// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ProjectController.hpp"

#include "PortableMode.hpp"

#include "camawesome/core/AutoZoom.hpp"
#include "camawesome/core/Cursor.hpp"
#include "camawesome/media/AudioReader.hpp"
#include "camawesome/media/VideoDecoder.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>

#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

namespace camawesome::app {

namespace {

QVariant toVariant(const core::Json& j)
{
    if (j.is_null()) return QVariant::fromValue(nullptr);
    // Wrap scalars so QJsonDocument can carry them, then unwrap.
    const QByteArray text = QByteArray::fromStdString(core::Json{{"v", j}}.dump());
    return QJsonDocument::fromJson(text).object().value(QStringLiteral("v")).toVariant();
}

core::Json toJson(const QVariantMap& map)
{
    return core::Json::parse(QJsonDocument(QJsonObject::fromVariantMap(map)).toJson(QJsonDocument::Compact).toStdString());
}

// A saved project keeps each media file's absolute path and, next to it, the path relative to the project
// file's folder. Opening uses the relative path when that file exists, else the absolute one, so a project
// folder moved or copied together with its media opens with the media next to it (decision 0022).
void addRelativePaths(core::Json& project, const QString& projectFile)
{
    const QDir folder = QFileInfo(projectFile).absoluteDir();
    for (auto& m : project["media"]) {
        const QString path = QString::fromStdString(m.value("path", std::string()));
        if (path.isEmpty()) continue;
        const QString relative = folder.relativeFilePath(path);
        // A file on another drive has no relative path; Qt then returns it absolute.
        if (QDir::isRelativePath(relative)) m["relative"] = QDir::fromNativeSeparators(relative).toStdString();
    }
}

int resolveRelativePaths(core::Json& project, const QString& projectFile)
{
    const QDir folder = QFileInfo(projectFile).absoluteDir();
    int moved = 0;
    if (!project.contains("media")) return 0;
    for (auto& m : project["media"]) {
        const QString path = QString::fromStdString(m.value("path", std::string()));
        const QString relative = QString::fromStdString(m.value("relative", std::string()));
        m.erase("relative");
        if (relative.isEmpty()) continue;
        // The file next to the project wins when it is there (a copied project folder uses its own copies);
        // otherwise the absolute path stands.
        const QString candidate = QDir::cleanPath(folder.absoluteFilePath(relative));
        if (!QFileInfo::exists(candidate)) continue;
        if (QFileInfo(candidate) == QFileInfo(path)) continue; // the same file
        m["path"] = candidate.toStdString();
        ++moved;
    }
    return moved;
}

double seconds(core::Micros us)
{
    return static_cast<double>(us) / 1e6;
}

ProjectController::Probe probeWithFfmpeg(const QString& path)
{
    // Opening the decoder reads the container header; nothing is decoded.
    media::DecoderOptions opts;
    opts.hardware = "none";
    const auto decoder = media::VideoDecoder::open(path.toStdString(), opts);
    ProjectController::Probe p;
    p.seconds = static_cast<double>(decoder->info().durationNs) / 1e9;
    try {
        p.audio = media::AudioReader::open(path.toStdString())->streams() > 0;
    } catch (const std::exception&) {
        p.audio = false;
    }
    return p;
}

} // namespace

ProjectController::ProjectController(QObject* parent) : QObject(parent), prober_(probeWithFfmpeg)
{
    core::addTimelineCommands(bus_, project_);
    bus_.setObserver([this](const std::string& kind, const std::string& name, const core::Json& params) {
        if (!bus_.undoable(name)) return; // queries and record.* change nothing in the project
        if (!replaying_) journal_.append(kind, name, params);
        modified_ = true;
        emit changed();
    });

    // Journals live with the settings: in the portable data folder, or the user's app data.
    const QString portable = portableRoot();
    autosaveDir_ = (portable.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) : portable + QStringLiteral("/data")) +
                   QStringLiteral("/autosave");
    QDir().mkpath(autosaveDir_);
    journalPath_ = QDir(autosaveDir_).filePath(QStringLiteral("session-%1-%2.journal")
                                                   .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")))
                                                   .arg(QCoreApplication::applicationPid()));
    lock_ = std::make_unique<QLockFile>(journalPath_ + QStringLiteral(".lock"));
    lock_->setStaleLockTime(0); // only a lock whose process is gone is stale, however old
    if (!lock_->tryLock(0)) qWarning("autosave: cannot lock %s", qPrintable(journalPath_));
    scanRecoverable();
    restartJournal();
    addProjectCommands();
    connect(&waveforms_, &Waveforms::ready, this, [this] {
        ++waveformVersion_;
        emit waveformsChanged();
    });
    connect(&transcription_, &Transcription::changed, this, &ProjectController::transcribeChanged);
}

// Commands that need the app (FFmpeg probing, files on disk): for agents, the CLI and the socket. None is
// undoable itself; project.add-files and project.append run undoable timeline commands as one step.
void ProjectController::addProjectCommands()
{
    const auto schema = [](const char* text) { return core::Json::parse(text); };
    const auto fail = [this](const QString& fallback) { throw std::runtime_error((error_.isEmpty() ? fallback : error_).toStdString()); };
    bus_.add({"media.probe", "Read a media file's duration and streams",
              schema(R"({"type":"object","properties":{"path":{"type":"string","minLength":1}},"required":["path"],"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 const QString path = QFileInfo(QString::fromStdString(a["path"].get<std::string>())).absoluteFilePath();
                 const Probe p = prober_(path); // throws: reported as failed
                 core::CommandResult r;
                 r.value = {{"path", path.toStdString()}, {"duration", p.seconds}, {"video", p.video}, {"audio", p.audio}};
                 return r;
             });
    bus_.add({"project.add-files", "Add files, each on a new track from 0 s",
              schema(R"({"type":"object","properties":{"paths":{"type":"array","items":{"type":"string"}}},"required":["paths"],
                        "additionalProperties":false})"),
              false},
             [this, fail](const core::Json& a) {
                 QStringList paths;
                 for (const auto& p : a["paths"]) paths << QString::fromStdString(p.get<std::string>());
                 if (paths.isEmpty()) throw std::runtime_error("no paths");
                 if (!addFiles(paths)) fail(QStringLiteral("could not add the files"));
                 core::CommandResult r;
                 r.value = project_.toJson();
                 return r;
             });
    bus_.add({"project.append", "Put a file at the end of the first video track",
              schema(R"({"type":"object","properties":{"path":{"type":"string","minLength":1}},"required":["path"],"additionalProperties":false})"),
              false},
             [this, fail](const core::Json& a) {
                 const QString clip = appendFile(QString::fromStdString(a["path"].get<std::string>()));
                 if (clip.isEmpty()) fail(QStringLiteral("could not add the file"));
                 core::CommandResult r;
                 r.value = {{"clip", clip.toStdString()}};
                 return r;
             });
    bus_.add({"project.save", "Save the project (to path, or where it was last saved)",
              schema(R"({"type":"object","properties":{"path":{"type":"string","minLength":1}},"additionalProperties":false})"), false},
             [this, fail](const core::Json& a) {
                 const QString path = a.contains("path") ? QFileInfo(QString::fromStdString(a["path"].get<std::string>())).absoluteFilePath() : filePath_;
                 if (path.isEmpty()) throw std::runtime_error("the project has no file yet: give a path");
                 if (!save(path)) fail(QStringLiteral("could not save"));
                 core::CommandResult r;
                 r.value = {{"path", path.toStdString()}};
                 return r;
             });
    bus_.add({"project.open", "Open a project file, replacing the open project and its history",
              schema(R"({"type":"object","properties":{"path":{"type":"string","minLength":1}},"required":["path"],"additionalProperties":false})"),
              false},
             [this, fail](const core::Json& a) {
                 const QString path = QFileInfo(QString::fromStdString(a["path"].get<std::string>())).absoluteFilePath();
                 if (!load(path)) fail(QStringLiteral("could not open"));
                 core::CommandResult r;
                 r.value = {{"path", path.toStdString()}};
                 return r;
             });
    bus_.add({"project.new", "Start an empty project, discarding the open one and its history",
              schema(R"({"type":"object","additionalProperties":false})"), false},
             [this](const core::Json&) {
                 newProject();
                 return core::CommandResult{};
             });
    bus_.add({"zoom.auto", "Add zooms where the recording under a clip was clicked (its .input.jsonl), as one undo step",
              schema(R"({"type":"object","properties":{"clip":{"type":"string"},"scale":{"type":"number","minimum":1.1,"maximum":8}},
                         "required":["clip"],"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 const std::string id = a["clip"].get<std::string>();
                 const core::Clip* clip = nullptr;
                 for (const auto& t : project_.tracks)
                     for (const auto& c : t.clips)
                         if (c.id == id) clip = &c;
                 if (clip == nullptr) throw std::runtime_error("no clip " + id);
                 const core::Media* m = project_.findMedia(clip->media);
                 if (m == nullptr) throw std::runtime_error(id + " is not a recording");
                 const QString logPath = inputLogFor(QString::fromStdString(m->path));
                 QFile f(logPath);
                 if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("no clicks saved with " + QFileInfo(logPath).fileName().toStdString());
                 core::AutoZoomOptions o;
                 if (a.contains("scale")) o.scale = a["scale"].get<double>();
                 const core::Clip c = *clip;
                 std::vector<core::Click> clicks;
                 for (const core::Click& k : core::parseClicks(f.readAll().toStdString())) // throws for a bad log
                     if (k.t >= c.in && k.t < c.in + c.duration) clicks.push_back(k);
                 const core::Micros shift = c.start - c.in; // recording time to timeline time
                 int added = 0, skipped = 0;
                 core::Json ids = core::Json::array();
                 bus_.beginGroup("Auto zoom");
                 for (const core::PlannedZoom& z : core::planZooms(clicks, o)) {
                     const core::Micros start = std::max(z.start + shift, c.start);
                     const core::Micros end = std::min(z.end + shift, c.end());
                     if (end - start < 500'000) {
                         ++skipped;
                         continue;
                     }
                     // Refused where a zoom is already there: that one stays.
                     const QVariant r = run(QStringLiteral("zoom.add"), {{QStringLiteral("start"), seconds(start)},
                                                                         {QStringLiteral("duration"), seconds(end - start)},
                                                                         {QStringLiteral("scale"), o.scale},
                                                                         {QStringLiteral("x"), std::round(z.x)},
                                                                         {QStringLiteral("y"), std::round(z.y)},
                                                                         {QStringLiteral("ease"), o.ease}});
                     if (r.isValid()) {
                         ++added;
                         ids.push_back(r.toMap().value(QStringLiteral("id")).toString().toStdString());
                     } else {
                         ++skipped;
                     }
                 }
                 bus_.endGroup();
                 setError({});
                 core::CommandResult r;
                 r.value = {{"clicks", clicks.size()}, {"added", added}, {"skipped", skipped}, {"zooms", ids}};
                 return r;
             });
    bus_.add({"project.missing-media", "List media whose file is not where the project says",
              schema(R"({"type":"object","additionalProperties":false})"), false},
             [this](const core::Json&) {
                 core::CommandResult r;
                 r.value = core::Json::array();
                 for (const QVariant& v : missingMedia()) r.value.push_back(toJson(v.toMap()));
                 return r;
             });
    bus_.add({"captions.open", "Add the captions of a SubRip (.srt) file, shifted by `offset` seconds; with `replace`, the old captions go first",
              schema(R"({"type":"object","properties":{"path":{"type":"string","minLength":1},"offset":{"type":"number","default":0},
                         "replace":{"type":"boolean","default":false}},
                         "required":["path"],"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 QFile f(QString::fromStdString(a["path"].get<std::string>()));
                 if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("could not read " + a["path"].get<std::string>());
                 core::CommandResult r;
                 // One undoable step, refused with the reason when the file has no captions.
                 r.value = bus_.execute("captions.import", {{"srt", f.readAll().toStdString()}, {"offset", a["offset"]}, {"replace", a["replace"]}});
                 return r;
             });
    bus_.add({"captions.transcribe", "Turn a clip's speech into captions on this computer (whisper.cpp); runs in the background, see captions.transcribe-status",
              schema(R"({"type":"object","properties":{"clip":{"type":"string"},"model":{"type":"string"},
                         "language":{"type":"string","default":"auto"}},
                         "required":["clip"],"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 if (!transcribe::available()) throw std::runtime_error("this build has no speech recognition (built without whisper.cpp)");
                 if (transcription_.running()) throw std::runtime_error("a transcription is already running");
                 const std::string id = a["clip"].get<std::string>();
                 const core::Clip* clip = nullptr;
                 for (const auto& t : project_.tracks)
                     for (const auto& c : t.clips)
                         if (c.id == id) clip = &c;
                 if (clip == nullptr) throw std::runtime_error("no clip " + id);
                 const core::Media* m = project_.findMedia(clip->media);
                 if (m == nullptr) throw std::runtime_error(id + " has no sound (it is a " + clip->plugin + ")");
                 const QString model = Transcription::findModel(QString::fromStdString(a.value("model", std::string())));
                 if (model.isEmpty() && a.contains("model")) throw std::runtime_error("no model file " + a["model"].get<std::string>());
                 if (model.isEmpty()) {
                     throw std::runtime_error(("no speech model found: put a whisper.cpp model (such as ggml-base.en.bin) in " +
                                               Transcription::modelFolders().join(QStringLiteral(" or ")))
                                                  .toStdString());
                 }
                 transcribe::Options o;
                 o.model = model.toStdString();
                 o.language = a["language"].get<std::string>();
                 lastTranscription_ = {{"running", true}, {"clip", id}, {"model", o.model}};
                 transcription_.start(QString::fromStdString(m->path), clip->in, clip->duration, clip->start, o,
                                      [this](const Transcription::Result& r) {
                                          lastTranscription_["running"] = false;
                                          lastTranscription_["cancelled"] = r.cancelled;
                                          if (!r.error.isEmpty()) {
                                              lastTranscription_["error"] = r.error.toStdString();
                                              setError(tr("Transcription failed: %1").arg(r.error));
                                              return;
                                          }
                                          if (r.captions.empty()) {
                                              lastTranscription_["added"] = 0;
                                              setError(r.cancelled ? QString() : tr("No speech found in the clip"));
                                              return;
                                          }
                                          // One undo step; where a caption is already there, it stays.
                                          const QVariant added = run(QStringLiteral("captions.import"),
                                                                     {{QStringLiteral("srt"), QString::fromStdString(core::toSrt(r.captions))}});
                                          const QVariantMap m2 = added.toMap();
                                          lastTranscription_["added"] = m2.value(QStringLiteral("added")).toInt();
                                          lastTranscription_["skipped"] = m2.value(QStringLiteral("skipped")).toInt();
                                      });
                 core::CommandResult r;
                 r.value = {{"started", true}, {"model", o.model}};
                 return r;
             });
    bus_.add({"captions.transcribe-status", "How the last captions.transcribe went: {running, progress, added, skipped, error}",
              schema(R"({"type":"object","additionalProperties":false})"), false},
             [this](const core::Json&) {
                 core::CommandResult r;
                 r.value = lastTranscription_;
                 r.value["progress"] = transcription_.progress();
                 return r;
             });
    bus_.add({"captions.transcribe-cancel", "Stop the running transcription (the captions found so far are added)",
              schema(R"({"type":"object","additionalProperties":false})"), false},
             [this](const core::Json&) {
                 transcription_.cancel();
                 core::CommandResult r;
                 r.value = {{"running", transcription_.running()}};
                 return r;
             });
    bus_.add({"captions.save", "Write the captions to a SubRip (.srt) file",
              schema(R"({"type":"object","properties":{"path":{"type":"string","minLength":1}},"required":["path"],"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 const core::Json srt = bus_.execute("captions.srt", core::Json::object());
                 if (srt["count"].get<int>() == 0) throw std::runtime_error("there are no captions to save");
                 QFile f(QString::fromStdString(a["path"].get<std::string>()));
                 if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) throw std::runtime_error("could not write " + a["path"].get<std::string>());
                 f.write(QByteArray::fromStdString(srt["srt"].get<std::string>()));
                 core::CommandResult r;
                 r.value = {{"path", a["path"]}, {"count", srt["count"]}};
                 return r;
             });
    bus_.add({"project.relink", "Point missing media at a file (probed first); other missing files found by name in its folder follow",
              schema(R"({"type":"object","properties":{"media":{"type":"string"},"path":{"type":"string","minLength":1}},
                         "required":["media","path"],"additionalProperties":false})"),
              false},
             [this, fail](const core::Json& a) {
                 if (!relink(QString::fromStdString(a["media"].get<std::string>()), QString::fromStdString(a["path"].get<std::string>()))) {
                     fail(QStringLiteral("could not relink"));
                 }
                 core::CommandResult r;
                 r.value = {{"missing", static_cast<int>(missingMedia().size())}};
                 return r;
             });
}

ProjectController::~ProjectController()
{
    journal_.close(true); // a clean exit leaves nothing to recover
    if (lock_) lock_->unlock();
}

void ProjectController::restartJournal()
{
    try {
        journal_.start(journalPath_.toStdWString(), project_.toJson(),
                       {{"file", filePath_.toStdString()},
                        {"pid", QCoreApplication::applicationPid()},
                        {"started", QDateTime::currentDateTime().toString(Qt::ISODate).toStdString()}});
    } catch (const std::exception& e) {
        qWarning("autosave: %s", e.what());
    }
}

void ProjectController::scanRecoverable()
{
    QVariantList found;
    const QDir dir(autosaveDir_);
    for (const QFileInfo& fi : dir.entryInfoList({QStringLiteral("*.journal")}, QDir::Files, QDir::Time)) {
        const QString path = fi.absoluteFilePath();
        if (path == QFileInfo(journalPath_).absoluteFilePath()) continue;
        QLockFile owner(path + QStringLiteral(".lock"));
        owner.setStaleLockTime(0);
        if (!owner.tryLock(0)) continue; // its run is still going
        owner.unlock();
        try {
            const auto summary = core::Journal::peek(path.toStdWString());
            if (summary.entries == 0) { // nothing changed after the last save: nothing to recover
                QFile::remove(path);
                continue;
            }
            found.append(QVariantMap{{QStringLiteral("path"), path},
                                     {QStringLiteral("file"), QString::fromStdString(summary.meta.value("file", std::string()))},
                                     {QStringLiteral("entries"), static_cast<qulonglong>(summary.entries)},
                                     {QStringLiteral("modified"), fi.lastModified()}});
        } catch (const std::exception& e) {
            qWarning("autosave: skipping %s: %s", qPrintable(path), e.what());
        }
    }
    recoverable_ = found;
    emit recoverableChanged();
}

bool ProjectController::recover(const QString& journal)
{
    core::Journal::Replayed r;
    replaying_ = true;
    try {
        r = core::Journal::replay(journal.toStdWString(), project_, bus_);
    } catch (const std::exception& e) {
        replaying_ = false;
        setError(tr("Could not recover %1: %2").arg(QFileInfo(journal).fileName(), QString::fromUtf8(e.what())));
        return false;
    }
    replaying_ = false;
    filePath_ = QString::fromStdString(r.meta.value("file", std::string()));
    modified_ = true;
    // Carry on in the recovered journal, so a second crash keeps both sessions' changes and history. If
    // part of it could not be replayed, start afresh from what was recovered instead.
    journal_.close(true);
    bool resumed = false;
    if (r.skipped == 0 && QFile::rename(journal, journalPath_)) {
        try {
            journal_.resume(journalPath_.toStdWString());
            resumed = true;
        } catch (const std::exception& e) {
            qWarning("autosave: %s", e.what());
        }
    }
    if (!resumed) {
        bus_.clearHistory();
        restartJournal();
    }
    QFile::remove(journal);
    QFile::remove(journal + QStringLiteral(".lock"));
    setError(r.skipped == 0 ? QString() : tr("Recovered %1 change(s); %2 could not be replayed.").arg(r.applied).arg(r.skipped));
    emit changed();
    scanRecoverable();
    return true;
}

void ProjectController::discardRecovery(const QString& journal)
{
    QFile::remove(journal);
    QFile::remove(journal + QStringLiteral(".lock"));
    scanRecoverable();
}

QVariantList ProjectController::clips() const
{
    QVariantList out;
    for (std::size_t t = 0; t < project_.tracks.size(); ++t) {
        const auto& track = project_.tracks[t];
        if (track.kind != "video") continue;
        for (const auto& c : track.clips) {
            const core::Media* m = project_.findMedia(c.media);
            if (m == nullptr || !m->video) continue;
            out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                   {QStringLiteral("path"), QString::fromStdString(m->path)},
                                   {QStringLiteral("track"), static_cast<int>(t)},
                                   {QStringLiteral("start"), seconds(c.start)},
                                   {QStringLiteral("in"), seconds(c.in)},
                                   {QStringLiteral("duration"), seconds(c.duration)}});
        }
    }
    return out;
}

QVariantList ProjectController::zooms() const
{
    QVariantList out;
    for (const auto& track : project_.tracks) {
        if (track.kind != "zoom") continue;
        for (const auto& c : track.clips) {
            if (c.plugin != "zoom") continue;
            out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                   {QStringLiteral("start"), seconds(c.start)},
                                   {QStringLiteral("duration"), seconds(c.duration)},
                                   {QStringLiteral("scale"), c.params.value("scale", 2.0)},
                                   {QStringLiteral("x"), c.params.value("x", 960.0)},
                                   {QStringLiteral("y"), c.params.value("y", 540.0)},
                                   {QStringLiteral("ease"), c.params.value("ease", 0.4)}});
        }
    }
    return out;
}

QVariantList ProjectController::cursors() const
{
    QVariantList out;
    for (std::size_t t = 0; t < project_.tracks.size(); ++t) {
        const auto& track = project_.tracks[t];
        if (track.kind != "video") continue;
        for (const auto& c : track.clips) {
            const core::Media* m = project_.findMedia(c.media);
            if (m == nullptr || !m->video) continue;
            const QString log = inputLogFor(QString::fromStdString(m->path));
            if (!QFileInfo::exists(log)) continue;
            const core::CursorStyle s = core::CursorStyle::fromParams(c.params);
            out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                   {QStringLiteral("log"), log},
                                   {QStringLiteral("track"), static_cast<int>(t)},
                                   {QStringLiteral("start"), seconds(c.start)},
                                   {QStringLiteral("in"), seconds(c.in)},
                                   {QStringLiteral("duration"), seconds(c.duration)},
                                   {QStringLiteral("show"), s.show},
                                   {QStringLiteral("scale"), s.scale},
                                   {QStringLiteral("smooth"), s.smooth},
                                   {QStringLiteral("clickRings"), s.rings}});
        }
    }
    return out;
}

QVariantList ProjectController::captions() const
{
    QVariantList out;
    for (const auto& track : project_.tracks) {
        if (track.kind != "caption") continue;
        for (const auto& c : track.clips) {
            if (c.plugin != "caption") continue;
            out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                   {QStringLiteral("start"), seconds(c.start)},
                                   {QStringLiteral("duration"), seconds(c.duration)},
                                   {QStringLiteral("text"), QString::fromStdString(c.params.value("text", std::string()))}});
        }
    }
    return out;
}

QVariantList ProjectController::overlays() const
{
    QVariantList out;
    for (const auto& track : project_.tracks) {
        if (track.kind != "overlay") continue;
        for (const auto& c : track.clips) {
            if (c.plugin.empty()) continue;
            out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                   {QStringLiteral("plugin"), QString::fromStdString(c.plugin)},
                                   {QStringLiteral("params"), QJsonDocument::fromJson(QByteArray::fromStdString(c.params.dump()))
                                                                  .object()
                                                                  .toVariantMap()},
                                   {QStringLiteral("start"), seconds(c.start)},
                                   {QStringLiteral("in"), seconds(c.in)},
                                   {QStringLiteral("duration"), seconds(c.duration)}});
        }
    }
    return out;
}

QVariantList ProjectController::peaks(const QString& mediaId, double from, double to, int count)
{
    const core::Media* m = project_.findMedia(mediaId.toStdString());
    if (m == nullptr || !m->audio) return {};
    return waveforms_.peaks(QString::fromStdString(m->path), seconds(m->duration), from, to, count);
}

QVariantList ProjectController::tracks() const
{
    QVariantList out;
    for (const auto& track : project_.tracks) {
        QVariantList clips;
        for (const auto& c : track.clips) {
            const core::Media* m = project_.findMedia(c.media);
            clips.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                     {QStringLiteral("name"), c.plugin == "zoom" ? QStringLiteral("Zoom %1×").arg(c.params.value("scale", 2.0), 0, 'g', 3)
                                                                  : !c.plugin.empty()
                                                                  ? QStringLiteral("\u201c%1\u201d").arg(QString::fromStdString(c.params.value("text", std::string())))
                                                                  : m != nullptr ? QFileInfo(QString::fromStdString(m->path)).fileName() : QString()},
                                     {QStringLiteral("plugin"), QString::fromStdString(c.plugin)},
                                     {QStringLiteral("text"), QString::fromStdString(c.params.value("text", std::string()))},
                                     {QStringLiteral("media"), QString::fromStdString(c.media)},
                                     {QStringLiteral("audio"), m != nullptr && m->audio},
                                     {QStringLiteral("clicks"), m != nullptr && QFileInfo::exists(inputLogFor(QString::fromStdString(m->path)))},
                                     {QStringLiteral("in"), seconds(c.in)},
                                     {QStringLiteral("volume"), c.volume},
                                     {QStringLiteral("fadeIn"), seconds(c.fadeIn)},
                                     {QStringLiteral("fadeOut"), seconds(c.fadeOut)},
                                     {QStringLiteral("start"), seconds(c.start)},
                                     {QStringLiteral("duration"), seconds(c.duration)}});
        }
        out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(track.id)},
                               {QStringLiteral("name"), QString::fromStdString(track.name)},
                               {QStringLiteral("kind"), QString::fromStdString(track.kind)},
                               {QStringLiteral("clips"), clips}});
    }
    return out;
}

double ProjectController::duration() const
{
    return seconds(project_.duration());
}

QString ProjectController::undoText() const
{
    return QString::fromStdString(bus_.undoLabel());
}

QString ProjectController::redoText() const
{
    return QString::fromStdString(bus_.redoLabel());
}

void ProjectController::setError(const QString& e)
{
    if (e == error_) return;
    error_ = e;
    emit errorChanged();
}

QVariant ProjectController::run(const QString& name, const QVariantMap& params)
{
    try {
        const core::Json result = bus_.execute(name.toStdString(), toJson(params));
        setError({});
        return toVariant(result);
    } catch (const std::exception& e) {
        setError(QString::fromUtf8(e.what()));
        return {};
    }
}

void ProjectController::undo()
{
    if (!bus_.canUndo()) return;
    bus_.undo();
    setError({});
}

void ProjectController::redo()
{
    if (!bus_.canRedo()) return;
    bus_.redo();
    setError({});
}

QString ProjectController::inputLogFor(const QString& mediaPath)
{
    return mediaPath + QStringLiteral(".input.jsonl");
}

QVariantList ProjectController::missingMedia() const
{
    QVariantList out;
    for (const auto& m : project_.media) {
        const QString path = QString::fromStdString(m.path);
        if (QFileInfo::exists(path)) continue;
        out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(m.id)},
                               {QStringLiteral("path"), path},
                               {QStringLiteral("name"), QFileInfo(path).fileName()}});
    }
    return out;
}

bool ProjectController::relink(const QString& mediaId, const QString& given)
{
    const QString path = QFileInfo(given).absoluteFilePath();
    const auto relinkOne = [this](const QString& id, const QString& file) {
        Probe probe;
        try {
            probe = prober_(file);
        } catch (const std::exception& e) {
            setError(tr("%1: %2").arg(QFileInfo(file).fileName(), QString::fromUtf8(e.what())));
            return false;
        }
        return run(QStringLiteral("media.relink"), {{QStringLiteral("media"), id},
                                                    {QStringLiteral("path"), file},
                                                    {QStringLiteral("duration"), probe.seconds},
                                                    {QStringLiteral("video"), probe.video},
                                                    {QStringLiteral("audio"), probe.audio}})
            .isValid();
    };
    bus_.beginGroup("Relink " + QFileInfo(path).fileName().toStdString());
    const bool ok = relinkOne(mediaId, path);
    if (ok) {
        // Files that moved together: look for the other missing ones next to this one.
        const QDir folder = QFileInfo(path).absoluteDir();
        for (const QVariant& v : missingMedia()) {
            const QVariantMap m = v.toMap();
            const QString candidate = folder.filePath(m.value(QStringLiteral("name")).toString());
            if (QFileInfo::exists(candidate)) relinkOne(m.value(QStringLiteral("id")).toString(), candidate);
        }
    }
    bus_.endGroup();
    if (ok) setError({});
    return ok;
}

bool ProjectController::addFiles(const QStringList& paths)
{
    QStringList failures;
    bus_.beginGroup(paths.size() == 1 ? "Add " + QFileInfo(paths.front()).fileName().toStdString()
                                      : "Add " + std::to_string(paths.size()) + " files");
    for (const QString& given : paths) {
        const QString path = QFileInfo(given).absoluteFilePath(); // projects keep absolute paths
        Probe probe;
        try {
            probe = prober_(path);
        } catch (const std::exception& e) {
            failures << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.what()));
            continue;
        }
        const QVariant media = run(QStringLiteral("media.add"), {{QStringLiteral("path"), path},
                                                                 {QStringLiteral("duration"), probe.seconds},
                                                                 {QStringLiteral("video"), probe.video},
                                                                 {QStringLiteral("audio"), probe.audio}});
        const QVariant track = media.isValid() ? run(QStringLiteral("track.add"), {{QStringLiteral("name"), QFileInfo(path).completeBaseName()}})
                                               : QVariant();
        const QVariant clip = track.isValid() ? run(QStringLiteral("clip.add"), {{QStringLiteral("track"), track.toMap().value(QStringLiteral("id"))},
                                                                                 {QStringLiteral("media"), media.toMap().value(QStringLiteral("id"))},
                                                                                 {QStringLiteral("start"), 0}})
                                              : QVariant();
        if (!clip.isValid()) failures << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error_);
    }
    bus_.endGroup();
    setError(failures.join(QLatin1Char('\n')));
    return failures.isEmpty();
}

QString ProjectController::appendFile(const QString& given)
{
    const QString path = QFileInfo(given).absoluteFilePath();
    Probe probe;
    try {
        probe = prober_(path);
    } catch (const std::exception& e) {
        setError(QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.what())));
        return {};
    }
    bus_.beginGroup("Add " + QFileInfo(path).fileName().toStdString());
    QString clipId;
    const QVariant media = run(QStringLiteral("media.add"), {{QStringLiteral("path"), path},
                                                             {QStringLiteral("duration"), probe.seconds},
                                                             {QStringLiteral("video"), probe.video},
                                                             {QStringLiteral("audio"), probe.audio}});
    if (media.isValid()) {
        QString track;
        double end = 0;
        for (const auto& t : project_.tracks) {
            if (t.kind != "video") continue;
            track = QString::fromStdString(t.id);
            if (!t.clips.empty()) end = seconds(t.clips.back().end());
            break;
        }
        if (track.isEmpty()) {
            track = run(QStringLiteral("track.add"), {{QStringLiteral("name"), tr("Screen")}}).toMap().value(QStringLiteral("id")).toString();
        }
        if (!track.isEmpty()) {
            clipId = run(QStringLiteral("clip.add"), {{QStringLiteral("track"), track},
                                                      {QStringLiteral("media"), media.toMap().value(QStringLiteral("id"))},
                                                      {QStringLiteral("start"), end}})
                         .toMap()
                         .value(QStringLiteral("id"))
                         .toString();
        }
    }
    bus_.endGroup();
    return clipId;
}

bool ProjectController::hasMedia(const QString& path) const
{
    const QString abs = QFileInfo(path).absoluteFilePath();
    for (const auto& m : project_.media)
        if (QString::fromStdString(m.path) == abs) return true;
    return false;
}

bool ProjectController::addUrls(const QList<QUrl>& urls)
{
    QStringList paths;
    for (const QUrl& u : urls) paths << (u.isLocalFile() ? u.toLocalFile() : u.toString());
    return addFiles(paths);
}

bool ProjectController::splitAt(double at)
{
    const auto t = static_cast<core::Micros>(std::llround(at * 1e6));
    std::vector<std::string> under;
    for (const auto& track : project_.tracks)
        for (const auto& c : track.clips)
            if (t - c.start >= core::kMinClip && c.end() - t >= core::kMinClip) under.push_back(c.id);
    if (under.empty()) {
        setError(tr("No clip runs under the playhead."));
        return false;
    }
    bool ok = true;
    bus_.beginGroup("Split at playhead");
    for (const auto& id : under) {
        ok = run(QStringLiteral("clip.split"), {{QStringLiteral("clip"), QString::fromStdString(id)}, {QStringLiteral("at"), at}}).isValid() && ok;
    }
    bus_.endGroup();
    return ok;
}

void ProjectController::newProject()
{
    project_ = core::Project{};
    bus_.clearHistory();
    modified_ = false;
    filePath_.clear();
    restartJournal();
    setError({});
    emit changed();
}

bool ProjectController::save(const QString& path)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        setError(tr("Could not write %1: %2").arg(path, f.errorString()));
        return false;
    }
    core::Json json = project_.toJson();
    addRelativePaths(json, path);
    const std::string text = json.dump(2) + "\n";
    f.write(text.data(), static_cast<qint64>(text.size()));
    if (!f.commit()) {
        setError(tr("Could not write %1: %2").arg(path, f.errorString()));
        return false;
    }
    modified_ = false;
    filePath_ = path;
    restartJournal();
    setError({});
    emit changed();
    return true;
}

bool ProjectController::load(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        setError(tr("Could not open %1: %2").arg(path, f.errorString()));
        return false;
    }
    int relinked = 0;
    try {
        core::Json json = core::Json::parse(f.readAll().toStdString());
        relinked = resolveRelativePaths(json, path);
        core::Project loaded = core::Project::fromJson(json);
        project_ = std::move(loaded);
    } catch (const std::exception& e) {
        setError(tr("%1 is not a project CamAwesome can open: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.what())));
        return false;
    }
    bus_.clearHistory();
    // Media found next to the project instead of at its saved path: the project changed, so it asks to be saved.
    modified_ = relinked > 0;
    filePath_ = path;
    restartJournal();
    setError({});
    emit changed();
    return true;
}

} // namespace camawesome::app
