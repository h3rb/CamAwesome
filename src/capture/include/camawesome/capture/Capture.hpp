// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// Platform-neutral screen capture interface. Backends: Windows.Graphics.Capture (Windows),
// xdg-desktop-portal + PipeWire (Linux). Qt-free so the recorder process and CLI use it directly.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace camawesome::capture {

struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    [[nodiscard]] bool empty() const { return width <= 0 || height <= 0; }
};

struct DisplayInfo {
    int index = 0;            // stable for the session, used on the command line
    std::string name;         // OS device name, e.g. \\.\DISPLAY1
    Rect bounds;              // virtual-desktop coordinates, physical pixels
    double refreshHz = 0.0;   // current mode; caps how many frames the compositor can deliver
    bool primary = false;
    std::uintptr_t nativeHandle = 0; // HMONITOR on Windows
    std::string connector;    // Linux: the output's connector (wl_output name), e.g. DP-1 or Meta-0
};

struct WindowInfo {
    std::uintptr_t nativeHandle = 0; // HWND on Windows
    std::string title;
};

enum class TargetKind { Display, Window };

struct CaptureOptions {
    TargetKind kind = TargetKind::Display;
    int displayIndex = 0;
    std::uintptr_t window = 0;
    Rect region;              // crop inside the target, empty = whole target. Applied on the GPU by the consumer.
    int maxFps = 120;         // frames arriving faster than this are skipped, not counted as drops
    bool drawCursor = false;  // off by default: the cursor is recorded as data and drawn by the editor
    // Linux: how the capture session opens. "portal" (default): xdg-desktop-portal ScreenCast; the desktop
    // asks the user which screen or window. "mutter": GNOME's own ScreenCast D-Bus API with no dialog, for
    // benches and headless test desktops only (sandboxed apps cannot reach it).
    std::string session = "portal";
    // Linux: accept DMA-BUF frames (zero copy into VA-API). Off: frames arrive in shared memory.
    bool allowDmaBuf = false;
};

// Where a frame's pixels live. The consumer must match the backend's device.
// Memory: CPU-visible pixels (Linux shared-memory buffers), 32 bits per pixel, layout given by drmFormat.
enum class NativeKind { D3D11Texture, DmaBuf, Memory };

// One plane of a DMA-BUF frame. The fd stays owned by the backend.
struct DmaBufPlane {
    int fd = -1;
    std::uint32_t offset = 0;
    std::uint32_t stride = 0;
};

// Valid only for the duration of the callback. Consumers copy what they need on the GPU.
struct VideoFrame {
    std::int64_t timestampNs = 0; // monotonic clock shared with InputRecorder (QPC on Windows, CLOCK_MONOTONIC on Linux)
    std::uint64_t index = 0;      // delivered-frame counter
    int width = 0;
    int height = 0;
    NativeKind kind = NativeKind::D3D11Texture;
    void* texture = nullptr;      // ID3D11Texture2D* (BGRA8), owned by the backend
    // Linux, DmaBuf and Memory: a DRM fourcc (DRM_FORMAT_XRGB8888 and friends).
    std::uint32_t drmFormat = 0;
    std::uint64_t modifier = 0;   // DmaBuf: DRM format modifier
    int planeCount = 0;           // DmaBuf
    DmaBufPlane planes[4];
    const std::uint8_t* data = nullptr; // Memory: first pixel
    int stride = 0;                     // Memory: bytes per row
    Rect crop;                    // region to keep, already clipped to the frame
};

using FrameCallback = std::function<void(const VideoFrame&)>;

class ScreenCapture {
public:
    virtual ~ScreenCapture() = default;
    // Native device the frames live on (ID3D11Device* on Windows, nullptr on Linux). Encoders share it for zero-copy.
    [[nodiscard]] virtual void* device() const = 0;
    // Frames arrive on a backend thread. Throws std::runtime_error when the target cannot be captured.
    // Opens the capture session and negotiates the stream without delivering frames, so the caller learns
    // the source size before it sets up encoders. Linux needs this: the portal picks the source and size.
    // Returns the size (x, y: desktop position when known), or an empty Rect when the backend cannot tell
    // before frames flow (Windows: callers use the display or window bounds). Optional; start() calls it.
    virtual Rect prepare(const CaptureOptions& options) { (void)options; return {}; }
    virtual void start(const CaptureOptions& options, FrameCallback onFrame) = 0;
    virtual void stop() = 0;
};

[[nodiscard]] std::vector<DisplayInfo> listDisplays();
[[nodiscard]] std::vector<WindowInfo> listWindows();
[[nodiscard]] bool captureSupported();
// nullptr when the platform has no backend yet.
[[nodiscard]] std::unique_ptr<ScreenCapture> createScreenCapture();

// Monotonic nanoseconds on the same clock as VideoFrame::timestampNs.
[[nodiscard]] std::int64_t monotonicNowNs();

// Cursor and click data for auto-zoom and cursor effects, recorded beside the video.
struct InputEvent {
    enum class Type : std::uint8_t { Move, ButtonDown, ButtonUp, Wheel, Key, Pad };
    Type type = Type::Move;
    std::int64_t timestampNs = 0;
    int x = 0;                // virtual-desktop pixels
    int y = 0;
    int button = 0;           // 1 left, 2 right, 3 middle, 4/5 extra
    int wheelDelta = 0;
    // Key: a keyboard shortcut pressed (core/Keys.hpp says which are kept: never plain typing).
    int key = 0;              // Windows virtual-key code. Pad: the game controller button pressed (an XInput
                              // button bit, or kPadLeftTrigger / kPadRightTrigger); `button` is the controller, 1 to 4
    int modifiers = 0;        // kCtrl | kAlt | kShift | kWin
    static constexpr int kCtrl = 1, kAlt = 2, kShift = 4, kWin = 8;
    static constexpr int kPadLeftTrigger = 0x10000, kPadRightTrigger = 0x20000;
};

class InputRecorder {
public:
    virtual ~InputRecorder() = default;
    virtual void start() = 0;
    virtual void stop() = 0;
    // Takes everything recorded since the last call. Thread-safe.
    [[nodiscard]] virtual std::vector<InputEvent> drain() = 0;
};

[[nodiscard]] std::unique_ptr<InputRecorder> createInputRecorder();

} // namespace camawesome::capture
