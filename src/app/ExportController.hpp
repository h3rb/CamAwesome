// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/Timeline.hpp"
#include "camawesome/core/Transitions.hpp"
#include "camawesome/render/Exporter.hpp"

#include "ProjectController.hpp"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <thread>
#include <vector>

namespace camawesome::app {

// Renders the project to a video file on a worker thread (render::exportTimeline), and registers the
// export.start, export.status and export.cancel commands on the project's bus.
class ExportController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(camawesome::app::ProjectController* project READ project WRITE setProject NOTIFY projectChanged)
    Q_PROPERTY(bool exporting READ exporting NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY stateChanged) // 0 to 1
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString lastFile READ lastFile NOTIFY stateChanged)
    // The part of the timeline start() exports, in seconds: from fromSeconds to toSeconds (below 0: the end).
    Q_PROPERTY(double fromSeconds MEMBER fromSeconds_ NOTIFY rangeChanged)
    Q_PROPERTY(double toSeconds MEMBER toSeconds_ NOTIFY rangeChanged)
    // start() saves one file per chapter: the part is cut at every timeline marker inside it (see chapterParts).
    Q_PROPERTY(bool splitChapters MEMBER splitChapters_ NOTIFY rangeChanged)
    // The loudness start() brings the sound to, in LUFS (render::ExportOptions::loudness); 0: as mixed.
    Q_PROPERTY(double loudness MEMBER loudness_ NOTIFY rangeChanged)
    // The file size start() aims under when its quality is "size", in megabytes (1,000,000 bytes).
    Q_PROPERTY(double targetMB MEMBER targetMB_ NOTIFY rangeChanged)

public:
    explicit ExportController(QObject* parent = nullptr);
    ~ExportController() override;

    ProjectController* project() const { return project_; }
    void setProject(ProjectController* project);
    bool exporting() const { return running_; }
    double progress() const { return totalFrames_ > 0 ? static_cast<double>(frames_) / static_cast<double>(totalFrames_) : 0; }
    QString status() const { return status_; }
    QString lastFile() const { return lastFile_; }

    // Starts an export of the whole timeline at 1080p60 (or the given size and rate). `captions`: "burn"
    // (drawn into the picture), "file" (a .srt next to the video), "both" or "none". Returns false and sets
    // status when one is already running or the project is empty. `framing`, for a size that is not 16:9:
    // "fit" (the whole picture, with bars) or "fill" (cut to fill the frame). `motionBlur` blurs what moves.
    // codec: h264 or hevc. quality: small, standard or high (bitrateFor), or size: fit under targetMB.
    Q_INVOKABLE bool start(const QString& path, int width = 1920, int height = 1080, int fps = 60,
                           const QString& captions = QStringLiteral("burn"), const QString& framing = QStringLiteral("fit"),
                           bool motionBlur = false, const QString& codec = QStringLiteral("h264"),
                           const QString& quality = QStringLiteral("standard"));
    Q_INVOKABLE bool startUrl(const QUrl& url, int width = 1920, int height = 1080, int fps = 60,
                              const QString& captions = QStringLiteral("burn"), const QString& framing = QStringLiteral("fit"),
                              bool motionBlur = false, const QString& codec = QStringLiteral("h264"),
                              const QString& quality = QStringLiteral("standard"))
    {
        return start(url.toLocalFile(), width, height, fps, captions, framing, motionBlur, codec, quality);
    }
    // The video bitrate for a quality: small (0.04 bits per pixel per frame), standard (0.08, as the encoder
    // picks by itself) or high (0.16). HEVC gets two thirds of that, for about the same look.
    static std::int64_t bitrateFor(const std::string& quality, const std::string& codec, int width, int height, int fps);
    // The video bitrate that keeps a video of `seconds` under `megabytes`: 5% is kept back for the container
    // and the encoder's overshoot, and the sound (AAC at 256 kbit/s) takes its share first. Never more than
    // the high quality's bitrate (`cap`), never less than 100 kbit/s.
    static std::int64_t bitrateForSize(double megabytes, double seconds, bool audio, std::int64_t cap);
    // Saves the frame at `seconds` as a picture (.png or .jpg), at the given size, as an export would draw it.
    Q_INVOKABLE bool saveFrame(const QString& path, double seconds, int width = 1920, int height = 1080);
    Q_INVOKABLE bool saveFrameUrl(const QUrl& url, double seconds, int width = 1920, int height = 1080)
    {
        return saveFrame(url.toLocalFile(), seconds, width, height);
    }
    // Saves the frame at every timeline marker as a PNG in `folder` ("01 <label>.png", ...), as an export
    // draws it: pictures for a how-to, a store page or release notes. In the background like an export;
    // finished() gives the folder. False (and status says why) when there are no markers or one is running.
    Q_INVOKABLE bool saveMarkerFrames(const QString& folder, int width = 1920, int height = 1080);
    Q_INVOKABLE bool saveMarkerFramesUrl(const QUrl& folder, int width = 1920, int height = 1080)
    {
        return saveMarkerFrames(folder.toLocalFile(), width, height);
    }
    // The file name for the frame at marker `index` (0-based) labelled `label`: "01 Label.png", with the
    // characters Windows refuses in names replaced by spaces; "01 Marker 1.png" for an empty label.
    static QString markerFrameName(int index, int count, const QString& label);
    // Is this path a picture (.png, .jpg) or a GIF rather than a video?
    static bool isStill(const QString& path);
    static bool isGif(const QString& path);
    // Where an export's captions file goes: the video's path with .srt.
    static QString srtPathFor(const QString& videoPath);
    Q_INVOKABLE void cancel() { cancel_ = true; }
    // After start(): the same edit again in other shapes, one after another once the first is done, each
    // beside it with its own suffix ("Clip (9x16).mp4"). shapes: [{width, height, framing ("fit" or
    // "fill"), suffix}]. The bitrate scales with the picture's area, so the quality (or a size target) holds.
    // Cancel stops the rest too. Returns how many were queued (0 when the export is not a video).
    Q_INVOKABLE int queueShapes(const QVariantList& shapes);
    // options cut at every marker strictly inside its range (end: the timeline's end), one export per chapter,
    // each named "<file> - NN <chapter>.<ext>": the part before the first marker is "Intro", the rest take the
    // marker's label ("Chapter N" when it has none). A single part (no markers inside) comes back unchanged.
    static std::vector<render::ExportOptions> chapterParts(const render::ExportOptions& options, std::int64_t endNs,
                                                           const std::vector<core::Marker>& markers);
    // Makes the file name part of a chapter safe on Windows: drops the characters it refuses and trailing dots.
    static QString safeFileName(const QString& name);

    // The timeline as the exporter sees it: video clips on video tracks, sound from every clip whose file has it.
    static std::vector<render::ExportClip> clipsOf(const core::Project& project);
    // The built-in plugins next to the executable (callout/ ...).
    static QString pluginsDir();
    // The user's own plugins (plugins.install copies them here): plugins/ in the app's data folder, or in the
    // portable data folder.
    static QString userPluginsDir();

signals:
    void projectChanged();
    void stateChanged();
    void rangeChanged();
    // After every export: error is empty on success (a cancelled export also succeeds, shorter).
    void finished(const QString& path, const QString& error);

private:
    // begin() the first of options' chapters (when chapters is set) and queue the rest; every file of the
    // queue, chapters and shapes, gets targetMB as its own size target.
    bool startParts(const render::ExportOptions& options, bool chapters, bool captionsFile, QString* why, double targetMB = 0);
    // targetMB > 0: pick the video bitrate to fit that size (bitrateForSize), now that the length is known.
    bool begin(const render::ExportOptions& options, bool captionsFile, QString* why, double targetMB = 0);
    void done(const render::ExportResult& result, const QString& error);
    void join();

    QPointer<ProjectController> project_;
    std::thread worker_;
    std::atomic<bool> cancel_{false};
    bool running_ = false;
    std::int64_t frames_ = 0;
    std::int64_t totalFrames_ = 0;
    QString status_;
    QString lastFile_;
    std::string srt_; // the captions file to write when the export finishes; empty: none
    double fromSeconds_ = 0;
    double loudness_ = 0;
    double targetMB_ = 10;
    std::int64_t bitrate_ = 0; // the last export's video bitrate
    double toSeconds_ = -1;
    render::ExportOptions lastOptions_; // the running (or last) export, for queueShapes
    bool lastCaptionsFile_ = false;
    std::vector<render::ExportOptions> queued_; // queueShapes, chapters: still to export, in order
    bool splitChapters_ = false;
    double queueTargetMB_ = 0; // the size target of every queued file (0: none)
};

} // namespace camawesome::app
