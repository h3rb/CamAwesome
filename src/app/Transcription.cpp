// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "Transcription.hpp"

#include "camawesome/media/AudioReader.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QStandardPaths>

#include <algorithm>
#include <exception>

namespace camawesome::app {

Transcription::~Transcription()
{
    cancel_ = true;
    join();
}

void Transcription::join()
{
    if (thread_.joinable()) thread_.join();
}

QStringList Transcription::modelFolders()
{
    QStringList out{QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("models"))};
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!data.isEmpty()) out << QDir(data).filePath(QStringLiteral("models"));
    return out;
}

QString Transcription::findModel(const QString& requested)
{
    if (!requested.isEmpty()) return QFileInfo(requested).isFile() ? QFileInfo(requested).absoluteFilePath() : QString();
    const QString env = qEnvironmentVariable("CAMAWESOME_WHISPER_MODEL");
    if (!env.isEmpty() && QFileInfo::exists(env)) return QFileInfo(env).absoluteFilePath();
    for (const QString& folder : modelFolders()) {
        // Smaller files first: base before small before medium, English-only before multilingual.
        QFileInfoList files = QDir(folder).entryInfoList({QStringLiteral("ggml-*.bin")}, QDir::Files, QDir::Size | QDir::Reversed);
        if (!files.isEmpty()) return files.front().absoluteFilePath();
    }
    return {};
}

bool Transcription::start(const QString& media, core::Micros inUs, core::Micros durationUs, core::Micros startUs,
                          const transcribe::Options& options, Done done)
{
    if (running_) return false;
    join(); // the last one has finished; reap its thread
    cancel_ = false;
    running_ = true;
    progress_ = 0;
    emit changed();
    QPointer<Transcription> self(this);
    thread_ = std::thread([this, self, path = media.toStdString(), inUs, durationUs, startUs, options, done = std::move(done)] {
        Result r;
        try {
            // The clip's sound, mixed to one channel at the model's rate.
            auto reader = media::AudioReader::open(path, transcribe::kSampleRate, 1);
            if (reader->streams() == 0) throw std::runtime_error("the clip has no sound");
            reader->seek(inUs * 1000);
            std::vector<float> samples(static_cast<std::size_t>(durationUs * transcribe::kSampleRate / 1'000'000));
            constexpr std::size_t kChunk = 16000 * 10;
            for (std::size_t at = 0; at < samples.size() && !cancel_; at += kChunk) {
                reader->read(samples.data() + at, static_cast<int>(std::min(kChunk, samples.size() - at)));
            }
            const auto segments = transcribe::transcribe(samples, options, [this, self](int p) {
                QMetaObject::invokeMethod(this, [this, self, p] {
                    if (self == nullptr || !running_) return;
                    progress_ = p;
                    emit changed();
                }, Qt::QueuedConnection);
            }, &cancel_);
            r.cancelled = cancel_;
            // Captions in timeline time, none past the clip's end.
            for (core::Caption& c : transcribe::toCaptions(segments, startUs)) {
                if (c.start >= startUs + durationUs) break;
                c.end = std::min(c.end, startUs + durationUs);
                r.captions.push_back(std::move(c));
            }
        } catch (const std::exception& e) {
            r.error = QString::fromUtf8(e.what());
        }
        QMetaObject::invokeMethod(this, [this, self, r, done] {
            if (self == nullptr) return;
            running_ = false;
            progress_ = 100;
            emit changed();
            if (done) done(r);
        }, Qt::QueuedConnection);
    });
    return true;
}

} // namespace camawesome::app
