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
    // The loudness start() brings the sound to, in LUFS (render::ExportOptions::loudness); 0: as mixed.
    Q_PROPERTY(double loudness MEMBER loudness_ NOTIFY rangeChanged)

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
    // codec: h264 or hevc. quality: small, standard or high (bitrateFor).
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
    bool begin(const render::ExportOptions& options, bool captionsFile, QString* why);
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
    double toSeconds_ = -1;
};

} // namespace camawesome::app
