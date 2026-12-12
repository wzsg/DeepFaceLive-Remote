#include "RemoteStreamClient.h"

#include <QDateTime>
#include <QHostInfo>
#include <QMetaObject>
#include <QNetworkDatagram>
#include <algorithm>
#include <nlohmann/json.hpp>

namespace dfl {

using json = nlohmann::json;

// ===================== MediaWorker =====================

MediaWorker::MediaWorker(QObject *parent)
    : QObject(parent)
{
}

MediaWorker::~MediaWorker()
{
    shutdownOnThread();
}

void MediaWorker::initializeOnThread()
{
    if (m_udp) {
        return;
    }

    m_udp = new QUdpSocket(this);
    m_udp->bind(QHostAddress::AnyIPv4, 0);
    m_udp->setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 4 * 1024 * 1024);
    m_udp->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 4 * 1024 * 1024);
    m_udp->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_udp, &QUdpSocket::readyRead, this, &MediaWorker::onUdpReadyRead);

    m_tickTimer = new QTimer(this);
    m_tickTimer->setInterval(500);
    connect(m_tickTimer, &QTimer::timeout, this, &MediaWorker::onPeriodicTick);
    m_tickTimer->start();

    m_statsWindowStartMs = QDateTime::currentMSecsSinceEpoch();
}

void MediaWorker::shutdownOnThread()
{
    m_active = false;
    if (m_tickTimer) {
        m_tickTimer->stop();
        delete m_tickTimer;
        m_tickTimer = nullptr;
    }
    if (m_udp) {
        m_udp->close();
        delete m_udp;
        m_udp = nullptr;
    }
}

void MediaWorker::startSession(
    quint32 ipv4Addr, quint16 udpPort, quint32 sessionId, int fps, int bitrateKbps)
{
    if (!m_udp) {
        initializeOnThread();
    }

    m_serverAddr = QHostAddress(ipv4Addr);
    m_serverUdpPort = udpPort;
    m_sessionId = sessionId;
    m_txFrameId = 0;
    m_txFramesTotal = 0;
    m_rxFramesTotal = 0;
    m_winTxFrames = 0;
    m_winRxFrames = 0;
    m_winTxBytes = 0;
    m_winRxBytes = 0;
    m_lastVideoLatencyMs = 0;
    m_statsWindowStartMs = QDateTime::currentMSecsSinceEpoch();

    m_reassembler.reset();
    m_decoder.reset();
    m_encoder.configure(fps, bitrateKbps, 60);
    m_encoder.forceIdr();

    m_active = true;
    sendBindPing();
}

void MediaWorker::stopSession()
{
    m_active = false;
    m_sessionId = 0;
    m_reassembler.reset();
}

void MediaWorker::updateEncoderConfig(int fps, int bitrateKbps)
{
    m_encoder.configure(fps, bitrateKbps, 60);
    m_encoder.forceIdr();
}

void MediaWorker::forceEncoderIdr()
{
    m_encoder.forceIdr();
}

void MediaWorker::enqueueCaptureFrame(const QVideoFrame &frame)
{
    {
        std::lock_guard<std::mutex> lock(m_inMutex);
        m_pendingInFrame = frame;
    }
    if (!m_encodeScheduled.exchange(true)) {
        QMetaObject::invokeMethod(this, &MediaWorker::processPendingEncode, Qt::QueuedConnection);
    }
}

bool MediaWorker::takeDecodedFrame(QVideoFrame &outFrame, int &outLatencyMs)
{
    m_renderNotifyPending.store(false);
    std::lock_guard<std::mutex> lock(m_outMutex);
    if (!m_hasDecodedFrame) {
        return false;
    }
    outFrame = m_latestDecodedFrame;
    outLatencyMs = m_latestDecodedLatencyMs;
    m_hasDecodedFrame = false;
    return true;
}

void MediaWorker::processPendingEncode()
{
    m_encodeScheduled.store(false);
    if (!m_active || !m_udp || m_sessionId == 0) {
        return;
    }

    QVideoFrame frame;
    {
        std::lock_guard<std::mutex> lock(m_inMutex);
        frame = m_pendingInFrame;
        m_pendingInFrame = QVideoFrame();
    }
    if (!frame.isValid()) {
        return;
    }

    const uint32_t tsMs = monotonicMs32();
    auto encoded = m_encoder.encode(frame);
    if (!encoded.has_value()) {
        return;
    }

    ++m_txFrameId;
    ++m_txFramesTotal;
    ++m_winTxFrames;
    m_winTxBytes += static_cast<uint64_t>(encoded->annexB.size());

    const auto packets = chunkFrame(reinterpret_cast<const uint8_t *>(encoded->annexB.constData()),
                                    static_cast<int>(encoded->annexB.size()),
                                    kPktUpstreamH264,
                                    encoded->isKeyframe,
                                    m_sessionId,
                                    m_txFrameId,
                                    tsMs);

    for (const QByteArray &pkt : packets) {
        m_udp->writeDatagram(pkt, m_serverAddr, m_serverUdpPort);
    }
}

void MediaWorker::sendBindPing()
{
    if (!m_active || !m_udp || m_sessionId == 0) {
        return;
    }
    PacketHeader hdr;
    hdr.pktType = kPktUdpBindPing;
    hdr.flags = kFlagNone;
    hdr.sessionId = m_sessionId;
    hdr.frameId = 0;
    hdr.timestampMs = monotonicMs32();
    hdr.chunkIdx = 0;
    hdr.chunkCnt = 0;
    m_udp->writeDatagram(packHeader(hdr), m_serverAddr, m_serverUdpPort);
}

void MediaWorker::sendUdpReqIdr()
{
    if (!m_active || !m_udp || m_sessionId == 0) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastIdrReqSentMs < 80) {
        return;
    }
    m_lastIdrReqSentMs = now;

    PacketHeader hdr;
    hdr.pktType = kPktUdpReqIdr;
    hdr.flags = kFlagNone;
    hdr.sessionId = m_sessionId;
    hdr.frameId = 0;
    hdr.timestampMs = monotonicMs32();
    hdr.chunkIdx = 0;
    hdr.chunkCnt = 0;
    m_udp->writeDatagram(packHeader(hdr), m_serverAddr, m_serverUdpPort);
    emit upstreamNeedServerIdr();
}

void MediaWorker::onUdpReadyRead()
{
    if (!m_udp) {
        return;
    }

    while (m_udp->hasPendingDatagrams()) {
        const QNetworkDatagram dgram = m_udp->receiveDatagram(2048);
        const QByteArray buf = dgram.data();
        if (buf.size() < kHeaderSize || !m_active) {
            continue;
        }

        const auto *raw = reinterpret_cast<const uint8_t *>(buf.constData());
        const auto hdrOpt = unpackHeader(raw, static_cast<int>(buf.size()));
        if (!hdrOpt.has_value() || hdrOpt->sessionId != m_sessionId) {
            continue;
        }

        const PacketHeader &hdr = *hdrOpt;
        if (hdr.pktType == kPktUdpBindPing) {
            continue;
        }
        if (hdr.pktType == kPktUdpReqIdr) {
            m_encoder.forceIdr();
            continue;
        }
        if (hdr.pktType != kPktDownstreamH264) {
            continue;
        }

        const int payloadLen = static_cast<int>(buf.size()) - kHeaderSize;
        m_winRxBytes += static_cast<uint64_t>(std::max(0, payloadLen));

        auto pushRes = m_reassembler.pushPacket(hdr, raw + kHeaderSize, payloadLen);
        if (pushRes.needIdr) {
            sendUdpReqIdr();
        }

        if (pushRes.frame.has_value()) {
            const AssembledFrame &af = *pushRes.frame;
            auto decodedVf = m_decoder.decode(
                reinterpret_cast<const uint8_t *>(af.data.constData()),
                static_cast<int>(af.data.size()));
            if (!decodedVf.has_value()) {
                sendUdpReqIdr();
                continue;
            }

            ++m_rxFramesTotal;
            ++m_winRxFrames;

            const uint32_t nowMs = monotonicMs32();
            const int roundTripVideoMs = static_cast<int>(nowMs - af.timestampMs);
            m_lastVideoLatencyMs = std::clamp(roundTripVideoMs, 0, 5000);

            {
                std::lock_guard<std::mutex> lock(m_outMutex);
                m_latestDecodedFrame = std::move(*decodedVf);
                m_latestDecodedLatencyMs = m_lastVideoLatencyMs;
                m_hasDecodedFrame = true;
            }
            if (!m_renderNotifyPending.exchange(true)) {
                emit decodedFrameReady();
            }
        }
    }
}

void MediaWorker::onPeriodicTick()
{
    if (!m_active) {
        return;
    }

    sendBindPing();

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const double dtSec = std::max(0.05, (now - m_statsWindowStartMs) / 1000.0);

    MediaStatsSnapshot snap;
    snap.txFps = m_winTxFrames / dtSec;
    snap.rxFps = m_winRxFrames / dtSec;
    snap.txBitrateKbps = static_cast<int>((m_winTxBytes * 8.0 / 1000.0) / dtSec);
    snap.rxBitrateKbps = static_cast<int>((m_winRxBytes * 8.0 / 1000.0) / dtSec);
    snap.videoLatencyMs = m_lastVideoLatencyMs;
    snap.txFrames = m_txFramesTotal;
    snap.rxFrames = m_rxFramesTotal;
    snap.droppedFrames = m_reassembler.droppedFrames();

    m_winTxFrames = 0;
    m_winRxFrames = 0;
    m_winTxBytes = 0;
    m_winRxBytes = 0;
    m_statsWindowStartMs = now;

    emit statsUpdated(snap);
}

// ===================== RemoteStreamClient =====================

RemoteStreamClient::RemoteStreamClient(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<dfl::MediaStatsSnapshot>("dfl::MediaStatsSnapshot");

    m_worker = new MediaWorker();
    m_worker->moveToThread(&m_mediaThread);
    connect(&m_mediaThread, &QThread::started, m_worker, &MediaWorker::initializeOnThread);
    connect(&m_mediaThread, &QThread::finished, m_worker, &QObject::deleteLater);

    connect(m_worker,
            &MediaWorker::decodedFrameReady,
            this,
            &RemoteStreamClient::onWorkerDecodedFrame,
            Qt::QueuedConnection);
    connect(m_worker,
            &MediaWorker::statsUpdated,
            this,
            &RemoteStreamClient::onWorkerStats,
            Qt::QueuedConnection);
    connect(m_worker,
            &MediaWorker::upstreamNeedServerIdr,
            this,
            &RemoteStreamClient::requestRemoteKeyframe,
            Qt::QueuedConnection);

    m_mediaThread.start(QThread::HighPriority);

    connect(&m_tcp, &QTcpSocket::connected, this, &RemoteStreamClient::onTcpConnected);
    connect(&m_tcp, &QTcpSocket::disconnected, this, &RemoteStreamClient::onTcpDisconnected);
    connect(&m_tcp, &QTcpSocket::readyRead, this, &RemoteStreamClient::onTcpReadyRead);
    connect(&m_tcp, &QTcpSocket::errorOccurred, this, &RemoteStreamClient::onTcpError);

    m_pingTimer.setInterval(1000);
    connect(&m_pingTimer, &QTimer::timeout, this, &RemoteStreamClient::onPingTimer);
}

RemoteStreamClient::~RemoteStreamClient()
{
    disconnectFromServer();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, &MediaWorker::shutdownOnThread, Qt::BlockingQueuedConnection);
        m_worker = nullptr;
    }
    m_mediaThread.quit();
    m_mediaThread.wait();
}

QString RemoteStreamClient::statusText() const
{
    switch (m_statusKind) {
    case StatusKind::Disconnected:
        return tr("Disconnected");
    case StatusKind::InvalidEndpoint:
        return tr("Invalid host or port");
    case StatusKind::Connecting:
        return tr("Connecting to %1:%2...").arg(m_targetHost).arg(m_targetTcpPort);
    case StatusKind::Negotiating:
        return tr("TCP connected, negotiating session...");
    case StatusKind::Streaming:
        return tr("Streaming with %1 (UDP:%2)").arg(m_remoteServerName).arg(m_remoteUdpPort);
    case StatusKind::ConnectionError:
        return tr("Connection error: %1").arg(m_lastError);
    }
    return tr("Disconnected");
}

void RemoteStreamClient::setRemoteVideoSink(QVideoSink *sink)
{
    m_remoteSink = sink;
}

void RemoteStreamClient::connectToServer(const QString &host, int tcpPort, int fps, int bitrateKbps)
{
    disconnectFromServer();

    const QString trimmed = host.trimmed();
    if (trimmed.isEmpty() || tcpPort <= 0 || tcpPort > 65535) {
        m_statusKind = StatusKind::InvalidEndpoint;
        emit stateChanged();
        return;
    }

    m_cfgFps = fps;
    m_cfgBitrateKbps = bitrateKbps;
    m_connecting = true;
    m_connected = false;
    m_welcomed = false;
    m_tcpReadBuf.clear();
    m_targetHost = trimmed;
    m_targetTcpPort = tcpPort;
    m_statusKind = StatusKind::Connecting;
    emit stateChanged();

    m_tcp.connectToHost(trimmed, static_cast<quint16>(tcpPort));
}

void RemoteStreamClient::disconnectFromServer()
{
    m_pingTimer.stop();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, &MediaWorker::stopSession, Qt::QueuedConnection);
    }

    if (m_tcp.state() != QAbstractSocket::UnconnectedState) {
        m_tcp.disconnectFromHost();
        if (m_tcp.state() != QAbstractSocket::UnconnectedState) {
            m_tcp.abort();
        }
    }

    const bool changed = m_connected || m_connecting || (m_statusKind != StatusKind::Disconnected);
    m_connected = false;
    m_connecting = false;
    m_welcomed = false;
    m_sessionId = 0;
    m_stats = MediaStatsSnapshot{};
    m_rttMs = 0;
    m_statusKind = StatusKind::Disconnected;
    if (changed) {
        emit stateChanged();
        emit telemetryChanged();
    }
}

void RemoteStreamClient::submitVideoFrame(const QVideoFrame &frame)
{
    if (m_connected && m_welcomed && m_worker) {
        m_worker->enqueueCaptureFrame(frame);
    }
}

void RemoteStreamClient::updateStreamConfig(int width, int height, int fps, int bitrateKbps)
{
    m_cfgWidth = width;
    m_cfgHeight = height;
    m_cfgFps = fps;
    m_cfgBitrateKbps = bitrateKbps;

    if (m_worker) {
        QMetaObject::invokeMethod(
            m_worker,
            [w = m_worker, fps, bitrateKbps]() { w->updateEncoderConfig(fps, bitrateKbps); },
            Qt::QueuedConnection);
    }

    if (m_connected && m_welcomed) {
        json msg = {
            {"type", "stream_config"},
            {"width", width},
            {"height", height},
            {"fps", fps},
            {"bitrate_kbps", bitrateKbps},
        };
        sendTcpJson(QByteArray::fromStdString(msg.dump()));
    }
}

void RemoteStreamClient::setEffectMode(const QString &mode)
{
    if (mode.isEmpty()) {
        return;
    }
    m_effectMode = mode;
    emit stateChanged();

    if (m_connected && m_welcomed) {
        json msg = {
            {"type", "effect_config"},
            {"mode", mode.toStdString()},
        };
        sendTcpJson(QByteArray::fromStdString(msg.dump()));
    }
}

void RemoteStreamClient::requestRemoteKeyframe()
{
    if (m_connected && m_welcomed) {
        json msg = {{"type", "request_idr"}};
        sendTcpJson(QByteArray::fromStdString(msg.dump()));
    }
}

void RemoteStreamClient::onTcpConnected()
{
    m_tcp.setSocketOption(QAbstractSocket::LowDelayOption, 1);
    m_connecting = false;
    m_connected = true;
    m_statusKind = StatusKind::Negotiating;
    emit stateChanged();

    json hello = {
        {"type", "hello"},
        {"version", kProtocolVersion},
        {"client_name", "DeepFaceLive-Remote-Qt"},
    };
    sendTcpJson(QByteArray::fromStdString(hello.dump()));
}

void RemoteStreamClient::onTcpDisconnected()
{
    m_pingTimer.stop();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, &MediaWorker::stopSession, Qt::QueuedConnection);
    }
    m_connected = false;
    m_connecting = false;
    m_welcomed = false;
    m_sessionId = 0;
    m_statusKind = StatusKind::Disconnected;
    emit stateChanged();
}

void RemoteStreamClient::onTcpError(QAbstractSocket::SocketError /*err*/)
{
    m_pingTimer.stop();
    if (m_worker) {
        QMetaObject::invokeMethod(m_worker, &MediaWorker::stopSession, Qt::QueuedConnection);
    }
    m_connected = false;
    m_connecting = false;
    m_welcomed = false;
    m_lastError = m_tcp.errorString();
    m_statusKind = StatusKind::ConnectionError;
    emit stateChanged();
}

void RemoteStreamClient::onTcpReadyRead()
{
    m_tcpReadBuf.append(m_tcp.readAll());
    int nlIdx = -1;
    while ((nlIdx = static_cast<int>(m_tcpReadBuf.indexOf('\n'))) >= 0) {
        const QByteArray line = m_tcpReadBuf.left(nlIdx).trimmed();
        m_tcpReadBuf.remove(0, nlIdx + 1);
        if (!line.isEmpty()) {
            handleJsonMessage(line);
        }
    }
}

void RemoteStreamClient::sendTcpJson(const QByteArray &jsonLine)
{
    if (m_tcp.state() == QAbstractSocket::ConnectedState) {
        m_tcp.write(jsonLine);
        m_tcp.write("\n", 1);
        m_tcp.flush();
    }
}

void RemoteStreamClient::handleJsonMessage(const QByteArray &line)
{
    json msg;
    try {
        msg = json::parse(line.constData(), line.constData() + line.size());
    } catch (...) {
        return;
    }

    const std::string type = msg.value("type", "");
    if (type == "welcome") {
        m_sessionId = msg.value("session_id", 0U);
        const int udpPort = msg.value("udp_port", 9001);
        m_remoteServerName = QString::fromStdString(msg.value("server_name", "DFL Server"));
        const std::string srvEffect = msg.value("effect_mode", "");
        if (!srvEffect.empty()) {
            m_effectMode = QString::fromStdString(srvEffect);
        }

        bool okIpv4 = false;
        quint32 ipv4 = m_tcp.peerAddress().toIPv4Address(&okIpv4);
        if (!okIpv4) {
            ipv4 = QHostAddress(QHostAddress::LocalHost).toIPv4Address();
        }

        m_welcomed = true;
        m_remoteUdpPort = udpPort;
        m_statusKind = StatusKind::Streaming;
        emit stateChanged();

        if (m_worker) {
            const quint32 sid = m_sessionId;
            const quint16 uport = static_cast<quint16>(udpPort);
            const int fps = m_cfgFps;
            const int br = m_cfgBitrateKbps;
            QMetaObject::invokeMethod(
                m_worker,
                [w = m_worker, ipv4, uport, sid, fps, br]() {
                    w->startSession(ipv4, uport, sid, fps, br);
                },
                Qt::QueuedConnection);
        }

        updateStreamConfig(m_cfgWidth, m_cfgHeight, m_cfgFps, m_cfgBitrateKbps);
        m_pingTimer.start();
        onPingTimer();
    } else if (type == "pong") {
        const uint32_t sentTs = msg.value("client_ts_ms", 0U);
        const uint32_t nowTs = monotonicMs32();
        m_rttMs = std::clamp(static_cast<int>(nowTs - sentTs), 0, 5000);
        const std::string srvEffect = msg.value("effect_mode", "");
        if (!srvEffect.empty()) {
            const QString qMode = QString::fromStdString(srvEffect);
            if (m_effectMode != qMode) {
                m_effectMode = qMode;
                emit stateChanged();
            }
        }
        emit telemetryChanged();
    } else if (type == "request_idr") {
        if (m_worker) {
            QMetaObject::invokeMethod(m_worker, &MediaWorker::forceEncoderIdr, Qt::QueuedConnection);
        }
    }
}

void RemoteStreamClient::onPingTimer()
{
    if (!m_connected || !m_welcomed) {
        return;
    }
    ++m_pingSeq;
    json ping = {
        {"type", "ping"},
        {"seq", m_pingSeq},
        {"client_ts_ms", monotonicMs32()},
    };
    sendTcpJson(QByteArray::fromStdString(ping.dump()));
}

void RemoteStreamClient::onWorkerDecodedFrame()
{
    if (!m_worker) {
        return;
    }
    QVideoFrame vf;
    int latencyMs = 0;
    if (m_worker->takeDecodedFrame(vf, latencyMs)) {
        m_stats.videoLatencyMs = latencyMs;
        if (m_remoteSink && vf.isValid()) {
            m_remoteSink->setVideoFrame(vf);
        }
    }
}

void RemoteStreamClient::onWorkerStats(dfl::MediaStatsSnapshot stats)
{
    m_stats = stats;
    emit telemetryChanged();
}

} // namespace dfl
