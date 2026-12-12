#pragma once

#include "H264Codec.h"
#include "Protocol.h"

#include <QHostAddress>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QVideoFrame>
#include <QVideoSink>
#include <atomic>
#include <mutex>

namespace dfl {

struct MediaStatsSnapshot
{
    double txFps = 0.0;
    double rxFps = 0.0;
    int txBitrateKbps = 0;
    int rxBitrateKbps = 0;
    int videoLatencyMs = 0;
    uint64_t txFrames = 0;
    uint64_t rxFrames = 0;
    uint64_t droppedFrames = 0;
};

class MediaWorker : public QObject
{
    Q_OBJECT

public:
    explicit MediaWorker(QObject *parent = nullptr);
    ~MediaWorker() override;

    // Thread-safe latest-frame-wins submission from capture source
    void enqueueCaptureFrame(const QVideoFrame &frame);
    bool takeDecodedFrame(QVideoFrame &outFrame, int &outLatencyMs);

public slots:
    void initializeOnThread();
    void shutdownOnThread();
    void startSession(quint32 ipv4Addr, quint16 udpPort, quint32 sessionId, int fps, int bitrateKbps);
    void stopSession();
    void updateEncoderConfig(int fps, int bitrateKbps);
    void forceEncoderIdr();
    void processPendingEncode();

signals:
    void decodedFrameReady();
    void upstreamNeedServerIdr();
    void statsUpdated(dfl::MediaStatsSnapshot stats);

private slots:
    void onUdpReadyRead();
    void onPeriodicTick();

private:
    void sendBindPing();
    void sendUdpReqIdr();

    QUdpSocket *m_udp = nullptr;
    QTimer *m_tickTimer = nullptr;

    bool m_active = false;
    QHostAddress m_serverAddr;
    quint16 m_serverUdpPort = 0;
    uint32_t m_sessionId = 0;

    OpenH264Encoder m_encoder;
    OpenH264Decoder m_decoder;
    H264FrameReassembler m_reassembler;

    uint32_t m_txFrameId = 0;
    uint64_t m_txFramesTotal = 0;
    uint64_t m_rxFramesTotal = 0;

    // Rolling window stats (updated every 500ms)
    qint64 m_statsWindowStartMs = 0;
    uint64_t m_winTxFrames = 0;
    uint64_t m_winRxFrames = 0;
    uint64_t m_winTxBytes = 0;
    uint64_t m_winRxBytes = 0;
    int m_lastVideoLatencyMs = 0;
    qint64 m_lastIdrReqSentMs = 0;

    // Coalesced upstream slot
    std::mutex m_inMutex;
    QVideoFrame m_pendingInFrame;
    std::atomic<bool> m_encodeScheduled{false};

    // Coalesced downstream slot
    std::mutex m_outMutex;
    QVideoFrame m_latestDecodedFrame;
    int m_latestDecodedLatencyMs = 0;
    bool m_hasDecodedFrame = false;
    std::atomic<bool> m_renderNotifyPending{false};
};

class RemoteStreamClient : public QObject
{
    Q_OBJECT

public:
    explicit RemoteStreamClient(QObject *parent = nullptr);
    ~RemoteStreamClient() override;

    bool isConnected() const { return m_connected; }
    bool isConnecting() const { return m_connecting; }
    QString statusText() const;
    QString remoteServerName() const { return m_remoteServerName; }
    QString effectMode() const { return m_effectMode; }
    void retranslate() { emit stateChanged(); }

    int rttMs() const { return m_rttMs; }
    const MediaStatsSnapshot &mediaStats() const { return m_stats; }

    void setRemoteVideoSink(QVideoSink *sink);
    void connectToServer(const QString &host, int tcpPort, int fps, int bitrateKbps);
    void disconnectFromServer();

    void submitVideoFrame(const QVideoFrame &frame);
    void updateStreamConfig(int width, int height, int fps, int bitrateKbps);
    void setEffectMode(const QString &mode);
    void requestRemoteKeyframe();

signals:
    void stateChanged();
    void telemetryChanged();

private slots:
    void onTcpConnected();
    void onTcpDisconnected();
    void onTcpReadyRead();
    void onTcpError(QAbstractSocket::SocketError err);
    void onPingTimer();
    void onWorkerDecodedFrame();
    void onWorkerStats(dfl::MediaStatsSnapshot stats);

private:
    enum class StatusKind
    {
        Disconnected,
        InvalidEndpoint,
        Connecting,
        Negotiating,
        Streaming,
        ConnectionError
    };

    void sendTcpJson(const QByteArray &jsonLine);
    void handleJsonMessage(const QByteArray &line);

    QTcpSocket m_tcp;
    QTimer m_pingTimer;
    QByteArray m_tcpReadBuf;

    QThread m_mediaThread;
    MediaWorker *m_worker = nullptr;
    QPointer<QVideoSink> m_remoteSink;

    bool m_connected = false;
    bool m_connecting = false;
    bool m_welcomed = false;
    uint32_t m_sessionId = 0;
    uint32_t m_pingSeq = 0;

    int m_cfgWidth = 1280;
    int m_cfgHeight = 720;
    int m_cfgFps = 30;
    int m_cfgBitrateKbps = 4000;

    StatusKind m_statusKind = StatusKind::Disconnected;
    QString m_targetHost;
    int m_targetTcpPort = 9000;
    int m_remoteUdpPort = 9001;
    QString m_lastError;
    QString m_remoteServerName;
    QString m_effectMode = QStringLiteral("merged_or_source");
    int m_rttMs = 0;
    MediaStatsSnapshot m_stats;
};

} // namespace dfl

Q_DECLARE_METATYPE(dfl::MediaStatsSnapshot)
