// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "camawesome/recorder/Session.hpp"

#include "camawesome/capture/Audio.hpp"
#include "camawesome/capture/Camera.hpp"
#include "camawesome/capture/FrameStats.hpp"
#include "camawesome/media/Recording.hpp"
#include "camawesome/media/Repair.hpp"
#include "camawesome/media/VideoEncoder.hpp"

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

#include <atomic>
#include <cmath>
#include <ctime>
#include <fstream>
#include <mutex>
#include <stdexcept>

namespace camawesome::recorder {

namespace cap = camawesome::capture;
namespace med = camawesome::media;
namespace fs = std::filesystem;

namespace {

fs::path markerFor(const fs::path& recording)
{
    return fs::path(recording.string() + ".recording");
}

void writeInput(const std::string& path, const std::vector<cap::InputEvent>& events, std::int64_t originNs, const cap::Rect& area)
{
    std::ofstream f(path, std::ios::binary);
    // Same format as camawesome-cli capture --input: microseconds from the recording's origin.
    f << "{\"format\":\"camawesome-input/0\",\"originX\":" << area.x << ",\"originY\":" << area.y << ",\"width\":" << area.width
      << ",\"height\":" << area.height << "}\n";
    static const char* kTypes[] = {"move", "down", "up", "wheel", "key", "pad"};
    for (const auto& e : events) {
        f << "{\"t\":" << (e.timestampNs - originNs) / 1000 << ",\"e\":\"" << kTypes[static_cast<int>(e.type)] << "\",\"x\":" << e.x
          << ",\"y\":" << e.y;
        if (e.button && e.type != cap::InputEvent::Type::Pad) f << ",\"b\":" << e.button;
        if (e.wheelDelta) f << ",\"w\":" << e.wheelDelta;
        if (e.type == cap::InputEvent::Type::Key) f << ",\"k\":" << e.key << ",\"m\":" << e.modifiers;
        if (e.type == cap::InputEvent::Type::Pad) f << ",\"k\":" << e.key << ",\"p\":" << e.button;
        f << "}\n";
    }
}

struct VideoCounter {
    std::atomic<std::uint64_t> frames{0};
    std::atomic<std::uint64_t> dropped{0};
    std::atomic<std::int64_t> firstNs{-1};
    std::atomic<std::int64_t> lastNs{-1};
};

} // namespace

struct Session::Impl {
    SessionOptions options;
    std::unique_ptr<med::Recording> recording;
    std::unique_ptr<cap::ScreenCapture> screen;
    cap::CaptureOptions screenOptions;
    cap::Rect area;
    med::VideoEncoder* screenEncoder = nullptr;
    std::unique_ptr<cap::FrameStats> pacing;
    std::mutex pacingMutex;
    VideoCounter screenCount;
    std::unique_ptr<cap::CameraCapture> camera;
    std::string cameraName;
    cap::CameraMode cameraMode;
    med::VideoEncoder* cameraEncoder = nullptr;
    double refreshHz = 0;
    double submitMsTotal = 0; // under pacingMutex
    std::uint64_t submitCount = 0;
    std::int64_t endNs = 0;
    VideoCounter cameraCount;
    std::vector<std::unique_ptr<cap::AudioCapture>> audio;
    std::vector<med::AudioTrackEncoder*> tracks;
    std::vector<std::string> trackKinds;
    std::unique_ptr<cap::InputRecorder> input;
    std::int64_t originNs = 0;
    bool running = false;
    mutable std::mutex mutex;
    std::string error;

    void stopAll()
    {
        if (screen) screen->stop();
        if (camera) camera->stop();
        for (auto& a : audio) a->stop();
    }
};

Session::Session() : d_(std::make_unique<Impl>()) {}

Session::~Session()
{
    try {
        stop();
    } catch (...) {
    }
}

void Session::start(const SessionOptions& options)
{
    if (d_->running) throw std::logic_error("already recording");
    auto d = std::make_unique<Impl>();
    d->options = options;
    if (!options.screen && options.webcam.empty() && options.mics.empty() && !options.systemAudio) {
        throw std::runtime_error("nothing to record");
    }
    const bool toFile = !options.path.empty();
    if (!toFile && (!options.mics.empty() || options.systemAudio)) throw std::runtime_error("audio needs an output file");
    if (toFile) {
        med::RecordingOptions ro;
        ro.replaySeconds = options.replaySeconds;
        d->recording = med::createRecording(options.path, ro);
        if (!d->recording) throw std::runtime_error("this build has no encoder (FFmpeg)");
    }

    // Screen.
    if (options.screen) {
        d->screen = options.screenSource ? options.screenSource() : cap::createScreenCapture();
        if (!d->screen) throw std::runtime_error("screen capture is not supported on this system");
        const auto displays = cap::listDisplays();
        cap::DisplayInfo display;
        if (options.display >= 0 && options.display < static_cast<int>(displays.size())) {
            display = displays[static_cast<std::size_t>(options.display)];
        }
        auto& so = d->screenOptions;
        so.kind = options.target;
        so.displayIndex = options.display;
        so.window = options.window;
        so.region = options.region;
        so.maxFps = options.fps;
        so.drawCursor = options.drawCursor;
        so.session = options.captureSession;
        so.allowDmaBuf = options.allowDmaBuf;
        d->area = display.bounds;
#ifdef _WIN32
        if (options.target == cap::TargetKind::Window) {
            RECT r{};
            DwmGetWindowAttribute(reinterpret_cast<HWND>(options.window), DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r));
            d->area = {r.left, r.top, r.right - r.left, r.bottom - r.top};
        }
#endif
        const cap::Rect source = d->screen->prepare(so);
        if (!source.empty()) d->area = source;
        if (!options.region.empty()) d->area = options.region;
        if (d->area.empty()) throw std::runtime_error("nothing to capture: no such display or window");
        const double refresh = options.sourceHz > 0 ? options.sourceHz : display.refreshHz > 0 ? display.refreshHz : options.fps;
        d->refreshHz = display.refreshHz;
        d->pacing = std::make_unique<cap::FrameStats>(refresh, options.fps);

        med::EncoderOptions eo;
        eo.width = options.width > 0 ? options.width : d->area.width;
        eo.height = options.height > 0 ? options.height : d->area.height;
        eo.fps = options.fps;
        eo.codec = options.codec;
        eo.encoder = options.encoder;
        eo.convert = options.convert;
        eo.bitrate = options.bitrate;
        eo.title = "Screen";
        if (d->recording) d->screenEncoder = &d->recording->addVideo(eo, d->screen->device());
    }

    // Webcam.
    if (!options.webcam.empty()) {
        d->camera = cap::createCameraCapture();
        if (!d->camera) throw std::runtime_error("webcams are not supported on this system yet");
        for (const auto& c : cap::listCameras()) {
            if (c.id == options.webcam) d->cameraName = c.name;
        }
        cap::CameraOptions co;
        co.id = options.webcam;
        co.width = options.webcamWidth;
        co.height = options.webcamHeight;
        co.fps = options.webcamFps;
        const cap::CameraMode mode = d->camera->open(co);
        d->cameraMode = mode;
        med::EncoderOptions eo;
        eo.width = mode.width;
        eo.height = mode.height;
        eo.fps = static_cast<int>(std::lround(std::max(mode.fps, 1.0)));
        eo.codec = options.codec;
        eo.encoder = options.encoder;
        eo.title = d->cameraName.empty() ? std::string("Webcam") : d->cameraName;
        if (d->recording) d->cameraEncoder = &d->recording->addVideo(eo, d->camera->device());
    }

    // Microphones and system audio, one track each.
    std::vector<std::pair<std::string, bool>> sources;
    for (const auto& m : options.mics) sources.emplace_back(m, false);
    if (options.systemAudio) sources.emplace_back(options.systemDevice, true);
    for (const auto& [id, system] : sources) {
        auto ac = cap::createAudioCapture(id);
        if (!ac) throw std::runtime_error("audio capture is not supported on this system");
        med::AudioTrackOptions to;
        to.title = ac->device().name;
        to.codec = options.audioCodec;
        to.driftCorrection = options.driftCorrection;
        d->tracks.push_back(&d->recording->addAudio(to, ac->format(), ac->device().system));
        d->trackKinds.push_back(system ? "system" : "mic");
        d->audio.push_back(std::move(ac));
    }

    const bool replay = options.replaySeconds > 0;
    if (options.recordInput && options.screen && !replay) {
        d->input = cap::createInputRecorder();
        if (d->input) d->input->start();
    }

    // The marker goes down before the first byte of the recording, so a crash at any point leaves it.
    if (toFile && !replay) {
        std::ofstream marker(markerFor(options.path), std::ios::binary | std::ios::trunc);
        marker << "recording started " << std::time(nullptr) << "\n";
    }

    Impl* raw = d.get();
    try {
        for (std::size_t i = 0; i < d->audio.size(); ++i) {
            d->audio[i]->start([raw, i, track = d->tracks[i]](const cap::AudioPacket& p) {
                if (raw->options.onAudioPacket) raw->options.onAudioPacket(i, p);
                track->submit(p);
            });
        }
        d->originNs = cap::monotonicNowNs();
        if (d->recording) d->recording->start(d->originNs);
        if (d->camera) {
            d->camera->start([raw](const cap::VideoFrame& f) {
                if (f.timestampNs < raw->originNs) return;
                std::int64_t none = -1;
                raw->cameraCount.firstNs.compare_exchange_strong(none, f.timestampNs);
                raw->cameraCount.lastNs = f.timestampNs;
                if (raw->cameraEncoder == nullptr || raw->cameraEncoder->submit(f)) ++raw->cameraCount.frames;
                else ++raw->cameraCount.dropped;
            });
        }
        if (d->screen) {
            d->screen->start(d->screenOptions, [raw](const cap::VideoFrame& f) {
                std::lock_guard lock(raw->pacingMutex);
                const bool keep = raw->pacing->accept(f.timestampNs);
                if (raw->options.onScreenFrame) raw->options.onScreenFrame(f.timestampNs, keep);
                if (!keep) return;
                const std::int64_t t0 = cap::monotonicNowNs();
                if (raw->screenEncoder == nullptr || raw->screenEncoder->submit(f)) ++raw->screenCount.frames;
                else ++raw->screenCount.dropped;
                raw->submitMsTotal += static_cast<double>(cap::monotonicNowNs() - t0) / 1e6;
                ++raw->submitCount;
            });
        }
    } catch (...) {
        d->stopAll();
        if (d->recording) d->recording->finish(cap::monotonicNowNs());
        std::error_code ec;
        if (toFile && !replay) fs::remove(markerFor(options.path), ec);
        throw;
    }
    d->running = true;
    d_ = std::move(d);
}

void Session::stop()
{
    if (!d_->running) return;
    d_->running = false;
    d_->stopAll();
    const std::int64_t endNs = cap::monotonicNowNs();
    d_->endNs = endNs;
    if (d_->recording) d_->recording->finish(endNs);
    if (d_->input) {
        d_->input->stop();
        const std::string inputPath = !d_->options.inputPath.empty() ? d_->options.inputPath : d_->options.path + ".input.jsonl";
        writeInput(inputPath, d_->input->drain(), d_->originNs, d_->area);
    }
    std::error_code ec;
    if (!d_->options.path.empty() && d_->options.replaySeconds <= 0) fs::remove(markerFor(d_->options.path), ec);
}

double Session::saveReplay(const std::string& path)
{
    if (!d_->running || !d_->recording || d_->options.replaySeconds <= 0) throw std::logic_error("not recording a replay");
    return d_->recording->saveReplay(path);
}

SessionStatus Session::status() const
{
    SessionStatus s;
    s.recording = d_->running;
    if (d_->originNs > 0) s.seconds = static_cast<double>(cap::monotonicNowNs() - d_->originNs) / 1e9;
    if (d_->screen) {
        s.tracks.push_back({"Screen", "screen", d_->screenCount.frames.load(), d_->screenCount.dropped.load(), -120});
    }
    if (d_->camera) {
        s.tracks.push_back({d_->cameraName, "webcam", d_->cameraCount.frames.load(), d_->cameraCount.dropped.load(), -120});
    }
    for (std::size_t i = 0; i < d_->tracks.size(); ++i) {
        const auto t = d_->tracks[i]->stats();
        s.tracks.push_back({t.title, d_->trackKinds[i], t.packets, t.queueDrops, t.peakDb});
        if (!t.error.empty() && s.error.empty()) s.error = t.title + ": " + t.error;
    }
    return s;
}

SessionReport Session::report() const
{
    SessionReport r;
    r.area = d_->area;
    r.refreshHz = d_->refreshHz;
    r.originNs = d_->originNs;
    r.endNs = d_->endNs;
    if (d_->pacing) {
        std::lock_guard lock(d_->pacingMutex);
        r.screen = d_->pacing->summary();
        r.submitMsAverage = d_->submitCount > 0 ? d_->submitMsTotal / static_cast<double>(d_->submitCount) : 0;
    }
    if (d_->screenEncoder) r.screenEncoder = d_->screenEncoder->stats();
    if (d_->camera) {
        r.cameraName = d_->cameraName;
        r.cameraMode = d_->cameraMode;
        r.camera = d_->camera->stats();
        r.cameraFrames = d_->cameraCount.frames.load();
        r.cameraDropped = d_->cameraCount.dropped.load();
        r.cameraFirstNs = d_->cameraCount.firstNs.load();
        r.cameraLastNs = d_->cameraCount.lastNs.load();
        if (d_->cameraEncoder) r.cameraEncoder = d_->cameraEncoder->stats();
    }
    for (const auto* t : d_->tracks) r.audio.push_back(t->stats());
    return r;
}

std::vector<fs::path> findUnfinished(const fs::path& folder)
{
    std::vector<fs::path> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(folder, ec)) {
        if (e.path().extension() != ".recording") continue;
        fs::path media = e.path();
        media.replace_extension(); // drop .recording
        if (fs::exists(media, ec)) out.push_back(media);
        else fs::remove(e.path(), ec); // nothing was written before the stop
    }
    return out;
}

void recoverUnfinished(const fs::path& recording)
{
    fs::path cut = recording;
    cut.replace_extension(".cut-off" + recording.extension().string());
    fs::rename(recording, cut);
    try {
        med::repairRecording(cut.string(), recording.string());
    } catch (...) {
        std::error_code ec;
        fs::remove(recording, ec);
        fs::rename(cut, recording, ec);
        throw;
    }
    std::error_code ec;
    fs::remove(markerFor(recording), ec);
}

} // namespace camawesome::recorder
