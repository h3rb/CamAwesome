// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "CrashReports.hpp"
#include "GlobalShortcut.hpp"
#include "PortableMode.hpp"
#include "PreviewBench.hpp"
#include "ProjectController.hpp"
#include "AgentServer.hpp"
#include "ExportController.hpp"
#include "PreviewItem.hpp"
#include "RecordTray.hpp"
#include "RecorderController.hpp"
#include "StripTest.hpp"
#include "camawesome/core/BuildInfo.hpp"

#include <QCommandLineParser>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QScreen>
#include <QApplication>
#include <QGuiApplication>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <cstdio>
#include <cstdlib>
#include <QTimer>

#ifdef _WIN32
#include <windows.h>
#endif

int main(int argc, char* argv[])
{
    // QApplication (not QGuiApplication) for the tray icon's menu, which is a widget.
    QApplication app(argc, argv);
    const auto& info = camawesome::core::buildInfo();
    QGuiApplication::setApplicationName(QStringLiteral("CamAwesome"));
    // No organization name: Qt puts it in the data path (%APPDATA%\<organization>\CamAwesome), and the app's
    // folder should be %APPDATA%\CamAwesome. QSettings falls back to the domain when the name is empty, so the
    // settings live under CamAwesome too (HKCU\Software\CamAwesome\CamAwesome).
    QGuiApplication::setOrganizationDomain(QStringLiteral("CamAwesome"));
    QGuiApplication::setApplicationVersion(
        QString::fromUtf8(info.version.data(), static_cast<qsizetype>(info.version.size())));
    // Before any QSettings or QML engine exists: both read the locations it sets.
    const bool portable = !camawesome::app::enablePortableMode().isEmpty();
    // Then, before anything reads settings or the data folder (crash reports, autosaves, the QML engine).
    if (const QString moved = camawesome::app::moveOldAppData(); !moved.isEmpty())
        std::fprintf(stderr, "moved from the old %s folder: %s\n", camawesome::app::kOldOrganization, qPrintable(moved));
    // After the name and portable mode, which choose the folder; before anything that could crash.
    camawesome::app::CrashReports::install();

    // Fusion follows the palette set in Main.qml on every platform; the native styles ignore parts of it.
    QQuickStyle::setStyle(QStringLiteral("Fusion"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("CamAwesome. Pass up to four video files to preview them as timeline tracks."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption hwOption(QStringLiteral("hw"),
                                      QStringLiteral("Preview decoding: software (default; seeks fastest), auto (hardware where available), d3d11va, vaapi."),
                                      QStringLiteral("mode"), QStringLiteral("software"));
    const QCommandLineOption benchOption(QStringLiteral("bench"),
                                         QStringLiteral("Run the preview bench: play for <seconds>, then scrub, print the results and exit."),
                                         QStringLiteral("seconds"));
    const QCommandLineOption reportOption(QStringLiteral("bench-report"), QStringLiteral("Also write the bench results to <file>."),
                                          QStringLiteral("file"));
    const QCommandLineOption sizeOption(QStringLiteral("size"), QStringLiteral("Window size, e.g. 1920x1080."),
                                        QStringLiteral("WxH"), QStringLiteral("1280x800"));
    const QCommandLineOption calloutsOption(QStringLiteral("callouts"),
                                            QStringLiteral("Draw <count> animated callouts (the built-in plugin) over the tracks."),
                                            QStringLiteral("count"), QStringLiteral("0"));
    const QCommandLineOption grabOption(QStringLiteral("grab"),
                                        QStringLiteral("Show the frame at --at seconds, save the window to <file> and exit."),
                                        QStringLiteral("file"));
    const QCommandLineOption atOption(QStringLiteral("at"), QStringLiteral("Timeline position for --grab, in seconds."),
                                      QStringLiteral("seconds"), QStringLiteral("3"));
    const QCommandLineOption recordOption(QStringLiteral("record"),
                                          QStringLiteral("Smoke test: record the main display and the default microphone for <seconds> "
                                                         "through the recorder page, then exit (with --grab: save the window halfway)."),
                                          QStringLiteral("seconds"));
    const QCommandLineOption regionTestOption(QStringLiteral("region-test"),
                                              QStringLiteral("Smoke test: open the region picker on the main screen, select a "
                                                             "rectangle, save the picker to <file>, print the region and exit."),
                                              QStringLiteral("file"));
    const QCommandLineOption hotkeyTestOption(QStringLiteral("hotkey-test"),
                                              QStringLiteral("Smoke test: check the record hotkey is registered, press a spare global "
                                                             "shortcut (Ctrl+Shift+F24) system-wide, report whether it arrived and exit."));
    const QCommandLineOption countdownTestOption(QStringLiteral("countdown-test"),
                                                 QStringLiteral("Smoke test: run the 3-2-1 countdown on the main screen, save it to <file> "
                                                                "mid-count, print how long it took and exit."),
                                                 QStringLiteral("file"));
    const QCommandLineOption editTestOption(QStringLiteral("edit-test"),
                                            QStringLiteral("Smoke test: split the first clip at 2 s, move its second half to 6 s, "
                                                           "save the project to <file>, open it again and print each step (with "
                                                           "--grab, the window is saved after the edits)."),
                                            QStringLiteral("file"));
    parser.addOptions({hwOption, benchOption, reportOption, sizeOption, calloutsOption, grabOption, atOption, recordOption,
                       regionTestOption, hotkeyTestOption, countdownTestOption, editTestOption});
    const QCommandLineOption agentOption(QStringLiteral("agent"),
                                         QStringLiteral("Turn on the agent socket for this run (JSON-RPC on the local socket "
                                                        "camawesome-agent; see camawesome-cli call)."));
    parser.addOption(agentOption);
    const QCommandLineOption exportOption(QStringLiteral("export"),
                                          QStringLiteral("Render the timeline to <file> (.mp4 or .mkv) without opening a window, "
                                                         "then exit. The timeline is the project (.camawesome) or the video "
                                                         "files given, one per track."),
                                          QStringLiteral("file"));
    const QCommandLineOption exportSizeOption(QStringLiteral("export-size"), QStringLiteral("Export size (default 1920x1080)."),
                                              QStringLiteral("WxH"), QStringLiteral("1920x1080"));
    const QCommandLineOption exportFpsOption(QStringLiteral("export-fps"), QStringLiteral("Export frame rate (default 60)."),
                                             QStringLiteral("fps"), QStringLiteral("60"));
    parser.addOptions({exportOption, exportSizeOption, exportFpsOption});
    const QCommandLineOption stripTestOption(QStringLiteral("strip-test"),
                                             QStringLiteral("Smoke test: drive the timeline strip with the mouse (select, split, trim, "
                                                            "move, delete, undo), print each step, save the window to <file> and exit."),
                                             QStringLiteral("file"));
    parser.addOption(stripTestOption);
    const QCommandLineOption journalCrashOption(QStringLiteral("journal-crash"),
                                                QStringLiteral("Smoke test: split and move clips, write the project to <file>, then "
                                                               "exit at once as a crash would (no clean-up). Run --journal-recover next."),
                                                QStringLiteral("file"));
    const QCommandLineOption journalRecoverOption(QStringLiteral("journal-recover"),
                                                  QStringLiteral("Smoke test: recover the newest crashed journal and compare the project "
                                                                 "with <file> (from --journal-crash)."),
                                                  QStringLiteral("file"));
    parser.addOption(journalCrashOption);
    parser.addOption(journalRecoverOption);
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Video files, one per track."));
    const QCommandLineOption crashTestOption(QStringLiteral("crash-test"),
                                             QStringLiteral("Smoke test: crash at once, so a crash report is written to the crashes folder."));
    parser.addOption(crashTestOption);
    parser.process(app);
    if (parser.isSet(crashTestOption)) camawesome::app::CrashReports::crashForTest();

    if (parser.isSet(exportOption)) {
        // Headless: build the timeline, render it on this thread, print progress, exit.
        camawesome::app::ProjectController project;
        const QStringList inputs = parser.positionalArguments();
        const bool ok = inputs.size() == 1 && inputs.front().endsWith(QStringLiteral(".camawesome"), Qt::CaseInsensitive)
                            ? project.load(inputs.front())
                            : !inputs.isEmpty() && project.addFiles(inputs);
        if (!ok) {
            std::fprintf(stderr, "export: %s\n",
                         inputs.isEmpty() ? "give a project or video files" : project.error().toUtf8().constData());
            return 2;
        }
        camawesome::render::ExportOptions o;
        o.path = QFileInfo(parser.value(exportOption)).absoluteFilePath().toStdString();
        const QStringList wh = parser.value(exportSizeOption).split(QLatin1Char('x'));
        o.width = wh.value(0).toInt();
        o.height = wh.value(1).toInt();
        o.fps = parser.value(exportFpsOption).toInt();
        o.pluginsDir = camawesome::app::ExportController::pluginsDir().toStdString();
        o.zooms = camawesome::core::zoomRegions(project.project());
        o.look = camawesome::core::lookOf(project.project().look);
        try {
            int lastPercent = -1;
            const auto r = camawesome::render::exportTimeline(
                camawesome::app::ExportController::clipsOf(project.project()), o,
                [&lastPercent](const camawesome::render::ExportProgress& p) {
                    const int percent = static_cast<int>(100 * p.frames / (std::max<std::int64_t>)(p.totalFrames, 1));
                    if (percent / 10 == lastPercent / 10) return;
                    lastPercent = percent;
                    std::printf("%3d%%  %lld/%lld frames  %.1f s\n", percent, static_cast<long long>(p.frames),
                                static_cast<long long>(p.totalFrames), p.elapsedS);
                    std::fflush(stdout);
                });
            std::printf("exported %s\n%lld frames, %.2f s of video in %.2f s (%.1fx real time), %s via %s\n", r.path.c_str(),
                        static_cast<long long>(r.frames), r.durationS, r.elapsedS, r.durationS / (std::max)(r.elapsedS, 1e-6),
                        r.encoder.c_str(), r.backend.c_str());
            return 0;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "export failed: %s\n", e.what());
            return 1;
        }
    }

    const QStringList size = parser.value(sizeOption).split(QLatin1Char('x'));
    camawesome::app::CrashReports crashReports; // outlives the engine that refers to it
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("appVersion"), QGuiApplication::applicationVersion());
    engine.rootContext()->setContextProperty(QStringLiteral("portableMode"), portable);
    engine.rootContext()->setContextProperty(QStringLiteral("crashReports"), &crashReports);
    engine.rootContext()->setContextProperty(QStringLiteral("qtVersion"), QString::fromLatin1(qVersion()));
    {
        // The license and notices built in (qrc:/notices), by path, for the About dialog.
        QVariantMap notices;
        QDirIterator it(QStringLiteral(":/notices"), QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            QFile f(it.next());
            if (f.open(QIODevice::ReadOnly)) notices.insert(it.filePath().mid(QStringLiteral(":/notices/").size()), QString::fromUtf8(f.readAll()));
        }
        engine.rootContext()->setContextProperty(QStringLiteral("notices"), notices);
    }
    engine.setInitialProperties({
        {QStringLiteral("initialFiles"), parser.positionalArguments()},
        {QStringLiteral("hardware"), parser.value(hwOption)},
        {QStringLiteral("agentSocket"), parser.isSet(agentOption)},
        {QStringLiteral("width"), size.value(0).toInt() > 0 ? size.value(0).toInt() : 1280},
        {QStringLiteral("height"), size.value(1).toInt() > 0 ? size.value(1).toInt() : 800},
    });
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule(QStringLiteral("CamAwesome"), QStringLiteral("Main"));

    auto* preview = engine.rootObjects().isEmpty()
                        ? nullptr
                        : engine.rootObjects().constFirst()->findChild<camawesome::app::PreviewItem*>(QStringLiteral("preview"));
    if (preview != nullptr) preview->setCallouts(parser.value(calloutsOption).toInt());
    if (parser.isSet(agentOption) && !engine.rootObjects().isEmpty()) {
        // Say where the socket is (or why it is not), for scripts that start the app and then connect.
        if (auto* agent = engine.rootObjects().constFirst()->findChild<camawesome::app::AgentServer*>(QStringLiteral("agent"))) {
            const auto report = [agent] { std::fprintf(stderr, "agent: %s\n", agent->status().toUtf8().constData()); };
            report();
            QObject::connect(agent, &camawesome::app::AgentServer::statusChanged, agent, report);
        }
    }
    if ((parser.isSet(journalCrashOption) || parser.isSet(journalRecoverOption)) && !engine.rootObjects().isEmpty()) {
        auto* project = engine.rootObjects().constFirst()->findChild<camawesome::app::ProjectController*>(QStringLiteral("project"));
        if (project == nullptr) return 1;
        const bool crash = parser.isSet(journalCrashOption);
        const QString file = parser.value(crash ? journalCrashOption : journalRecoverOption);
        QTimer::singleShot(800, project, [project, crash, file] {
            if (crash) {
                project->splitAt(2.0);
                const QString right = project->clips().value(1).toMap().value(QStringLiteral("id")).toString();
                project->run(QStringLiteral("clip.move"), {{QStringLiteral("clip"), right}, {QStringLiteral("start"), 6.0}});
                project->undo();
                project->redo();
                QFile out(file);
                if (!out.open(QIODevice::WriteOnly)) std::_Exit(1);
                out.write(QByteArray::fromStdString(project->project().toJson().dump()));
                out.close();
                std::printf("journal %s\nclips %lld, undo \"%s\"; exiting without clean-up\n", project->journalPath().toUtf8().constData(),
                            static_cast<long long>(project->clips().size()), project->undoText().toUtf8().constData());
                std::fflush(stdout);
                std::_Exit(3); // no destructors: the journal and its lock stay behind
            }
            const QVariantList found = project->recoverable();
            std::printf("recoverable journals: %lld\n", static_cast<long long>(found.size()));
            if (found.isEmpty()) {
                QCoreApplication::exit(1);
                return;
            }
            const auto newest = found.constFirst().toMap();
            std::printf("recovering %s (%llu changes, file \"%s\")\n", newest.value(QStringLiteral("path")).toString().toUtf8().constData(),
                        newest.value(QStringLiteral("entries")).toULongLong(), newest.value(QStringLiteral("file")).toString().toUtf8().constData());
            const bool ok = project->recover(newest.value(QStringLiteral("path")).toString());
            QFile in(file);
            const bool same = ok && in.open(QIODevice::ReadOnly) &&
                              camawesome::core::Json::parse(in.readAll().toStdString()) == project->project().toJson();
            std::printf("recovered: %s, same project: %s, modified: %s, undo \"%s\", still offered: %lld\n", ok ? "yes" : "no",
                        same ? "yes" : "no", project->modified() ? "yes" : "no", project->undoText().toUtf8().constData(),
                        static_cast<long long>(project->recoverable().size()));
            // The history came back: one undo takes back the move, and the clip is at 2 s again.
            project->undo();
            const double start = project->clips().value(1).toMap().value(QStringLiteral("start")).toDouble();
            std::printf("after undo: second clip starts at %.2f s\n", start);
            std::fflush(stdout);
            QCoreApplication::exit(same && start == 2.0 ? 0 : 1);
        });
    }
    if (parser.isSet(stripTestOption) && !engine.rootObjects().isEmpty()) {
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
        if (window == nullptr) return 1;
        camawesome::app::startStripTest(window, parser.value(stripTestOption));
    }
    if (parser.isSet(editTestOption) && !engine.rootObjects().isEmpty()) {
        auto* project = engine.rootObjects().constFirst()->findChild<camawesome::app::ProjectController*>(QStringLiteral("project"));
        if (project == nullptr) return 1;
        const QString file = parser.value(editTestOption);
        const bool exitAfter = !parser.isSet(grabOption);
        QTimer::singleShot(800, project, [project, file, exitAfter] {
            // The exit code says whether every step passed.
            bool passed = true;
            const auto step = [project, &passed](const char* what, bool ok) {
                passed = passed && ok;
                std::printf("%-26s %s  clips %lld, %.3f s, undo \"%s\"%s%s\n", what, ok ? "ok    " : "failed", static_cast<long long>(project->clips().size()),
                            project->duration(), project->undoText().toUtf8().constData(), project->error().isEmpty() ? "" : "  error: ",
                            project->error().toUtf8().constData());
            };
            step("opened", project->duration() > 0);
            step("split at 2 s", project->splitAt(2.0));
            const QString right = project->clips().size() > 1 ? project->clips()[1].toMap().value(QStringLiteral("id")).toString() : QString();
            step("move right half to 6 s",
                 project->run(QStringLiteral("clip.move"), {{QStringLiteral("clip"), right}, {QStringLiteral("start"), 6.0}}).isValid());
            step("move onto the left half", !project->run(QStringLiteral("clip.move"), {{QStringLiteral("clip"), right}, {QStringLiteral("start"), 1.0}}).isValid());
            project->undo();
            step("undo the move", true);
            project->redo();
            step("redo the move", true);
            step("save", project->save(file));
            project->newProject();
            step("new project", project->clips().isEmpty());
            step("open the saved project", project->load(file));
            step("same clips as saved", project->clips().size() == 2);
            std::fflush(stdout);
            if (exitAfter) QCoreApplication::exit(passed ? 0 : 1);
        });
    }
    if (parser.isSet(benchOption) && !engine.rootObjects().isEmpty()) {
        if (preview == nullptr) return 1;
        camawesome::app::PreviewBench::Options opts;
        opts.playSeconds = parser.value(benchOption).toDouble();
        opts.reportPath = parser.value(reportOption);
        auto* bench = new camawesome::app::PreviewBench(preview, opts, &app);
        QObject::connect(bench, &camawesome::app::PreviewBench::finished, &app, [](int code) { QCoreApplication::exit(code); });
        bench->start();
    }
    if (parser.isSet(countdownTestOption) && !engine.rootObjects().isEmpty()) {
        auto* countdown = engine.rootObjects().constFirst()->findChild<QQuickWindow*>(QStringLiteral("countdown"));
        if (countdown == nullptr) return 1;
        const QString file = parser.value(countdownTestOption);
        auto* clock = new QElapsedTimer;
        QObject::connect(countdown, SIGNAL(finished()), &app, SLOT(quit()));
        QObject::connect(countdown, &QObject::destroyed, &app, [clock] { delete clock; });
        QObject::connect(&app, &QCoreApplication::aboutToQuit, countdown, [countdown, clock] {
            std::printf("countdown finished after %.2f s, window %s\n", static_cast<double>(clock->elapsed()) / 1000,
                        countdown->isVisible() ? "still showing" : "closed");
            std::fflush(stdout);
        });
        QTimer::singleShot(800, countdown, [countdown, clock] {
            clock->start();
            QMetaObject::invokeMethod(countdown, "startOnScreenNamed", Q_ARG(QVariant, QGuiApplication::primaryScreen()->name()));
        });
        QTimer::singleShot(1300, countdown, [countdown, file] { countdown->grabWindow().save(file); });
        QTimer::singleShot(6000, &app, [] { QCoreApplication::exit(1); });
    } else if (parser.isSet(hotkeyTestOption) && !engine.rootObjects().isEmpty()) {
        auto* record = engine.rootObjects().constFirst()->findChild<camawesome::app::GlobalShortcut*>(QStringLiteral("recordHotkey"));
        if (record == nullptr) return 1;
        std::printf("record hotkey %s: %s\n", record->sequence().toUtf8().constData(), record->registered() ? "registered" : "not registered");
        auto* tray = engine.rootObjects().constFirst()->findChild<camawesome::app::RecordTray*>(QStringLiteral("tray"));
        std::printf("tray icon: %s\n", tray == nullptr ? "missing" : !tray->available() ? "no tray on this desktop" : tray->visible() ? "shown" : "hidden");
        auto* spare = new camawesome::app::GlobalShortcut(&app);
        spare->setSequence(QStringLiteral("Ctrl+Shift+F24"));
        QObject::connect(spare, &camawesome::app::GlobalShortcut::activated, &app, [] {
            std::printf("Ctrl+Shift+F24 arrived\n");
            std::fflush(stdout);
            QCoreApplication::exit(0);
        });
        QTimer::singleShot(500, &app, [] {
#ifdef _WIN32
            // Pressed system-wide, as another application having focus would see it.
            INPUT in[6]{};
            const WORD keys[3] = {VK_CONTROL, VK_SHIFT, VK_F24};
            for (int i = 0; i < 3; ++i) {
                in[i].type = INPUT_KEYBOARD;
                in[i].ki.wVk = keys[i];
                in[5 - i].type = INPUT_KEYBOARD;
                in[5 - i].ki.wVk = keys[i];
                in[5 - i].ki.dwFlags = KEYEVENTF_KEYUP;
            }
            SendInput(6, in, sizeof(INPUT));
#endif
        });
        QTimer::singleShot(3000, &app, [] {
            std::printf("Ctrl+Shift+F24 did not arrive\n");
            std::fflush(stdout);
            QCoreApplication::exit(1);
        });
    } else if (parser.isSet(regionTestOption) && !engine.rootObjects().isEmpty()) {
        auto* picker = engine.rootObjects().constFirst()->findChild<QQuickWindow*>(QStringLiteral("regionPicker"));
        if (picker == nullptr) return 1;
        const QString file = parser.value(regionTestOption);
        QTimer::singleShot(800, picker, [picker] {
            QMetaObject::invokeMethod(picker, "openOnScreenNamed", Q_ARG(QVariant, QGuiApplication::primaryScreen()->name()));
        });
        QTimer::singleShot(1600, picker, [picker] { picker->setProperty("selection", QRectF(200, 150, 640, 360)); });
        QTimer::singleShot(2400, picker, [picker, file] {
            picker->grabWindow().save(file);
            QVariant value;
            QMetaObject::invokeMethod(picker, "accept", Q_RETURN_ARG(QVariant, value));
            if (value.canConvert<QJSValue>()) value = value.value<QJSValue>().toVariant();
            const QVariantList r = value.toList();
            QStringList parts;
            for (const QVariant& v : r) parts << v.toString();
            std::printf("region %s (screen device pixel ratio %.2f)\n", parts.join(QLatin1Char(',')).toUtf8().constData(),
                        QGuiApplication::primaryScreen()->devicePixelRatio());
            std::fflush(stdout);
            QCoreApplication::exit(r.size() == 4 ? 0 : 1);
        });
    } else if (parser.isSet(recordOption) && !engine.rootObjects().isEmpty()) {
        auto* rec = engine.rootObjects().constFirst()->findChild<camawesome::app::RecorderController*>(QStringLiteral("recorder"));
        auto* project = engine.rootObjects().constFirst()->findChild<camawesome::app::ProjectController*>(QStringLiteral("project"));
        if (rec == nullptr || project == nullptr) return 1;
        const int ms = static_cast<int>(parser.value(recordOption).toDouble() * 1000);
        const QString grab = parser.value(grabOption);
        // Started and stopped through the command bus (record.start / record.stop), as an agent would.
        QTimer::singleShot(1000, rec, [rec, project, ms, grab] {
            QVariantList mics;
            for (const QVariant& m : rec->microphones()) {
                if (m.toMap().value(QStringLiteral("isDefault")).toBool()) mics << m.toMap().value(QStringLiteral("id"));
            }
            int display = 0;
            for (const QVariant& d : rec->displays()) {
                if (d.toMap().value(QStringLiteral("label")).toString().contains(QStringLiteral(", main"))) {
                    display = d.toMap().value(QStringLiteral("index")).toInt();
                }
            }
            if (!project->run(QStringLiteral("record.start"), {{QStringLiteral("target"), QStringLiteral("display")},
                                                                {QStringLiteral("display"), display},
                                                                {QStringLiteral("fps"), 60},
                                                                {QStringLiteral("microphones"), mics}})
                     .isValid()) {
                std::fprintf(stderr, "%s\n", project->error().toUtf8().constData());
                QCoreApplication::exit(1);
                return;
            }
            const bool refused = !project->run(QStringLiteral("record.start")).isValid();
            std::printf("second record.start refused: %s (%s)\n", refused ? "yes" : "no", project->error().toUtf8().constData());
            if (!grab.isEmpty()) {
                QTimer::singleShot(ms / 2, rec, [grab] {
                    for (QWindow* w : QGuiApplication::topLevelWindows()) {
                        if (auto* qw = qobject_cast<QQuickWindow*>(w)) qw->grabWindow().save(grab);
                    }
                });
            }
            QObject::connect(rec, &camawesome::app::RecorderController::recordingChanged, rec, [rec, project] {
                if (rec->recording()) return;
                std::printf("%s\n", rec->message().toUtf8().constData());
                for (const QVariant& t : rec->tracks()) {
                    const auto m = t.toMap();
                    std::printf("  %s %s: %llu frames, %llu dropped, peak %.1f dB\n", m.value(QStringLiteral("kind")).toString().toUtf8().constData(),
                                m.value(QStringLiteral("title")).toString().toUtf8().constData(), m.value(QStringLiteral("frames")).toULongLong(),
                                m.value(QStringLiteral("dropped")).toULongLong(), m.value(QStringLiteral("peakDb")).toDouble());
                }
                std::fflush(stdout);
                // After the page has put the recording on the timeline (recordingFinished, emitted next).
                QTimer::singleShot(0, project, [project] {
                    const auto clips = project->clips();
                    std::printf("timeline: %lld clip(s), %.2f s, undo \"%s\"\n", static_cast<long long>(clips.size()), project->duration(),
                                project->undoText().toUtf8().constData());
                    std::fflush(stdout);
                    QCoreApplication::exit(clips.size() == 1 ? 0 : 1);
                });
            });
            QTimer::singleShot(ms, rec, [rec, project] {
                project->run(QStringLiteral("record.stop"));
                std::printf("stop returned while saving: %s\n", rec->saving() ? "yes" : "no");
            });
        });
    } else if (parser.isSet(grabOption) && preview != nullptr) {
        const QString file = parser.value(grabOption);
        const double at = parser.value(atOption).toDouble();
        QTimer::singleShot(1500, preview, [preview, at] { preview->seek(at); });
        QTimer::singleShot(3000, preview, [preview, file] {
            const bool saved = preview->window() != nullptr && preview->window()->grabWindow().save(file);
            QCoreApplication::exit(saved ? 0 : 1);
        });
    }
    return QGuiApplication::exec();
}
