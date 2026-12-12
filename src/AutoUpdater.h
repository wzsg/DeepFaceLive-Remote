#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>

namespace dfl {

class AutoUpdater : public QObject
{
    Q_OBJECT

public:
    enum class State
    {
        Idle,
        Checking,
        UpToDate,
        UpdateAvailable,
        Downloading,
        Verifying,
        Installing,
        ReadyDryRun,
        Error
    };
    Q_ENUM(State)

    explicit AutoUpdater(QObject *parent = nullptr);
    ~AutoUpdater() override;

    State state() const { return m_state; }
    bool isUpdateAvailable() const { return m_updateAvailable; }
    bool isForceUpdate() const { return m_forceUpdate; }
    bool isChecking() const { return m_state == State::Checking; }
    bool isDownloading() const { return m_state == State::Downloading; }
    bool isBusy() const
    {
        return m_state == State::Checking || m_state == State::Downloading
               || m_state == State::Verifying || m_state == State::Installing;
    }

    QString currentVersion() const;
    QString latestVersion() const { return m_latestVersion; }
    QString releaseNotes(const QString &langCode) const;
    QString assetName() const { return m_assetName; }
    qint64 assetSize() const { return m_assetSize; }
    double downloadProgress() const { return m_downloadProgress; }
    QString statusText() const;
    QString verifiedFilePath() const { return m_verifiedFilePath; }

    void setManifestUrl(const QUrl &url) { m_manifestUrl = url; }
    QUrl manifestUrl() const { return m_manifestUrl; }

    void setDryRunInstall(bool dryRun) { m_dryRunInstall = dryRun; }

    void checkForUpdates(bool silent);
    void startDownloadAndInstall();
    void cancelDownload();
    void skipCurrentUpdateVersion();
    void retranslate();

signals:
    void stateChanged();
    void progressChanged();
    void promptUpdateRequested();

private slots:
    void onManifestFinished();
    void onDownloadReadyRead();
    void onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal);
    void onDownloadFinished();
    void onNetworkTimeout();

private:
    static QString detectPlatformAssetKey();
    static bool isNewerVersion(const QString &candidate, const QString &current);
    bool launchPlatformInstaller(const QString &packagePath, QString &outError);
    void setState(State s);
    void failWithError(const QString &errMsg);

    QNetworkAccessManager m_nam;
    QPointer<QNetworkReply> m_reply;
    QTimer m_timeoutTimer;

    QUrl m_manifestUrl;
    bool m_silentCheck = true;
    bool m_dryRunInstall = false;

    State m_state = State::Idle;
    bool m_updateAvailable = false;
    bool m_forceUpdate = false;

    QString m_latestVersion;
    QMap<QString, QString> m_notesByLang;
    QString m_selectedAssetKey;
    QString m_assetName;
    QUrl m_assetUrl;
    qint64 m_assetSize = 0;
    QString m_expectedSha256;

    QFile m_partFile;
    QCryptographicHash m_hasher{QCryptographicHash::Sha256};
    double m_downloadProgress = 0.0;
    QString m_verifiedFilePath;
    QString m_lastError;
};

} // namespace dfl
