#include "AppController.h"
#include "AutoUpdater.h"
#include "MdnsDiscovery.h"
#include "RemoteStreamClient.h"
#include "VideoCaptureSource.h"

#include <QCommandLineParser>
#include <QFile>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QSettings>
#include <QTextStream>
#include <QTimer>
#include <QVideoSink>
#include <QWindow>

namespace {

void appendLogLine(const QString &logPath, const QString &msg)
{
    if (logPath.isEmpty()) {
        return;
    }
    QFile f(logPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << msg << '\n';
        ts.flush();
    }
}

int runHeadlessSelfTest(QGuiApplication &app,
                        const QString &fallbackHost,
                        int fallbackPort,
                        const QString &logPath)
{
    appendLogLine(logPath, QStringLiteral("[SELF-TEST] Starting components..."));

    // Verify embedded en_US, zh_CN, and ko_KR translations load & resolve both QML and C++ contexts!
    {
        QSettings settings;
        const bool hadSaved = settings.contains(QStringLiteral("ui/language"));
        const QVariant prevSaved = settings.value(QStringLiteral("ui/language"));

        AppController i18nCheck;
        i18nCheck.setLanguage(QStringLiteral("zh_CN"));
        const QString zhBtn = QCoreApplication::translate("Main", "Connect & Stream");
        const QString zhStat = i18nCheck.statusText();
        i18nCheck.setLanguage(QStringLiteral("ko_KR"));
        const QString koBtn = QCoreApplication::translate("Main", "Connect & Stream");
        const QString koStat = i18nCheck.statusText();
        i18nCheck.setLanguage(QStringLiteral("en_US"));
        const QString enBtn = QCoreApplication::translate("Main", "Connect & Stream");

        if (hadSaved) {
            settings.setValue(QStringLiteral("ui/language"), prevSaved);
        } else {
            settings.remove(QStringLiteral("ui/language"));
        }

        appendLogLine(logPath,
                      QStringLiteral("[SELF-TEST] I18N zh='%1'/'%2' | ko='%3'/'%4' | en='%5'")
                          .arg(zhBtn, zhStat, koBtn, koStat, enBtn));
        if (zhBtn == enBtn || koBtn == enBtn || zhBtn == koBtn) {
            appendLogLine(logPath, QStringLiteral("[SELF-TEST] ERROR: i18n translation verification failed!"));
            return 3;
        }
    }
    dfl::MdnsDiscovery mdns;
    dfl::VideoCaptureSource capture;
    dfl::RemoteStreamClient client;
    QVideoSink dummyRemoteSink;
    int remoteSinkFrames = 0;

    QObject::connect(&dummyRemoteSink,
                     &QVideoSink::videoFrameChanged,
                     &app,
                     [&remoteSinkFrames](const QVideoFrame &vf) {
                         if (vf.isValid()) {
                             ++remoteSinkFrames;
                         }
                     });

    client.setRemoteVideoSink(&dummyRemoteSink);
    QObject::connect(&capture,
                     &dfl::VideoCaptureSource::frameCaptured,
                     &client,
                     &dfl::RemoteStreamClient::submitVideoFrame);

    capture.configure(0, 1280, 720, 30);
    capture.start();

    // After mDNS scan finishes, connect to discovered server (or fallback endpoint)
    QObject::connect(&mdns, &dfl::MdnsDiscovery::scanningChanged, &app, [&]() {
        if (mdns.isScanning()) {
            return;
        }
        QString targetHost = fallbackHost;
        int targetPort = fallbackPort;
        const bool mdnsFound = !mdns.services().empty();
        if (mdnsFound) {
            targetHost = mdns.services().front().hostAddress;
            targetPort = mdns.services().front().tcpPort;
            appendLogLine(logPath,
                          QStringLiteral("[SELF-TEST] mDNS discovered '%1' at %2:%3 (UDP:%4)")
                              .arg(mdns.services().front().serverName, targetHost)
                              .arg(targetPort)
                              .arg(mdns.services().front().udpPort));
        } else {
            appendLogLine(
                logPath,
                QStringLiteral("[SELF-TEST] mDNS found 0 services; using fallback %1:%2")
                    .arg(targetHost)
                    .arg(targetPort));
        }

        client.updateStreamConfig(1280, 720, 30, 4000);
        client.connectToServer(targetHost, targetPort, 30, 4000);
    });

    appendLogLine(logPath, QStringLiteral("[SELF-TEST] Launching mDNS scan..."));
    mdns.startScan(1200);

    // Switch remote effect mode mid-stream to verify live control channel
    QTimer::singleShot(2600, &app, [&]() {
        appendLogLine(logPath, QStringLiteral("[SELF-TEST] Switching effect mode -> split_compare"));
        client.setEffectMode(QStringLiteral("split_compare"));
    });

    // Evaluate results at t = 4.8s
    QTimer::singleShot(4800, &app, [&]() {
        const auto st = client.mediaStats();
        appendLogLine(
            logPath,
            QStringLiteral("[SELF-TEST] RESULT connected=%1 tx_frames=%2 rx_frames=%3 "
                           "sink_frames=%4 tx_fps=%5 rx_fps=%6 rtt_ms=%7 video_latency_ms=%8 "
                           "dropped=%9 status='%10'")
                .arg(client.isConnected() ? 1 : 0)
                .arg(st.txFrames)
                .arg(st.rxFrames)
                .arg(remoteSinkFrames)
                .arg(st.txFps, 0, 'f', 1)
                .arg(st.rxFps, 0, 'f', 1)
                .arg(client.rttMs())
                .arg(st.videoLatencyMs)
                .arg(st.droppedFrames)
                .arg(client.statusText()));

        capture.stop();
        client.disconnectFromServer();

        const bool pass = (st.txFrames >= 40 && st.rxFrames >= 30 && remoteSinkFrames >= 30);
        app.exit(pass ? 0 : 2);
    });

    return app.exec();
}

int runUpdaterSelfTest(QGuiApplication &app,
                       const QString &manifestUrl,
                       const QString &badManifestUrl,
                       const QString &logPath)
{
    appendLogLine(logPath,
                  QStringLiteral("[UPDATER-TEST] Testing manifestUrl=%1").arg(manifestUrl));

    auto *updater = new dfl::AutoUpdater(&app);
    updater->setDryRunInstall(true);
    updater->setManifestUrl(QUrl(manifestUrl));

    int phase = 1; // 1 = check & download valid update; 2 = verify bad sha256 rejected
    QObject::connect(updater, &dfl::AutoUpdater::stateChanged, &app, [&]() {
        const auto st = updater->state();
        appendLogLine(logPath,
                      QStringLiteral("[UPDATER-TEST] phase=%1 state=%2 status='%3'")
                          .arg(phase)
                          .arg(static_cast<int>(st))
                          .arg(updater->statusText()));

        if (phase == 1) {
            if (st == dfl::AutoUpdater::State::UpdateAvailable) {
                appendLogLine(logPath,
                              QStringLiteral("[UPDATER-TEST] Found v%1 asset='%2' size=%3")
                                  .arg(updater->latestVersion(), updater->assetName())
                                  .arg(updater->assetSize()));
                updater->startDownloadAndInstall();
            } else if (st == dfl::AutoUpdater::State::ReadyDryRun) {
                appendLogLine(logPath,
                              QStringLiteral("[UPDATER-TEST] Valid SHA-256 verified: '%1'")
                                  .arg(updater->verifiedFilePath()));
                if (badManifestUrl.isEmpty()) {
                    app.exit(0);
                    return;
                }
                phase = 2;
                updater->setManifestUrl(QUrl(badManifestUrl));
                updater->checkForUpdates(false);
            } else if (st == dfl::AutoUpdater::State::Error
                       || st == dfl::AutoUpdater::State::UpToDate) {
                appendLogLine(logPath, QStringLiteral("[UPDATER-TEST] FAIL in phase 1"));
                app.exit(4);
            }
        } else if (phase == 2) {
            if (st == dfl::AutoUpdater::State::UpdateAvailable) {
                updater->startDownloadAndInstall();
            } else if (st == dfl::AutoUpdater::State::Error) {
                appendLogLine(
                    logPath,
                    QStringLiteral("[UPDATER-TEST] Corrupted SHA-256 properly rejected: '%1'")
                        .arg(updater->statusText()));
                app.exit(0);
            } else if (st == dfl::AutoUpdater::State::ReadyDryRun) {
                appendLogLine(
                    logPath,
                    QStringLiteral("[UPDATER-TEST] FAIL: Corrupted SHA-256 was not rejected!"));
                app.exit(5);
            }
        }
    });

    QTimer::singleShot(15000, &app, [&]() {
        appendLogLine(logPath, QStringLiteral("[UPDATER-TEST] FAIL: Timed out!"));
        app.exit(6);
    });

    QTimer::singleShot(50, &app, [updater]() { updater->checkForUpdates(false); });
    return app.exec();
}

} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("DeepFaceLive"));
    app.setApplicationName(QStringLiteral("DeepFaceLive Remote"));
#ifdef APP_VERSION
    app.setApplicationVersion(QStringLiteral(APP_VERSION));
#endif

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption selfTestOpt(
        QStringLiteral("self-test"),
        QStringLiteral("Run automated mDNS + bidirectional H.264 streaming verification."));
    QCommandLineOption hostOpt(QStringLiteral("host"),
                               QStringLiteral("Fallback server host."),
                               QStringLiteral("host"),
                               QStringLiteral("127.0.0.1"));
    QCommandLineOption portOpt(QStringLiteral("port"),
                               QStringLiteral("Fallback server TCP port."),
                               QStringLiteral("port"),
                               QStringLiteral("9000"));
    QCommandLineOption logFileOpt(QStringLiteral("log-file"),
                                  QStringLiteral("Self-test output log file."),
                                  QStringLiteral("path"),
                                  QString());
    QCommandLineOption testUpdaterOpt(QStringLiteral("test-updater"),
                                      QStringLiteral("Run automated AutoUpdater verification against manifest URL."),
                                      QStringLiteral("url"),
                                      QString());
    QCommandLineOption testBadUpdaterOpt(QStringLiteral("test-bad-updater"),
                                         QStringLiteral("Optional corrupted-SHA256 manifest URL to verify rejection."),
                                         QStringLiteral("url"),
                                         QString());
    parser.addOption(selfTestOpt);
    parser.addOption(hostOpt);
    parser.addOption(portOpt);
    parser.addOption(logFileOpt);
    parser.addOption(testUpdaterOpt);
    parser.addOption(testBadUpdaterOpt);
    parser.parse(app.arguments());

    if (parser.isSet(testUpdaterOpt)) {
        return runUpdaterSelfTest(app,
                                  parser.value(testUpdaterOpt),
                                  parser.value(testBadUpdaterOpt),
                                  parser.value(logFileOpt));
    }

    if (parser.isSet(selfTestOpt)) {
        return runHeadlessSelfTest(
            app, parser.value(hostOpt), parser.value(portOpt).toInt(), parser.value(logFileOpt));
    }

    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("Fusion"));
    }

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);

    engine.loadFromModule("DeepFaceLive.Remote", "Main");
    if (!engine.rootObjects().isEmpty()) {
        if (auto *win = qobject_cast<QWindow *>(engine.rootObjects().first())) {
            win->showNormal();
            win->raise();
            win->requestActivate();
        }
    }

    return app.exec();
}
