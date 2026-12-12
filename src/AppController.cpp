#include "AppController.h"

#include <QCoreApplication>
#include <QLocale>
#include <QQmlEngine>
#include <QSettings>
#include <QSysInfo>
#include <QTimer>
#include <QVariantMap>

AppController::AppController(QObject *parent)
    : QObject(parent)
{
    // Load persisted language or detect from OS locale before QML binds properties
    QSettings settings;
    const QString initialLang = settings.value(QStringLiteral("ui/language"), detectDefaultLanguage()).toString();
    applyLanguageInternal(initialLang, false);

    connect(&m_mdns, &dfl::MdnsDiscovery::servicesChanged, this, [this]() {
        emit discoveredServersChanged();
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

    connect(&m_updater, &dfl::AutoUpdater::stateChanged, this, &AppController::updateStateChanged);
    connect(&m_updater,
            &dfl::AutoUpdater::progressChanged,
            this,
            &AppController::updateStateChanged);
    connect(&m_updater, &dfl::AutoUpdater::promptUpdateRequested, this, [this]() {
        // Do not interrupt active streaming with a modal dialog; bottom badge still lights up
        if (!m_client.isConnected() && !m_client.isConnecting()) {
            setUpdateDialogVisible(true);
        }
    });

    // Start local preview & auto-scan LAN on startup
    QTimer::singleShot(100, this, [this]() {
        m_capture.refreshDevices();
        m_capture.start();
        m_mdns.startScan(1500);
    });

    // Silent non-blocking update check 2s after startup
    QTimer::singleShot(2000, this, [this]() {
        m_updater.checkForUpdates(true);
    });
}

AppController::~AppController()
{
    m_capture.stop();
    m_client.disconnectFromServer();
}

QString AppController::detectDefaultLanguage()
{
    const QLocale sys = QLocale::system();
    if (sys.language() == QLocale::Chinese) {
        return QStringLiteral("zh_CN");
    }
    if (sys.language() == QLocale::Korean) {
        return QStringLiteral("ko_KR");
    }
    return QStringLiteral("en_US");
}

QVariantList AppController::availableLanguages() const
{
    return {
        QVariantMap{{QStringLiteral("code"), QStringLiteral("en_US")},
                    {QStringLiteral("label"), QStringLiteral("English")}},
        QVariantMap{{QStringLiteral("code"), QStringLiteral("zh_CN")},
                    {QStringLiteral("label"), QStringLiteral("简体中文")}},
        QVariantMap{{QStringLiteral("code"), QStringLiteral("ko_KR")},
                    {QStringLiteral("label"), QStringLiteral("한국어")}},
    };
}

void AppController::setLanguage(const QString &langCode)
{
    if (langCode != m_currentLanguage) {
        applyLanguageInternal(langCode, true);
    }
}

void AppController::applyLanguageInternal(const QString &langCode, bool persist)
{
    QString normalized = langCode;
    if (normalized != QLatin1String("en_US") && normalized != QLatin1String("zh_CN")
        && normalized != QLatin1String("ko_KR")) {
        normalized = QStringLiteral("en_US");
    }

    QCoreApplication::removeTranslator(&m_translator);
    if (normalized != QLatin1String("en_US")) {
        const QString qmPath = QStringLiteral(":/i18n/DeepFaceLiveRemote_%1.qm").arg(normalized);
        if (m_translator.load(qmPath)) {
            QCoreApplication::installTranslator(&m_translator);
        }
    }

    m_currentLanguage = normalized;
    if (persist) {
        QSettings settings;
        settings.setValue(QStringLiteral("ui/language"), normalized);
    }

    m_capture.retranslate();
    m_client.retranslate();
    m_updater.retranslate();
    emit languageChanged();

    if (QQmlEngine *eng = qmlEngine(this)) {
        eng->retranslate();
    }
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

void AppController::setUpdateDialogVisible(bool visible)
{
    if (m_updateDialogVisible != visible) {
        m_updateDialogVisible = visible;
        emit updateDialogVisibleChanged();
    }
}

void AppController::checkForUpdates()
{
    setUpdateDialogVisible(true);
    m_updater.checkForUpdates(false);
}

void AppController::openUpdateDialog()
{
    setUpdateDialogVisible(true);
    if (!m_updater.isUpdateAvailable() && !m_updater.isBusy()) {
        m_updater.checkForUpdates(false);
    }
}

void AppController::closeUpdateDialog()
{
    setUpdateDialogVisible(false);
}

void AppController::startUpdate()
{
    m_updater.startDownloadAndInstall();
}

void AppController::cancelUpdateDownload()
{
    m_updater.cancelDownload();
}

void AppController::skipUpdateVersion()
{
    m_updater.skipCurrentUpdateVersion();
    setUpdateDialogVisible(false);
}
