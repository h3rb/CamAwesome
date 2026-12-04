// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PreviewItem.hpp"

#include "camawesome/render/Layout.hpp"

#include "camawesome/plugins/CursorShapes.hpp"
#include "camawesome/plugins/CaptionShapes.hpp"
#include "camawesome/plugins/Plugin.hpp"
#include "camawesome/render/Compositor.hpp"
#include "camawesome/render/ShapeRenderer.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <QQuickWindow>
#include <QScreen>
#include <rhi/qrhi.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>

namespace camawesome::app {

namespace {

std::int64_t toNs(PreviewItem::Clock::duration d)
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();
}

// The parameters of callout `i` of `count`: spread over the canvas, each pointing somewhere nearby and
// popping in at its own time in the first two seconds. Seeded, so every run draws the same scene.
std::string calloutParams(int i, std::mt19937& rng)
{
    std::uniform_real_distribution<double> x(180, 1740), y(80, 1000), off(-220, 220);
    static constexpr std::array<const char*, 6> labels = {"Click here", "Save", "New layer", "Export", "Zoom", "Undo"};
    static constexpr std::array<const char*, 5> colors = {"#ffcc33", "#5ec8ff", "#ff7a7a", "#8ef08a", "#d3a6ff"};
    const double cx = x(rng), cy = y(rng);
    QJsonObject o;
    o[QStringLiteral("text")] = QString::fromLatin1(labels[static_cast<std::size_t>(i) % labels.size()]);
    o[QStringLiteral("x")] = cx;
    o[QStringLiteral("y")] = cy;
    o[QStringLiteral("targetX")] = std::clamp(cx + off(rng), 0.0, 1920.0);
    o[QStringLiteral("targetY")] = std::clamp(cy + off(rng), 0.0, 1080.0);
    o[QStringLiteral("color")] = QString::fromLatin1(colors[static_cast<std::size_t>(i) % colors.size()]);
    o[QStringLiteral("size")] = 24 + (i % 4) * 6;
    return QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
}

} // namespace

class PreviewRenderer : public QQuickRhiItemRenderer {
public:
    void initialize(QRhiCommandBuffer*) override
    {
        if (compositor_ == nullptr || compositorRhi_ != rhi()) {
            compositor_ = std::make_unique<render::Compositor>(rhi());
            shapes_ = std::make_unique<render::ShapeRenderer>(rhi());
            captionRenderer_ = std::make_unique<render::ShapeRenderer>(rhi());
            compositorRhi_ = rhi();
        }
    }

    void synchronize(QQuickRhiItem* rhiItem) override
    {
        auto* item = static_cast<PreviewItem*>(rhiItem);
        // Playback time starts at the first refresh after play(), so later refreshes land on whole periods.
        if (item->playStartPending_) {
            item->baseTime_ = PreviewItem::Clock::now();
            item->playStartPending_ = false;
        }
        const std::int64_t t = item->playheadNs();
        const QSize px = renderTarget() != nullptr ? renderTarget()->pixelSize() : QSize(1, 1);
        // Letterbox a 16:9 canvas into the item.
        QSizeF canvas(px.width(), px.width() * 9.0 / 16.0);
        if (canvas.height() > px.height()) canvas = QSizeF(px.height() * 16.0 / 9.0, px.height());
        const QPointF origin((px.width() - canvas.width()) / 2, (px.height() - canvas.height()) / 2);

        layers_.clear();
        bool allCover = !item->tracks_.empty();
        std::lock_guard lock(item->logMutex);
        auto& log = item->log;
        ++log.syncs;
        if (item->playing_) ++log.playingSyncs;
        log.distinctFrames.resize(item->tracks_.size());
        lastShown_.resize(item->tracks_.size());
        // The frames on screen when a jump started, to tell when every track first shows something new.
        if (item->seekId_ != seenSeekId_) {
            seenSeekId_ = item->seekId_;
            beforeSeek_ = lastShown_;
        }
        bool allResponded = !item->tracks_.empty();
        for (std::size_t i = 0; i < item->tracks_.size(); ++i) {
            // A clip off the playhead draws nothing; its source waits on its first (or last) frame.
            if (!item->showing(i, t)) continue;
            const std::int64_t st = item->sourceTime(i, t);
            render::Layer l = render::placeTrack(static_cast<std::size_t>(item->placements_[i].track), canvas, origin);
            l.frame = item->tracks_[i]->frameAt(st);
            const bool current = l.frame != nullptr && media::covers(*l.frame, st);
            allCover = allCover && current;
            allResponded = allResponded && l.frame != nullptr &&
                           (current || i >= beforeSeek_.size() || l.frame != beforeSeek_[i]);
            if (item->playing_) {
                if (!current) ++log.notCovered;
                if (l.frame != nullptr && l.frame != lastShown_[i]) ++log.distinctFrames[i];
            }
            lastShown_[i] = l.frame;
            layers_.push_back(std::move(l));
        }
        if (!item->playing_ && log.seekFirstId != item->seekId_ && allResponded) {
            log.seekFirstId = item->seekId_;
            log.firstSwapPending = true;
        }
        if (!item->playing_ && log.seekShownId != item->seekId_ && allCover) {
            log.seekShownId = item->seekId_;
            log.seekShownSync = PreviewItem::Clock::now();
            log.swapPending = true;
        }
        runPlugins(item, t, log);
        addCursors(item, t);
        canvas_ = QRectF(origin, canvas);
        wholeCanvas_ = canvas_;
        captionShapes_.clear();
        for (const auto& c : item->captionClips_)
            if (t >= c.startNs && t < c.endNs) plugins::appendCaptionShapes(captionShapes_, c.text);
        // Zoom: the view fills the letterboxed canvas, callouts included, and nothing spills past it.
        clip_ = canvas_.toAlignedRect();
        core::ZoomMap zoom;
        zoom.left = origin.x();
        zoom.top = origin.y();
        zoom.unit = canvas.width() / core::kCanvasWidth;
        zoom.view = core::zoomViewAt(item->zoomRegions_, t);
        if (!zoom.view.whole()) {
            const auto map = [&zoom](const QRectF& r) {
                return QRectF(QPointF(zoom.mapX(r.left()), zoom.mapY(r.top())), QPointF(zoom.mapX(r.right()), zoom.mapY(r.bottom())));
            };
            for (auto& l : layers_) l.rect = map(l.rect);
            canvas_ = map(canvas_);
        }
        log.uploadedFrames = compositor_ != nullptr ? compositor_->uploadedFrames() : 0;
        log.uploadedBytes = compositor_ != nullptr ? compositor_->uploadedBytes() : 0;
    }

    void render(QRhiCommandBuffer* cb) override
    {
        QRhiResourceUpdateBatch* updates = rhi()->nextResourceUpdateBatch();
        compositor_->setClip(clip_);
        shapes_->setClip(clip_);
        compositor_->prepare(updates, renderTarget(), layers_);
        shapes_->prepare(updates, renderTarget(), shapeList_, canvas_);
        captionRenderer_->setClip(clip_);
        captionRenderer_->prepare(updates, renderTarget(), captionShapes_, wholeCanvas_);
        cb->beginPass(renderTarget(), QColor(18, 18, 20), {1.0f, 0}, updates);
        compositor_->draw(cb, renderTarget()->pixelSize());
        shapes_->draw(cb, renderTarget()->pixelSize());
        captionRenderer_->draw(cb, renderTarget()->pixelSize());
        cb->endPass();
    }

private:
    // Plugins live on the render thread: they are created and called here only, while the GUI thread
    // waits in synchronize, so a script always runs on the thread whose stack its interpreter measures.
    void runPlugins(PreviewItem* item, std::int64_t t, PreviewItem::RenderLog& log)
    {
        // The bench's callouts and the project's callout clips share one plugin; any change reloads it with
        // fresh instances (the plugin has no way to drop one).
        if (item->callouts_ != calloutCount_ || item->overlaysVersion_ != seenOverlays_) {
            calloutCount_ = item->callouts_;
            seenOverlays_ = item->overlaysVersion_;
            callout_.reset();
            instances_.clear();
            if (calloutCount_ > 0 || !item->overlays_.isEmpty()) {
                const QString folder = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins/callout"));
                try {
                    callout_ = plugins::Plugin::loadFolder(folder.toStdWString());
                    std::mt19937 rng(5);
                    std::uniform_real_distribution<double> start(0, 2);
                    for (int i = 0; i < calloutCount_; ++i) {
                        instances_.push_back({callout_->addInstance(calloutParams(i, rng)), start(rng)});
                    }
                    for (const QVariant& v : item->overlays_) {
                        const QVariantMap o = v.toMap();
                        if (o.value(QStringLiteral("plugin")).toString() != QStringLiteral("callout")) continue;
                        const QByteArray params = QJsonDocument(QJsonObject::fromVariantMap(o.value(QStringLiteral("params")).toMap()))
                                                      .toJson(QJsonDocument::Compact);
                        const double begin = o.value(QStringLiteral("start")).toDouble();
                        Instance inst{callout_->addInstance(params.toStdString()), begin};
                        inst.endSeconds = begin + o.value(QStringLiteral("duration")).toDouble();
                        inst.inSeconds = o.value(QStringLiteral("in")).toDouble();
                        instances_.push_back(inst);
                    }
                } catch (const std::exception& e) {
                    log.pluginError = e.what();
                    callout_.reset();
                }
            }
        }
        shapeList_.clear();
        if (callout_ == nullptr) return;
        const double seconds = static_cast<double>(t) / 1e9;
        const auto start = std::chrono::steady_clock::now();
        for (const auto& inst : instances_) {
            if (seconds < inst.startSeconds || seconds >= inst.endSeconds) continue; // a clip off the playhead
            if (!callout_->render(inst.id, seconds - inst.startSeconds + inst.inSeconds, shapeList_)) {
                ++log.pluginFailures;
                log.pluginError = callout_->lastError();
            }
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        if (item->playing_) {
            ++log.pluginSyncs;
            log.pluginMs += ms;
            log.pluginMaxMs = std::max(log.pluginMaxMs, ms);
        }
        log.shapes = shapeList_.size();
        if (shapes_ != nullptr) log.shapeDrawCalls = shapes_->lastDrawCalls();
    }

    // Recorded cursors, under the callouts.
    void addCursors(PreviewItem* item, std::int64_t t)
    {
        cursorShapes_.clear();
        for (const auto& c : item->cursorClips_) {
            if (!c.style.show || t < c.startNs || t >= c.startNs + c.durationNs) continue;
            const core::Micros rt = (c.inNs + (t - c.startNs)) / 1000;
            const QRectF r = render::placeTrack(static_cast<std::size_t>(std::max(c.track, 0)), QSizeF(core::kCanvasWidth, core::kCanvasHeight)).rect;
            plugins::appendCursorShapes(cursorShapes_, core::cursorAt(*c.path, rt, c.style.smooth), core::clickRingsAt(*c.path, rt), c.style,
                                        static_cast<float>(r.x()), static_cast<float>(r.y()), static_cast<float>(r.width()),
                                        static_cast<float>(r.height()));
        }
        if (!cursorShapes_.empty()) shapeList_.insert(shapeList_.begin(), cursorShapes_.begin(), cursorShapes_.end());
    }

    struct Instance {
        int id;
        double startSeconds;
        double endSeconds = std::numeric_limits<double>::infinity(); // the bench's callouts never end
        double inSeconds = 0;
    };
    std::unique_ptr<render::ShapeRenderer> shapes_;
    std::unique_ptr<render::ShapeRenderer> captionRenderer_; // captions: on the whole canvas, never zoomed
    std::vector<plugins::Shape> captionShapes_;
    QRectF wholeCanvas_;
    std::unique_ptr<plugins::Plugin> callout_;
    std::vector<Instance> instances_;
    int calloutCount_ = 0;
    int seenOverlays_ = 0;
    std::vector<plugins::Shape> shapeList_;
    std::vector<plugins::Shape> cursorShapes_;
    QRectF canvas_;
    QRect clip_;
    std::unique_ptr<render::Compositor> compositor_;
    QRhi* compositorRhi_ = nullptr;
    std::vector<render::Layer> layers_;
    std::vector<std::shared_ptr<const media::DecodedFrame>> lastShown_;
    std::vector<std::shared_ptr<const media::DecodedFrame>> beforeSeek_;
    std::uint64_t seenSeekId_ = 0;
};

PreviewItem::PreviewItem(QQuickItem* parent) : QQuickRhiItem(parent)
{
    connect(this, &QQuickItem::windowChanged, this, [this](QQuickWindow* w) {
        if (w == nullptr) return;
        // Once per presented frame, back on the GUI thread: advance the playhead and ask for the next frame.
        // (An update() from afterAnimating does not schedule another frame with the threaded render loop.)
        connect(w, &QQuickWindow::frameSwapped, this, &PreviewItem::onFrame, Qt::QueuedConnection);
        // Emitted on the render thread after each frame is presented.
        connect(
            w, &QQuickWindow::frameSwapped, this,
            [this] {
                const auto now = Clock::now();
                std::lock_guard lock(logMutex);
                log.swaps.push_back(now);
                if (log.firstSwapPending) {
                    log.seekFirstSwap = now;
                    log.firstSwapPending = false;
                }
                if (log.swapPending) {
                    log.seekShownSwap = now;
                    log.swapPending = false;
                }
            },
            Qt::DirectConnection);
    });
}

PreviewItem::~PreviewItem() = default;

QQuickRhiItemRenderer* PreviewItem::createRenderer()
{
    return new PreviewRenderer;
}

void PreviewItem::setSources(const QStringList& paths)
{
    if (paths == paths_ && clips_.isEmpty()) return;
    QVariantList clips;
    for (qsizetype i = 0; i < paths.size() && i < 4; ++i) {
        clips.append(QVariantMap{{QStringLiteral("id"), QStringLiteral("file%1").arg(i)},
                                 {QStringLiteral("path"), paths[i]},
                                 {QStringLiteral("track"), static_cast<int>(i)}});
    }
    setClips(clips);
    clips_.clear(); // whole files: report them through sources only
    paths_ = paths;
}

void PreviewItem::setZooms(const QVariantList& zooms)
{
    if (zooms == zooms_) return;
    zooms_ = zooms;
    zoomRegions_.clear();
    for (const QVariant& v : zooms) {
        const QVariantMap m = v.toMap();
        core::ZoomRegion z;
        z.startNs = static_cast<std::int64_t>(m.value(QStringLiteral("start")).toDouble() * 1e9);
        z.endNs = z.startNs + static_cast<std::int64_t>(m.value(QStringLiteral("duration")).toDouble() * 1e9);
        z.scale = m.value(QStringLiteral("scale"), 2.0).toDouble();
        z.x = m.value(QStringLiteral("x"), core::kCanvasWidth / 2).toDouble();
        z.y = m.value(QStringLiteral("y"), core::kCanvasHeight / 2).toDouble();
        z.ease = m.value(QStringLiteral("ease"), 0.4).toDouble();
        zoomRegions_.push_back(z);
    }
    emit zoomsChanged();
    update();
}

void PreviewItem::setCursors(const QVariantList& cursors)
{
    if (cursors == cursors_) return;
    cursors_ = cursors;
    cursorClips_.clear();
    const auto ns = [](const QVariant& v) { return static_cast<std::int64_t>(std::llround(v.toDouble() * 1e9)); };
    for (const QVariant& v : cursors) {
        const QVariantMap m = v.toMap();
        const QString logPath = m.value(QStringLiteral("log")).toString();
        auto [it, fresh] = cursorLogs_.try_emplace(logPath);
        if (fresh) {
            QFile f(logPath);
            try {
                if (f.open(QIODevice::ReadOnly)) it->second = std::make_shared<const core::CursorPath>(core::parseCursorPath(f.readAll().toStdString()));
            } catch (const std::exception&) {
                // Not an input log: no cursor for it.
            }
        }
        if (it->second == nullptr || it->second->empty()) continue;
        CursorClip c;
        c.path = it->second;
        c.track = m.value(QStringLiteral("track")).toInt();
        c.startNs = ns(m.value(QStringLiteral("start")));
        c.inNs = ns(m.value(QStringLiteral("in")));
        c.durationNs = ns(m.value(QStringLiteral("duration")));
        c.style.show = m.value(QStringLiteral("show"), true).toBool();
        c.style.scale = m.value(QStringLiteral("scale"), 1.0).toDouble();
        c.style.smooth = m.value(QStringLiteral("smooth"), 0.0).toDouble();
        c.style.rings = m.value(QStringLiteral("clickRings"), true).toBool();
        cursorClips_.push_back(std::move(c));
    }
    emit cursorsChanged();
    update();
}

void PreviewItem::setCaptions(const QVariantList& captions)
{
    if (captions == captions_) return;
    captions_ = captions;
    captionClips_.clear();
    for (const QVariant& v : captions) {
        const QVariantMap m = v.toMap();
        CaptionClip c;
        c.startNs = static_cast<std::int64_t>(std::llround(m.value(QStringLiteral("start")).toDouble() * 1e9));
        c.endNs = c.startNs + static_cast<std::int64_t>(std::llround(m.value(QStringLiteral("duration")).toDouble() * 1e9));
        c.text = m.value(QStringLiteral("text")).toString().toStdString();
        captionClips_.push_back(std::move(c));
    }
    emit captionsChanged();
    update();
}

void PreviewItem::setOverlays(const QVariantList& overlays)
{
    if (overlays == overlays_) return;
    overlays_ = overlays;
    ++overlaysVersion_;
    emit overlaysChanged();
    update();
}

void PreviewItem::setClips(const QVariantList& clips)
{
    if (clips == clips_ && !clips.isEmpty()) return;
    clips_ = clips;
    paths_.clear();
    for (const QVariant& c : clips) paths_ << c.toMap().value(QStringLiteral("path")).toString();
    openSources(true);
    emit sourcesChanged();
}

std::int64_t PreviewItem::sourceTime(std::size_t i, std::int64_t t) const
{
    const Placement& p = placements_[i];
    return std::clamp(t - p.startNs, std::int64_t{0}, std::max<std::int64_t>(p.durationNs - 1, 0)) + p.inNs;
}

bool PreviewItem::showing(std::size_t i, std::int64_t t) const
{
    const Placement& p = placements_[i];
    return t >= p.startNs && t < p.endNs();
}

void PreviewItem::setHardware(const QString& hw)
{
    if (hw == hardware_) return;
    hardware_ = hw;
    emit hardwareChanged();
    if (!paths_.isEmpty()) openSources(false);
}

void PreviewItem::openSources(bool reuse)
{
    pause();
    const auto toNsSeconds = [](const QVariant& v) { return static_cast<std::int64_t>(std::llround(v.toDouble() * 1e9)); };
    // The clips to show, back to front.
    struct Wanted {
        Placement place;
        QString path;
    };
    std::vector<Wanted> wanted;
    for (const QVariant& v : clips_) {
        const QVariantMap c = v.toMap();
        Wanted w;
        w.path = c.value(QStringLiteral("path")).toString();
        w.place.key = c.value(QStringLiteral("id")).toString() + QLatin1Char('|') + w.path;
        w.place.track = std::clamp(c.value(QStringLiteral("track")).toInt(), 0, 3);
        w.place.startNs = toNsSeconds(c.value(QStringLiteral("start")));
        w.place.inNs = toNsSeconds(c.value(QStringLiteral("in")));
        w.place.durationNs = toNsSeconds(c.value(QStringLiteral("duration")));
        wanted.push_back(std::move(w));
    }
    std::stable_sort(wanted.begin(), wanted.end(), [](const Wanted& a, const Wanted& b) { return a.place.track < b.place.track; });

    std::vector<std::unique_ptr<media::FrameSource>> old = std::move(tracks_);
    std::vector<Placement> oldPlaces = std::move(placements_);
    tracks_.clear();
    placements_.clear();
    durationNs_ = 0;
    QStringList notes;
    for (Wanted& w : wanted) {
        if (tracks_.size() == kMaxSources) {
            notes << QStringLiteral("Showing the first %1 clips; the preview decodes at most that many at once.").arg(kMaxSources);
            break;
        }
        std::unique_ptr<media::FrameSource> source;
        for (std::size_t i = 0; reuse && i < old.size(); ++i) {
            if (old[i] != nullptr && oldPlaces[i].key == w.place.key) {
                source = std::move(old[i]);
                break;
            }
        }
        if (source == nullptr) {
            try {
                media::DecoderOptions opts;
                opts.hardware = hardware_.toStdString();
                // Software decoding threads per track (0: FFmpeg picks); a tuning knob for the bench.
                opts.threads = qEnvironmentVariableIntValue("CAMAWESOME_DECODE_THREADS");
                source = std::make_unique<media::FrameSource>(media::VideoDecoder::open(w.path.toStdString(), opts));
            } catch (const std::exception& e) {
                notes << QString::fromUtf8(e.what());
                continue;
            }
        }
        if (w.place.durationNs <= 0) w.place.durationNs = std::max<std::int64_t>(source->info().durationNs - w.place.inNs, 1);
        durationNs_ = std::max(durationNs_, w.place.endNs());
        notes << QStringLiteral("%1: %2x%3 %4 fps, %5")
                     .arg(w.path.section(QLatin1Char('/'), -1).section(QLatin1Char('\\'), -1))
                     .arg(source->info().width)
                     .arg(source->info().height)
                     .arg(source->info().frameRate, 0, 'f', 2)
                     .arg(QString::fromStdString(source->describe()));
        tracks_.push_back(std::move(source));
        placements_.push_back(w.place);
    }
    notes.removeDuplicates();
    status_ = notes.join(QLatin1Char('\n'));
    emit statusChanged();
    // Old sources stop their decoders here, after the new ones have started.
    old.clear();
    seek(static_cast<double>(std::min(basePosNs_, durationNs_)) / 1e9);
}

void PreviewItem::setCallouts(int n)
{
    n = std::clamp(n, 0, 500);
    if (n == callouts_) return;
    callouts_ = n;
    emit calloutsChanged();
    update();
}

double PreviewItem::frameRate() const
{
    return tracks_.empty() ? 60.0 : tracks_.front()->info().frameRate;
}

std::int64_t PreviewItem::playheadNs() const
{
    if (!playing_ || playStartPending_) return basePosNs_;
    std::int64_t elapsed = toNs(Clock::now() - baseTime_);
    // Advance in whole display refreshes: the time each refresh samples then steps evenly, so render-thread
    // jitter cannot flip between two frames at a frame boundary (a skip followed by a repeat).
    if (refreshNs_ > 0) elapsed = (elapsed + refreshNs_ / 2) / refreshNs_ * refreshNs_;
    return std::min(durationNs_, basePosNs_ + elapsed);
}

double PreviewItem::position() const
{
    return static_cast<double>(playheadNs()) / 1e9;
}

double PreviewItem::duration() const
{
    return static_cast<double>(durationNs_) / 1e9;
}

void PreviewItem::play()
{
    if (playing_ || tracks_.empty()) return;
    const auto frameNs = static_cast<std::int64_t>(1e9 / frameRate());
    if (basePosNs_ >= durationNs_ - frameNs) basePosNs_ = 0;
    // Start in the middle of the current frame, so whole-refresh steps sample frames away from their edges.
    basePosNs_ = basePosNs_ / frameNs * frameNs + frameNs / 2;
    const double hz = window() != nullptr && window()->screen() != nullptr ? window()->screen()->refreshRate() : 0;
    refreshNs_ = hz >= 23 ? static_cast<std::int64_t>(1e9 / hz) : 0;
    for (std::size_t i = 0; i < tracks_.size(); ++i) tracks_[i]->play(sourceTime(i, basePosNs_));
    baseTime_ = Clock::now();
    playStartPending_ = true;
    playing_ = true;
    emit playingChanged();
    update();
}

void PreviewItem::pause()
{
    if (!playing_) return;
    basePosNs_ = playheadNs();
    playing_ = false;
    for (auto& t : tracks_) t->pause();
    emit playingChanged();
    emit positionChanged();
}

void PreviewItem::seek(double seconds)
{
    const auto t = std::clamp(static_cast<std::int64_t>(seconds * 1e9), std::int64_t{0}, std::max<std::int64_t>(durationNs_ - 1, 0));
    if (playing_) {
        basePosNs_ = t;
        baseTime_ = Clock::now();
        playStartPending_ = true;
        for (std::size_t i = 0; i < tracks_.size(); ++i) tracks_[i]->play(sourceTime(i, t));
    } else {
        basePosNs_ = t;
        ++seekId_;
        for (std::size_t i = 0; i < tracks_.size(); ++i) tracks_[i]->seek(sourceTime(i, t));
    }
    emit positionChanged();
    update();
}

void PreviewItem::stepFrames(int count)
{
    pause();
    const double step = 1.0 / frameRate();
    // Aim at the middle of the frame so rounding never lands on the previous one.
    const double frame = std::floor(static_cast<double>(basePosNs_) / 1e9 / step) + count;
    seek((frame + 0.5) * step);
}

void PreviewItem::onFrame()
{
    if (playing_) {
        if (playheadNs() >= durationNs_) {
            pause();
        }
        emit positionChanged();
        update();
        return;
    }
    // Paused: keep presenting until every track shows the frame it was asked for.
    bool waiting = false;
    {
        std::lock_guard lock(logMutex);
        waiting = log.seekShownId != seekId_ || log.swapPending;
    }
    if (waiting) update();
}

void PreviewItem::resetLog()
{
    std::lock_guard lock(logMutex);
    const auto seekShown = log.seekShownId;
    const auto seekFirst = log.seekFirstId;
    log = RenderLog{};
    log.seekShownId = seekShown;
    log.seekFirstId = seekFirst;
}

} // namespace camawesome::app
