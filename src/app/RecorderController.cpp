// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "RecorderController.hpp"

#include "ProjectController.hpp"

#include "camawesome/capture/Audio.hpp"
#include "camawesome/capture/Camera.hpp"
#include "camawesome/capture/Capture.hpp"
#include "camawesome/recorder/Session.hpp"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

#include <exception>

namespace camawesome::app {

namespace cap = camawesome::capture;

RecorderController::RecorderController(QObject* parent) : QObject(parent)
{
    QSettings settings;
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    outputFolder_ = settings.value(QStringLiteral("recorder/folder"), QDir(videos).filePath(QStringLiteral("CamAwesome"))).toString();
    timer_.setInterval(250);
    connect(&timer_, &QTimer::timeout, this, &RecorderController::poll);
    refresh();
}

RecorderController::~RecorderController()
{
    if (stopper_.joinable()) stopper_.join();
    if (session_) session_->stop();
}

void RecorderController::setOutputFolder(const QString& folder)
{
    QString f = folder;
    if (f.startsWith(QStringLiteral("file:"))) f = QUrl(f).toLocalFile();
    if (f == outputFolder_ || f.isEmpty()) return;
    outputFolder_ = f;
    QSettings().setValue(QStringLiteral("recorder/folder"), f);
    emit outputFolderChanged();
    scanUnfinished();
}

void RecorderController::refresh()
{
    displays_.clear();
    windows_.clear();
    microphones_.clear();
    cameras_.clear();
    try {
        for (const auto& d : cap::listDisplays()) {
            displays_.append(QVariantMap{
                {QStringLiteral("index"), d.index},
                {QStringLiteral("name"), QString::fromStdString(d.name)},
                {QStringLiteral("x"), d.bounds.x},
                {QStringLiteral("y"), d.bounds.y},
                {QStringLiteral("width"), d.bounds.width},
                {QStringLiteral("height"), d.bounds.height},
                {QStringLiteral("refreshHz"), d.refreshHz},
                {QStringLiteral("label"), QStringLiteral("Display %1: %2×%3, %4 Hz%5")
                                              .arg(d.index + 1)
                                              .arg(d.bounds.width)
                                              .arg(d.bounds.height)
                                              .arg(qRound(d.refreshHz))
                                              .arg(d.primary ? tr(", main") : QString())},
            });
        }
        for (const auto& w : cap::listWindows()) {
            windows_.append(QVariantMap{{QStringLiteral("handle"), QString::number(w.nativeHandle)},
                                        {QStringLiteral("label"), QString::fromStdString(w.title)}});
        }
        for (const auto& a : cap::listAudioDevices()) {
            if (a.system || a.id.rfind("default-", 0) == 0) continue;
            microphones_.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(a.id)},
                                            {QStringLiteral("label"), QString::fromStdString(a.name)},
                                            {QStringLiteral("isDefault"), a.isDefault}});
        }
        for (const auto& c : cap::listCameras()) {
            cameras_.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                        {QStringLiteral("label"), QString::fromStdString(c.name)}});
        }
    } catch (const std::exception& e) {
        setMessage(tr("Could not list devices: %1").arg(QString::fromUtf8(e.what())));
    }
    emit devicesChanged();
    scanUnfinished();
}

bool RecorderController::start(const QVariantMap& config)
{
    if (recording_ || saving_) return false;
    if (stopper_.joinable()) stopper_.join();
    QDir().mkpath(outputFolder_);
    const QString format = config.value(QStringLiteral("format"), QStringLiteral("mkv")).toString();
    const QString name = QStringLiteral("Recording %1.%2")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss")), format);
    const QString path = QDir(outputFolder_).filePath(name);

    recorder::SessionOptions o;
    o.path = QDir::toNativeSeparators(path).toStdString();
    const QString target = config.value(QStringLiteral("target"), QStringLiteral("display")).toString();
    o.screen = target != QStringLiteral("none");
    o.target = target == QStringLiteral("window") ? cap::TargetKind::Window : cap::TargetKind::Display;
    o.display = config.value(QStringLiteral("display"), 0).toInt();
    o.window = static_cast<std::uintptr_t>(config.value(QStringLiteral("window")).toString().toULongLong());
    o.fps = config.value(QStringLiteral("fps"), 60).toInt();
    const QVariantList region = config.value(QStringLiteral("region")).toList();
    if (region.size() == 4) {
        o.region = {region[0].toInt(), region[1].toInt(), region[2].toInt(), region[3].toInt()};
    }
    for (const QVariant& m : config.value(QStringLiteral("microphones")).toList()) o.mics.push_back(m.toString().toStdString());
    o.systemAudio = config.value(QStringLiteral("systemAudio")).toBool();
    o.webcam = config.value(QStringLiteral("camera")).toString().toStdString();

    auto session = std::make_unique<recorder::Session>();
    try {
        session->start(o);
    } catch (const std::exception& e) {
        setMessage(tr("Could not start recording: %1").arg(QString::fromUtf8(e.what())));
        return false;
    }
    session_ = std::move(session);
    lastFile_ = path;
    emit lastFileChanged();
    recording_ = true;
    emit recordingChanged();
    setMessage(tr("Recording to %1").arg(QDir::toNativeSeparators(path)));
    timer_.start();
    poll();
    return true;
}

void RecorderController::stop()
{
    if (!recording_ || saving_) return;
    timer_.stop();
    poll();
    saving_ = true;
    emit recordingChanged();
    setMessage(tr("Saving %1…").arg(QDir::toNativeSeparators(lastFile_)));
    // Draining the encoders takes up to a second or so; the window keeps drawing meanwhile.
    recorder::Session* session = session_.get();
    stopper_ = std::thread([this, session] {
        session->stop();
        QMetaObject::invokeMethod(this, &RecorderController::finishStop, Qt::QueuedConnection);
    });
}

void RecorderController::finishStop()
{
    if (stopper_.joinable()) stopper_.join();
    poll(); // final counts, after the encoders drained
    saving_ = false;
    recording_ = false;
    const bool failed = session_ && !session_->status().error.empty();
    if (!failed) setMessage(tr("Saved %1 (%2 s)").arg(QDir::toNativeSeparators(lastFile_)).arg(seconds_, 0, 'f', 1));
    emit recordingChanged();
    if (!failed && !lastFile_.isEmpty()) emit recordingFinished(lastFile_);
}

void RecorderController::setProject(ProjectController* project)
{
    if (project == project_) return;
    if (project_ != nullptr || project == nullptr) return; // commands are registered once, on the first project
    project_ = project;
    core::CommandBus& bus = project->bus();
    // record.* change no project state, so they are not undoable and leave the history alone.
    bus.add({"record.start", "Start recording",
             core::Json::parse(R"({"type":"object","properties":{
                 "target":{"enum":["display","window","none"],"default":"display"},
                 "display":{"type":"integer","minimum":0,"default":0},
                 "region":{"type":"array","items":{"type":"integer"}},
                 "window":{"type":"string"},
                 "fps":{"type":"integer","minimum":1,"maximum":240,"default":60},
                 "microphones":{"type":"array","items":{"type":"string"}},
                 "systemAudio":{"type":"boolean","default":false},
                 "camera":{"type":"string","default":""},
                 "format":{"enum":["mkv","mp4"],"default":"mkv"}},
                 "additionalProperties":false})"),
             false},
            [this](const core::Json& params) {
                if (recording_ || saving_) throw std::runtime_error("already recording");
                const QVariantMap config =
                    QJsonDocument::fromJson(QByteArray::fromStdString(params.dump())).object().toVariantMap();
                if (!start(config)) throw std::runtime_error(message_.toStdString());
                core::CommandResult r;
                r.value = {{"recording", true}};
                return r;
            });
    bus.add({"record.stop", "Stop recording", core::Json::parse(R"({"type":"object","additionalProperties":false})"), false},
            [this](const core::Json&) {
                if (!recording_ || saving_) throw std::runtime_error("not recording");
                stop();
                core::CommandResult r;
                r.value = {{"saving", true}}; // record.status reports the file once it is closed
                return r;
            });
    bus.add({"record.status", "Recording status", core::Json::parse(R"({"type":"object","additionalProperties":false})"), false},
            [this](const core::Json&) {
                core::CommandResult r;
                r.value = {{"recording", recording_},
                           {"saving", saving_},
                           {"seconds", seconds_},
                           {"lastFile", lastFile_.toStdString()},
                           {"message", message_.toStdString()}};
                return r;
            });
    emit projectChanged();
}

void RecorderController::poll()
{
    if (!session_) return;
    const auto s = session_->status();
    seconds_ = s.seconds;
    tracks_.clear();
    for (const auto& t : s.tracks) {
        tracks_.append(QVariantMap{{QStringLiteral("title"), QString::fromStdString(t.title)},
                                   {QStringLiteral("kind"), QString::fromStdString(t.kind)},
                                   {QStringLiteral("frames"), static_cast<qulonglong>(t.frames)},
                                   {QStringLiteral("dropped"), static_cast<qulonglong>(t.dropped)},
                                   {QStringLiteral("peakDb"), t.peakDb}});
    }
    if (!s.error.empty()) setMessage(QString::fromStdString(s.error));
    emit statusChanged();
}

void RecorderController::scanUnfinished()
{
    QStringList found;
    for (const auto& p : recorder::findUnfinished(outputFolder_.toStdWString())) {
        if (recording_ && QString::fromStdWString(p.wstring()) == QDir::toNativeSeparators(lastFile_)) continue;
        found << QString::fromStdWString(p.wstring());
    }
    if (found != unfinished_) {
        unfinished_ = found;
        emit unfinishedChanged();
    }
}

void RecorderController::recoverUnfinished()
{
    int ok = 0;
    QStringList failed;
    for (const QString& f : unfinished_) {
        try {
            recorder::recoverUnfinished(f.toStdWString());
            ++ok;
        } catch (const std::exception& e) {
            failed << QStringLiteral("%1: %2").arg(f, QString::fromUtf8(e.what()));
        }
    }
    scanUnfinished();
    setMessage(failed.isEmpty() ? tr("Repaired %n recording(s).", nullptr, ok)
                                : tr("Repaired %1; could not repair %2").arg(ok).arg(failed.join(QStringLiteral("; "))));
}

void RecorderController::setMessage(const QString& m)
{
    if (m == message_) return;
    message_ = m;
    emit messageChanged();
}

} // namespace camawesome::app
