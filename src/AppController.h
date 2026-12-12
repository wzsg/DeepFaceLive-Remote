#pragma once

#include "AutoUpdater.h"
#include "MdnsDiscovery.h"
#include "RemoteStreamClient.h"
#include "VideoCaptureSource.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVariantList>
#include <QVideoSink>
#include <QtQml/qqmlregistration.h>

class AppController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // App, system & language metadata
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(QString qtVersion READ qtVersion CONSTANT)
    Q_PROPERTY(QString platformName READ platformName CONSTANT)
    Q_PROPERTY(QVariantList availableLanguages READ availableLanguages CONSTANT)
    Q_PROPERTY(QString currentLanguage READ currentLanguage NOTIFY languageChanged)

    // mDNS discovery & connection
    Q_PROPERTY(QVariantList discoveredServers READ discoveredServers NOTIFY discoveredServersChanged)
    Q_PROPERTY(bool scanning READ isScanning NOTIFY scanningChanged)
    Q_PROPERTY(QString serverHost READ serverHost WRITE setServerHost NOTIFY serverEndpointChanged)
    Q_PROPERTY(int serverPort READ serverPort WRITE setServerPort NOTIFY serverEndpointChanged)
    Q_PROPERTY(bool connected READ isConnected NOTIFY connectionStateChanged)
    Q_PROPERTY(bool connecting READ isConnecting NOTIFY connectionStateChanged)
    Q_PROPERTY(QString statusText READ statusText NOTIFY connectionStateChanged)

    // Capture & encoding config
    Q_PROPERTY(QStringList videoSources READ videoSources NOTIFY videoSourcesChanged)
    Q_PROPERTY(int currentSourceIndex READ currentSourceIndex NOTIFY captureConfigChanged)
    Q_PROPERTY(QString resolutionPreset READ resolutionPreset NOTIFY captureConfigChanged)
    Q_PROPERTY(int targetFps READ targetFps NOTIFY captureConfigChanged)
    Q_PROPERTY(int bitrateKbps READ bitrateKbps NOTIFY captureConfigChanged)
    Q_PROPERTY(bool capturing READ isCapturing NOTIFY capturingChanged)
    Q_PROPERTY(QString effectMode READ effectMode NOTIFY connectionStateChanged)

    // Live telemetry
    Q_PROPERTY(double txFps READ txFps NOTIFY telemetryChanged)
    Q_PROPERTY(double rxFps READ rxFps NOTIFY telemetryChanged)
    Q_PROPERTY(int txBitrateKbps READ txBitrateKbps NOTIFY telemetryChanged)
    Q_PROPERTY(int rxBitrateKbps READ rxBitrateKbps NOTIFY telemetryChanged)
    Q_PROPERTY(int rttMs READ rttMs NOTIFY telemetryChanged)
    Q_PROPERTY(int videoLatencyMs READ videoLatencyMs NOTIFY telemetryChanged)
    Q_PROPERTY(quint64 txFrames READ txFrames NOTIFY telemetryChanged)
    Q_PROPERTY(quint64 rxFrames READ rxFrames NOTIFY telemetryChanged)
    Q_PROPERTY(quint64 droppedFrames READ droppedFrames NOTIFY telemetryChanged)

    // Auto-update
    Q_PROPERTY(bool updateAvailable READ isUpdateAvailable NOTIFY updateStateChanged)
    Q_PROPERTY(bool updateForce READ isUpdateForce NOTIFY updateStateChanged)
    Q_PROPERTY(bool updateBusy READ isUpdateBusy NOTIFY updateStateChanged)
    Q_PROPERTY(bool updateChecking READ isUpdateChecking NOTIFY updateStateChanged)
    Q_PROPERTY(bool updateDownloading READ isUpdateDownloading NOTIFY updateStateChanged)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY updateStateChanged)
    Q_PROPERTY(QString updateReleaseNotes READ updateReleaseNotes NOTIFY updateStateChanged)
    Q_PROPERTY(QString updateAssetName READ updateAssetName NOTIFY updateStateChanged)
    Q_PROPERTY(double updateSizeMb READ updateSizeMb NOTIFY updateStateChanged)
    Q_PROPERTY(double updateProgress READ updateProgress NOTIFY updateStateChanged)
    Q_PROPERTY(QString updateStatusText READ updateStatusText NOTIFY updateStateChanged)
    Q_PROPERTY(bool updateDialogVisible READ isUpdateDialogVisible WRITE setUpdateDialogVisible NOTIFY updateDialogVisibleChanged)

public:
    explicit AppController(QObject *parent = nullptr);
    ~AppController() override;

    QString appVersion() const;
    QString qtVersion() const;
    QString platformName() const;

    QVariantList availableLanguages() const;
    QString currentLanguage() const { return m_currentLanguage; }
    Q_INVOKABLE void setLanguage(const QString &langCode);

    QVariantList discoveredServers() const { return m_mdns.servicesVariant(); }
    bool isScanning() const { return m_mdns.isScanning(); }

    QString serverHost() const { return m_serverHost; }
    void setServerHost(const QString &host);
    int serverPort() const { return m_serverPort; }
    void setServerPort(int port);

    bool isConnected() const { return m_client.isConnected(); }
    bool isConnecting() const { return m_client.isConnecting(); }
    QString statusText() const { return m_client.statusText(); }

    QStringList videoSources() const { return m_capture.availableSources(); }
    int currentSourceIndex() const { return m_capture.currentSourceIndex(); }
    QString resolutionPreset() const;
    int targetFps() const { return m_capture.targetFps(); }
    int bitrateKbps() const { return m_bitrateKbps; }
    bool isCapturing() const { return m_capture.isRunning(); }
    QString effectMode() const { return m_client.effectMode(); }

    double txFps() const { return m_client.mediaStats().txFps; }
    double rxFps() const { return m_client.mediaStats().rxFps; }
    int txBitrateKbps() const { return m_client.mediaStats().txBitrateKbps; }
    int rxBitrateKbps() const { return m_client.mediaStats().rxBitrateKbps; }
    int rttMs() const { return m_client.rttMs(); }
    int videoLatencyMs() const { return m_client.mediaStats().videoLatencyMs; }
    quint64 txFrames() const { return m_client.mediaStats().txFrames; }
    quint64 rxFrames() const { return m_client.mediaStats().rxFrames; }
    quint64 droppedFrames() const { return m_client.mediaStats().droppedFrames; }

    bool isUpdateAvailable() const { return m_updater.isUpdateAvailable(); }
    bool isUpdateForce() const { return m_updater.isForceUpdate(); }
    bool isUpdateBusy() const { return m_updater.isBusy(); }
    bool isUpdateChecking() const { return m_updater.isChecking(); }
    bool isUpdateDownloading() const { return m_updater.isDownloading(); }
    QString latestVersion() const { return m_updater.latestVersion(); }
    QString updateReleaseNotes() const { return m_updater.releaseNotes(m_currentLanguage); }
    QString updateAssetName() const { return m_updater.assetName(); }
    double updateSizeMb() const { return static_cast<double>(m_updater.assetSize()) / (1024.0 * 1024.0); }
    double updateProgress() const { return m_updater.downloadProgress(); }
    QString updateStatusText() const { return m_updater.statusText(); }
    bool isUpdateDialogVisible() const { return m_updateDialogVisible; }
    void setUpdateDialogVisible(bool visible);

    Q_INVOKABLE void setLocalVideoSink(QVideoSink *sink);
    Q_INVOKABLE void setRemoteVideoSink(QVideoSink *sink);

    Q_INVOKABLE void scanLanServers();
    Q_INVOKABLE void selectDiscoveredServer(int index);
    Q_INVOKABLE void toggleConnect();
    Q_INVOKABLE void connectServer();
    Q_INVOKABLE void disconnectServer();

    Q_INVOKABLE void refreshVideoSources();
    Q_INVOKABLE void applyCaptureSettings(int sourceIdx,
                                          const QString &resolution,
                                          int fps,
                                          int bitrateKbps);
    Q_INVOKABLE void toggleCapture();
    Q_INVOKABLE void selectEffectMode(const QString &mode);
    Q_INVOKABLE void requestKeyframe();

    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void openUpdateDialog();
    Q_INVOKABLE void closeUpdateDialog();
    Q_INVOKABLE void startUpdate();
    Q_INVOKABLE void cancelUpdateDownload();
    Q_INVOKABLE void skipUpdateVersion();

signals:
    void languageChanged();
    void discoveredServersChanged();
    void scanningChanged();
    void serverEndpointChanged();
    void connectionStateChanged();
    void videoSourcesChanged();
    void captureConfigChanged();
    void capturingChanged();
    void telemetryChanged();
    void updateStateChanged();
    void updateDialogVisibleChanged();

private:
    void applyLanguageInternal(const QString &langCode, bool persist);
    static QString detectDefaultLanguage();

    QTranslator m_translator;
    QString m_currentLanguage = QStringLiteral("en_US");

    dfl::MdnsDiscovery m_mdns;
    dfl::VideoCaptureSource m_capture;
    dfl::RemoteStreamClient m_client;
    dfl::AutoUpdater m_updater;

    QString m_serverHost = QStringLiteral("127.0.0.1");
    int m_serverPort = 9000;
    int m_bitrateKbps = 4000;
    bool m_updateDialogVisible = false;
};
