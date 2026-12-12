#include "AppController.h"

#include <QSysInfo>
#include <QTimer>

AppController::AppController(QObject *parent)
    : QObject(parent)
{
    connect(&m_mdns, &dfl::MdnsDiscovery::servicesChanged, this, [this]() {
        emit discoveredServersChanged();
        // Auto-populate endpoint if we found a LAN server and aren't connected yet
        if (!m_client.isConnected() && !m_client.isConnecting() && !m_mdns.services().empty()) {
            const auto &first = m_mdns.services().front();
            setServerHost(first.hostAddress);
            setServerPort(first.tcpPort);
        }
    });
    connect(&m_mdns, &dfl::MdnsDiscovery::scanningChanged, this, &AppController::scanningChanged);

    connect(&m_capture,
            &dfl::VideoCaptureSource::sourcesChanged,
            this,
            &AppController::videoSourcesChanged);
    connect(&m_capture,
            &dfl::VideoCaptureSource::runningChanged,
            this,
            &AppController::capturingChanged);
    connect(&m_capture,
            &dfl::VideoCaptureSource::frameCaptured,
            &m_client,
            &dfl::RemoteStreamClient::submitVideoFrame);

    connect(&m_client,
            &dfl::RemoteStreamClient::stateChanged,
            this,
            &AppController::connectionStateChanged);
    connect(&m_client,
            &dfl::RemoteStreamClient::telemetryChanged,
            this,
            &AppController::telemetryChanged);

    // Start local preview & auto-scan LAN on startup
    QTimer::singleShot(100, this, [this]() {
        m_capture.refreshDevices();
        m_capture.start();
        m_mdns.startScan(1500);
    });
}

AppController::~AppController()
{
    m_capture.stop();
    m_client.disconnectFromServer();
}

QString AppController::appVersion() const
{
#ifdef APP_VERSION
    return QStringLiteral(APP_VERSION);
#else
    return QStringLiteral("0.1.0");
#endif
}

QString AppController::qtVersion() const
{
    return QString::fromLatin1(qVersion());
}

QString AppController::platformName() const
{
    return QSysInfo::prettyProductName();
}

void AppController::setServerHost(const QString &host)
{
    const QString trimmed = host.trimmed();
    if (m_serverHost != trimmed) {
        m_serverHost = trimmed;
        emit serverEndpointChanged();
    }
}

void AppController::setServerPort(int port)
{
    if (port > 0 && port <= 65535 && m_serverPort != port) {
        m_serverPort = port;
        emit serverEndpointChanged();
    }
}

QString AppController::resolutionPreset() const
{
    return QStringLiteral("%1x%2").arg(m_capture.targetWidth()).arg(m_capture.targetHeight());
}

void AppController::setLocalVideoSink(QVideoSink *sink)
{
    m_capture.setPreviewSink(sink);
}

void AppController::setRemoteVideoSink(QVideoSink *sink)
{
    m_client.setRemoteVideoSink(sink);
}

void AppController::scanLanServers()
{
    m_mdns.startScan(1500);
}

void AppController::selectDiscoveredServer(int index)
{
    const auto &list = m_mdns.services();
    if (index >= 0 && static_cast<size_t>(index) < list.size()) {
        const auto &svc = list[static_cast<size_t>(index)];
        setServerHost(svc.hostAddress);
        setServerPort(svc.tcpPort);
    }
}

void AppController::toggleConnect()
{
    if (m_client.isConnected() || m_client.isConnecting()) {
        disconnectServer();
    } else {
        connectServer();
    }
}

void AppController::connectServer()
{
    if (!m_capture.isRunning()) {
        m_capture.start();
    }
    m_client.updateStreamConfig(
        m_capture.targetWidth(), m_capture.targetHeight(), m_capture.targetFps(), m_bitrateKbps);
    m_client.connectToServer(m_serverHost, m_serverPort, m_capture.targetFps(), m_bitrateKbps);
}

void AppController::disconnectServer()
{
    m_client.disconnectFromServer();
}

void AppController::refreshVideoSources()
{
    m_capture.refreshDevices();
}

void AppController::applyCaptureSettings(int sourceIdx,
                                         const QString &resolution,
                                         int fps,
                                         int bitrateKbps)
{
    int w = 1280;
    int h = 720;
    const QStringList parts = resolution.split(QLatin1Char('x'), Qt::SkipEmptyParts);
    if (parts.size() == 2) {
        const int pw = parts[0].toInt();
        const int ph = parts[1].toInt();
        if (pw >= 320 && ph >= 240) {
            w = pw;
            h = ph;
        }
    }

    m_bitrateKbps = std::clamp(bitrateKbps, 500, 20000);
    m_capture.configure(sourceIdx, w, h, fps);
    m_client.updateStreamConfig(w, h, fps, m_bitrateKbps);
    emit captureConfigChanged();
}

void AppController::toggleCapture()
{
    if (m_capture.isRunning()) {
        m_capture.stop();
    } else {
        m_capture.start();
    }
}

void AppController::selectEffectMode(const QString &mode)
{
    m_client.setEffectMode(mode);
}

void AppController::requestKeyframe()
{
    m_client.requestRemoteKeyframe();
}
