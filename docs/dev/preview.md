# Timeline preview

How the editor plays and scrubs video tracks, and how to measure it. Why it is built this way: [decision 0012](../../2nd/decisions/0012%20Timeline%20preview%20pipeline.md).

## Pipeline

```
file ─▶ VideoDecoder (FFmpeg) ─▶ FrameSource (one thread per track) ─▶ PreviewItem (Qt Quick) ─▶ Compositor (QRhi) ─▶ screen
         software, frame-threaded      read-ahead while playing           picks each track's frame        Y/UV textures, YUV→RGB
         or D3D11VA / VA-API           exact-frame seek when paused       for the playhead, once per      in the shader, layers
         NV12 or YUV 4:2:0 out         keyframe shown first on a jump     display refresh                 blended on the GPU
```

- **`media::VideoDecoder`** (`src/media/src/ffmpeg/VideoDecoder.cpp`): demux and decode one file. Output is 8-bit 4:2:0 in system memory (NV12 from hardware, three planes from software; other formats go through swscale). `--hw software` is the default because frame-threaded software decoding reaches a seek target about four times faster than D3D11VA with read-back. Frames passed over on the way to a seek target come back without pixels, so hardware decoding skips their read-back.
- **`media::FrameSource`** (`src/media/src/FrameSource.cpp`): owns a decoder and a worker thread. Playing: keeps up to 8 frames decoded ahead. Paused: `seek(t)` decodes to the frame on screen at `t`. A jump up to 1 s ahead decodes forward instead of seeking. After a keyframe seek the keyframe is queued at once, so the picture changes after one decode while the exact frame follows. A newer seek replaces an older one mid-decode. `frameAt(t)` never waits.
- **`render::Compositor`** (`src/render`): one QRhi pipeline. Each layer uploads its frame's planes once (R8 for Y, RG8 or R8 for chroma), converts BT.709 or BT.601, limited or full range, in `shaders/layer.frag`, and blends premultiplied. Shaders are GLSL compiled by Qt Shader Tools to Direct3D, Vulkan, Metal and OpenGL variants. The same code will serve the headless render worker.
- **`PreviewItem`** (`src/app`, a `QQuickRhiItem`): shows the project's clips (`clips`: id, path, track, start, in, duration) on up to four video tracks, with one `FrameSource` per clip (at most eight). A clip shows `[in, in + duration)` of its file at `[start, start + duration)`; outside that window it draws nothing and its source waits on its first frame, so playback reaches it without a seek. An edit that keeps a clip's id and path keeps its decoder. Track 1 fills a 16:9 canvas, and tracks 2 to 4 are picture-in-picture layers, one of them rotated, at 85% opacity. During playback the playhead advances in whole display refreshes from the first refresh after Play and starts mid-frame, so a 60 fps clip on a 60 Hz display shows each frame exactly once.

## The canvas view

`PreviewItem` shows the 1920x1080 canvas where its view puts it: `viewScale` (1: the frame as large as fits, 0.1 to 8) about `viewCenterX`/`viewCenterY` (the canvas point at the item's middle), and `canvasRect` says where the frame landed in item coordinates. The editor's overlays (guides, the callout, motion and zoom editors) follow `canvasRect`. When the frame no longer covers the item the drawing is not clipped to it, so layers and plugin shapes placed off the frame show on the pasteboard, which QML dims; a timeline zoom still clips to the frame. `zoomAt(factor, x, y)` keeps the canvas point under the pointer in place, `panBy` and `fitView` move and reset it, and agents use `preview.view {scale, x, y, fit}`.

The project's frame (`core::Canvas`, set with `project.set-canvas {width, height, focusX, focusY}` and saved as `canvas` in the project) is the size Export makes by default and the part of the canvas that is the picture: `Canvas::frame()` is the part the frame's shape covers when it fills the canvas, the same crop `render::stageRect` makes with `Framing::Fill` and the frame's focus, so the editor and the export agree. The view fits the frame at scale 1 (`frameRect`), the canvas around it is pasteboard, and the guides draw over the frame.

## Running it

```powershell
build\windows-msvc-release\camawesome.exe a.mkv b.mkv c.mkv d.mkv
```

Each file becomes a clip on a track of its own, from 0 s. Space plays and pauses, the arrow keys step one frame, and the slider or the timeline strip scrubs. Click a clip to select it. S splits the selected clip at the playhead, or every clip under the playhead when none is selected. Delete removes the selected clip. Dragging a clip moves it in time or onto another track, and dragging its edges trims it; both snap to the playhead, the markers and other clips' edges. A move that would overlap another clip is refused and shown in the toolbar. Ctrl+Z and Ctrl+Y undo and redo, and Ctrl+S and Ctrl+O save and open a project (`.camawesome`). `--hw auto|d3d11va|vaapi|software` picks the decoder. Qt's `bin` folder must be on `PATH` when running from the build folder.

## Bench

```powershell
build\windows-msvc-release\camawesome.exe --bench 20 --size 1920x1080 a.mp4 b.mp4 c.mp4 d.mp4
```

The bench plays for the given number of seconds, then makes 40 random jumps, 40 jumps within 1 s, and 40 single-frame steps. It prints the results and exits with 0 when both gates pass. `--bench-report FILE` also writes the results to a file, and `CAMAWESOME_DECODE_THREADS` sets the software decoding threads per track.

- **Playback:** frames presented per second, the p99 frame interval, refreshes where a track's frame was not the current one ("behind"), and the share of each track's frames that reached the screen.
- **Scrub:** time from the seek call to the frame swap where every track shows the exact frame, and to the swap where every track first shows a new picture (the keyframe or the exact frame).
- **Gate (dev plan, spike 4):** playback of at least 59 fps presented with tracks behind under 1%, and a scrub p95 under 100 ms.

Test clips: four 30 s 1080p60 H.264 files with a GOP of 60 or 120, made from FFmpeg's lavfi sources (`testsrc2`, `mandelbrot`, `life`, `gradients`) with `h264_nvenc`. They live in `build/preview-clips` and are not committed.

## Sound

Playback plays the timeline's sound with the picture. `media::AudioMixer` mixes every media clip, with its volume and fades, through the same limiter as the export. The export uses this same mixer, so what you hear is what gets exported. The mix plays on the default output device through WASAPI shared mode, with a 40 ms buffer.

- A new mixer and output start on every play and on every jump while playing. They stop on pause.
- The picture's clock starts once the first sample can be heard (the output's latency), so the two line up.
- The files under the playhead open before playback starts. A clip further on opens when the mix reaches it.
- Mute is the speaker button next to Play, or M. Muted playback keeps the device open and plays silence.
- For tests, `CAMAWESOME_PREVIEW_AUDIO_FILE=<file.wav>` writes the sound to a 32-bit float WAV instead of playing it, at real-time pace.
- Other platforms have no output yet: playback is silent and `audioStatus` says why.

## Limits

- Frames go through system memory: about 745 MB/s of uploads for four 1080p60 tracks. Decoding into D3D11 textures and sampling them directly (zero copy) needs NV12 plane views that QRhi does not expose. That is the next step if 4K timelines need it.
- 10-bit and 4:2:2/4:4:4 sources are converted to 8-bit 4:2:0 on the CPU.
- Playback runs to the end of the last video or sound clip, so music or a voice-over that runs past the video plays over black.
- Opening a file partway through playback happens on the audio thread, so a slow disk can drop a few milliseconds there.
