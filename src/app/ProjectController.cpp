// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ProjectController.hpp"

#include "PortableMode.hpp"

#include "camawesome/core/AutoZoom.hpp"
#include "camawesome/core/Keys.hpp"
#include "camawesome/core/Cursor.hpp"
#include "camawesome/core/Crop.hpp"
#include "camawesome/core/Fillers.hpp"
#include "camawesome/core/Keyframes.hpp"
#include "camawesome/core/Pauses.hpp"
#include "camawesome/core/Transitions.hpp"
#include "camawesome/media/AudioReader.hpp"
#include "camawesome/media/Repair.hpp"
#include "camawesome/media/VideoDecoder.hpp"
#include "camawesome/render/Layout.hpp"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

#include <cmath>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

namespace camawesome::app {

namespace {

// A clip's keyframes for QML and the preview: [{at (s in the file), x, y, scale, opacity, rotation, ease}].
QVariantList keyframeList(const core::Clip& c)
{
    QVariantList out;
    for (const core::Keyframe& k : core::keyframesOf(c)) {
        out.append(QVariantMap{{QStringLiteral("at"), static_cast<double>(k.at) / 1e6},
                               {QStringLiteral("x"), k.motion.x},
                               {QStringLiteral("y"), k.motion.y},
                               {QStringLiteral("scale"), k.motion.scale},
                               {QStringLiteral("opacity"), k.motion.opacity},
                               {QStringLiteral("rotation"), k.motion.rotation},
                               {QStringLiteral("ease"), QString::fromLatin1(core::easeName(k.ease))}});
    }
    return out;
}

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

// How long a picture's clip is when it is added; trim it to taste.
constexpr double kStillSeconds = 5.0;

// clip.add's params, plus a length for a picture (its media is a day long).
QVariantMap clipParams(const QString& path, QVariantMap params)
{
    if (media::isStillImage(path.toStdString()) || media::isAnimatedPicture(path.toStdString())) params.insert(QStringLiteral("duration"), kStillSeconds);
    return params;
}

double seconds(core::Micros us)
{
    return static_cast<double>(us) / 1e6;
}

ProjectController::Probe probeWithFfmpeg(const QString& path)
{
    // Opening the decoders reads the container header; nothing is decoded.
    ProjectController::Probe p;
    std::unique_ptr<media::AudioReader> sound;
    try {
        sound = media::AudioReader::open(path.toStdString());
        p.audio = sound->streams() > 0;
    } catch (const std::exception&) {
        p.audio = false;
    }
    media::DecoderOptions opts;
    opts.hardware = "none";
    try {
        const auto decoder = media::VideoDecoder::open(path.toStdString(), opts);
        p.seconds = static_cast<double>(decoder->info().durationNs) / 1e9;
    } catch (const std::exception&) {
        // Sound only (music, a voice-over): fine, if it says how long it is.
        if (!p.audio || sound->durationNs() <= 0) throw;
        p.video = false;
        p.seconds = static_cast<double>(sound->durationNs()) / 1e9;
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
    connect(&speechModels_, &SpeechModels::changed, this, &ProjectController::speechChanged);
    connect(&speechModels_, &SpeechModels::finished, this, [this](bool ok) {
        setError(ok ? QString() : tr("Speech model download failed: %1").arg(speechModels_.lastError()));
    });
}

// Commands that need the app (FFmpeg probing, files on disk): for agents, the CLI and the socket. None is
// undoable itself; project.add-files and project.append run undoable timeline commands as one step.
void ProjectController::addProjectCommands()
{
    const auto schema = [](const char* text) { return core::Json::parse(text); };
    const auto fail = [this](const QString& fallback) { throw std::runtime_error((error_.isEmpty() ? fallback : error_).toStdString()); };
    // Not undoable and not saved: what the editor shows in its inspector.
    bus_.add({"editor.select", "Select a clip in the editor, as a click on the timeline does, so the inspector shows its "
                               "settings; an empty or missing clip clears the selection",
              core::Json::parse(R"({"type":"object","properties":{"clip":{"type":"string"}},"additionalProperties":false})"), false},
             [this](const core::Json& a) {
                 const std::string id = a.value("clip", std::string());
                 bool found = id.empty();
                 for (const auto& t : project_.tracks)
                     for (const auto& c : t.clips) found = found || c.id == id;
                 if (!found) throw std::runtime_error("no clip " + id);
                 emit selectRequested(QString::fromStdString(id));
                 return core::CommandResult{};
             });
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
    bus_.add({"clip.key-callouts", "Show the keyboard shortcuts and game controller buttons pressed during the recording under a "
                                   "clip (its .input.jsonl) as "
                                   "key-cap callouts on an overlay track, each up to `duration` seconds or until the next one, "
                                   "as one undo step",
              schema(R"({"type":"object","properties":{"clip":{"type":"string"},
                         "duration":{"type":"number","minimum":0.3,"maximum":10,"default":1.5}},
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
                 if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("no input saved with " + QFileInfo(logPath).fileName().toStdString());
                 const core::Clip c = *clip;
                 std::vector<core::KeyPress> keys;
                 for (core::KeyPress& k : core::parseKeyPresses(f.readAll().toStdString())) // throws for a bad log
                     if (k.t >= c.in && k.t < c.sourceEnd()) keys.push_back(std::move(k));
                 const auto onTimeline = [&c](core::Micros t) { return c.start + static_cast<core::Micros>(std::llround(static_cast<double>(t - c.in) / c.speed)); };
                 if (keys.empty()) throw std::runtime_error("no keyboard shortcuts or controller buttons were pressed in this part of the recording");
                 const auto longest = static_cast<core::Micros>(std::llround(a.value("duration", 1.5) * 1e6));
                 core::Json ids = core::Json::array();
                 bus_.beginGroup("Key callouts");
                 for (std::size_t i = 0; i < keys.size(); ++i) {
                     const core::Micros start = onTimeline(keys[i].t);
                     core::Micros end = std::min(start + longest, c.end());
                     if (i + 1 < keys.size()) end = std::min(end, onTimeline(keys[i + 1].t)); // the next one takes over
                     if (end - start < 100'000) continue; // pressed too fast after another to read
                     const QVariant r = run(QStringLiteral("overlay.add"),
                                            {{QStringLiteral("plugin"), QStringLiteral("keys")},
                                             {QStringLiteral("start"), seconds(start)},
                                             {QStringLiteral("duration"), seconds(end - start)},
                                             {QStringLiteral("params"), QVariantMap{{QStringLiteral("keys"), QString::fromStdString(keys[i].label)}}}});
                     if (r.isValid()) ids.push_back(r.toMap().value(QStringLiteral("id")).toString().toStdString());
                 }
                 bus_.endGroup();
                 setError({});
                 core::CommandResult r;
                 r.value = {{"keys", keys.size()}, {"added", ids.size()}, {"callouts", ids}};
                 return r;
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
                     if (k.t >= c.in && k.t < c.sourceEnd()) clicks.push_back(k);
                 // Recording time to timeline time.
                 const auto onTimeline = [&c](core::Micros t) { return c.start + static_cast<core::Micros>(std::llround(static_cast<double>(t - c.in) / c.speed)); };
                 int added = 0, skipped = 0;
                 core::Json ids = core::Json::array();
                 bus_.beginGroup("Auto zoom");
                 for (const core::PlannedZoom& z : core::planZooms(clicks, o)) {
                     const core::Micros start = std::max(onTimeline(z.start), c.start);
                     const core::Micros end = std::min(onTimeline(z.end), c.end());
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
    bus_.add({"captions.cut-fillers",
              "Find filler words (um, uh, erm ...) in the captions' word timings and cut each out of the whole timeline, "
              "with the short pause after it, as one undo step. `words` replaces the list of fillers. With dryRun, only "
              "lists them. Needs captions with word timings (captions.transcribe)",
              schema(R"({"type":"object","properties":{"words":{"type":"array","items":{"type":"string","minLength":1},"minItems":1},
                         "dryRun":{"type":"boolean"}},"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 std::vector<std::string> fillers = core::defaultFillers();
                 if (a.contains("words")) fillers = a["words"].get<std::vector<std::string>>();
                 const auto found = core::fillerCuts(project_, fillers);
                 core::Json list = core::Json::array();
                 core::Micros total = 0;
                 int count = 0;
                 for (const core::FillerCut& f : found) {
                     list.push_back({{"from", seconds(f.from)}, {"to", seconds(f.to)}, {"words", f.words}});
                     total += f.to - f.from;
                     count += static_cast<int>(f.words.size());
                 }
                 core::CommandResult r;
                 r.value = {{"cuts", list}, {"count", count}, {"seconds", seconds(total)}};
                 if (a.value("dryRun", false) || found.empty()) return r;
                 // Last first, so the earlier ones stay where they were found.
                 bus_.beginGroup("Cut filler words");
                 int cut = 0;
                 for (auto it = found.rbegin(); it != found.rend(); ++it) {
                     const QVariant done = run(QStringLiteral("timeline.cut"), {{QStringLiteral("from"), seconds(it->from)},
                                                                               {QStringLiteral("to"), seconds(it->to)}});
                     if (done.isValid()) ++cut;
                 }
                 bus_.endGroup();
                 setError({});
                 r.value["cut"] = cut;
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
    bus_.add({"clip.cut-pauses",
              "Find the pauses in a clip's sound (quiet for minPause seconds or more) and cut each out of the whole "
              "timeline, keeping `margin` seconds at each side, as one undo step. With dryRun, only lists them. The "
              "quiet level is picked from the sound unless threshold (dBFS) is given",
              schema(R"({"type":"object","properties":{"clip":{"type":"string"},"minPause":{"type":"number","minimum":0.2,"maximum":10},
                         "margin":{"type":"number","minimum":0,"maximum":1},"threshold":{"type":"number","minimum":-90,"maximum":-1},
                         "dryRun":{"type":"boolean"}},"required":["clip"],"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 const std::string id = a["clip"].get<std::string>();
                 const core::Clip* clip = nullptr;
                 for (const auto& t : project_.tracks)
                     for (const auto& c : t.clips)
                         if (c.id == id) clip = &c;
                 if (clip == nullptr) throw std::runtime_error("no clip " + id);
                 const core::Media* m = project_.findMedia(clip->media);
                 if (m == nullptr || !m->audio) throw std::runtime_error(id + " has no sound");
                 const auto peaks = waveforms_.all(QString::fromStdString(m->path), seconds(m->duration));
                 if (peaks == nullptr) throw std::runtime_error("still reading the clip's sound: try again in a moment");
                 if (peaks->empty()) throw std::runtime_error(id + " has no sound that can be read");
                 core::PauseOptions o;
                 if (a.contains("minPause")) o.minPause = a["minPause"].get<double>();
                 if (a.contains("margin")) o.margin = a["margin"].get<double>();
                 if (a.contains("threshold")) o.thresholdDb = a["threshold"].get<double>();
                 const core::Clip c = *clip;
                 // Found in the file, timed on the timeline: a clip at 200% shows a 1 s pause in 0.5 s, so the
                 // lengths asked for are scaled to the file first.
                 o.minPause *= c.speed;
                 o.margin *= c.speed;
                 const auto onTimeline = [&c](core::Micros source) {
                     return c.start + static_cast<core::Micros>(std::llround(static_cast<double>(source - c.in) / c.speed));
                 };
                 const auto found = core::findPauses(*peaks, Waveforms::kPeaksPerSecond, c.in, c.sourceEnd(), o);
                 core::Json list = core::Json::array();
                 core::Micros total = 0;
                 for (const core::Pause& p : found) {
                     list.push_back({{"from", seconds(onTimeline(p.from))}, {"to", seconds(onTimeline(p.to))}});
                     total += onTimeline(p.to) - onTimeline(p.from);
                 }
                 core::CommandResult r;
                 r.value = {{"pauses", list}, {"count", found.size()}, {"seconds", seconds(total)}};
                 if (a.value("dryRun", false) || found.empty()) return r;
                 // Last first, so the earlier ones stay where they were found.
                 bus_.beginGroup("Cut pauses");
                 int cut = 0;
                 for (auto it = found.rbegin(); it != found.rend(); ++it) {
                     const QVariant done = run(QStringLiteral("timeline.cut"), {{QStringLiteral("from"), seconds(onTimeline(it->from))},
                                                                               {QStringLiteral("to"), seconds(onTimeline(it->to))}});
                     if (done.isValid()) ++cut;
                 }
                 bus_.endGroup();
                 setError({});
                 r.value["cut"] = cut;
                 return r;
             });
    bus_.add({"clip.normalize",
              "Set a clip's volume so its loudest moment reaches `peak` dBFS (default -1): quiet recordings come up, "
              "loud ones come down. One undo step",
              schema(R"({"type":"object","properties":{"clip":{"type":"string"},"peak":{"type":"number","minimum":-24,"maximum":0,"default":-1}},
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
                 if (m == nullptr || !m->audio) throw std::runtime_error(id + " has no sound");
                 const auto peaks = waveforms_.all(QString::fromStdString(m->path), seconds(m->duration));
                 if (peaks == nullptr) throw std::runtime_error("still reading the clip's sound: try again in a moment");
                 const float loudest = core::loudestPeak(*peaks, Waveforms::kPeaksPerSecond, clip->in, clip->sourceEnd());
                 const double volume = core::normalizeGain(loudest, a.value("peak", -1.0));
                 if (volume <= 0) throw std::runtime_error(id + " is silent: there is nothing to bring up");
                 core::CommandResult r;
                 r.value = {{"volume", volume}, {"loudestDb", core::peakDb(loudest)}};
                 bus_.beginGroup("Normalize volume");
                 const QVariant done = run(QStringLiteral("clip.set-audio"), {{QStringLiteral("clip"), QString::fromStdString(id)},
                                                                              {QStringLiteral("volume"), volume}});
                 bus_.endGroup();
                 if (!done.isValid()) throw std::runtime_error("could not set the volume");
                 setError({});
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
                 if (clip->speed != 1.0) throw std::runtime_error(id + " plays at another speed: set it back to 100% to transcribe it");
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
                                          // One undo step; where a caption is already there, it stays. Each word keeps
                                          // its time, for cutting single words out.
                                          core::Json list = core::Json::array();
                                          for (const core::Caption& c : r.captions) {
                                              core::Json words = core::Json::array();
                                              for (const core::CaptionWord& w : c.words) {
                                                  words.push_back({{"start", seconds(w.start)}, {"end", seconds(w.end)}, {"text", w.text}});
                                              }
                                              list.push_back({{"start", seconds(c.start)}, {"end", seconds(c.end)}, {"text", c.text}, {"words", words}});
                                          }
                                          const QVariant added = run(QStringLiteral("captions.import"),
                                                                     {{QStringLiteral("captions"), toVariant(list)}});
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
    bus_.add({"speech.models", "The speech models offered for transcription, and which are installed",
              schema(R"({"type":"object","properties":{"folder":{"type":"string"}},"additionalProperties":false})"), false},
             [this](const core::Json& a) {
                 core::CommandResult r;
                 r.value = {{"models", toJson(QVariantMap{{QStringLiteral("m"), speechModels_.list(QString::fromStdString(a.value("folder", std::string())))}})["m"]},
                            {"folder", SpeechModels::downloadFolder().toStdString()},
                            {"using", Transcription::findModel({}).toStdString()}};
                 return r;
             });
    bus_.add({"speech.download", "Download a speech model (see speech.models) in the background; see speech.download-status",
              schema(R"({"type":"object","properties":{"name":{"type":"string"},"folder":{"type":"string"}},
                         "required":["name"],"additionalProperties":false})"),
              false},
             [this](const core::Json& a) {
                 QString why;
                 if (!speechModels_.download(QString::fromStdString(a["name"].get<std::string>()),
                                             QString::fromStdString(a.value("folder", std::string())), &why)) {
                     throw std::runtime_error(why.toStdString());
                 }
                 core::CommandResult r;
                 r.value = {{"started", true}, {"path", speechModels_.lastPath().toStdString()}};
                 return r;
             });
    bus_.add({"speech.download-status", "How the last speech.download is going: {running, name, progress, path, error}",
              schema(R"({"type":"object","additionalProperties":false})"), false},
             [this](const core::Json&) {
                 core::CommandResult r;
                 r.value = {{"running", speechModels_.running()},
                            {"name", speechModels_.current().toStdString()},
                            {"progress", speechModels_.progress()},
                            {"path", speechModels_.lastPath().toStdString()},
                            {"error", speechModels_.lastError().toStdString()}};
                 return r;
             });
    bus_.add({"speech.download-cancel", "Stop the speech model download", schema(R"({"type":"object","additionalProperties":false})"), false},
             [this](const core::Json&) {
                 speechModels_.cancel();
                 core::CommandResult r;
                 r.value = {{"running", speechModels_.running()}};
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
    const auto transitions = core::clipTransitions(project_);
    for (std::size_t t = 0; t < project_.tracks.size(); ++t) {
        const auto& track = project_.tracks[t];
        if (track.kind != "video") continue;
        for (const auto& c : track.clips) {
            const core::Media* m = project_.findMedia(c.media);
            if (m == nullptr || !m->video) continue;
            QVariantMap clip{{QStringLiteral("id"), QString::fromStdString(c.id)},
                             {QStringLiteral("path"), QString::fromStdString(m->path)},
                             {QStringLiteral("track"), static_cast<int>(t)},
                             {QStringLiteral("hidden"), track.hidden},
                             {QStringLiteral("start"), seconds(c.start)},
                             {QStringLiteral("in"), seconds(c.in)},
                             {QStringLiteral("duration"), seconds(c.duration)},
                             {QStringLiteral("speed"), c.freeze ? 0.0 : c.speed}};
            if (const QVariantList keys = keyframeList(c); !keys.isEmpty()) clip.insert(QStringLiteral("keyframes"), keys);
            if (const core::Crop flip = core::cropOf(c.params); flip.flipH || flip.flipV)
                clip.insert(QStringLiteral("flip"), QString(flip.flipH ? "h" : "") + (flip.flipV ? "v" : ""));
            if (const core::Crop crop = core::cropOf(c.params); !crop.none()) {
                clip.insert(QStringLiteral("crop"), QVariantList{crop.left, crop.top, crop.right, crop.bottom});
            }
            if (const std::string shape = core::shapeOf(c.params); shape != "rect") clip.insert(QStringLiteral("shape"), QString::fromStdString(shape));
            if (const core::ChromaKey k = core::keyOf(c.params); !k.none()) {
                clip.insert(QStringLiteral("key"), QVariantList{k.rgb[0], k.rgb[1], k.rgb[2], k.tolerance, k.softness});
                clip.insert(QStringLiteral("keyColor"), QString::fromStdString(c.params["key"].value("color", std::string())).toLower());
            }
            if (const core::ColorAdjust adj = core::adjustOf(c.params); !adj.none())
                clip.insert(QStringLiteral("adjust"), QVariantList{adj.brightness, adj.contrast, adj.saturation});
            if (const core::Border b = core::borderOf(c.params); !b.none()) {
                clip.insert(QStringLiteral("border"), QVariantList{b.rgb[0], b.rgb[1], b.rgb[2], b.width});
                clip.insert(QStringLiteral("borderColor"), QString::fromStdString(c.params["border"].value("color", std::string("#ffffff"))));
            }
            if (const auto tr = transitions.find(c.id); tr != transitions.end()) {
                // As set (for the toolbar), and as drawn (a fade from nothing is drawn as a plain fade).
                clip.insert(QStringLiteral("transition"), QString::fromStdString(core::transitionOf(c).type));
                clip.insert(QStringLiteral("transitionDrawn"), QString::fromStdString(tr->second.in.type));
                clip.insert(QStringLiteral("transitionDuration"), seconds(tr->second.in.duration));
                clip.insert(QStringLiteral("extend"), seconds(tr->second.extend));
                clip.insert(QStringLiteral("transitionOut"), QString::fromStdString(tr->second.outType));
                clip.insert(QStringLiteral("exit"), QString::fromStdString(tr->second.exit.type));
                clip.insert(QStringLiteral("exitDuration"), seconds(tr->second.exit.duration));
            }
            // What the clip asks for at its end, shown on the toolbar even while a touching next clip's
            // transition takes its place.
            if (const core::Transition own = core::transitionOf(c, "transitionOut"); !own.type.empty()) {
                clip.insert(QStringLiteral("outSetting"), QString::fromStdString(own.type));
                clip.insert(QStringLiteral("outSettingDuration"), seconds(own.duration));
            }
            out.append(clip);
        }
    }
    return out;
}

QVariantList ProjectController::sounds() const
{
    QVariantList out;
    for (const auto& track : project_.tracks) {
        for (const auto& c : track.clips) {
            if (!c.plugin.empty() || c.freeze) continue; // a freeze frame is silent
            const core::Media* m = project_.findMedia(c.media);
            if (m == nullptr) continue;
            // Projects saved before the probe looked for sound say audio: false, so every file is offered;
            // the mixer leaves out files with no sound.
            out.append(QVariantMap{{QStringLiteral("path"), QString::fromStdString(m->path)},
                                   {QStringLiteral("start"), seconds(c.start)},
                                   {QStringLiteral("in"), seconds(c.in)},
                                   {QStringLiteral("duration"), seconds(c.duration)},
                                   {QStringLiteral("speed"), c.speed},
                                   {QStringLiteral("volume"), c.volume},
                                   {QStringLiteral("fadeIn"), seconds(c.fadeIn)},
                                   {QStringLiteral("duck"), c.duck},
                                   {QStringLiteral("fadeOut"), seconds(c.fadeOut)},
                                   {QStringLiteral("denoise"), c.denoise},
                                   {QStringLiteral("clarity"), c.clarity},
                                   {QStringLiteral("muted"), track.muted}});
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
                                   {QStringLiteral("ease"), c.params.value("ease", 0.4)},
                                   {QStringLiteral("hidden"), track.hidden}});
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
                                   {QStringLiteral("speed"), c.freeze ? 0.0 : c.speed},
                                   {QStringLiteral("show"), s.show},
                                   {QStringLiteral("scale"), s.scale},
                                   {QStringLiteral("highlight"), s.highlight},
                                   {QStringLiteral("clickSound"), s.clickSound},
                                   {QStringLiteral("spotlight"), s.spotlight},
                                   {QStringLiteral("muted"), track.muted},
                                   {QStringLiteral("smooth"), s.smooth},
                                   {QStringLiteral("clickRings"), s.rings},
                                   {QStringLiteral("hidden"), track.hidden},
                                   {QStringLiteral("keyframes"), keyframeList(c)}});
        }
    }
    return out;
}

QVariantMap ProjectController::look() const
{
    return QJsonDocument::fromJson(QByteArray::fromStdString(project_.look.dump())).object().toVariantMap();
}

QVariantMap ProjectController::canvas() const
{
    const core::Canvas& c = project_.canvas;
    const core::Canvas::Rect f = c.frame();
    return {{QStringLiteral("width"), c.width},
            {QStringLiteral("height"), c.height},
            {QStringLiteral("focusX"), c.focusX},
            {QStringLiteral("focusY"), c.focusY},
            {QStringLiteral("frame"), QVariantMap{{QStringLiteral("x"), f.x}, {QStringLiteral("y"), f.y},
                                                  {QStringLiteral("width"), f.w}, {QStringLiteral("height"), f.h}}}};
}

QString ProjectController::chaptersText() const
{
    const auto stamp = [](core::Micros us) {
        const qint64 total = us / 1'000'000;
        const qint64 h = total / 3600;
        const qint64 m = total / 60 % 60;
        const qint64 s = total % 60;
        return h > 0 ? QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'))
                     : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
    };
    QStringList lines;
    if (project_.markers.empty()) return {};
    if (project_.markers.front().at >= 1'000'000) lines << QStringLiteral("0:00 ") + tr("Intro");
    int n = 0;
    for (const auto& k : project_.markers) {
        ++n;
        const QString name = k.label.empty() ? tr("Chapter %1").arg(n) : QString::fromStdString(k.label);
        lines << stamp(lines.isEmpty() ? 0 : k.at) + QLatin1Char(' ') + name;
    }
    return lines.join(QLatin1Char('\n'));
}

void ProjectController::copyChapters() const
{
    if (QClipboard* clipboard = QGuiApplication::clipboard()) clipboard->setText(chaptersText());
}

QVariantList ProjectController::markers() const
{
    QVariantList out;
    for (const auto& k : project_.markers) {
        out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(k.id)},
                               {QStringLiteral("at"), seconds(k.at)},
                               {QStringLiteral("label"), QString::fromStdString(k.label)}});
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
            QVariantList words;
            for (const core::CaptionWord& w : core::captionWords(c)) {
                words.append(QVariantMap{{QStringLiteral("start"), seconds(w.start)},
                                         {QStringLiteral("end"), seconds(w.end)},
                                         {QStringLiteral("text"), QString::fromStdString(w.text)}});
            }
            out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(c.id)},
                                   {QStringLiteral("start"), seconds(c.start)},
                                   {QStringLiteral("duration"), seconds(c.duration)},
                                   {QStringLiteral("text"), QString::fromStdString(c.params.value("text", std::string()))},
                                   {QStringLiteral("words"), words},
                                   {QStringLiteral("hidden"), track.hidden}});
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
                                   {QStringLiteral("duration"), seconds(c.duration)},
                                   {QStringLiteral("hidden"), track.hidden}});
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
                                                                  : c.plugin == "step" ? tr("Step %1").arg(QString::fromStdString(c.params.value("number", std::string())))
                                                                  : c.plugin == "highlight" ? tr("Highlight")
                                                                  : c.plugin == "arrow" ? tr("Arrow")
                                                                  : c.plugin == "blur" ? tr("Blur")
                                                                  : c.plugin == "keys" ? QString::fromStdString(c.params.value("keys", std::string()))
                                                                  : !c.plugin.empty()
                                                                  ? QStringLiteral("\u201c%1\u201d").arg(QString::fromStdString(c.params.value("text", std::string())))
                                                                  : m != nullptr ? QFileInfo(QString::fromStdString(m->path)).fileName() : QString()},
                                     {QStringLiteral("plugin"), QString::fromStdString(c.plugin)},
                                     {QStringLiteral("text"), QString::fromStdString(c.params.value("text", std::string()))},
                                     {QStringLiteral("media"), QString::fromStdString(c.media)},
                                     {QStringLiteral("audio"), m != nullptr && m->audio && !c.freeze},
                                     {QStringLiteral("video"), m != nullptr && m->video},
                                     {QStringLiteral("path"), m != nullptr ? QString::fromStdString(m->path) : QString()},
                                     {QStringLiteral("clicks"), m != nullptr && QFileInfo::exists(inputLogFor(QString::fromStdString(m->path)))},
                                     {QStringLiteral("in"), seconds(c.in)},
                                     {QStringLiteral("speed"), c.speed},
                                     {QStringLiteral("freeze"), c.freeze},
                                     {QStringLiteral("volume"), c.volume},
                                     {QStringLiteral("fadeIn"), seconds(c.fadeIn)},
                                     {QStringLiteral("duck"), c.duck},
                                     {QStringLiteral("fadeOut"), seconds(c.fadeOut)},
                                     {QStringLiteral("denoise"), c.denoise},
                                     {QStringLiteral("clarity"), c.clarity},
                                     {QStringLiteral("start"), seconds(c.start)},
                                     {QStringLiteral("duration"), seconds(c.duration)},
                                     {QStringLiteral("keyframes"), keyframeList(c)}});
        }
        out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(track.id)},
                               {QStringLiteral("name"), QString::fromStdString(track.name)},
                               {QStringLiteral("kind"), QString::fromStdString(track.kind)},
                               {QStringLiteral("hidden"), track.hidden},
                               {QStringLiteral("muted"), track.muted},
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

QVariantList ProjectController::mediaFiles() const
{
    QVariantList out;
    for (const auto& m : project_.media) {
        int uses = 0;
        for (const auto& t : project_.tracks)
            for (const auto& c : t.clips)
                if (c.media == m.id) ++uses;
        const QString path = QString::fromStdString(m.path);
        out.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(m.id)},
                               {QStringLiteral("path"), path},
                               {QStringLiteral("name"), QFileInfo(path).fileName()},
                               {QStringLiteral("duration"), seconds(m.duration)},
                               {QStringLiteral("video"), m.video},
                               {QStringLiteral("audio"), m.audio},
                               {QStringLiteral("uses"), uses},
                               {QStringLiteral("missing"), !QFileInfo::exists(path)}});
    }
    return out;
}

QString ProjectController::placeMedia(const QString& mediaId, double at)
{
    const core::Media* m = project_.findMedia(mediaId.toStdString());
    if (m == nullptr) {
        setError(tr("No media %1").arg(mediaId));
        return {};
    }
    const QString path = QString::fromStdString(m->path);
    const std::string kind = m->video ? "video" : "audio";
    bus_.beginGroup("Add " + QFileInfo(path).fileName().toStdString());
    QString track;
    for (const auto& t : project_.tracks) {
        if (t.kind == kind) {
            track = QString::fromStdString(t.id);
            break;
        }
    }
    if (track.isEmpty()) {
        track = run(QStringLiteral("track.add"), {{QStringLiteral("kind"), QString::fromStdString(kind)},
                                                  {QStringLiteral("name"), QFileInfo(path).completeBaseName()}})
                    .toMap()
                    .value(QStringLiteral("id"))
                    .toString();
    }
    QString clipId;
    if (!track.isEmpty()) {
        clipId = run(QStringLiteral("clip.add"), clipParams(path, {{QStringLiteral("track"), track},
                                                              {QStringLiteral("media"), mediaId},
                                                              {QStringLiteral("start"), std::max(0.0, at)}}))
                     .toMap()
                     .value(QStringLiteral("id"))
                     .toString();
    }
    bus_.endGroup();
    return clipId;
}

int ProjectController::removeUnusedMedia()
{
    QStringList unused;
    for (const QVariant& v : mediaFiles()) {
        const QVariantMap f = v.toMap();
        if (f.value(QStringLiteral("uses")).toInt() == 0) unused << f.value(QStringLiteral("id")).toString();
    }
    if (unused.isEmpty()) return 0;
    bus_.beginGroup(unused.size() == 1 ? std::string("Remove unused media") : "Remove " + std::to_string(unused.size()) + " unused media files");
    int removed = 0;
    for (const QString& id : unused)
        if (run(QStringLiteral("media.remove"), {{QStringLiteral("media"), id}}).isValid()) ++removed;
    bus_.endGroup();
    return removed;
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
        // Sound-only files go on an audio track.
        const QVariant track = media.isValid() ? run(QStringLiteral("track.add"), {{QStringLiteral("name"), QFileInfo(path).completeBaseName()},
                                                                                   {QStringLiteral("kind"), probe.video ? QStringLiteral("video") : QStringLiteral("audio")}})
                                               : QVariant();
        const QVariant clip = track.isValid() ? run(QStringLiteral("clip.add"), clipParams(path, {{QStringLiteral("track"), track.toMap().value(QStringLiteral("id"))},
                                                                                             {QStringLiteral("media"), media.toMap().value(QStringLiteral("id"))},
                                                                                             {QStringLiteral("start"), 0}}))
                                              : QVariant();
        if (!clip.isValid()) failures << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), error_);
        else {
            addRecordingMarkers(path, 0, probe.seconds);
            if (probe.video) addWebcams(path, track.toMap().value(QStringLiteral("id")).toString(), 0, probe.seconds);
        }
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
            clipId = run(QStringLiteral("clip.add"), clipParams(path, {{QStringLiteral("track"), track},
                                                                  {QStringLiteral("media"), media.toMap().value(QStringLiteral("id"))},
                                                                  {QStringLiteral("start"), end}}))
                         .toMap()
                         .value(QStringLiteral("id"))
                         .toString();
            if (!clipId.isEmpty()) addRecordingMarkers(path, end, probe.seconds);
            if (!clipId.isEmpty() && probe.video) addWebcams(path, track, end, probe.seconds);
        }
    }
    bus_.endGroup();
    return clipId;
}

QString ProjectController::markersPathFor(const QString& mediaPath)
{
    return mediaPath + QStringLiteral(".markers.json");
}

void ProjectController::addRecordingMarkers(const QString& path, double start, double seconds)
{
    QFile f(markersPathFor(path));
    if (!f.open(QIODevice::ReadOnly)) return;
    const core::Json doc = core::Json::parse(f.readAll().toStdString(), nullptr, false);
    if (!doc.is_object() || !doc.contains("markers") || !doc["markers"].is_array()) return;
    for (const core::Json& m : doc["markers"]) {
        if (!m.is_object() || !m.contains("at") || !m["at"].is_number()) continue;
        const double at = m["at"].get<double>();
        if (at < 0 || at > seconds) continue;
        run(QStringLiteral("marker.add"), {{QStringLiteral("at"), start + at},
                                           {QStringLiteral("label"), QString::fromStdString(m.value("label", std::string()))}});
    }
}

void ProjectController::addWebcams(const QString& path, const QString& screenTrack, double start, double seconds)
{
    std::vector<media::ExtraVideo> extras;
    try {
        extras = media::extraVideoTracks(path.toStdString());
    } catch (const std::exception&) {
        return; // not a file FFmpeg reads: no webcam in it either
    }
    const QFileInfo file(path);
    int n = 0;
    for (const media::ExtraVideo& v : extras) {
        ++n;
        const QString out = file.absolutePath() + QLatin1Char('/') + file.completeBaseName() +
                            (n == 1 ? QStringLiteral(" webcam") : QStringLiteral(" webcam %1").arg(n)) + QStringLiteral(".mkv");
        if (!QFileInfo::exists(out)) {
            try {
                media::extractTrack(path.toStdString(), v.stream, out.toStdString());
            } catch (const std::exception& e) {
                QFile::remove(out);
                setError(tr("The webcam in %1 could not be read: %2").arg(file.fileName(), QString::fromUtf8(e.what())));
                continue;
            }
        }
        Probe probe;
        try {
            probe = prober_(out);
        } catch (const std::exception&) {
            continue;
        }
        // In step with the screen: the webcam's first frame may come a little after the screen's, or before.
        const double inPoint = std::max(0.0, -v.offset);
        const double clipStart = start + std::max(0.0, v.offset);
        const double length = std::min(probe.seconds - inPoint, seconds - std::max(0.0, v.offset));
        if (length < 0.1) continue;
        int above = 0;
        for (std::size_t i = 0; i < project_.tracks.size(); ++i)
            if (QString::fromStdString(project_.tracks[i].id) == screenTrack) above = static_cast<int>(i) + 1;
        const QVariant media = run(QStringLiteral("media.add"), {{QStringLiteral("path"), out},
                                                                 {QStringLiteral("duration"), probe.seconds},
                                                                 {QStringLiteral("video"), true},
                                                                 {QStringLiteral("audio"), false}});
        const QVariant track = media.isValid() ? run(QStringLiteral("track.add"), {{QStringLiteral("kind"), QStringLiteral("video")},
                                                                                   {QStringLiteral("name"), v.title.empty() ? tr("Webcam") : QString::fromStdString(v.title)},
                                                                                   {QStringLiteral("at"), above}})
                                               : QVariant();
        const QString clip = track.isValid() ? run(QStringLiteral("clip.add"), {{QStringLiteral("track"), track.toMap().value(QStringLiteral("id"))},
                                                                               {QStringLiteral("media"), media.toMap().value(QStringLiteral("id"))},
                                                                               {QStringLiteral("start"), clipStart},
                                                                               {QStringLiteral("in"), inPoint},
                                                                               {QStringLiteral("duration"), length}})
                                                   .toMap()
                                                   .value(QStringLiteral("id"))
                                                   .toString()
                                             : QString();
        if (clip.isEmpty()) continue;
        // Picture in picture: 28% of the width, 40 px in from the bottom right corner, rounded and upright. A
        // track above the first starts in a corner of its own (render::placeTrack); one keyframe moves it from there.
        std::size_t index = 0;
        const QString trackId = track.toMap().value(QStringLiteral("id")).toString();
        for (std::size_t i = 0; i < project_.tracks.size(); ++i)
            if (QString::fromStdString(project_.tracks[i].id) == trackId) index = i;
        const render::Layer placed = render::placeTrack(index, QSizeF(core::kCanvasWidth, core::kCanvasHeight));
        const double scale = 0.28 * core::kCanvasWidth / placed.rect.width();
        const double margin = 40;
        const QPointF centre(core::kCanvasWidth - margin - placed.rect.width() * scale / 2,
                             core::kCanvasHeight - margin - placed.rect.height() * scale / 2);
        run(QStringLiteral("clip.set-shape"), {{QStringLiteral("clip"), clip}, {QStringLiteral("shape"), QStringLiteral("rounded")}});
        run(QStringLiteral("clip.set-keyframe"), {{QStringLiteral("clip"), clip},
                                                  {QStringLiteral("at"), clipStart},
                                                  {QStringLiteral("x"), std::round(centre.x() - placed.rect.center().x())},
                                                  {QStringLiteral("y"), std::round(centre.y() - placed.rect.center().y())},
                                                  {QStringLiteral("scale"), scale},
                                                  {QStringLiteral("rotation"), -placed.rotationDeg}});
    }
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
    rememberRecent(path);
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
    rememberRecent(path);
    restartJournal();
    setError({});
    emit changed();
    return true;
}

namespace {
constexpr int kRecentProjects = 8;
}

QStringList ProjectController::recentProjects() const
{
    QStringList out;
    for (const QString& p : QSettings().value(QStringLiteral("recent/projects")).toStringList())
        if (QFileInfo::exists(p)) out << p;
    return out;
}

void ProjectController::rememberRecent(const QString& path)
{
    const QString p = QDir::fromNativeSeparators(QFileInfo(path).absoluteFilePath());
    QSettings settings;
    QStringList list = settings.value(QStringLiteral("recent/projects")).toStringList();
    list.removeIf([&p](const QString& q) { return q.compare(p, Qt::CaseInsensitive) == 0; });
    list.prepend(p);
    while (list.size() > kRecentProjects) list.removeLast();
    settings.setValue(QStringLiteral("recent/projects"), list);
}

} // namespace camawesome::app
