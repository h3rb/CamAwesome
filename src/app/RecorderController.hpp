// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <thread>
#include <vector>

namespace camawesome::recorder {
class Session;
}

namespace camawesome::app {

class ProjectController;

// The recorder page's model: what can be recorded (displays, windows, microphones, cameras), one
// recording at a time through recorder::Session, and recordings a crash left unfinished.
class RecorderController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList displays READ displays NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList windows READ windows NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList microphones READ microphones NOTIFY devicesChanged)
    Q_PROPERTY(QVariantList cameras READ cameras NOTIFY devicesChanged)
    Q_PROPERTY(QString outputFolder READ outputFolder WRITE setOutputFolder NOTIFY outputFolderChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    // True between stop() and the file being closed (encoders drain off the GUI thread).
    Q_PROPERTY(bool saving READ saving NOTIFY recordingChanged)
    // Recording in instant replay mode: the last seconds are kept in memory, and saveReplay() writes them.
    Q_PROPERTY(bool replay READ replay NOTIFY recordingChanged)
    // True while saveReplay() writes its file.
    Q_PROPERTY(bool savingReplay READ savingReplay NOTIFY replaySavingChanged)
    Q_PROPERTY(double seconds READ seconds NOTIFY statusChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY statusChanged)
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
    Q_PROPERTY(QString lastFile READ lastFile NOTIFY lastFileChanged)
    Q_PROPERTY(QStringList unfinished READ unfinished NOTIFY unfinishedChanged)
    // Markers dropped during the current (or last) recording.
    Q_PROPERTY(int markers READ markers NOTIFY markersChanged)
    // Set once: registers record.start, record.stop and record.status on the project's command bus, so
    // the CLI, the agent socket and the MCP server can drive the recorder like the Record button does.
    Q_PROPERTY(camawesome::app::ProjectController* project READ project WRITE setProject NOTIFY projectChanged)

public:
    explicit RecorderController(QObject* parent = nullptr);
    ~RecorderController() override;

    QVariantList displays() const { return displays_; }
    QVariantList windows() const { return windows_; }
    QVariantList microphones() const { return microphones_; }
    QVariantList cameras() const { return cameras_; }
    QString outputFolder() const { return outputFolder_; }
    void setOutputFolder(const QString& folder);
    bool recording() const { return recording_; }
    bool saving() const { return saving_; }
    bool replay() const { return replay_; }
    bool savingReplay() const { return savingReplay_; }
    double seconds() const { return seconds_; }
    QVariantList tracks() const { return tracks_; }
    QString message() const { return message_; }
    QString lastFile() const { return lastFile_; }
    QStringList unfinished() const { return unfinished_; }
    int markers() const { return static_cast<int>(markers_.size()); }
    ProjectController* project() const { return project_; }
    void setProject(ProjectController* project);

    Q_INVOKABLE void refresh();
    // config: target ("display", "window" or "none"), display (index), region ([x, y, width, height] in the
    // display's physical pixels; optional), window (handle as a string), fps,
    // microphones (list of ids), systemAudio (bool), camera (id or ""), format ("mkv" or "mp4"),
    // replay (seconds; > 0: instant replay, nothing is written until saveReplay()).
    Q_INVOKABLE bool start(const QVariantMap& config);
    // Returns at once; recordingChanged fires again when the file is closed.
    Q_INVOKABLE void stop();
    // Instant replay: writes the last seconds to "Replay <date time>" in the output folder, off the GUI
    // thread; recording goes on. recordingFinished fires with the file. False when not in replay mode or a
    // save is still running.
    Q_INVOKABLE bool saveReplay();
    Q_INVOKABLE void recoverUnfinished();
    // Marks this moment of the recording, to find it again in the editor: saved next to the recording at
    // once (ProjectController::markersPathFor), and put on the timeline with the recording. Returns the
    // seconds from the start, or -1 when not recording (instant replay keeps no markers).
    Q_INVOKABLE double addMarker();

signals:
    void devicesChanged();
    void outputFolderChanged();
    void recordingChanged();
    void statusChanged();
    void messageChanged();
    void lastFileChanged();
    void unfinishedChanged();
    void markersChanged();
    void replaySavingChanged();
    void projectChanged();
    // A recording was closed without an error; `path` is the finished file.
    void recordingFinished(const QString& path);

private:
    void poll();
    void setMessage(const QString& m);
    void scanUnfinished();
    void finishStop();
    void finishReplay(const QString& path, double seconds, const QString& error);

    QVariantList displays_, windows_, microphones_, cameras_, tracks_;
    QString outputFolder_;
    bool recording_ = false;
    bool saving_ = false;
    std::thread stopper_;
    bool replay_ = false;
    bool savingReplay_ = false;
    QString replayFormat_;
    std::thread replaySaver_;
    double seconds_ = 0;
    QString message_;
    QString lastFile_;
    QStringList unfinished_;
    std::vector<double> markers_;
    ProjectController* project_ = nullptr;
    std::unique_ptr<recorder::Session> session_;
    QTimer timer_;
};

} // namespace camawesome::app
