// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/Captions.hpp"
#include "camawesome/transcribe/Transcriber.hpp"

#include <QObject>
#include <QString>

#include <atomic>
#include <functional>
#include <thread>
#include <vector>

namespace camawesome::app {

// One transcription at a time, on a worker thread: reads a clip's sound at 16 kHz, runs whisper.cpp on it
// and hands back captions in timeline time, on the GUI thread.
class Transcription : public QObject {
    Q_OBJECT

public:
    struct Result {
        std::vector<core::Caption> captions;
        QString error;      // empty: it worked
        bool cancelled = false;
    };
    using Done = std::function<void(const Result&)>;

    explicit Transcription(QObject* parent = nullptr) : QObject(parent) {}
    ~Transcription() override;

    [[nodiscard]] bool running() const { return running_; }
    [[nodiscard]] int progress() const { return progress_; }

    // The clip's sound: `media` from `inUs` for `durationUs`, placed on the timeline at `startUs`.
    // False when one is already running.
    bool start(const QString& media, core::Micros inUs, core::Micros durationUs, core::Micros startUs,
               const transcribe::Options& options, Done done);
    void cancel() { cancel_ = true; }

    // The speech model to use: `requested` if given, else $CAMAWESOME_WHISPER_MODEL, else the first
    // ggml-*.bin in the app's models/ folder or the user's data folder (…/CamAwesome/models). Empty if none.
    static QString findModel(const QString& requested);
    // Where findModel looks, for messages.
    static QStringList modelFolders();

signals:
    void changed(); // running or progress

private:
    void join();

    std::thread thread_;
    std::atomic<bool> cancel_{false};
    bool running_ = false;
    int progress_ = 0;
};

} // namespace camawesome::app
