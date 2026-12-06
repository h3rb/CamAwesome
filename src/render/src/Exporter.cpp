// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// Export: the preview's compositor on a headless GPU device, straight into the hardware encoder.
#include "camawesome/render/Exporter.hpp"

#include "camawesome/media/AudioMixer.hpp"
#include "camawesome/media/AudioReader.hpp"
#include "camawesome/media/FrameSource.hpp"
#include "camawesome/media/GifWriter.hpp"
#include "camawesome/media/Loudness.hpp"
#include "camawesome/media/Recording.hpp"
#include "camawesome/media/VideoDecoder.hpp"
#include "camawesome/render/Accumulator.hpp"
#include "camawesome/render/Compositor.hpp"
#include "camawesome/render/Layout.hpp"
#include "camawesome/render/Stage.hpp"
#include "camawesome/render/Blur.hpp"
#include "camawesome/render/ShapeRenderer.hpp"

#include "camawesome/core/CursorFollow.hpp"
#include "camawesome/plugins/CursorShapes.hpp"
#include "camawesome/plugins/CaptionShapes.hpp"
#include "camawesome/plugins/LookShapes.hpp"
#include "camawesome/plugins/Plugin.hpp"

#include <QImage>
#include <QString>
#include <rhi/qrhi.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <map>
#include <memory>
#include <stdexcept>

#ifdef _WIN32
#include <d3d11_4.h>
#include <winrt/base.h>
#endif

namespace camawesome::render {

#ifdef _WIN32
namespace {

constexpr int kRate = 48000;
constexpr int kChannels = 2;

// A video clip being drawn: its decoder, opened when the clip first shows and closed after it ends.
struct VideoState {
    std::unique_ptr<media::VideoDecoder> decoder;
    std::shared_ptr<media::DecodedFrame> current;
    bool ended = false;
    bool done = false;
};

// The frame of `clip` to show at timeline time t, or nullptr.
std::shared_ptr<const media::DecodedFrame> frameAt(const ExportClip& clip, VideoState& s, std::int64_t t)
{
    const std::int64_t st = clip.sourceNs(t);
    if (!s.decoder) {
        s.decoder = media::VideoDecoder::open(clip.path);
        s.decoder->seek(st);
    }
    while (!s.ended && (s.current == nullptr || s.current->ptsNs + std::max<std::int64_t>(s.current->durationNs, 1) <= st)) {
        auto f = s.decoder->next(st);
        if (f == nullptr) {
            s.ended = true;
            break;
        }
        s.current = std::move(f);
    }
    if (s.current == nullptr || !s.current->holder) return nullptr; // nothing decoded, or timing only
    return s.current;
}

// Turns every clip up or down by the same amount so the mix from fromNs to endNs measures `target` LUFS
// (integrated loudness, BS.1770): one pass of the mix to measure it, at most 20 dB either way. Silence, or a
// cancel, leaves the clips as they are.
void matchLoudness(std::vector<media::MixClip>& clips, const std::vector<bool>& ducked, double target, std::int64_t fromNs,
                   std::int64_t endNs, const std::atomic<bool>* cancel)
{
    if (target >= 0 || clips.empty()) return;
    media::AudioMixer mixer(clips, kRate, kChannels);
    mixer.setDucked(ducked);
    mixer.seek(fromNs);
    media::LoudnessMeter meter(kRate, kChannels);
    const std::int64_t total = (endNs - fromNs) * kRate / 1'000'000'000;
    constexpr int kBlock = kRate / 10;
    std::vector<float> buf(static_cast<std::size_t>(kBlock) * kChannels);
    for (std::int64_t done = 0; done < total; done += kBlock) {
        if (cancel != nullptr && cancel->load()) return;
        const auto n = static_cast<int>(std::min<std::int64_t>(kBlock, total - done));
        mixer.mix(buf.data(), n);
        meter.add(buf.data(), static_cast<std::size_t>(n));
    }
    const double measured = meter.integrated();
    if (!std::isfinite(measured)) return;
    const double gain = std::pow(10.0, std::clamp(target - measured, -20.0, 20.0) / 20);
    for (media::MixClip& c : clips) c.volume *= gain;
}

// Writes a little-endian integer of `bytes` bytes.
void putLE(std::ofstream& f, std::uint32_t v, int bytes)
{
    for (int i = 0; i < bytes; ++i) f.put(static_cast<char>((v >> (8 * i)) & 0xff));
}

// The sound only: the timeline's mix, as the video export would hear it, written as a 16-bit PCM WAV file.
// No GPU and no picture; a chunk of 1/fps seconds counts as one frame for progress.
ExportResult exportWav(const std::vector<ExportClip>& clips, const ExportOptions& options, std::int64_t endNs,
                       const std::function<void(const ExportProgress&)>& progress, const std::atomic<bool>* cancel)
{
    const auto wallStart = std::chrono::steady_clock::now();
    std::vector<media::MixClip> mixClips;
    std::vector<bool> ducked;
    std::map<std::string, bool> hasSound;
    for (const auto& c : clips) {
        if (!c.audio || !c.plugin.empty() || c.durationNs <= 0) continue;
        if (c.startNs + c.durationNs <= options.fromNs || c.startNs >= endNs) continue;
        auto [it, fresh] = hasSound.try_emplace(c.path, false);
        if (fresh) {
            try {
                it->second = media::AudioReader::open(c.path, kRate, kChannels)->streams() > 0;
            } catch (const std::exception&) {
                it->second = false;
            }
        }
        if (!it->second) continue;
        mixClips.push_back({c.path, c.startNs, c.inNs, c.durationNs, c.volume, c.fadeInNs, c.fadeOutNs, c.denoise, c.speed});
        ducked.push_back(c.duck);
    }
    if (mixClips.empty()) throw std::runtime_error("nothing to hear: no clip in that range has sound");
    matchLoudness(mixClips, ducked, options.loudness, options.fromNs, endNs, cancel);
    media::AudioMixer mixer(std::move(mixClips), kRate, kChannels);
    mixer.setDucked(ducked);
    mixer.seek(options.fromNs);

    const std::int64_t spanNs = endNs - options.fromNs;
    const std::int64_t totalSamples = spanNs * kRate / 1'000'000'000;
    const std::uint64_t dataBytes = static_cast<std::uint64_t>(totalSamples) * kChannels * 2;
    if (dataBytes > 0xFFFF'FF00ull) throw std::runtime_error("too long for one WAV file (over 4 GB)");
    const std::int64_t totalFrames = std::max<std::int64_t>(1, (spanNs * options.fps + 999'999'999) / 1'000'000'000);

    std::ofstream f(std::filesystem::path(std::u8string(options.path.begin(), options.path.end())), std::ios::binary | std::ios::trunc);
    if (!f) throw std::runtime_error("cannot write " + options.path);
    // The header, with the sizes filled in again at the end (a cancelled export is shorter).
    const auto header = [&](std::uint32_t bytes) {
        f.seekp(0);
        f.write("RIFF", 4);
        putLE(f, 36 + bytes, 4);
        f.write("WAVEfmt ", 8);
        putLE(f, 16, 4);
        putLE(f, 1, 2); // PCM
        putLE(f, kChannels, 2);
        putLE(f, kRate, 4);
        putLE(f, kRate * kChannels * 2, 4);
        putLE(f, kChannels * 2, 2);
        putLE(f, 16, 2);
        f.write("data", 4);
        putLE(f, bytes, 4);
    };
    header(static_cast<std::uint32_t>(dataBytes));

    ExportResult result;
    result.path = options.path;
    result.encoder = "wav";
    result.backend = "CPU";
    std::vector<float> mix;
    std::vector<char> pcm;
    std::int64_t written = 0;
    std::int64_t samples = 0;
    for (std::int64_t k = 0; k < totalFrames; ++k) {
        if (cancel != nullptr && cancel->load()) {
            result.cancelled = true;
            break;
        }
        const std::int64_t s0 = std::min(totalSamples, k * kRate / options.fps);
        const std::int64_t s1 = std::min(totalSamples, (k + 1) * kRate / options.fps);
        const auto n = static_cast<std::size_t>(s1 - s0);
        mix.resize(n * kChannels);
        if (n > 0) mixer.mix(mix.data(), static_cast<int>(n));
        pcm.resize(mix.size() * 2);
        for (std::size_t i = 0; i < mix.size(); ++i) {
            const auto v = static_cast<std::int16_t>(std::lround(std::clamp(mix[i], -1.0f, 1.0f) * 32767.0f));
            pcm[2 * i] = static_cast<char>(v & 0xff);
            pcm[2 * i + 1] = static_cast<char>((v >> 8) & 0xff);
        }
        f.write(pcm.data(), static_cast<std::streamsize>(pcm.size()));
        samples = s1;
        ++written;
        if (progress) {
            ExportProgress pr;
            pr.frames = written;
            pr.totalFrames = totalFrames;
            pr.elapsedS = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
            progress(pr);
        }
    }
    header(static_cast<std::uint32_t>(samples * kChannels * 2));
    f.close();
    if (!f) throw std::runtime_error("could not finish writing " + options.path);
    result.frames = written;
    result.durationS = static_cast<double>(samples) / kRate;
    result.elapsedS = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
    return result;
}

} // namespace
#endif

ExportResult exportTimeline(const std::vector<ExportClip>& clips, const ExportOptions& options,
                            const std::function<void(const ExportProgress&)>& progress, const std::atomic<bool>* cancel)
{
#ifndef _WIN32
    (void)clips;
    (void)options;
    (void)progress;
    (void)cancel;
    throw std::runtime_error("export is only built for Windows so far");
#else
    if (options.path.empty()) throw std::runtime_error("no output file");
    if (options.width < 16 || options.height < 16 || options.fps < 1 || options.fps > 240) {
        throw std::runtime_error("bad export size or frame rate");
    }
    // What the file's extension asks for: a video, an animated GIF, one picture (the frame at fromNs) or the sound only.
    std::string extension = std::filesystem::path(std::u8string(options.path.begin(), options.path.end())).extension().string();
    for (char& ch : extension) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const bool gif = extension == ".gif";
    const bool still = extension == ".png" || extension == ".jpg" || extension == ".jpeg";
    std::int64_t endNs = options.toNs;
    if (endNs < 0) {
        endNs = 0;
        for (const auto& c : clips) endNs = std::max(endNs, c.startNs + c.durationNs);
    }
    const std::int64_t spanNs = endNs - options.fromNs;
    if (spanNs <= 0) throw std::runtime_error("nothing to export: the timeline is empty");
    if (extension == ".wav") return exportWav(clips, options, endNs, progress, cancel);
    const std::int64_t totalFrames = still ? 1 : std::max<std::int64_t>(1, (spanNs * options.fps + 999'999'999) / 1'000'000'000);
    const int width = options.width & ~1;
    const int height = options.height & ~1;
    const auto wallStart = std::chrono::steady_clock::now();

    // One D3D11 device for compositing and encoding, so frames never leave the GPU. VIDEO_SUPPORT: the
    // encoder converts BGRA to NV12 with the video processor. Multithread-protected: the encoder's thread
    // uses the device too.
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL level{};
    winrt::check_hresult(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                           D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels,
                                           ARRAYSIZE(levels), D3D11_SDK_VERSION, device.put(), &level, context.put()));
    if (auto mt = device.try_as<ID3D11Multithread>()) mt->SetMultithreadProtected(TRUE);

    QRhiD3D11InitParams params;
    QRhiD3D11NativeHandles handles;
    handles.dev = device.get();
    handles.context = context.get();
    handles.featureLevel = level;
    std::unique_ptr<QRhi> rhi(QRhi::create(QRhi::D3D11, &params, {}, &handles));
    if (!rhi) throw std::runtime_error("could not create a Direct3D 11 renderer for the export");

    const QSize size(width, height);
    std::unique_ptr<QRhiTexture> texture(
        rhi->newTexture(QRhiTexture::BGRA8, size, 1, QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    if (!texture->create()) throw std::runtime_error("could not create the export frame");
    std::unique_ptr<QRhiTextureRenderTarget> target(rhi->newTextureRenderTarget({QRhiColorAttachment(texture.get())}));
    std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
    target->setRenderPassDescriptor(pass.get());
    if (!target->create()) throw std::runtime_error("could not create the export render target");
    auto compositor = std::make_unique<Compositor>(rhi.get());
    auto shapeRenderer = std::make_unique<ShapeRenderer>(rhi.get());
    auto captionRenderer = std::make_unique<ShapeRenderer>(rhi.get()); // captions are never zoomed

    // Which clips are drawn and heard.
    std::vector<std::size_t> videoClips;
    std::vector<std::size_t> audioClips;
    // Plugin clips: one plugin per name, one instance per clip, drawn over the video in track order.
    struct Overlay {
        std::size_t clip;
        plugins::Plugin* plugin;
        int instance;
    };
    std::map<std::string, std::unique_ptr<plugins::Plugin>> loadedPlugins;
    std::vector<Overlay> overlays;
    std::vector<std::size_t> captionClips;
    std::vector<std::size_t> blurClips; // blur annotations
    std::vector<BlurRegion> blurRegions;
    std::vector<plugins::Shape> captionShapes;
    for (std::size_t i = 0; i < clips.size(); ++i) {
        const auto& c = clips[i];
        if (c.durationNs <= 0 || c.startNs + c.durationNs <= options.fromNs || c.startNs >= endNs) continue;
        if (c.plugin == "zoom") continue; // zooms come in options.zooms
        if (c.plugin == "blur") { // not a script: drawn by the compositor
            blurClips.push_back(i);
            continue;
        }
        if (c.plugin == "caption") {
            if (options.burnCaptions) captionClips.push_back(i);
            continue;
        }
        if (!c.plugin.empty()) {
            auto& plugin = loadedPlugins[c.plugin];
            if (!plugin) {
                if (options.pluginsDir.empty()) throw std::runtime_error("no plugins folder for " + c.plugin);
                if (c.plugin.find_first_of("/\\.:") != std::string::npos) throw std::runtime_error("not a plugin name: " + c.plugin);
                std::filesystem::path folder = std::filesystem::path(std::u8string(options.pluginsDir.begin(), options.pluginsDir.end())) / c.plugin;
                if (!std::filesystem::exists(folder) && !options.userPluginsDir.empty())
                    folder = std::filesystem::path(std::u8string(options.userPluginsDir.begin(), options.userPluginsDir.end())) / c.plugin;
                plugin = plugins::Plugin::loadFolder(folder);
            }
            overlays.push_back({i, plugin.get(), plugin->addInstance(c.paramsJson)});
            continue;
        }
        if (c.video) videoClips.push_back(i);
        if (c.audio && options.audio && !gif && !still) audioClips.push_back(i); // pictures have no sound
    }
    // Recorded cursors, one parsed log per file. A log that cannot be read leaves its clip without one.
    std::map<std::string, std::shared_ptr<const core::CursorPath>> cursorPaths;
    std::map<std::size_t, std::shared_ptr<const core::CursorPath>> clipCursors;
    std::map<std::size_t, std::shared_ptr<const core::CursorPath>> followCursors; // drawn or not
    const bool follow = options.fill && options.followCursor;
    std::vector<std::int64_t> clickNs; // click sounds, on the timeline
    const bool sound = options.audio && !gif && !still;
    for (std::size_t i : videoClips) {
        const auto& c = clips[i];
        const bool ticks = sound && c.cursor.clickSound && c.audio;
        if (c.cursorLog.empty() || (!c.cursor.show && !ticks && !follow)) continue;
        auto [it, fresh] = cursorPaths.try_emplace(c.cursorLog);
        if (fresh) {
            std::ifstream f(std::filesystem::path(std::u8string(c.cursorLog.begin(), c.cursorLog.end())), std::ios::binary);
            std::stringstream text;
            text << f.rdbuf();
            try {
                if (f) it->second = std::make_shared<const core::CursorPath>(core::parseCursorPath(text.str()));
            } catch (const std::exception&) {
            }
        }
        if (it->second == nullptr || it->second->empty()) continue;
        if (c.cursor.show) clipCursors[i] = it->second;
        if (follow) followCursors[i] = it->second;
        if (ticks) {
            for (const core::Micros t : core::clickTimes(*it->second, c.startNs / 1000, c.inNs / 1000, c.durationNs / 1000, c.speed)) {
                if (t * 1000 >= options.fromNs && t * 1000 < endNs) clickNs.push_back(t * 1000);
            }
        }
    }
    std::stable_sort(overlays.begin(), overlays.end(), [&](const Overlay& a, const Overlay& b) { return clips[a.clip].track < clips[b.clip].track; });
    std::vector<plugins::Shape> shapes;
    // Only files that really have sound get mixed, and with none the export has no audio track.
    {
        std::map<std::string, bool> hasSound;
        std::erase_if(audioClips, [&](std::size_t i) {
            auto [it, fresh] = hasSound.try_emplace(clips[i].path, false);
            if (fresh) {
                try {
                    it->second = media::AudioReader::open(clips[i].path, kRate, kChannels)->streams() > 0;
                } catch (const std::exception&) {
                    it->second = false;
                }
            }
            return !it->second;
        });
    }
    // Lower tracks first, so higher tracks draw on top, as in the preview.
    std::stable_sort(videoClips.begin(), videoClips.end(), [&](std::size_t a, std::size_t b) { return clips[a].track < clips[b].track; });

    // A video goes to the hardware encoder; a GIF or a picture is read back from the GPU and written here.
    std::unique_ptr<media::Recording> recording;
    std::unique_ptr<media::GifWriter> gifWriter;
    if (gif) gifWriter = media::GifWriter::open(options.path, width, height, options.fps);
    if (!gif && !still) {
        // A plain file for players and editors, not a crash-safe one, with the markers as chapters.
        media::RecordingOptions ro;
        ro.crashSafe = false;
        for (const core::Chapter& c : core::chaptersFor(options.markers, options.fromNs / 1000, endNs / 1000))
            ro.chapters.push_back({c.start * 1000, c.end * 1000, c.title});
        recording = media::createRecording(options.path, ro);
    }
    if (!gif && !still && recording == nullptr) throw std::runtime_error("this build cannot write video files");
    media::VideoEncoder* video = nullptr;
    media::AudioTrackEncoder* audio = nullptr;
    if (recording != nullptr) {
        media::EncoderOptions eo;
        eo.width = width;
        eo.height = height;
        eo.fps = options.fps;
        eo.codec = options.codec;
        eo.encoder = options.encoder;
        eo.bitrate = options.bitrate;
        eo.title = "Video";
        eo.offline = true;
        video = &recording->addVideo(eo, device.get());
        if (!audioClips.empty() || !clickNs.empty()) {
            media::AudioTrackOptions ao;
            ao.title = "Mix";
            ao.codec = "aac";
            ao.sampleRate = kRate;
            ao.channels = kChannels;
            ao.driftCorrection = false;
            ao.offline = true;
            audio = &recording->addAudio(ao, capture::AudioFormat{kRate, kChannels}, false);
        }
        recording->start(0);
    }

    std::map<std::size_t, VideoState> videoStates;
    std::vector<Layer> layers;
    std::vector<media::MixClip> mixClips;
    for (std::size_t i : audioClips) {
        const auto& c = clips[i];
        mixClips.push_back({c.path, c.startNs, c.inNs, c.durationNs, c.volume, c.fadeInNs, c.fadeOutNs, c.clarity, c.denoise, c.speed});
    }
    if (audio != nullptr && options.loudness < 0) {
        std::vector<bool> duck;
        for (std::size_t i : audioClips) duck.push_back(clips[i].duck);
        matchLoudness(mixClips, duck, options.loudness, options.fromNs, endNs, cancel);
    }
    media::AudioMixer mixer(std::move(mixClips), kRate, kChannels);
    {
        std::vector<bool> ducked;
        for (std::size_t i : audioClips) ducked.push_back(clips[i].duck);
        mixer.setDucked(ducked);
    }
    mixer.setClicks(clickNs);
    mixer.seek(options.fromNs);
    std::vector<float> mix;
    ExportResult result;
    result.path = options.path;
    result.backend = rhi->backendName();
    std::int64_t written = 0;
    // Where the 16:9 canvas sits in the frame (all of it for a 16:9 export), and where captions go.
    // The look sets the picture in from the stage's edges, on a background drawn behind it.
    const auto inner = options.look.inner();
    QRectF outerStage;
    double unit = 1;
    QRectF stage;
    const auto placeStage = [&](double focusX, double focusY) {
        outerStage = stageRect(QSizeF(width, height), options.fill ? Framing::Fill : Framing::Fit, focusX, focusY);
        unit = outerStage.width() / core::kCanvasWidth;
        stage = options.look.active()
                    ? QRectF(outerStage.x() + inner[0] * unit, outerStage.y() + inner[1] * unit, inner[2] * unit, inner[3] * unit)
                    : outerStage;
    };
    placeStage(options.focusX, options.focusY);
    // A crop that follows the cursor starts where focusX/focusY put it, until a cursor shows.
    core::CursorFollow follower;
    follower.visibleX = std::min(1.0, width / outerStage.width());
    follower.visibleY = std::min(1.0, height / outerStage.height());
    follower.x = options.focusX;
    follower.y = options.focusY;
    // Where the cursor of the top recording on screen at `t` is, as a fraction of what the frame shows of the
    // canvas (after any zoom); false when none is on screen.
    const auto cursorFocus = [&](std::int64_t t, double& fx, double& fy) {
        bool found = false;
        int topTrack = -1;
        for (const auto& [i, path] : followCursors) {
            const auto& c = clips[i];
            if (t < c.startNs || t >= c.startNs + c.durationNs || c.track < topTrack) continue;
            const core::Micros rt = c.sourceNs(t) / 1000;
            const core::CursorState cursor = core::cursorAt(*path, rt, std::max(c.cursor.smooth, 0.3));
            if (!cursor.visible) continue;
            Layer placed = placeTrack(static_cast<std::size_t>(std::max(c.track, 0)), QSizeF(core::kCanvasWidth, core::kCanvasHeight));
            if (!c.keyframes.empty()) applyMotion(placed, core::motionAt(c.keyframes, rt), 1.0);
            // The recording sits in its layer at its own shape, centred (as plugins::appendCursorShapes maps it).
            QRectF r = placed.rect;
            if (path->aspect > 0 && r.width() > 0 && r.height() > 0) {
                const double own = r.width() / r.height();
                if (path->aspect > own) {
                    const double h = r.width() / path->aspect;
                    r = QRectF(r.x(), r.y() + (r.height() - h) / 2, r.width(), h);
                } else if (path->aspect < own) {
                    const double w = r.height() * path->aspect;
                    r = QRectF(r.x() + (r.width() - w) / 2, r.y(), w, r.height());
                }
            }
            const double cx = r.x() + cursor.x / core::kCanvasWidth * r.width();
            const double cy = r.y() + cursor.y / core::kCanvasHeight * r.height();
            const core::ZoomView view = core::zoomViewAt(options.zooms, t);
            fx = (cx - view.x) / view.w;
            fy = (cy - view.y) / view.h;
            topTrack = c.track;
            found = true;
        }
        return found;
    };
    std::vector<plugins::Shape> backgroundShapes;
    plugins::appendBackgroundShapes(backgroundShapes, options.look);
    auto backgroundRenderer = std::make_unique<ShapeRenderer>(rhi.get());
    const QRectF captionArea = captionRect(QSizeF(width, height));
    // Nothing of the picture (a slide, a zoom) spills into the bars of a fitted frame.
    if (stage != QRectF(0, 0, width, height)) {
        compositor->setClip(stage.intersected(QRectF(0, 0, width, height)).toAlignedRect());
        shapeRenderer->setClip(stage.intersected(QRectF(0, 0, width, height)).toAlignedRect());
    }

    // Motion blur: each frame is the average of kBlurMoments moments spread over half a frame around it (a
    // 180-degree shutter), drawn one by one and added up on the GPU. Without it, one moment per frame.
    const int moments = options.motionBlur ? kBlurMoments : 1;
    std::unique_ptr<Accumulator> accumulator;
    if (moments > 1) accumulator = std::make_unique<Accumulator>(rhi.get(), size, QRhiTexture::BGRA8);
    QRhiRenderTarget* drawTarget = accumulator ? static_cast<QRhiRenderTarget*>(accumulator->scene()) : target.get();
    const std::int64_t frameLengthNs = 1'000'000'000 / options.fps;

    for (std::int64_t step = 0; step < totalFrames * moments; ++step) {
        const std::int64_t k = step / moments;
        const int moment = static_cast<int>(step % moments);
        if (cancel != nullptr && cancel->load()) {
            result.cancelled = true;
            break;
        }
        const std::int64_t frameNs = k * 1'000'000'000 / options.fps;
        const std::int64_t shutterNs = moments > 1 ? (2 * moment - (moments - 1)) * frameLengthNs / (4 * (moments - 1)) : 0;
        const std::int64_t t = std::max(options.fromNs, options.fromNs + frameNs + shutterNs);
        if (follow) {
            double fx = 0, fy = 0;
            if (cursorFocus(t, fx, fy)) follower.update(fx, fy, t);
            placeStage(follower.x, follower.y);
            if (stage != QRectF(0, 0, width, height)) {
                compositor->setClip(stage.intersected(QRectF(0, 0, width, height)).toAlignedRect());
                shapeRenderer->setClip(stage.intersected(QRectF(0, 0, width, height)).toAlignedRect());
            }
        }

        // Picture.
        layers.clear();
        for (std::size_t i : videoClips) {
            const auto& c = clips[i];
            auto& s = videoStates[i];
            if (s.done) continue;
            if (t >= c.startNs + c.durationNs + c.extendNs) { // past its end (and the next clip's transition): free the decoder
                s = VideoState{};
                s.done = true;
                continue;
            }
            const auto look = core::clipLookAt(c.startNs, c.durationNs, c.transitionIn, c.transitionInNs, c.extendNs, c.transitionOut, t, c.exitType, c.exitNs);
            if (!look) continue;
            Layer l = placeTrack(static_cast<std::size_t>(std::max(c.track, 0)), stage.size(), stage.topLeft());
            if (!c.keyframes.empty()) applyMotion(l, core::motionAt(c.keyframes, c.sourceNs(t) / 1000), stage.width() / core::kCanvasWidth);
            applyTransition(l, *look, stage.size());
            l.frame = frameAt(c, s, t);
            fitToFrame(l);
            applyCrop(l, c.crop);
            applyShape(l, c.shape);
            applyBorder(l, c.border);
            applyKey(l, c.chromaKey);
            applyAdjust(l, c.adjust);
            if (l.frame != nullptr) layers.push_back(std::move(l));
        }
        shapes.clear();
        // Cursors over their recordings, under the callouts.
        for (const auto& [i, path] : clipCursors) {
            const auto& c = clips[i];
            if (t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const core::Micros rt = c.sourceNs(t) / 1000;
            Layer placed = placeTrack(static_cast<std::size_t>(std::max(c.track, 0)), QSizeF(core::kCanvasWidth, core::kCanvasHeight));
            if (!c.keyframes.empty()) applyMotion(placed, core::motionAt(c.keyframes, rt), 1.0);
            const QRectF r = placed.rect;
            plugins::appendCursorShapes(shapes, core::cursorAt(*path, rt, c.cursor.smooth), core::clickRingsAt(*path, rt), c.cursor,
                                        static_cast<float>(r.x()), static_cast<float>(r.y()), static_cast<float>(r.width()),
                                        static_cast<float>(r.height()), path->aspect);
        }
        for (const auto& o : overlays) {
            const auto& c = clips[o.clip];
            if (t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const double animation = static_cast<double>(t - c.startNs + c.inNs) / 1e9;
            const std::size_t first = shapes.size();
            if (!o.plugin->render(o.instance, animation, shapes)) {
                throw std::runtime_error(c.plugin + " failed at " + std::to_string(static_cast<double>(t) / 1e9) + " s: " +
                                         o.plugin->lastError());
            }
            plugins::fadeOverlayOut(shapes, first, static_cast<double>(c.startNs + c.durationNs - t) / 1e9, static_cast<double>(c.durationNs) / 1e9);
        }
        captionShapes.clear();
        for (std::size_t i : captionClips) {
            const auto& c = clips[i];
            if (t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const core::Json captionParams = core::Json::parse(c.paramsJson, nullptr, false);
            if (captionParams.is_object()) plugins::appendCaptionShapes(captionShapes, captionParams.value("text", std::string()), options.look.captions);
        }
        if (options.look.radius > 0) {
            for (Layer& l : layers) l.radius = std::max(l.radius, static_cast<float>(options.look.radius * unit));
        }
        blurRegions.clear();
        for (std::size_t i : blurClips) {
            const auto& c = clips[i];
            if (t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const core::Json bp = core::Json::parse(c.paramsJson, nullptr, false);
            if (!bp.is_object()) continue;
            blurRegions.push_back({QRectF(bp.value("x", 760.0), bp.value("y", 390.0), bp.value("w", 400.0), bp.value("h", 300.0)),
                                   std::max(2.0, bp.value("block", 24.0))});
        }
        addBlurLayers(layers, blurRegions, stage);
        // Zoom: the part of the canvas on screen fills the frame, callouts included.
        QRectF canvasRect = stage;
        core::ZoomMap zoom;
        zoom.left = stage.left();
        zoom.top = stage.top();
        zoom.unit = stage.width() / core::kCanvasWidth;
        zoom.view = core::zoomViewAt(options.zooms, t);
        if (!zoom.view.whole()) {
            const auto map = [&zoom](const QRectF& r) {
                return QRectF(QPointF(zoom.mapX(r.left()), zoom.mapY(r.top())), QPointF(zoom.mapX(r.right()), zoom.mapY(r.bottom())));
            };
            for (Layer& l : layers) l.rect = map(l.rect);
            canvasRect = map(canvasRect);
        }
        QRhiCommandBuffer* cb = nullptr;
        if (rhi->beginOffscreenFrame(&cb) != QRhi::FrameOpSuccess) throw std::runtime_error("the GPU refused an export frame");
        QRhiResourceUpdateBatch* updates = rhi->nextResourceUpdateBatch();
        compositor->prepare(updates, drawTarget, layers);
        shapeRenderer->prepare(updates, drawTarget, shapes, canvasRect);
        backgroundRenderer->prepare(updates, drawTarget, backgroundShapes, outerStage);
        captionRenderer->prepare(updates, drawTarget, captionShapes, captionArea);
        cb->beginPass(drawTarget, QColor(0, 0, 0), {1.0f, 0}, updates);
        backgroundRenderer->draw(cb, size);
        compositor->draw(cb, size);
        shapeRenderer->draw(cb, size);
        captionRenderer->draw(cb, size);
        cb->endPass();
        if (accumulator) {
            accumulator->add(cb, 1.0f / static_cast<float>(moments), moment == 0);
            if (moment == moments - 1) accumulator->resolve(cb, target.get());
        }
        QRhiReadbackResult readback;
        if (moment == moments - 1 && video == nullptr) {
            QRhiResourceUpdateBatch* rb = rhi->nextResourceUpdateBatch();
            rb->readBackTexture(QRhiReadbackDescription(texture.get()), &readback);
            cb->resourceUpdate(rb);
        }
        rhi->endOffscreenFrame(); // waits for the GPU, so the read-back is complete
        if (moment != moments - 1) continue; // more moments of this frame to add

        if (video == nullptr) {
            const auto* bgra = reinterpret_cast<const std::uint8_t*>(readback.data.constData());
            const int stride = readback.pixelSize.width() * 4;
            if (readback.data.size() < static_cast<qsizetype>(stride) * height) throw std::runtime_error("the GPU returned no picture");
            if (gifWriter != nullptr) {
                gifWriter->write(bgra, stride);
            } else {
                // BGRA in memory is QImage's ARGB32 on little-endian machines (every Windows one).
                const QImage picture(bgra, width, height, stride, QImage::Format_ARGB32);
                if (!picture.convertToFormat(QImage::Format_RGB32).save(QString::fromStdString(options.path)))
                    throw std::runtime_error("cannot write " + options.path);
            }
            ++written;
            if (progress) {
                ExportProgress pr;
                pr.frames = written;
                pr.totalFrames = totalFrames;
                pr.elapsedS = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
                progress(pr);
            }
            continue;
        }

        capture::VideoFrame vf;
        vf.timestampNs = frameNs;
        vf.index = static_cast<std::uint64_t>(k);
        vf.width = width;
        vf.height = height;
        vf.kind = capture::NativeKind::D3D11Texture;
        vf.texture = reinterpret_cast<void*>(texture->nativeTexture().object);
        vf.crop = capture::Rect{0, 0, width, height};
        if (!video->submit(vf)) throw std::runtime_error("the encoder refused frame " + std::to_string(k));
        ++written;

        // Sound for the same span, sample-exact so frames and samples never drift apart.
        if (audio != nullptr) {
            const std::int64_t s0 = k * kRate / options.fps;
            const std::int64_t s1 = (k + 1) * kRate / options.fps;
            const auto n = static_cast<std::size_t>(s1 - s0);
            mix.resize(n * kChannels);
            mixer.mix(mix.data(), static_cast<int>(n));
            capture::AudioPacket p;
            p.samples = mix.data();
            p.frames = static_cast<int>(n);
            p.timestampNs = s0 * 1'000'000'000 / kRate;
            p.arrivalNs = p.timestampNs;
            p.devicePosition = static_cast<std::uint64_t>(s0);
            audio->submit(p);
        }

        if (progress) {
            ExportProgress pr;
            pr.frames = written;
            pr.totalFrames = totalFrames;
            pr.elapsedS = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
            progress(pr);
        }
    }

    const std::int64_t endFileNs = written * 1'000'000'000 / options.fps;
    if (video != nullptr) {
        result.encoder = video->stats().encoderName;
        recording->finish(endFileNs);
        recording.reset();
    } else if (gifWriter != nullptr) {
        result.encoder = "gif";
        gifWriter->finish();
        gifWriter.reset();
    } else {
        result.encoder = extension.substr(1);
    }
    // The compositor's GPU resources go before the device they live on.
    accumulator.reset();
    shapeRenderer.reset();
    captionRenderer.reset();
    compositor.reset();
    target.reset();
    pass.reset();
    texture.reset();
    rhi.reset();

    result.frames = written;
    result.durationS = static_cast<double>(endFileNs) / 1e9;
    result.elapsedS = std::chrono::duration<double>(std::chrono::steady_clock::now() - wallStart).count();
    return result;
#endif
}

} // namespace camawesome::render
