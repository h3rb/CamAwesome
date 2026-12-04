// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// Export: the preview's compositor on a headless GPU device, straight into the hardware encoder.
#include "camawesome/render/Exporter.hpp"

#include "camawesome/media/AudioReader.hpp"
#include "camawesome/media/Limiter.hpp"
#include "camawesome/media/FrameSource.hpp"
#include "camawesome/media/Recording.hpp"
#include "camawesome/media/VideoDecoder.hpp"
#include "camawesome/render/Compositor.hpp"
#include "camawesome/render/Layout.hpp"
#include "camawesome/render/ShapeRenderer.hpp"

#include "camawesome/plugins/CursorShapes.hpp"
#include "camawesome/plugins/CaptionShapes.hpp"
#include "camawesome/plugins/Plugin.hpp"

#include <rhi/qrhi.h>

#include <algorithm>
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
    const std::int64_t st = clip.inNs + (t - clip.startNs);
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

// An audio clip being mixed.
struct AudioState {
    std::unique_ptr<media::AudioReader> reader;
    bool done = false;
};

std::int64_t toSamples(std::int64_t ns)
{
    return static_cast<std::int64_t>(std::llround(static_cast<double>(ns) * kRate / 1e9));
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
    std::int64_t endNs = options.toNs;
    if (endNs < 0) {
        endNs = 0;
        for (const auto& c : clips) endNs = std::max(endNs, c.startNs + c.durationNs);
    }
    const std::int64_t spanNs = endNs - options.fromNs;
    if (spanNs <= 0) throw std::runtime_error("nothing to export: the timeline is empty");
    const std::int64_t totalFrames = std::max<std::int64_t>(1, (spanNs * options.fps + 999'999'999) / 1'000'000'000);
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
    std::vector<plugins::Shape> captionShapes;
    for (std::size_t i = 0; i < clips.size(); ++i) {
        const auto& c = clips[i];
        if (c.durationNs <= 0 || c.startNs + c.durationNs <= options.fromNs || c.startNs >= endNs) continue;
        if (c.plugin == "zoom") continue; // zooms come in options.zooms
        if (c.plugin == "caption") {
            captionClips.push_back(i);
            continue;
        }
        if (!c.plugin.empty()) {
            auto& plugin = loadedPlugins[c.plugin];
            if (!plugin) {
                if (options.pluginsDir.empty()) throw std::runtime_error("no plugins folder for " + c.plugin);
                plugin = plugins::Plugin::loadFolder(std::filesystem::path(std::u8string(options.pluginsDir.begin(), options.pluginsDir.end())) / c.plugin);
            }
            overlays.push_back({i, plugin.get(), plugin->addInstance(c.paramsJson)});
            continue;
        }
        if (c.video) videoClips.push_back(i);
        if (c.audio && options.audio) audioClips.push_back(i);
    }
    // Recorded cursors, one parsed log per file. A log that cannot be read leaves its clip without one.
    std::map<std::string, std::shared_ptr<const core::CursorPath>> cursorPaths;
    std::map<std::size_t, std::shared_ptr<const core::CursorPath>> clipCursors;
    for (std::size_t i : videoClips) {
        const auto& c = clips[i];
        if (c.cursorLog.empty() || !c.cursor.show) continue;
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
        if (it->second != nullptr && !it->second->empty()) clipCursors[i] = it->second;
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

    auto recording = media::createRecording(options.path);
    media::EncoderOptions eo;
    eo.width = width;
    eo.height = height;
    eo.fps = options.fps;
    eo.codec = options.codec;
    eo.encoder = options.encoder;
    eo.bitrate = options.bitrate;
    eo.title = "Video";
    eo.offline = true;
    media::VideoEncoder& video = recording->addVideo(eo, device.get());
    media::AudioTrackEncoder* audio = nullptr;
    if (!audioClips.empty()) {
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

    std::map<std::size_t, VideoState> videoStates;
    std::map<std::size_t, AudioState> audioStates;
    std::vector<Layer> layers;
    std::vector<float> mix;
    media::Limiter limiter(kRate, kChannels); // clips summed over full scale are turned down, not clipped
    std::vector<float> part;
    ExportResult result;
    result.path = options.path;
    result.backend = rhi->backendName();
    std::int64_t written = 0;

    for (std::int64_t k = 0; k < totalFrames; ++k) {
        if (cancel != nullptr && cancel->load()) {
            result.cancelled = true;
            break;
        }
        const std::int64_t frameNs = k * 1'000'000'000 / options.fps;
        const std::int64_t t = options.fromNs + frameNs;

        // Picture.
        layers.clear();
        for (std::size_t i : videoClips) {
            const auto& c = clips[i];
            auto& s = videoStates[i];
            if (s.done) continue;
            if (t >= c.startNs + c.durationNs) { // past its end: free the decoder
                s = VideoState{};
                s.done = true;
                continue;
            }
            if (t < c.startNs) continue;
            Layer l = placeTrack(static_cast<std::size_t>(std::max(c.track, 0)), QSizeF(width, height));
            l.frame = frameAt(c, s, t);
            if (l.frame != nullptr) layers.push_back(std::move(l));
        }
        shapes.clear();
        // Cursors over their recordings, under the callouts.
        for (const auto& [i, path] : clipCursors) {
            const auto& c = clips[i];
            if (t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const core::Micros rt = (c.inNs + (t - c.startNs)) / 1000;
            const QRectF r = placeTrack(static_cast<std::size_t>(std::max(c.track, 0)), QSizeF(core::kCanvasWidth, core::kCanvasHeight)).rect;
            plugins::appendCursorShapes(shapes, core::cursorAt(*path, rt, c.cursor.smooth), core::clickRingsAt(*path, rt), c.cursor,
                                        static_cast<float>(r.x()), static_cast<float>(r.y()), static_cast<float>(r.width()),
                                        static_cast<float>(r.height()));
        }
        for (const auto& o : overlays) {
            const auto& c = clips[o.clip];
            if (t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const double animation = static_cast<double>(t - c.startNs + c.inNs) / 1e9;
            if (!o.plugin->render(o.instance, animation, shapes)) {
                throw std::runtime_error(c.plugin + " failed at " + std::to_string(static_cast<double>(t) / 1e9) + " s: " +
                                         o.plugin->lastError());
            }
        }
        captionShapes.clear();
        for (std::size_t i : captionClips) {
            const auto& c = clips[i];
            if (t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const core::Json captionParams = core::Json::parse(c.paramsJson, nullptr, false);
            if (captionParams.is_object()) plugins::appendCaptionShapes(captionShapes, captionParams.value("text", std::string()));
        }
        // Zoom: the part of the canvas on screen fills the frame, callouts included.
        QRectF canvasRect(0, 0, width, height);
        core::ZoomMap zoom;
        zoom.unit = static_cast<double>(width) / core::kCanvasWidth;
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
        compositor->prepare(updates, target.get(), layers);
        shapeRenderer->prepare(updates, target.get(), shapes, canvasRect);
        captionRenderer->prepare(updates, target.get(), captionShapes, QRectF(0, 0, width, height));
        cb->beginPass(target.get(), QColor(0, 0, 0), {1.0f, 0}, updates);
        compositor->draw(cb, size);
        shapeRenderer->draw(cb, size);
        captionRenderer->draw(cb, size);
        cb->endPass();
        rhi->endOffscreenFrame();

        capture::VideoFrame vf;
        vf.timestampNs = frameNs;
        vf.index = static_cast<std::uint64_t>(k);
        vf.width = width;
        vf.height = height;
        vf.kind = capture::NativeKind::D3D11Texture;
        vf.texture = reinterpret_cast<void*>(texture->nativeTexture().object);
        vf.crop = capture::Rect{0, 0, width, height};
        if (!video.submit(vf)) throw std::runtime_error("the encoder refused frame " + std::to_string(k));
        ++written;

        // Sound for the same span, sample-exact so frames and samples never drift apart.
        if (audio != nullptr) {
            const std::int64_t s0 = k * kRate / options.fps;
            const std::int64_t s1 = (k + 1) * kRate / options.fps;
            const auto n = static_cast<std::size_t>(s1 - s0);
            mix.assign(n * kChannels, 0.0f);
            const std::int64_t fromS = toSamples(options.fromNs);
            for (std::size_t i : audioClips) {
                const auto& c = clips[i];
                auto& st = audioStates[i];
                if (st.done) continue;
                const std::int64_t cs = toSamples(c.startNs) - fromS;
                const std::int64_t ce = cs + toSamples(c.durationNs);
                const std::int64_t a = std::max(s0, cs);
                const std::int64_t b = std::min(s1, ce);
                if (s0 >= ce) {
                    st = AudioState{};
                    st.done = true;
                    continue;
                }
                if (a >= b) continue;
                if (!st.reader) {
                    st.reader = media::AudioReader::open(c.path, kRate, kChannels);
                    st.reader->seek(c.inNs + (a - cs) * 1'000'000'000 / kRate);
                }
                part.resize(static_cast<std::size_t>(b - a) * kChannels);
                st.reader->read(part.data(), static_cast<int>(b - a));
                const std::size_t off = static_cast<std::size_t>(a - s0) * kChannels;
                const double fadeIn = static_cast<double>(toSamples(c.fadeInNs));
                const double fadeOut = static_cast<double>(toSamples(c.fadeOutNs));
                for (std::int64_t s = a; s < b; ++s) {
                    // Gain at this sample: the volume, times the fades (linear in amplitude).
                    double g = c.volume;
                    const double sinceStart = static_cast<double>(s - cs);
                    const double toEnd = static_cast<double>(ce - s);
                    if (fadeIn > 0 && sinceStart < fadeIn) g *= sinceStart / fadeIn;
                    if (fadeOut > 0 && toEnd < fadeOut) g *= toEnd / fadeOut;
                    const auto from = static_cast<std::size_t>(s - a) * kChannels;
                    for (std::size_t ch = 0; ch < static_cast<std::size_t>(kChannels); ++ch) {
                        mix[off + from + ch] += static_cast<float>(part[from + ch] * g);
                    }
                }
            }
            limiter.process(mix.data(), n);
            for (float& v : mix) v = std::clamp(v, -1.0f, 1.0f);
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

    result.encoder = video.stats().encoderName;
    const std::int64_t endFileNs = written * 1'000'000'000 / options.fps;
    recording->finish(endFileNs);
    recording.reset();
    // The compositor's GPU resources go before the device they live on.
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
