// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/Timeline.hpp"

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

namespace camawesome::core {

// Zooms are clips on the zoom track (plugin "zoom"). Each one shows part of the canvas, eased in from the
// whole picture at its start and back out at its end. The preview and the export both draw through
// zoomViewAt(), so they always agree.

struct ZoomRegion {
    std::int64_t startNs = 0;
    std::int64_t endNs = 0;
    double scale = 2;   // 1: the whole canvas
    double x = 960;     // the point zoomed on, canvas units
    double y = 540;
    double ease = 0.4;  // seconds zooming in at the start and out at the end
};

// The part of the canvas on screen, canvas units.
struct ZoomView {
    double x = 0;
    double y = 0;
    double w = kCanvasWidth;
    double h = kCanvasHeight;
    [[nodiscard]] bool whole() const { return w >= kCanvasWidth && h >= kCanvasHeight; }
};

// The zoom clips of a project, in time order.
inline std::vector<ZoomRegion> zoomRegions(const Project& p)
{
    std::vector<ZoomRegion> out;
    for (const auto& t : p.tracks) {
        if (t.kind != "zoom" || t.hidden) continue;
        for (const auto& c : t.clips) {
            if (c.plugin != "zoom") continue;
            ZoomRegion z;
            z.startNs = c.start * 1000;
            z.endNs = c.end() * 1000;
            z.scale = c.params.value("scale", 2.0);
            z.x = c.params.value("x", kCanvasWidth / 2);
            z.y = c.params.value("y", kCanvasHeight / 2);
            z.ease = c.params.value("ease", 0.4);
            out.push_back(z);
        }
    }
    std::sort(out.begin(), out.end(), [](const ZoomRegion& a, const ZoomRegion& b) { return a.startNs < b.startNs; });
    return out;
}

// What is on screen at `tNs`: the whole canvas outside every zoom; inside one, its scale and point, eased
// (smoothstep) over `ease` seconds at each end. Two zooms that touch (the second starts where the first
// ends) pan straight from one to the other instead of zooming out and back in. The view never leaves the
// canvas, so a point near an edge is shown off-centre rather than with a border.
inline ZoomView zoomViewAt(std::span<const ZoomRegion> zooms, std::int64_t tNs)
{
    constexpr std::int64_t kTouch = 1'000'000; // 1 ms: zooms this close count as touching
    const auto smooth = [](double p) {
        p = std::clamp(p, 0.0, 1.0);
        return p * p * (3 - 2 * p);
    };
    ZoomView v;
    for (std::size_t i = 0; i < zooms.size(); ++i) {
        const ZoomRegion& z = zooms[i];
        if (tNs < z.startNs || tNs >= z.endNs || z.scale <= 1) continue;
        const ZoomRegion* prev = i > 0 && z.startNs - zooms[i - 1].endNs <= kTouch && zooms[i - 1].scale > 1 ? &zooms[i - 1] : nullptr;
        const bool nextTouches = i + 1 < zooms.size() && zooms[i + 1].startNs - z.endNs <= kTouch && zooms[i + 1].scale > 1;
        const double easeNs = z.ease * 1e9;
        const double in = easeNs > 0 ? smooth(static_cast<double>(tNs - z.startNs) / easeNs) : 1.0;
        // Easing out only toward the whole picture; into a touching zoom, that zoom's ease in pans instead.
        const double out = easeNs > 0 && !nextTouches ? smooth(static_cast<double>(z.endNs - tNs) / easeNs) : 1.0;
        // Where the ease in starts from: the whole picture, or the zoom before.
        const double fromScale = prev != nullptr ? prev->scale : 1.0;
        const double fromX = prev != nullptr ? prev->x : kCanvasWidth / 2;
        const double fromY = prev != nullptr ? prev->y : kCanvasHeight / 2;
        double scale = fromScale + (z.scale - fromScale) * in;
        double cx = fromX + (z.x - fromX) * in;
        double cy = fromY + (z.y - fromY) * in;
        // Then the ease out, toward the whole picture.
        scale = 1 + (scale - 1) * out;
        cx = kCanvasWidth / 2 + (cx - kCanvasWidth / 2) * out;
        cy = kCanvasHeight / 2 + (cy - kCanvasHeight / 2) * out;
        v.w = kCanvasWidth / scale;
        v.h = kCanvasHeight / scale;
        v.x = std::clamp(cx - v.w / 2, 0.0, kCanvasWidth - v.w);
        v.y = std::clamp(cy - v.h / 2, 0.0, kCanvasHeight - v.h);
        break;
    }
    return v;
}

// Maps a point on a canvas drawn at (left, top) with `unit` pixels per canvas unit, so the view fills it.
struct ZoomMap {
    double left = 0;
    double top = 0;
    double unit = 1;
    ZoomView view;
    [[nodiscard]] double k() const { return kCanvasWidth / view.w; }
    [[nodiscard]] double mapX(double px) const { return left + ((px - left) / unit - view.x) * k() * unit; }
    [[nodiscard]] double mapY(double py) const { return top + ((py - top) / unit - view.y) * k() * unit; }
};

} // namespace camawesome::core
