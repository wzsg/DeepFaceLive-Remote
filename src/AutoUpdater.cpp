#include "AutoUpdater.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QVersionNumber>
#include <algorithm>
#include <nlohmann/json.hpp>

namespace dfl {

using json = nlohmann::json;

namespace {

constexpr const char *kDefaultManifestUrl
    = "https://github.com/wzsg/DeepFaceLive-Remote/releases/latest/download/latest.json";

QString cleanVersionString(QString v)
{
    v = v.trimmed();
    if (v.startsWith(QLatin1Char('v')) || v.startsWith(QLatin1Char('V'))) {
        v.remove(0, 1);
    }
    return v;
}

} // namespace

AutoUpdater::AutoUpdater(QObject *parent)
    : QObject(parent)
{
    const QString envUrl = qEnvironmentVariable("DFL_UPDATE_MANIFEST_URL").trimmed();
    m_manifestUrl = QUrl(envUrl.isEmpty() ? QString::fromLatin1(kDefaultManifestUrl) : envUrl);

    m_timeoutTimer.setSingleShot(true);
    connect(&m_timeoutTimer, &QTimer::timeout, this, &AutoUpdater::onNetworkTimeout);
}

AutoUpdater::~AutoUpdater()
{
    cancelDownload();
}

QString AutoUpdater::currentVersion() const
{
#ifdef APP_VERSION
    return QStringLiteral(APP_VERSION);
#else
    return QStringLiteral("0.1.0");
#endif
}

QString AutoUpdater::releaseNotes(const QString &langCode) const
{
    if (m_notesByLang.contains(langCode) && !m_notesByLang.value(langCode).isEmpty()) {
        return m_notesByLang.value(langCode);
    }
    if (m_notesByLang.contains(QStringLiteral("en_US"))) {
        return m_notesByLang.value(QStringLiteral("en_US"));
    }
    return m_notesByLang.isEmpty() ? QString() : m_notesByLang.first();
}

QString AutoUpdater::statusText() const
{
    switch (m_state) {
    case State::Idle:
        return QString();
    case State::Checking:
        return tr("Checking for updates...");
    case State::UpToDate:
        return tr("You are running the latest version (v%1).").arg(currentVersion());
    case State::UpdateAvailable:
        return tr("New version v%1 is available!").arg(m_latestVersion);
    case State::Downloading:
        return tr("Downloading update (%1%)...")
            .arg(static_cast<int>(m_downloadProgress * 100.0 + 0.5));
    case State::Verifying:
        return tr("Verifying SHA-256 checksum...");
    case State::Installing:
        return tr("Applying update and restarting...");
    case State::ReadyDryRun:
        return tr("Update verified and ready: %1").arg(m_assetName);
    case State::Error:
        return tr("Update error: %1").arg(m_lastError);
    }
    return QString();
}

void AutoUpdater::retranslate()
{
    emit stateChanged();
}

bool AutoUpdater::isNewerVersion(const QString &candidate, const QString &current)
{
    qsizetype suf1 = 0;
    qsizetype suf2 = 0;
    const QVersionNumber candVer = QVersionNumber::fromString(cleanVersionString(candidate), &suf1);
    const QVersionNumber currVer = QVersionNumber::fromString(cleanVersionString(current), &suf2);
    if (candVer.isNull() || currVer.isNull()) {
        return false;
    }
    return QVersionNumber::compare(candVer, currVer) > 0;
}

QString AutoUpdater::detectPlatformAssetKey()
{
#if defined(Q_OS_WIN)
    const QString appDir = QCoreApplication::applicationDirPath();
    if (QFileInfo::exists(appDir + QStringLiteral("/Uninstall.exe"))
        || QFileInfo::exists(appDir + QStringLiteral("/../Uninstall.exe"))) {
        return QStringLiteral("windows-x64-setup");
    }
    return QStringLiteral("windows-x64-portable");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos-arm64-dmg");
#elif defined(Q_OS_LINUX)
    if (!qEnvironmentVariableIsEmpty("APPIMAGE")) {
        return QStringLiteral("linux-x64-appimage");
    }
    return QStringLiteral("linux-x64-deb");
#else
    return QString();
#endif
}

void AutoUpdater::checkForUpdates(bool silent)
{
    if (isBusy()) {
        return;
    }

    m_silentCheck = silent;
    m_lastError.clear();
    setState(State::Checking);

    QNetworkRequest req(m_manifestUrl);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("DeepFaceLive-Remote/%1").arg(currentVersion()));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

    m_reply = m_nam.get(req);
    connect(m_reply, &QNetworkReply::finished, this, &AutoUpdater::onManifestFinished);
    m_timeoutTimer.start(12000);
}

void AutoUpdater::onManifestFinished()
{
    m_timeoutTimer.stop();
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if (!reply) {
        return;
    }

    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto netErr = reply->error();
    const QString errStr = reply->errorString();
    const QByteArray body = reply->readAll();
    reply->deleteLater();

    if (netErr != QNetworkReply::NoError) {
        // If no release has been published yet (HTTP 404), treat gracefully
        if (httpStatus == 404) {
            m_updateAvailable = false;
            setState(m_silentCheck ? State::Idle : State::UpToDate);
            return;
        }
        if (m_silentCheck) {
            setState(State::Idle);
        } else {
            failWithError(errStr);
        }
        return;
    }

    json doc;
    try {
        doc = json::parse(body.constData(), body.constData() + body.size());
    } catch (...) {
        if (m_silentCheck) {
            setState(State::Idle);
        } else {
            failWithError(tr("Invalid update manifest JSON."));
        }
        return;
    }

    const QString remoteVer = cleanVersionString(
        QString::fromStdString(doc.value("version", std::string())));
    if (remoteVer.isEmpty() || !isNewerVersion(remoteVer, currentVersion())) {
        m_updateAvailable = false;
        setState(m_silentCheck ? State::Idle : State::UpToDate);
        return;
    }

    if (!doc.contains("assets") || !doc["assets"].is_object()) {
        if (m_silentCheck) {
            setState(State::Idle);
        } else {
            failWithError(tr("No platform assets in manifest."));
        }
        return;
    }

    const json &assetsObj = doc["assets"];
    QString key = detectPlatformAssetKey();
    if (!assetsObj.contains(key.toStdString())) {
        // Fallback between installer variants on the same OS
#if defined(Q_OS_WIN)
        key = QStringLiteral("windows-x64-setup");
#elif defined(Q_OS_LINUX)
        key = QStringLiteral("linux-x64-appimage");
#endif
    }

    if (key.isEmpty() || !assetsObj.contains(key.toStdString())) {
        if (m_silentCheck) {
            setState(State::Idle);
        } else {
            failWithError(tr("No compatible package for this platform."));
        }
        return;
    }

    const json &asset = assetsObj[key.toStdString()];
    const QString urlStr = QString::fromStdString(asset.value("url", std::string()));
    const QString shaStr = QString::fromStdString(asset.value("sha256", std::string())).trimmed();
    const QString nameStr = QString::fromStdString(asset.value("name", std::string())).trimmed();
    if (urlStr.isEmpty() || shaStr.size() != 64 || nameStr.isEmpty()) {
        if (m_silentCheck) {
            setState(State::Idle);
        } else {
            failWithError(tr("Incomplete asset metadata in manifest."));
        }
        return;
    }

    m_latestVersion = remoteVer;
    m_forceUpdate = doc.value("force_update", false);
    m_selectedAssetKey = key;
    m_assetName = nameStr;
    m_assetUrl = QUrl(urlStr);
    m_assetSize = static_cast<qint64>(asset.value("size", 0ULL));
    m_expectedSha256 = shaStr.toLower();

    m_notesByLang.clear();
    if (doc.contains("notes")) {
        if (doc["notes"].is_object()) {
            for (auto it = doc["notes"].begin(); it != doc["notes"].end(); ++it) {
                if (it.value().is_string()) {
                    m_notesByLang.insert(QString::fromStdString(it.key()),
                                         QString::fromStdString(it.value().get<std::string>()));
                }
            }
        } else if (doc["notes"].is_string()) {
            const QString n = QString::fromStdString(doc["notes"].get<std::string>());
            m_notesByLang.insert(QStringLiteral("en_US"), n);
        }
    }

    m_updateAvailable = true;
    setState(State::UpdateAvailable);

    QSettings settings;
    const QString skipped = settings.value(QStringLiteral("update/skippedVersion")).toString();
    if (!m_silentCheck || m_forceUpdate || skipped != m_latestVersion) {
        emit promptUpdateRequested();
    }
}

void AutoUpdater::skipCurrentUpdateVersion()
{
    if (!m_latestVersion.isEmpty()) {
        QSettings settings;
        settings.setValue(QStringLiteral("update/skippedVersion"), m_latestVersion);
    }
}

void AutoUpdater::startDownloadAndInstall()
{
    if (!m_updateAvailable || isBusy() || !m_assetUrl.isValid()) {
        return;
    }

    QString stageDirPath;
#if defined(Q_OS_LINUX)
    const QString appImageEnv = qEnvironmentVariable("APPIMAGE");
    if (!appImageEnv.isEmpty()) {
        const QString parentDir = QFileInfo(appImageEnv).absolutePath();
        if (QFileInfo(parentDir).isWritable()) {
            stageDirPath = parentDir;
        }
    }
#endif
    if (stageDirPath.isEmpty()) {
        stageDirPath = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                       + QStringLiteral("/dfl_remote_update");
    }

    QDir dir(stageDirPath);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        failWithError(tr("Cannot create temporary update directory."));
        return;
    }

    const QString partPath = dir.filePath(m_assetName + QStringLiteral(".part"));
    if (m_partFile.isOpen()) {
        m_partFile.close();
    }
    QFile::remove(partPath);

    m_partFile.setFileName(partPath);
    if (!m_partFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        failWithError(tr("Cannot open temporary file for writing."));
        return;
    }

    m_hasher.reset();
    m_downloadProgress = 0.0;
    m_verifiedFilePath.clear();
    setState(State::Downloading);
    emit progressChanged();

    QNetworkRequest req(m_assetUrl);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("DeepFaceLive-Remote/%1").arg(currentVersion()));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);

    m_reply = m_nam.get(req);
    connect(m_reply, &QNetworkReply::readyRead, this, &AutoUpdater::onDownloadReadyRead);
    connect(m_reply, &QNetworkReply::downloadProgress, this, &AutoUpdater::onDownloadProgress);
    connect(m_reply, &QNetworkReply::finished, this, &AutoUpdater::onDownloadFinished);
    m_timeoutTimer.start(25000);
}

void AutoUpdater::cancelDownload()
{
    m_timeoutTimer.stop();
    if (m_reply) {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
    if (m_partFile.isOpen()) {
        const QString name = m_partFile.fileName();
        m_partFile.close();
        QFile::remove(name);
    }
    if (m_state == State::Downloading || m_state == State::Checking) {
        setState(m_updateAvailable ? State::UpdateAvailable : State::Idle);
    }
}

void AutoUpdater::onDownloadReadyRead()
{
    if (!m_reply || !m_partFile.isOpen()) {
        return;
    }
    m_timeoutTimer.start(25000); // Refresh stall watchdog on activity
    const QByteArray chunk = m_reply->readAll();
    if (!chunk.isEmpty()) {
        m_partFile.write(chunk);
        m_hasher.addData(chunk);
    }
}

void AutoUpdater::onDownloadProgress(qint64 bytesReceived, qint64 bytesTotal)
{
    const qint64 total = (bytesTotal > 0) ? bytesTotal : m_assetSize;
    if (total > 0) {
        m_downloadProgress = std::clamp(static_cast<double>(bytesReceived) / total, 0.0, 1.0);
        emit progressChanged();
        emit stateChanged();
    }
}

void AutoUpdater::onDownloadFinished()
{
    m_timeoutTimer.stop();
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if (!reply) {
        return;
    }

    // Drain any final buffered bytes
    if (m_partFile.isOpen()) {
        const QByteArray tail = reply->readAll();
        if (!tail.isEmpty()) {
            m_partFile.write(tail);
            m_hasher.addData(tail);
        }
        m_partFile.flush();
        m_partFile.close();
    }

    const auto netErr = reply->error();
    const QString errStr = reply->errorString();
    reply->deleteLater();

    const QString partPath = m_partFile.fileName();
    if (netErr != QNetworkReply::NoError) {
        QFile::remove(partPath);
        failWithError(errStr);
        return;
    }

    setState(State::Verifying);
    const qint64 actualSize = QFileInfo(partPath).size();
    if (actualSize <= 0 || (m_assetSize > 0 && actualSize != m_assetSize)) {
        QFile::remove(partPath);
        failWithError(tr("Downloaded file size mismatch."));
        return;
    }

    const QString actualSha256 = QString::fromLatin1(m_hasher.result().toHex()).toLower();
    if (actualSha256 != m_expectedSha256) {
        QFile::remove(partPath);
        failWithError(tr("SHA-256 checksum verification failed."));
        return;
    }

    const QString finalPath = partPath.left(partPath.size() - 5); // strip ".part"
    QFile::remove(finalPath);
    if (!QFile::rename(partPath, finalPath)) {
        QFile::remove(partPath);
        failWithError(tr("Failed to finalize downloaded installer file."));
        return;
    }

    m_downloadProgress = 1.0;
    m_verifiedFilePath = finalPath;
    emit progressChanged();

    if (m_dryRunInstall || qEnvironmentVariableIntValue("DFL_UPDATE_DRY_RUN") == 1) {
        setState(State::ReadyDryRun);
        return;
    }

    setState(State::Installing);
    QString installErr;
    if (!launchPlatformInstaller(finalPath, installErr)) {
        failWithError(installErr);
        return;
    }

    QTimer::singleShot(150, qApp, &QCoreApplication::quit);
}

void AutoUpdater::onNetworkTimeout()
{
    const bool wasSilent = m_silentCheck && (m_state == State::Checking);
    cancelDownload();
    if (!wasSilent) {
        failWithError(tr("Network request timed out."));
    }
}

bool AutoUpdater::launchPlatformInstaller(const QString &packagePath, QString &outError)
{
    const qint64 myPid = QCoreApplication::applicationPid();
    const QString appExe = QCoreApplication::applicationFilePath();
    const QString appDir = QCoreApplication::applicationDirPath();

#if defined(Q_OS_WIN)
    const QString stageDir = QFileInfo(packagePath).absolutePath();
    const QString psScriptPath = stageDir + QStringLiteral("/apply_dfl_update.ps1");

    QFile scriptFile(psScriptPath);
    if (!scriptFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        outError = tr("Cannot write Windows update helper script.");
        return false;
    }

    QString ps;
    ps += QStringLiteral("$ErrorActionPreference = 'SilentlyContinue'\n");
    ps += QStringLiteral("Wait-Process -Id %1 -Timeout 20\n").arg(myPid);
    ps += QStringLiteral("Start-Sleep -Milliseconds 400\n");

    if (m_selectedAssetKey == QLatin1String("windows-x64-setup")) {
        QString installRoot = appDir;
        if (QFileInfo::exists(appDir + QStringLiteral("/../Uninstall.exe"))) {
            installRoot = QDir(appDir + QStringLiteral("/..")).canonicalPath();
        }
        const QString winPkg = QDir::toNativeSeparators(packagePath);
        const QString winRoot = QDir::toNativeSeparators(installRoot);
        const QString winExe = QDir::toNativeSeparators(appExe);
        // Note: NSIS requires `/D=...` to be the last parameter without quotes
        ps += QStringLiteral("$p = Start-Process -FilePath '%1' -ArgumentList '/S /D=%2' -Wait -PassThru\n")
                  .arg(winPkg, winRoot);
        ps += QStringLiteral("Start-Process -FilePath '%1'\n").arg(winExe);
    } else {
        // Portable .zip self-replacement (supports both CPack bin/plugins/qml layout and flat folder layout)
        const QString extractDir = stageDir + QStringLiteral("/extracted");
        const bool isCpackHierarchy = QDir(appDir + QStringLiteral("/../plugins")).exists();
        const QString targetRoot
            = isCpackHierarchy ? QDir(appDir + QStringLiteral("/..")).canonicalPath() : appDir;

        ps += QStringLiteral("Remove-Item -LiteralPath '%1' -Recurse -Force\n")
                  .arg(QDir::toNativeSeparators(extractDir));
        ps += QStringLiteral("Expand-Archive -LiteralPath '%1' -DestinationPath '%2' -Force\n")
                  .arg(QDir::toNativeSeparators(packagePath), QDir::toNativeSeparators(extractDir));
        ps += QStringLiteral("$inner = Get-ChildItem -LiteralPath '%1' -Directory | Select-Object -First 1\n")
                  .arg(QDir::toNativeSeparators(extractDir));
        ps += QStringLiteral("$srcRoot = if ($inner) { $inner.FullName } else { '%1' }\n")
                  .arg(QDir::toNativeSeparators(extractDir));

        if (isCpackHierarchy) {
            ps += QStringLiteral("robocopy $srcRoot '%1' /E /NFL /NDL /NJH /NJS | Out-Null\n")
                      .arg(QDir::toNativeSeparators(targetRoot));
        } else {
            ps += QStringLiteral("robocopy \"$srcRoot\\bin\" '%1' /E /XF qt.conf /NFL /NDL /NJH /NJS | Out-Null\n")
                      .arg(QDir::toNativeSeparators(appDir));
            ps += QStringLiteral("robocopy \"$srcRoot\\plugins\" '%1' /E /NFL /NDL /NJH /NJS | Out-Null\n")
                      .arg(QDir::toNativeSeparators(appDir));
            ps += QStringLiteral("robocopy \"$srcRoot\\qml\" '%1\\qml' /E /NFL /NDL /NJH /NJS | Out-Null\n")
                      .arg(QDir::toNativeSeparators(appDir));
        }
        ps += QStringLiteral("Start-Process -FilePath '%1'\n")
                  .arg(QDir::toNativeSeparators(appExe));
    }

    scriptFile.write(ps.toUtf8());
    scriptFile.close();

    const bool started = QProcess::startDetached(
        QStringLiteral("powershell.exe"),
        {QStringLiteral("-NoProfile"),
         QStringLiteral("-ExecutionPolicy"),
         QStringLiteral("Bypass"),
         QStringLiteral("-WindowStyle"),
         QStringLiteral("Hidden"),
         QStringLiteral("-File"),
         QDir::toNativeSeparators(psScriptPath)});
    if (!started) {
        outError = tr("Failed to launch Windows updater process.");
        return false;
    }
    return true;

#elif defined(Q_OS_MACOS)
    // Walk up from DeepFaceLiveRemote.app/Contents/MacOS/DeepFaceLiveRemote -> .app bundle
    QDir bundleDir(appDir);
    bundleDir.cdUp(); // Contents
    bundleDir.cdUp(); // *.app
    const QString bundlePath = bundleDir.canonicalPath();
    const QString parentPath = QFileInfo(bundlePath).absolutePath();

    if (!bundlePath.endsWith(QLatin1String(".app")) || !QFileInfo(parentPath).isWritable()) {
        QProcess::startDetached(QStringLiteral("/usr/bin/open"), {packagePath});
        return true;
    }

    const QString shPath = QFileInfo(packagePath).absolutePath() + QStringLiteral("/apply_dfl_update.sh");
    QFile shFile(shPath);
    if (!shFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        outError = tr("Cannot write macOS update helper script.");
        return false;
    }

    const QString sh = QStringLiteral(
                           "#!/bin/sh\n"
                           "while kill -0 %1 2>/dev/null; do sleep 0.2; done\n"
                           "MNT=\"$(mktemp -d /tmp/dfl_dmg.XXXXXX)\"\n"
                           "if hdiutil attach -nobrowse -readonly -mountpoint \"$MNT\" \"%2\"; then\n"
                           "  SRC_APP=\"$(find \"$MNT\" -maxdepth 1 -name '*.app' | head -n 1)\"\n"
                           "  if [ -n \"$SRC_APP\" ]; then\n"
                           "    rm -rf \"%3\"\n"
                           "    ditto \"$SRC_APP\" \"%3\"\n"
                           "    xattr -cr \"%3\" 2>/dev/null || true\n"
                           "  fi\n"
                           "  hdiutil detach \"$MNT\" -force 2>/dev/null || true\n"
                           "fi\n"
                           "rmdir \"$MNT\" 2>/dev/null || true\n"
                           "open \"%3\"\n")
                           .arg(myPid)
                           .arg(packagePath, bundlePath);
    shFile.write(sh.toUtf8());
    shFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    shFile.close();

    if (!QProcess::startDetached(QStringLiteral("/bin/sh"), {shPath})) {
        outError = tr("Failed to launch macOS updater script.");
        return false;
    }
    return true;

#elif defined(Q_OS_LINUX)
    const QString appImageEnv = qEnvironmentVariable("APPIMAGE");
    if (!appImageEnv.isEmpty() && m_selectedAssetKey == QLatin1String("linux-x64-appimage")) {
        QFile::setPermissions(packagePath,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                  | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                                  | QFileDevice::ReadOther | QFileDevice::ExeOther);
        const QString tmpTarget = appImageEnv + QStringLiteral(".new");
        QFile::remove(tmpTarget);
        if (packagePath != tmpTarget) {
            if (!QFile::rename(packagePath, tmpTarget)) {
                if (!QFile::copy(packagePath, tmpTarget)) {
                    outError = tr("Cannot write updated AppImage.");
                    return false;
                }
                QFile::remove(packagePath);
            }
        }
        QFile::setPermissions(tmpTarget,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                  | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                                  | QFileDevice::ReadOther | QFileDevice::ExeOther);
        QFile::remove(appImageEnv);
        if (!QFile::rename(tmpTarget, appImageEnv)) {
            outError = tr("Failed to replace existing AppImage file.");
            return false;
        }
        QProcess::startDetached(appImageEnv, {});
        return true;
    }

    // Debian/Ubuntu .deb install via pkexec
    const QString shPath = QFileInfo(packagePath).absolutePath() + QStringLiteral("/apply_dfl_deb.sh");
    QFile shFile(shPath);
    if (shFile.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        const QString sh = QStringLiteral(
                               "#!/bin/sh\n"
                               "while kill -0 %1 2>/dev/null; do sleep 0.2; done\n"
                               "if command -v pkexec >/dev/null 2>&1; then\n"
                               "  pkexec dpkg -i \"%2\" && /usr/bin/deepfacelive-remote &\n"
                               "else\n"
                               "  xdg-open \"%3\" >/dev/null 2>&1 &\n"
                               "fi\n")
                               .arg(myPid)
                               .arg(packagePath, QFileInfo(packagePath).absolutePath());
        shFile.write(sh.toUtf8());
        shFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        shFile.close();
        if (QProcess::startDetached(QStringLiteral("/bin/sh"), {shPath})) {
            return true;
        }
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(packagePath).absolutePath()));
    return true;
#else
    Q_UNUSED(myPid);
    Q_UNUSED(appExe);
    Q_UNUSED(appDir);
    outError = tr("Auto-install is not supported on this OS.");
    return false;
#endif
}

void AutoUpdater::setState(State s)
{
    if (m_state != s) {
        m_state = s;
        emit stateChanged();
    }
}

void AutoUpdater::failWithError(const QString &errMsg)
{
    m_lastError = errMsg;
    m_state = State::Error;
    emit stateChanged();
}

} // namespace dfl
