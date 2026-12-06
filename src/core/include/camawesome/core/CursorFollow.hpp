// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace camawesome::core {

// A crop that follows the cursor, like a camera operator: for a vertical or square export cut from the 16:9
// canvas. The crop holds still while the cursor moves about its middle (the dead zone), then glides after
// it once it nears an edge, easing in over about kSeconds, and never shows past the canvas's edges.
// Positions are fractions of the canvas, 0 to 1, as render::stageRect's focus takes them.
struct CursorFollow {
    // What share of the canvas the frame shows across and down (1: all of it, so nothing to follow).
    double visibleX = 1;
    double visibleY = 1;
    // The middle of the crop now.
    double x = 0.5;
    double y = 0.5;

    static constexpr double kDeadZone = 0.25; // of the visible span, each side of the middle
    static constexpr double kSeconds = 0.4;   // how fast the crop catches up

    // Moves the crop towards the cursor at (cursorX, cursorY) for the moment tNs. Call in time order; the
    // first call puts the crop on the cursor at once.
    void update(double cursorX, double cursorY, std::int64_t tNs)
    {
        const double dt = started_ ? std::max(0.0, static_cast<double>(tNs - lastNs_) / 1e9) : 0;
        const double ease = 1 - std::exp(-dt / kSeconds);
        x = step(x, cursorX, visibleX, ease);
        y = step(y, cursorY, visibleY, ease);
        started_ = true;
        lastNs_ = tNs;
    }

private:
    [[nodiscard]] double step(double now, double cursor, double visible, double ease) const
    {
        if (visible >= 1) return 0.5;
        const double half = visible / 2;
        if (!started_) return std::clamp(cursor, half, 1 - half);
        const double dead = kDeadZone * visible;
        double wanted = now;
        if (cursor > now + dead) wanted = cursor - dead;
        if (cursor < now - dead) wanted = cursor + dead;
        return std::clamp(now + (wanted - now) * ease, half, 1 - half);
    }

    bool started_ = false;
    std::int64_t lastNs_ = 0;
};

} // namespace camawesome::core
