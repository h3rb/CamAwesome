// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "camawesome/core/Cursor.hpp"
#include "camawesome/core/Chapters.hpp"
#include "camawesome/core/Crop.hpp"
#include "camawesome/core/Keyframes.hpp"
#include "camawesome/core/Look.hpp"
#include "camawesome/core/Zoom.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace camawesome::render {

// One clip of the timeline, as the exporter needs it. Times in nanoseconds.
struct ExportClip {
    std::string path;
    int track = 0;            // index of its track in the project; decides where it is drawn (Layout.hpp)
    bool video = true;        // drawn (on a video track, from a file with video)
    bool audio = false;       // heard (the file's audio streams, all of them mixed)
    std::int64_t startNs = 0; // on the timeline
    std::int64_t inNs = 0;    // in the file
    std::int64_t durationNs = 0;
    double speed = 1.0;       // media: how fast the file plays (2: twice as fast)
    // The time in the file shown at timeline time t.
    [[nodiscard]] std::int64_t sourceNs(std::int64_t t) const
    {
        return inNs + static_cast<std::int64_t>(static_cast<double>(t - startNs) * speed);
    }
    // A plugin clip (a callout): drawn by the plugin with these params (a JSON object) instead of media.
    std::string plugin;
    std::string paramsJson = "{}";
    // Sound: gain, and linear fades from silence at the start and to silence at the end of the clip.
    double volume = 1.0;
    bool duck = false; // turned down while the clips not ducked are heard (AudioMixer::setDucked)
    std::int64_t fadeInNs = 0;
    std::int64_t fadeOutNs = 0;
    double denoise = 0; // noise removal, 0 off to 1
    double clarity = 0; // voice clarity, 0 off to 1
    // A recording's cursor: its input log (empty: none), drawn over the clip as the style says.
    std::string cursorLog;
    core::CursorStyle cursor;
    // Keyframes (core/Keyframes.hpp), timed in the file: how the picture moves.
    std::vector<core::Keyframe> keyframes{};
    core::Crop crop{}; // edges cut away (core/Crop.hpp)
    std::string shape = "rect"; // rect, rounded or circle (core::shapeOf)
    core::Border border{};      // a line inside the edge (core::borderOf)
    core::ChromaKey chromaKey{}; // a colour taken out (core::keyOf)
    core::ColorAdjust adjust{};  // brightness, contrast, saturation (core::adjustOf)
    // Transitions (core/Transitions.hpp): the one at its start, and how long it shows past its end for the
    // next clip's, with that one's type.
    std::string transitionIn;
    std::int64_t transitionInNs = 0;
    std::int64_t extendNs = 0;
    std::string transitionOut;
    std::string exitType;        // its own way out over its last exitNs (none when the next clip comes in)
    std::int64_t exitNs = 0;
};

// Moments averaged per frame for motion blur.
inline constexpr int kBlurMoments = 8;

struct ExportOptions {
    std::string path;           // .mp4 or .mkv; .gif, .png, .jpg; .wav for the sound only
    int width = 1920;
    int height = 1080;
    int fps = 60;
    std::string codec = "h264"; // h264 or hevc
    std::string encoder = "auto";
    std::int64_t bitrate = 0;   // 0: picked from the size and rate
    bool audio = true;          // false: video only
    // Loudness to bring the sound to, in LUFS (-14 for YouTube, -16 for podcasts); 0 leaves it as mixed. The
    // mix is measured first (ITU BS.1770) and every clip turned up or down by the same amount, at most 20 dB.
    double loudness = 0;
    std::int64_t fromNs = 0;    // the part of the timeline to export
    std::int64_t toNs = -1;     // -1: to the end of the last clip
    std::string pluginsDir;     // folder holding the built-in plugins (callout/ ...); needed for plugin clips
    std::string userPluginsDir; // the user's own plugins (plugins.install), used for names the built-ins lack
    bool burnCaptions = true;   // draw caption clips into the picture
    std::vector<core::ZoomRegion> zooms; // the zoom track (core::zoomRegions): what part of the picture is shown
    // A frame that is not 16:9 (1080 x 1920 for phones, 1080 x 1080 for feeds): false shows the whole picture
    // with bars, true fills the frame and cuts off the sides (or top and bottom), keeping focusX/focusY
    // (0 to 1 across the picture) in view.
    bool fill = false;
    double focusX = 0.5;
    double focusY = 0.5;
    // With fill: the crop follows the recorded cursor (core::CursorFollow) instead of holding focusX/focusY,
    // so a vertical or square cut keeps what is being pointed at in view. Where no recording with a cursor
    // is on screen, the crop stays where it last was.
    bool followCursor = false;
    core::Look look; // padding, rounded corners, shadow and background (the project's look)
    // Blur what moves (zooms, slides, the cursor, callouts) the way a camera would: each frame averages
    // kBlurMoments moments over half a frame. Slower to export.
    bool motionBlur = false;
    // The project's markers: those in the exported part become the file's chapters (core::chaptersFor).
    std::vector<core::Marker> markers;
};

struct ExportProgress {
    std::int64_t frames = 0;       // video frames written so far
    std::int64_t totalFrames = 0;
    double elapsedS = 0;           // wall time so far
};

struct ExportResult {
    std::string path;
    std::int64_t frames = 0;
    double durationS = 0;          // of the exported video
    double elapsedS = 0;           // wall time it took
    std::string encoder;           // e.g. h264_nvenc
    std::string backend;           // the graphics API that composited, e.g. D3D11
    bool cancelled = false;
};

// Renders the timeline through the preview's compositor (render::Compositor) on a headless GPU device and
// encodes it with the hardware encoder, plus one audio track mixing every clip's sound. Runs on the calling
// thread and needs no window, so it works in a worker thread or a command-line run. `progress` is called
// after each frame. Setting `cancel` stops at the next frame and keeps what was written. Throws
// std::runtime_error when the export cannot start or fails.
ExportResult exportTimeline(const std::vector<ExportClip>& clips, const ExportOptions& options,
                            const std::function<void(const ExportProgress&)>& progress = {},
                            const std::atomic<bool>* cancel = nullptr);

} // namespace camawesome::render
