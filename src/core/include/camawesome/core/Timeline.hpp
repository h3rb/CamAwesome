// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/CommandBus.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace camawesome::core {

// Times are whole microseconds in the model. Command params and results use seconds (a JSON number),
// which is what people and agents write; the bus rounds them to the nearest microsecond.
using Micros = std::int64_t;

// A file the project uses. Probing it (duration, streams) is the caller's job: core reads no media.
struct Media {
    std::string id;
    std::string path;
    Micros duration = 0;
    bool video = true;
    bool audio = false;
};

// A stretch of one media file placed on a track: [start, start + duration) on the timeline shows
// [in, in + duration × speed) of the media.
struct Clip {
    std::string id;
    std::string media;  // empty for a plugin clip
    Micros start = 0;
    Micros in = 0;      // media: where in the file; plugin: the animation time at start
    Micros duration = 0;
    // A plugin clip (a callout) draws shapes instead of media. It lives on an "overlay" track.
    std::string plugin;
    Json params = Json::object();
    // Sound: turned down while the clips not ducked are heard (music under a voice-over). Saved only when on.
    bool duck = false;
    // Sound: a gain (1 is as recorded, 0 silent, up to 4) and fades from silence at the start and to silence
    // at the end. Saved only when changed.
    double volume = 1.0;
    Micros fadeIn = 0;
    Micros fadeOut = 0;
    // Noise removal: 0 off, up to 1 (strongest). Saved only when on.
    double denoise = 0;
    // Voice clarity (rumble out, mud down, presence up): 0 off, up to 1. Saved only when on.
    double clarity = 0;
    // Media clips: how fast the media plays, 2 being twice as fast (and half as long on the timeline).
    // Saved only when not 1.
    double speed = 1.0;
    // A freeze frame: shows the frame at `in` for its whole length, with no sound. Saved only when on.
    bool freeze = false;
    [[nodiscard]] Micros end() const { return start + duration; }
    // How much media `timeline` microseconds of this clip show.
    [[nodiscard]] Micros sourceSpan(Micros timeline) const
    {
        return freeze ? 0 : static_cast<Micros>(std::llround(static_cast<double>(timeline) * speed));
    }
    // The media time shown at timeline time t.
    [[nodiscard]] Micros sourceAt(Micros t) const { return in + sourceSpan(t - start); }
    // The end of the part of the media this clip shows.
    [[nodiscard]] Micros sourceEnd() const { return in + sourceSpan(duration); }
};

// Clips on a track never overlap and are kept sorted by start. Track 0 is drawn at the back.
struct Track {
    std::string id;
    // video, audio, overlay (plugin clips such as callouts, drawn above video) or zoom (zoom clips: the
    // part of the canvas shown, for the whole picture)
    std::string kind = "video";
    std::string name;
    bool hidden = false; // its pictures, callouts, captions or zooms are left out of the preview and the export
    bool muted = false;  // its clips' sound is left out
    std::vector<Clip> clips;
};

// A named point in time on the timeline ("Intro", "Demo"), to jump to and to export as chapters.
struct Marker {
    std::string id;
    Micros at = 0;
    std::string label;
};

// Canvas units: everything is placed on a 1920x1080 canvas whatever the output size (clips, callouts, zooms).
inline constexpr double kCanvasWidth = 1920;
inline constexpr double kCanvasHeight = 1080;

// The project's frame: the size it exports at, and so the part of the canvas that is the picture. A frame of
// another shape than 16:9 is the part of the canvas that shape covers when it fills it (render::stageRect
// with Framing::Fill), placed by focusX/Y (0..1: the middle by default). The rest of the canvas is the
// pasteboard: it can hold things, but they are not exported.
struct Canvas {
    int width = 1920;
    int height = 1080;
    double focusX = 0.5;
    double focusY = 0.5;
    struct Rect {
        double x = 0, y = 0, w = kCanvasWidth, h = kCanvasHeight;
    };
    // The frame's part of the canvas, in canvas units.
    [[nodiscard]] Rect frame() const
    {
        const double aspect = static_cast<double>(width) / std::max(1, height);
        Rect r;
        if (aspect >= kCanvasWidth / kCanvasHeight) r.h = kCanvasWidth / aspect;
        else r.w = kCanvasHeight * aspect;
        r.x = std::clamp(focusX * kCanvasWidth - r.w / 2, 0.0, kCanvasWidth - r.w);
        r.y = std::clamp(focusY * kCanvasHeight - r.h / 2, 0.0, kCanvasHeight - r.h);
        return r;
    }
    [[nodiscard]] bool isDefault() const { return width == 1920 && height == 1080 && focusX == 0.5 && focusY == 0.5; }
};

struct Project {
    std::vector<Media> media;
    std::vector<Track> tracks;
    int nextId = 1; // ids are "m1", "t2", "c3": unique in the project, never reused
    Json look = Json::object(); // padding, radius, shadow, background (core/Look.hpp); empty: full frame
    std::vector<Marker> markers; // in time order
    Canvas canvas;

    [[nodiscard]] Micros duration() const; // end of the last clip
    [[nodiscard]] const Media* findMedia(const std::string& id) const;
    [[nodiscard]] Json toJson() const;
    // Throws std::invalid_argument on a malformed or inconsistent project (overlaps, unknown media).
    static Project fromJson(const Json& j);
};

// The shortest clip a trim or split may leave.
constexpr Micros kMinClip = 1000;
// The slowest and fastest a media clip plays (clip.set-speed).
constexpr double kMinSpeed = 0.25;
constexpr double kMaxSpeed = 16.0;

// Registers the timeline commands on `bus`, all acting on `project` (which must outlive the bus):
// media.add, track.add, clip.add, clip.move, clip.trim, clip.split, clip.delete, and the query project.get.
// Each change is one undo step that restores the project as it was.
void addTimelineCommands(CommandBus& bus, Project& project);

} // namespace camawesome::core
