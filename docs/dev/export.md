# Export

How the editor renders the timeline to a video file. Why it is built this way: [decision 0020](../../2nd/decisions/0020%20Export%20pipeline.md).

## Pipeline

```
clips ─▶ VideoDecoder per clip ─▶ Compositor (QRhi, headless D3D11) ─▶ BGRA texture ─▶ VideoEncoder (NVENC, AMF, MF) ─▶ MP4/MKV
      └▶ AudioReader per clip (every stream, 48 kHz stereo) ─▶ sum ─▶ AudioTrackEncoder (AAC) ──────────────────────▶ same file
```

- **`render::exportTimeline`** (`src/render/src/Exporter.cpp`) takes a plain list of clips (`ExportClip`: path, track, start, in, duration, video, audio) and options (size, fps, codec, range). It creates one D3D11 device with video support, hands it to QRhi and to the hardware encoder, and draws every frame with the preview's own `Compositor` and `placeTrack()` layout (`Layout.hpp`), so an export looks like the preview. The finished texture goes to the encoder without leaving the GPU. Decoders open when a clip first shows and close after it ends.
- **Callouts** and other plugin clips are drawn over the video by the same plugin and `ShapeRenderer` as the preview, with the plugins from `plugins/` next to the executable (`ExportOptions::pluginsDir`). The 1920×1080 canvas is scaled to the export size.
- **Sound**: `media::AudioReader` (`src/media/src/ffmpeg/AudioReader.cpp`) decodes every audio stream in a file (a recording keeps each microphone and the system audio apart), resamples them to 48 kHz stereo float and sums them. The exporter mixes all clips sample-exactly against the frame clock (`k * 48000 / fps` samples per frame), clamps, and writes one AAC track named "Mix". Files without sound are left out, and an export with no sound has no audio track.
- **Offline encoders**: `EncoderOptions::offline` and `AudioTrackOptions::offline` make `submit()` wait for room instead of dropping, and stop the audio writer from filling silence by the wall clock. Export runs faster than real time, so both matter.
- **Threads**: in the app, `ExportController` runs the export on a worker thread with a copy of the timeline, so editing during an export changes nothing in the file. The command line runs it on the main thread.
- Windows only for now. On Linux `exportTimeline` throws; the plan is the same compositor on Vulkan with a read-back into the VA-API encoder.

## Running it

- App: **Export…** in the Preview toolbar opens the export settings (shape, frame rate, motion blur, captions; kept between runs), then the file dialog. A progress bar and **Cancel export** show while it runs.
- Headless: `camawesome --export out.mp4 [--export-size 1280x720] [--export-fps 30] [--export-max-mb 10] project.camawesome` (or video files, one per track). It prints progress and a summary, then exits with 0, 1 for a failed export, or 2 for bad input.
- Commands: `export.start {path, width, height, fps, codec, audio, from, to, captions, framing, focusX, focusY}`, `export.status`, `export.cancel` (see [commands](commands.md)). For example, `camawesome-cli call export.start '{"path":"C:/tmp/out.mp4"}'`.

## Measured (REMORSE, RTX, h264_nvenc)

| Timeline | Output | Time | Speed |
|---|---|---|---|
| Two 1080p tracks, 30 s, no sound | 1920×1080, 60 fps | 9.1 s | 3.3× real time |
| Two clips (one trimmed, one moved, two audio streams), 9 s | 1280×720, 30 fps | 1.0 s | 9.1× real time |

The check for the second one: per-second tone levels in the export match the edit (silence until 1 s, 440 Hz from 1 to 6 s, 1000 Hz from 4 to 9 s, 250 Hz from 4 to 7 s), and the video has one frame per 1/30 s with no repeated timestamps.

## Other shapes and frame rates

The timeline is a 16:9 canvas. An export of another shape (1080 x 1920 for phones, 1080 x 1080 for feeds) places that canvas in the frame with `render::stageRect`: `fit` shows all of it as large as it fits, centred, with black bars, and nothing (a slide, a zoom) spills into the bars; `fill` covers the frame and cuts off what does not fit, keeping `focusX`, `focusY` in view (the middle by default). `framing: "follow"` (`ExportOptions::followCursor`) fills too, but moves the crop with the recorded cursor of the top recording on screen, mapped through its track place, motion and any zoom: `core::CursorFollow` holds it still while the pointer is within a quarter of the visible width of the middle, eases after it over about 0.4 s, and never shows past the canvas's edges. With no recorded cursor on screen it stays where it was. Everything drawn on the canvas (video, cursors, callouts and other plugins, zooms) moves with it. Captions instead are drawn larger in a tall frame (their 16:9 canvas is half as wide again as the frame, centred, so a full line still fits), a little above its bottom edge. A 16:9 size is exactly as before.

In the app, the export settings pick Landscape 16:9, Vertical 9:16 (cropped or whole) or Square 1:1 (cropped or whole), and 30, 60 or 120 fps. 120 fps keeps every frame of a 120 fps recording; with slower sources frames repeat.

### Every shape at once

`ExportController::queueShapes` (the export dialog's **Every shape** box, or `export.queue-shapes` while an export runs) queues the running export again in other shapes. Each copy keeps every other setting, adds its suffix to the file name and scales the bitrate with its area; they run one after another, and an error or Cancel drops the rest of the queue. The dialog queues the two shapes not picked: landscape is always `fit`, and vertical and square follow the picked framing when it was a whole (`fit`) non-landscape shape, else `fill`.

### One file per chapter

`ExportController::chapterParts` cuts an export at every marker inside its range into one export per chapter, named `<file> - NN <chapter>.<ext>` (Intro before the first marker, else the marker's label or "Chapter N", with the characters Windows refuses dropped). A marker within half a second of the start names the first chapter instead of cutting, and one within half a second of the end or of the previous cut is skipped. `start()` does this when `splitChapters` is set (the dialog's **Chapters** box), and `export.start` with `chapters: true`: the first chapter starts and the rest wait in the same queue as the shapes, and `queueShapes` repeats every chapter in each shape. With a size target (`quality: "size"`) every file of the queue, each chapter and shape, is fitted under it on its own.

## Motion blur

With `motionBlur` (Motion blur in the export settings), each frame is the average of 8 moments spread over half a frame around it, as a camera with a 180° shutter would see it: zooms, slides, keyframed motion, the cursor and callouts smear in the direction they move, and still things stay sharp. The moments are drawn one after another into a scene texture and added into a half-float buffer with a blend constant of 1/8 (`render::Accumulator`), then the sum is copied to the frame the encoder takes. Video frames are decoded as usual, so a moment inside one video frame shows that frame. It costs about 8 times the drawing per frame, which matters at 4K and 120 fps; decoding and encoding are unchanged. The preview does not blur.

## The look

`project.set-look` (saved in the project as `look`, `core/Look.hpp`) sets the whole picture in from the edges by `padding`, on a background: a gradient preset or one colour, drawn as shapes (`plugins/LookShapes.hpp`) by a shape renderer that runs before the compositor. Every layer gets rounded corners of `radius` (the compositor's layer shader masks them, antialiased), and `shadow` adds soft dark rounded rectangles under the picture. Everything on the canvas (tracks, cursors, callouts, zooms) goes inside the inset picture, in the preview and the export alike. In the app, the Look box on the toolbar picks full frame or a preset (padding 6%, radius 22, shadow).
