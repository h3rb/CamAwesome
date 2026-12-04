// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/CommandBus.hpp"
#include "camawesome/core/Journal.hpp"
#include "camawesome/core/Timeline.hpp"

#include "Transcription.hpp"
#include "Waveforms.hpp"

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

class QLockFile;

namespace camawesome::app {

// The open project, for QML: owns the timeline model and the command bus that changes it. Every edit the
// UI makes goes through run() (or a helper built on it), so it is undoable and an agent could make it too.
class ProjectController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    // For PreviewItem.clips: [{id, path, track, start, in, duration}], seconds.
    Q_PROPERTY(QVariantList clips READ clips NOTIFY changed)
    // For the timeline strip: [{id, name, kind, clips: [{id, name, start, duration}]}].
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY changed)
    // For PreviewItem.overlays: plugin clips (callouts) on overlay tracks, [{id, plugin, params, start, in, duration}].
    Q_PROPERTY(QVariantList overlays READ overlays NOTIFY changed)
    // For PreviewItem.zooms: the zoom track, [{id, start, duration, scale, x, y, ease}].
    Q_PROPERTY(QVariantList zooms READ zooms NOTIFY changed)
    // For PreviewItem.cursors: video clips whose recording saved its cursor,
    // [{id, log, track, start, in, duration, show, scale, smooth, clickRings}].
    Q_PROPERTY(QVariantList cursors READ cursors NOTIFY changed)
    // For PreviewItem.captions: the caption track, [{id, start, duration, text}].
    Q_PROPERTY(QVariantList captions READ captions NOTIFY changed)
    // Media whose file is not where the project says: [{id, path, name}]. Relink them with relink().
    Q_PROPERTY(QVariantList missingMedia READ missingMedia NOTIFY changed)
    // Goes up each time a media file's waveform is ready: bind to it to ask peaks() again.
    Q_PROPERTY(int waveformVersion READ waveformVersion NOTIFY waveformsChanged)
    Q_PROPERTY(double duration READ duration NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(QString undoText READ undoText NOTIFY changed)
    Q_PROPERTY(QString redoText READ redoText NOTIFY changed)
    Q_PROPERTY(bool modified READ modified NOTIFY changed)
    Q_PROPERTY(QString filePath READ filePath NOTIFY changed)
    // The last refusal or failure, for a status line; cleared by the next success.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // Journals that another run left behind (it crashed or was killed) with changes in them:
    // [{path, file, entries, modified}], newest first. See recover() and discardRecovery().
    Q_PROPERTY(QVariantList recoverable READ recoverable NOTIFY recoverableChanged)
    // Speech to text into captions (captions.transcribe): built in, running, and how far (0 to 100).
    Q_PROPERTY(bool transcribeAvailable READ transcribeAvailable CONSTANT)
    Q_PROPERTY(bool transcribing READ transcribing NOTIFY transcribeChanged)
    Q_PROPERTY(int transcribeProgress READ transcribeProgress NOTIFY transcribeChanged)

public:
    // How a file's duration and streams are found; the app probes with FFmpeg, tests pass their own.
    struct Probe {
        double seconds = 0;
        bool video = true;
        bool audio = false;
    };
    using Prober = std::function<Probe(const QString& path)>;

    explicit ProjectController(QObject* parent = nullptr);
    ~ProjectController() override;
    void setProber(Prober prober) { prober_ = std::move(prober); }

    QVariantList clips() const;
    QVariantList tracks() const;
    QVariantList overlays() const;
    QVariantList zooms() const;
    QVariantList cursors() const;
    QVariantList captions() const;
    double duration() const;
    bool canUndo() const { return bus_.canUndo(); }
    bool canRedo() const { return bus_.canRedo(); }
    QString undoText() const;
    QString redoText() const;
    bool modified() const { return modified_; }
    QString filePath() const { return filePath_; }
    QString error() const { return error_; }
    QVariantList recoverable() const { return recoverable_; }
    bool transcribeAvailable() const { return transcribe::available(); }
    bool transcribing() const { return transcription_.running(); }
    int transcribeProgress() const { return transcription_.progress(); }

    // Runs a command by name; returns its result, or an invalid QVariant (and sets error) when refused.
    Q_INVOKABLE QVariant run(const QString& name, const QVariantMap& params = {});
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    // Adds each file as media on a new track of its own, from 0 s: one undo step. Returns false and
    // sets error if any file could not be read (the ones that could are still added).
    Q_INVOKABLE bool addFiles(const QStringList& paths);
    Q_INVOKABLE bool addUrls(const QList<QUrl>& urls);
    // Puts a file at the end of the first video track (a new "Screen" track if there is none): where
    // a finished recording goes. One undo step. Returns the new clip's id, or "" (and sets error).
    Q_INVOKABLE QString appendFile(const QString& path);
    Q_INVOKABLE bool hasMedia(const QString& path) const;
    QVariantList missingMedia() const;
    // Where a recording's cursor and clicks are saved (recorder::Session): next to the video.
    static QString inputLogFor(const QString& mediaPath);
    // Points missing media at `path` (probed first), then finds any other missing files by name in the same
    // folder. One undo step. False, with error set, when the file is not usable.
    Q_INVOKABLE bool relink(const QString& mediaId, const QString& path);
    Q_INVOKABLE bool relinkUrl(const QString& mediaId, const QUrl& url) { return relink(mediaId, url.toLocalFile()); }
    // A media file's loudness over [from, to) seconds of the file, as `count` values from 0 to 1 (Waveforms).
    // Empty while the file is still being read, and for media without sound.
    Q_INVOKABLE QVariantList peaks(const QString& mediaId, double from, double to, int count);
    int waveformVersion() const { return waveformVersion_; }
    // Splits whichever clips run under `seconds`: one undo step.
    Q_INVOKABLE bool splitAt(double seconds);
    Q_INVOKABLE void newProject();
    // camawesome-project/0 JSON. Paths stay as they were added (absolute).
    Q_INVOKABLE bool save(const QString& path);
    Q_INVOKABLE bool saveUrl(const QUrl& url) { return save(url.toLocalFile()); }
    Q_INVOKABLE bool load(const QString& path);
    Q_INVOKABLE bool loadUrl(const QUrl& url) { return load(url.toLocalFile()); }
    // Replays a journal from `recoverable` into this project (replacing it) and keeps journaling into it;
    // the undo history comes back too. The project counts as modified until it is saved.
    Q_INVOKABLE bool recover(const QString& journal);
    Q_INVOKABLE void discardRecovery(const QString& journal);
    QString journalPath() const { return journalPath_; }

    core::CommandBus& bus() { return bus_; }
    const core::Project& project() const { return project_; }

signals:
    void changed();
    void errorChanged();
    void recoverableChanged();
    void waveformsChanged();
    void transcribeChanged();

private:
    void setError(const QString& e);
    // A new journal whose base is the project as it is now (after new, open, save or a recovery).
    void restartJournal();
    void scanRecoverable();
    void addProjectCommands();

    core::Project project_;
    core::CommandBus bus_;
    Prober prober_;
    bool modified_ = false;
    QString filePath_;
    QString error_;
    core::Journal journal_;
    QString autosaveDir_;
    QString journalPath_;
    std::unique_ptr<QLockFile> lock_; // held while this run owns journalPath_
    bool replaying_ = false;
    QVariantList recoverable_;
    Waveforms waveforms_;
    Transcription transcription_;
    core::Json lastTranscription_ = core::Json::object(); // captions.transcribe-status
    int waveformVersion_ = 0;
};

} // namespace camawesome::app
