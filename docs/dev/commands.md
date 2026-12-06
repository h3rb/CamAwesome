# Commands

Everything that changes a project goes through `core::CommandBus` (`src/core/include/camawesome/core/CommandBus.hpp`). The UI, the CLI and (later) the agent socket and MCP server call the same commands by name with JSON params, so anything a person can do, an agent can do and undo. Why: [decision 0017](../../2nd/decisions/0017%20Command%20bus.md).

## Adding a command

```cpp
bus.add({"clip.rename", "Rename clip",
         Json::parse(R"({"type":"object","properties":{"index":{"type":"integer","minimum":0},
                         "name":{"type":"string"}},"required":["index","name"],"additionalProperties":false})")},
        [&model](const Json& p) {
            const auto i = p["index"].get<std::size_t>();
            const std::string before = model.clips[i], after = p["name"];
            model.clips[i] = after;
            CommandResult r;
            r.undo = [&model, i, before] { model.clips[i] = before; };
            r.redo = [&model, i, after] { model.clips[i] = after; };
            r.label = "Rename " + before; // "Undo Rename intro"
            return r;
        });
bus.execute("clip.rename", {{"index", 0}, {"name", "Opening"}});
```

- **Names** are lowercase `noun.verb`. The noun is the thing changed (`clip`, `track`, `callout`, `record`, `project`).
- **Params** are a JSON Schema object. The bus checks them and fills in defaults before your handler runs, so a handler can trust types and ranges. It still has to check things the schema can't express (does clip 4 exist?) and throw: any exception becomes a `failed` error carrying its message.
- **Undo** must restore exactly what the handler changed. Capture values, not pointers into state that later commands may move. Give a `redo` when running the handler again would not give the same result (anything that creates ids or reads the clock).
- **Queries** and irreversible actions set `undoable = false`.
- Several commands can make up one user action, such as a drag. Wrap them in `beginGroup(label)` / `endGroup()`.

## Errors

| Code | When |
|---|---|
| `unknown_command` | no command by that name |
| `invalid_params` | the params don't fit the schema; the message names the parameter |
| `failed` | the handler threw |
| `nothing_to_undo` / `nothing_to_redo` | the history is empty |

Tests: `tests/core/CommandBusTest.cpp`.

## Timeline commands

`addTimelineCommands(bus, project)` (`src/core/include/camawesome/core/Timeline.hpp`) registers the first real commands. Times in params and results are **seconds**. The model holds whole microseconds. Ids are `m`, `t` or `c` plus a number, unique in the project and never reused.

| Command | Params | Returns |
|---|---|---|
| `media.add` | `path`, `duration`, `video` (true), `audio` (false) | `{id}` |
| `media.relink` | `media`, `path`, optional `duration`, `video`, `audio` (refused when `duration` is shorter than a clip needs) | `{id, path, duration}` |
| `media.remove` | `media` (refused while a clip uses it) | `{id, path}`. In the app, Media… lists every file with how many clips use it, adds one at the playhead and removes the unused ones |
| `track.add` | `kind` (`video` or `audio`), `name`, `at` (index) | `{id, index}` |
| `track.close-gaps` | `track` | `{moved, closed}`: each clip moves earlier to start where the one before it ends; the first clip and other tracks stay put. Refused when there is no gap. In the app, right-click a track's name |
| `track.delete` | `track` | `{clipsDeleted}`: the track goes with its clips, as one undo step. In the app, right-click a track's name |
| `track.move` | `track`, then `to` (an index; 0 is drawn at the back) or `by` (-1 back, 1 front) | `{id, index}`. Refused when the track is already there. In the app, right-click a track's name: Move up (toward the back, as the strip lists the back track first) or Move down |
| `track.set` | `track`, then any of `name`, `hidden` (its clips are left out of the preview and the export), `muted` (its sound is left out) | the track. In the app, double-click a track's name to rename it; the eye and speaker buttons in its header hide and mute it |
| `clip.add` | `track`, `media`, `start`, `in` (0), `duration` (rest of the media) | the clip |
| `clip.move` | `clip`, `start`, `track` (optional, to change track) | the clip |
| `clip.duplicate` | `clip`, `start` (optional; default where the clip ends), `track` (optional) | the copy, with a new id; refused where it would overlap |
| `clip.trim` | `clip`, `edge` (`start` or `end`), `to` (timeline seconds) | the clip |
| `clip.split` | `clip`, `at` | `{left, right}` |
| `clip.delete` | `clip`, `ripple` (false: the clips after it on its track move earlier by its length) | `{moved}`: how many clips moved. In the app, Shift+Delete or Ctrl+Delete ripple-deletes the selected clip |
| `caption.add` | `start`, `duration` (3), `text` | the caption, on the caption track (made when needed) |
| `caption.set` | `clip`, `text` | the caption |
| `captions.import` | `srt` (SubRip text) or `captions` (`[{start, end, text, words: [{start, end, text}]}]`, seconds, as a transcript gives them), `offset` (seconds, 0), `replace` (false) | `{added, skipped, track}`: one undo step; captions that land on an existing one are skipped |
| `clip.cut-pauses` | `clip`, `minPause` (0.7 s), `margin` (0.15 s), `threshold` (dBFS; left out, it is picked from the sound), `dryRun` | `{pauses: [{from, to}], count, seconds, cut}`: the quiet stretches in the clip's sound (from its waveform; `core/Pauses.hpp`), each less its margins, in timeline seconds; without `dryRun` each is cut out of the whole timeline with `timeline.cut`, as one undo step. In the app, Cut pauses… on a selected clip with sound shows what it found and asks first |
| `clip.normalize` | `clip`, `peak` (dBFS, -24 to 0; -1) | `{volume, loudestDb}`: sets the clip's volume (`clip.set-audio`, up to 4) so the loudest moment of the part it plays reaches `peak`. Refused for a silent clip, and while its sound is still being read. In the app, the Normalize button by the volume slider |
| `captions.srt` | none | `{srt, count}`: the captions as SubRip text |
| `captions.open` | `path` (a .srt file), `offset`, `replace` | as `captions.import` (app only) |
| `captions.transcribe` | `clip` (with sound), `model` (a ggml file; default: found as in building.md), `language` (`auto`) | `{started, model}`: turns the clip's speech into captions in the background, added as one undo step when done (app only; needs a build with whisper.cpp) |
| `captions.transcribe-status` | none | `{running, progress, added, skipped, error, cancelled}` for the last transcription |
| `captions.transcribe-cancel` | none | `{running}`: stops it; what was found so far is added |
| `captions.cut-fillers` | `words` (the fillers; default um, umm, uh, uhh, uhm, erm, er, ah, hmm, mm, mhm), `dryRun` | `{cuts: [{from, to, words}], count, seconds, cut}`: the filler words in the visible captions' word timings (`core/Fillers.hpp`), matched without case or punctuation, each with the pause after it up to the next word (0.6 s at most), fillers side by side as one; without `dryRun` each is cut with `timeline.cut`, as one undo step. In the app, Captions… → Cut filler words… shows what it found and asks first |
| `speech.models` | `folder` (default: the user's models folder) | `{models: [{name, label, megabytes, installed, path}], folder, using}`: the speech models offered, and the one Transcribe would use |
| `speech.download` | `name` (from `speech.models`), `folder` | `{started, path}`: downloads the model in the background into the models folder (app only) |
| `speech.download-status` | none | `{running, name, progress, path, error}` |
| `speech.download-cancel` | none | `{running}` |
| `captions.save` | `path` | `{path, count}`: writes the captions as a .srt file (app only) |
| `clip.set-cursor` | `clip` (a recording), any of `show`, `scale` (0.25 to 8, 1 as recorded), `smooth` (seconds averaged, 0 to 1; 0 off), `clickRings`, `highlight` (a disc behind the pointer), `clickSound` (a short tick in the mix at each click, in the preview and the export; silent on a muted track), `spotlight` (the picture dimmed but a soft-edged circle round the pointer) | the clip |
| `clip.set-transition` | `clip` (a video clip), `type` (`none`, `dissolve`, `fade`, `slide`, `push` or `zoom`), `duration` (seconds, 0.1 to 5, default 0.5; no longer than the clip), `at` (`start`, the default, or `end`) | the clip |
| `clip.set-audio` | `clip`, any of `volume` (0 to 4, 1 as recorded), `fadeIn`, `fadeOut` (seconds; together no longer than the clip), `denoise` (noise removal, 0 off to 1), `clarity` (voice clarity: rumble out, mud down, presence up; 0 off to 1) | the clip |
| `clip.separate-audio` | `clip` (on a video track, from a file with sound) | `{clip, track}`: the new sound clip and its track. The clip's sound goes on the first audio track free at that time (or a new one, named after the video's track), with its volume, fades and noise removal; the video clip goes silent. One undo step. In the app, Separate audio on a selected video clip's toolbar |
| `timeline.insert` | `at`, `duration` (seconds, up to 3600) | `{inserted}`. Time put into every track at `at`: what starts there or later moves later; video and sound playing there are split around a gap; callouts, captions and zooms showing there stay up longer; markers there or later move. Refused at or past the end. In the app, Insert time… puts it in at the playhead |
| `timeline.cut` | `from`, `to` (seconds) | `{removed, clipsCut}`: on every track, what lies between `from` and `to` is removed (clips across an edge are trimmed or split, losing the fade or transition at the cut) and everything after moves earlier. In the app, a selected caption's Cut out button cuts its time: edit by transcript |
| `clip.set-speed` | `clip`, `speed` (0.25 to 16; 2 is twice as fast) | the clip. A media clip keeps its start and the part of the media it shows, so its length becomes that part's length divided by the speed; the clips after it on its track move by the change. Splits, trims, keyframes, the cursor and auto zoom follow the speed. The sound plays faster or slower and its pitch follows, like a tape. In the app, the Speed list on the toolbar of a selected media clip; the clip's name on the timeline shows its speed. A clip at another speed can't be transcribed yet |
| `clip.freeze` | `clip` (one with a picture), `at` (inside it), `duration` (0.1 to 60; 2) | `{freeze, duration}`: the new freeze frame's id. Time is put in at `at` on every track: video clips playing there are split around a freeze frame (a clip with `freeze: true`, showing the frame at its `in` with no sound), sound playing there is split around silence, callouts, captions and zooms showing there stay up longer, and later clips and markers move later. A freeze frame has no speed. In the app, the Freeze frame button by the speed box |
| `callout.add` | `start`, `duration` (3), `text` ("Note"), `x`, `y`, `targetX`, `targetY` (canvas pixels, 1920×1080), `color`, `textColor`, `size`, `track` (optional) | the clip, plus `track` |
| `callout.set` | `clip`, then any of the `callout.add` params except `start`, `duration`, `track` | the clip |
| `annotation.add` | `kind` (`step`, `highlight`, `arrow`, `blur`, `callout`, `title` or `lower-third`), `start`, `duration` (3), `track` (optional), `params` (see below) | the clip, plus `track` |
| `overlay.add` | `plugin` (a plain name: letters, digits, `-`, `_`), `start`, `duration` (3), `track` (optional), `params` (passed to the plugin as they are) | the clip, plus `track`. Any plugin: a built-in one or one added with `plugins.install` |
| `annotation.set` | `clip`, `params`: the ones to change; the rest stay | the clip |
| `zoom.add` | `start`, `duration` (3), `scale` (2, 1 to 8), `x`, `y` (960, 540: the point zoomed on, canvas units), `ease` (0.4 s) | the clip, plus `track` |
| `marker.add` | `at` (seconds), `label` ("") | `{id, at, label}`. Markers are named points in time, kept in time order and saved with the project. A `timeline.cut` moves them with the clips |
| `marker.set` | `marker`, then `at` and/or `label` | `{id, at, label}` |
| `marker.delete` | `marker` | null. In the app, Ctrl+M adds a marker at the playhead and Ctrl+Left / Ctrl+Right jump between them. On the ruler, click a marker's flag to go there, drag it to move it, double-click to rename it; right-click for Delete and "Copy markers as YouTube chapters" (`ProjectController::chaptersText`: one `m:ss Name` line each, starting at 0:00) |
| `zoom.set` | `clip`, then any of `scale`, `x`, `y`, `ease` | the clip |
| `clip.set-keyframe` | `clip` (a video clip), `at` (timeline seconds, inside the clip), any of `x`, `y` (canvas pixels the centre moves), `scale` (0.05 to 10), `opacity` (0 to 1), `rotation` (degrees), `ease` (`smooth`, `linear` or `hold`: how it goes on to the next keyframe) | the clip: a keyframe there is changed, else one is added with what the clip shows there now |
| `clip.delete-keyframe` | `clip`, `at` (timeline seconds) or `all` | the clip |
| `clip.motion-preset` | `clip`, `preset` (`zoom-in`, `zoom-out`, `pan-left`, `pan-right`), `amount` (default 0.15) | the clip, with two keyframes over its whole length in place of its old ones |
| `clip.set-crop` | `clip` (a video clip), any of `left`, `top`, `right`, `bottom` (fractions of its width or height, 0 to 0.9 each, leaving at least 0.05) | the clip; what is left stays where it was, and all four 0 removes the crop |
| `clip.set-flip` | `clip` (a video clip), any of `horizontal` (mirror left to right), `vertical` (upside down) | the clip; only the ones given change, and both false removes it. Saved in the clip's params as `flip` (`h`, `v` or `hv`); what a crop keeps is turned over where it stands. The cursor drawn from a recording's input log is not mirrored. In the app, the Flip box next to Shape |
| `clip.set-shape` | `clip` (a video clip), `shape` (`rect`, `rounded` or `circle`: the middle square of what the crop leaves, as a circle) | the clip |
| `clip.set-border` | `clip`, `width` (a fraction of the picture's shorter side, 0 for none, up to 0.1), `color` (`#rrggbb`; white) | the clip. A line just inside the edge of the picture, following its shape: a ring round a circle, rounded with rounded corners. Saved in the clip's params as `border`. In the app, the Border box next to Shape |
| `clip.set-key` | `clip`, `color` (`#rrggbb`, or `none` to turn it off), `tolerance` (0.01 to 2; 0.4), `softness` (0 to 2; 0.15) | the clip. A green screen: pixels near `color` in hue (the direction of their BT.709 chroma), however bright or dark, become see-through, with a soft edge; greys stay, and colour is eased out near the edge so no fringe shows. Saved in the clip's params as `key`. In the app, the Background box next to Border |
| `clip.set-color` | `clip`, any of `brightness`, `contrast`, `saturation` (each -1 to 1, 0 as recorded; saturation -1 is black and white) | the clip; only the ones given change, and all three 0 removes it. Saved in the clip's params as `adjust`. In the app, the Colour… button next to Crop |
| `project.set-canvas` | any of `width` (16 to 7680), `height` (16 to 4320), `focusX`, `focusY` (0 to 1) | `{width, height, focusX, focusY, frame: {x, y, width, height}}`: the project's frame, the size Export makes by default, and `frame`, its part of the 1920x1080 canvas (another shape than 16:9 covers the canvas, placed by the focus). One undo step |
| `project.set-look` | any of `padding` (each side, 0 to 0.3 of the frame), `radius` (corners, canvas pixels), `shadow`, `background` (`midnight`, `ocean`, `sunset`, `forest`, `graphite`, `paper` or `#rrggbb`) | the look; only the params given change |
| `project.get` | none | the project document, plus `duration` |

A **callout** is a plugin clip: instead of media it names a plugin (`callout`) and its params, and it lives on an `overlay` track, drawn above every video track. `clip.move`, `clip.trim`, `clip.split` and `clip.delete` work on callouts too. A callout's `in` is the animation time at its start, so the second half of a split carries on mid-animation. `callout.add` without `track` picks the lowest overlay track with room, or adds one on top, so callouts at the same time stack. Callouts and media never share a track. In the app, the selected callout shows two handles on the preview: drag the round one to move the box and the small one to move the arrow's tip. Each drag is one `callout.set`. Selecting a callout moves the playhead into it if it is outside.

**Annotations** are more built-in plugins on overlay tracks, added and edited like callouts. Their params, in canvas pixels (anything left out takes the plugin's default from its `manifest.json`):

- `step`: a numbered circle that pops in. `number` (a string; left out, one more than the step numbers already in the project), `x`, `y` (its centre), `size`, `color`, `textColor`.
- `highlight`: dims everything but a rectangle and outlines it. `x`, `y`, `w`, `h`, `dim` (0 to 1), `color` (the outline).
- `arrow`: draws itself from its tail to its tip. `x`, `y` (tail), `targetX`, `targetY` (tip), `width`, `color`.
- `blur`: pixelates the picture under a rectangle (a face, a password, an email). `x`, `y`, `w`, `h`, `block` (block size, canvas pixels; 24). Not a script: the compositor draws each layer under it again, in blocks, only inside it (`render/Blur.hpp`).
- `callout`: as `callout.add`.
- `title`: a title card that rises and fades in. `text`, `subtitle` (empty: none), `x`, `y` (its centre), `size` (the heading; the line under it is 40% of it), `color` (text), `background` (the panel; `#00000000` for none).
- `lower-third`: a name and a line under it in a bar near the bottom left; an accent stripe drops in and the bar slides out from it. `text`, `subtitle` (empty: none), `x`, `y` (the bar's top left), `size`, `color` (the stripe), `textColor`, `background`.

A param the kind does not take, or of the wrong type, is refused. In the app, Annotate on the toolbar adds one at the playhead (or N, H, A), and the selected one shows handles on the preview: the centre for a step, the top left and the bottom right corner for a highlight, the tail and the tip for an arrow. A step's label, and a title's or lower third's two lines, are edited in the boxes on the toolbar; a title's or lower third's handle is its centre or top left. The preview and the export load each plugin by name from the `plugins` folder next to the executable; a name with a slash, backslash or dot is refused.

A **zoom** is a clip on the zoom track (made on first use, one per project, since zooms never overlap). For its length the picture shows part of the canvas, `scale` times larger around `x`, `y`, easing in from the whole picture and back out over `ease` seconds; callouts zoom with it. `clip.move`, `clip.trim`, `clip.split` and `clip.delete` work on zooms. In the app, Zoom (Z) adds one at the playhead; a selected zoom shows the whole picture with its frame drawn on it, to drag, and a Scale box on the toolbar. **Auto zoom** (`zoom.auto`, or the Auto zoom button on a selected recording with its clicks saved) groups left clicks that come within 2.5 s of each other and fit in one zoomed view, and zooms on the middle of each group from 0.7 s before its first click to 1.5 s after its last. Why: [decision 0023](../../2nd/decisions/0023%20Zoom%20clips.md).

A **caption** is a clip on the caption track (one per project, since captions follow one another) with `plugin: "caption"` and its `text`. It is drawn at the bottom of the frame, over everything, up to three lines wrapped at about 44 characters, and is never zoomed. `captions.open` and `captions.save` read and write SubRip (.srt) files, the format video sites take. **Transcribe** (`captions.transcribe`, or the Transcribe button on a selected clip with sound) runs whisper.cpp on the clip's sound on this computer and adds a caption per sentence or so, starting where the speech does; nothing leaves the machine. Each word's time comes too (`params.words` on the caption, `[start, end, text]` in seconds from its start), so single words can be cut: in the app a selected caption shows its words as chips, Shift+click picks a run, and Cut word runs `timeline.cut` over them (and the pause up to the next word, if 0.6 s or less). A caption with timed words stays one caption through a cut, its text closing up; a split shares the words out and typed text drops them. Why: [decision 0026](../../2nd/decisions/0026%20On-device%20transcription.md). In the app, Caption (T) adds one at the playhead with its text ready to type, and the Captions… menu opens and saves .srt files. Why: [decision 0025](../../2nd/decisions/0025%20Captions.md). **Caption style** is part of the look (`project.set-look`): `captionSize` (24 to 96 canvas pixels, 46 by default), `captionPosition` (`bottom` or `top`), `captionBox` (the dark box; false draws bold text over a shadow instead) and `captionColor` (#rrggbb). In the app: Captions… → Caption style.

A recording's **cursor** is not in its video: the recorder saves its path and clicks in `<video>.input.jsonl`, and the editor draws it over the clip in the preview and the export, as a white arrow with a ring at each left click. `clip.set-cursor` hides it, sizes it, smooths its path or turns the rings off; the settings live in the clip's params, so a split keeps them on both halves. In the app, selecting such a recording shows Cursor, Smooth and Click rings boxes on the toolbar. Why: [decision 0024](../../2nd/decisions/0024%20Cursor%20drawn%20by%20the%20editor.md).

A video clip's **keyframes** move its picture: where its centre is (canvas pixels from where it would be), its scale, opacity and rotation, eased from one keyframe to the next and held before the first and after the last. They are timed in the clip's file, so a trim, split or cut keeps each one on its frame, and a recording's cursor moves with the picture. In the app, a selected video clip shows Motion on the toolbar: Key adds a keyframe at the playhead (Remove when on one), the arrows jump between keyframes, and changing X, Y, Size, Opacity or Turn sets a keyframe at the playhead, as does dragging the picture on the preview (X and Y). On a keyframe with another after it, Ease picks smooth (eased in and out), steady (an even speed) or hold (no movement, then a jump). Keyframes show as diamonds on the clip in the strip. Presets gives a ready-made motion over the whole clip (slow zoom in or out, pan left or right) in place of its keyframes. Why: [decision 0030](../../2nd/decisions/0030%20Keyframes.md).

A video clip can have a **transition** at its start (`clip.set-transition`). When it touches the clip before it on the same track, that clip keeps showing past its end for the transition's length and the two blend: a dissolve, a fade through black, a slide in, a push or a zoom. Otherwise the clip comes in over what is below it. A clip can also go out at its end (`at: "end"`), for example fading the last clip to black. A touching next clip's transition in replaces it. A split keeps the way in on the left half and the way out on the right half. In the app, selecting a video clip shows In and Out lists, each with its length, on the toolbar. Why: [decision 0027](../../2nd/decisions/0027%20Transitions.md).

A clip's **sound** has a volume, a fade in and fade out, and noise removal (`clip.set-audio`), used by the preview and the export. Noise removal (`media::Denoiser`) measures the steady noise in the quietest tenth of the clip's first 10 seconds and turns each band down where the sound is no louder than that, by up to 24 dB at 1; the app offers kept (0), reduced (0.5) and removed (1). A split keeps the volume on both halves, the fade in on the left one and the fade out on the right one. In the app, selecting a clip with sound shows a Volume slider and Fade in and out boxes on the toolbar, and its waveform on the strip takes the shape of the volume and fades. `clip.set-audio` also takes `duck` (true or false): a ducked clip (the Duck box) is turned down by 12 dB while the clips not ducked are louder than about -34 dBFS, held for 0.35 s through gaps between words, then brought back up over about half a second: music under a voice-over (`media::AudioMixer::setDucked`). Why: [decision 0021](../../2nd/decisions/0021%20Callouts%20as%20plugin%20clips.md).

Clips on a track never overlap; a change that would overlap is refused and changes nothing. Trimming the start edge moves the clip's start and in point together, so the end stays put. Each change is one undo step that restores the whole project as it was. That's simple and always correct, and per-command inverses can replace it if large projects make snapshots slow.

## Recording commands

`RecorderController` registers these on the project's bus once QML sets its `project`. They change no project state, so they are not undoable and leave the history alone.

| Command | Params | Returns |
|---|---|---|
| `record.start` | `target` (`display`, `window` or `none`), `display` (index), `region` ([x, y, w, h], physical pixels), `window` (handle), `fps` (1 to 240, 60), `microphones` (ids), `systemAudio`, `camera` (id), `format` (`mkv` or `mp4`), `replay` (seconds, 0 to 600; 0 = an ordinary recording. Above 0: instant replay, which writes nothing and keeps that many seconds in memory for `record.save-replay`) | `{recording: true}`; refused while recording |
| `record.stop` | none | `{saving: true}`: returns at once while the file closes. Stopping an instant replay throws away what it kept |
| `record.marker` | none | `{at, markers}`: marks this moment of the recording (`at`, seconds from its start) in `<recording>.markers.json`; `markers` is how many so far. Adding the recording to a project (`appendFile`, `addFiles`) puts them on the timeline. Refused when not recording or in instant replay |
| `record.save-replay` | none | `{saving: true}`: writes the kept seconds to "Replay <date time>" in the output folder while recording goes on, from the screen's keyframe just before them; `record.status` gives the file as `lastFile` once it is written. Refused when not in instant replay or while a save runs |
| `record.status` | none | `{recording, saving, replay, savingReplay, seconds, lastFile, message}` |

When a recording closes without an error, the Record tab puts it at the end of the first video track (`ProjectController::appendFile`, one undo step), unless "Add the recording to the end of the timeline" is off. `camawesome --record SECONDS` starts and stops through these commands and checks that the recording landed on the timeline.

## In the app

`ProjectController` (`src/app`, a QML element) owns the `Project` and the bus. QML calls `run(name, params)`, `undo()`, `redo()`, and helpers built on commands: `addFiles` (probes each file with FFmpeg, then `media.add`, `track.add` and `clip.add` as one step). A picture (PNG, JPEG, BMP, WebP or TIFF) is media a day long that shows the same frame throughout (`media::VideoDecoder::open` decodes it once), so its clip can be trimmed to any length; it is added 5 s long. See-through parts of a picture (PNG, WebP, GIF) stay see-through: the decoder gives such a picture an alpha plane (`PlaneLayout::Yuva420p`) and the layer shader uses it. An animated GIF plays over and over for as long as its clip, 5 s to start with (its frames are decoded once). Tracks above the first start as solid, upright tiles in a corner; keyframes place, size, turn and animate them. It also offers `splitAt` (every clip under the playhead, one step). It exposes `clips` for the preview, `tracks` for the timeline strip, and `canUndo`, `undoText`, `modified`, `filePath` and `error`. `save` and `load` write and read the project document; loading clears the history. The timeline strip (`TimelineStrip.qml`) turns each gesture into one command when the mouse is released: `clip.move` (with `track` when dropped on another row) and `clip.trim`. It runs the command on the next event-loop turn, because the change rebuilds the delegate that handled the gesture. The strip has a time ruler and zooms: Ctrl+wheel zooms around the pointer, the wheel scrolls, and `=`, `-` and `0` (or Ctrl+=, Ctrl+- and Ctrl+0) zoom in, zoom out and fit. While zoomed, it scrolls to keep the playhead in view. Zoom and scroll are view state, not commands. Clips with sound show a loudness outline: `Waveforms` decodes each file once on a worker thread into 100 peaks per second, and the strip asks `peaks(media, from, to, count)` for the part on screen only. `camawesome --strip-test FILE a.mp4 b.mp4` drives the strip with synthetic mouse input: select, split, trim, move, a refused move, delete, a move to another track, a click and a drag at 4× zoom, scrolled, then undo everything. `camawesome --edit-test FILE a.mp4 b.mp4` runs a split, a move, a refused overlap, undo, redo, save and open, and prints each step.

The saved form is `Project::toJson()` (`"format": "camawesome-project/0"`). `Project::fromJson()` refuses unknown media and overlapping clips.

## Autosave journal

`core::Journal` (`src/core/include/camawesome/core/Journal.hpp`) records every undoable change the bus makes, so a crash loses nothing. `ProjectController` owns one per run, in `<app data>/autosave` (or the portable data folder), and restarts it on New, Open and Save. At startup it offers journals left by runs that are gone (their `QLockFile` is free) through `recoverable`, and `recover(path)` replays one, undo history included. Why: [decision 0018](../../2nd/decisions/0018%20Autosave%20journal.md).

`camawesome --journal-crash FILE a.mp4 b.mp4` edits, writes the project to FILE and exits without cleaning up. `camawesome --journal-recover FILE` then recovers the newest journal and checks that it matches FILE and that undo still works.

## Project commands

`ProjectController` registers these. They are not undoable themselves. A saved project stores each media path absolute and relative to the project file; opening falls back to the relative one when a file has moved (decision 0022). `project.add-files` and `project.append` run timeline commands as one undo step, and `project.open` and `project.new` clear the history.

| Command | Params | Returns |
|---|---|---|
| `media.probe` | `path` | `{path, duration, video, audio}`, read with FFmpeg |
| `project.add-files` | `paths` | the project document: each file on a new track from 0 s. A file with sound and no video (music, a voice-over) goes on an audio track |
| `project.append` | `path` | `{clip}`: at the end of the first video track |
| `project.save` | `path` (optional after the first save) | `{path}` |
| `project.open` | `path` | `{path}` |
| `project.new` | none | null |
| `clip.key-callouts` | `clip` (a recording), `duration` (1.5) | `{keys, added, callouts}`: a `keys` callout (key caps such as Ctrl + S) on an overlay track for each keyboard shortcut or game controller combo (XInput buttons and triggers; presses under 250 ms apart joined, as "A B LT"; "P2 A" with several controllers) pressed during the recording, from `<video>.input.jsonl`, each until the next or `duration` seconds, as one undo step. Recordings keep only shortcuts (a key with Ctrl, Alt or Windows held, F1 to F24, Esc), never typing. In the app: Key callouts on a selected recording |
| `zoom.auto` | `clip` (a recording), `scale` (2) | `{clicks, added, skipped, zooms}`: zooms where the recording was left-clicked, from `<video>.input.jsonl`, as one undo step; places that already have a zoom are skipped |
| `project.missing-media` | none | `[{id, path, name}]`, media whose file is gone |
| `project.relink` | `media`, `path` | `{missing}`: probes the file, runs `media.relink`, then relinks other missing files found by name in the same folder, as one undo step |

## Export commands

`ExportController` registers these once QML sets its `project`. They are not undoable. How export works: [export](export.md).

| Command | Params | Returns |
|---|---|---|
| `export.start` | `path` (.mp4 or .mkv; .gif for an animated GIF without sound; .wav for the sound only, as 16-bit 48 kHz stereo; .png or .jpg for one picture of the frame at `from`), `width`, `height` (the project's frame, `project.set-canvas`; 1920 x 1080 unless set), `fps` (60), `codec` (`h264` or `hevc`), `quality` (`small`, `standard` or `high`: 0.04, 0.08 or 0.16 bits per pixel per frame, two thirds of that for HEVC; or `size`: the bitrate that keeps the file under `sizeMB`), `sizeMB` (10; megabytes of 1,000,000 bytes, with 5% kept back and the sound's 256 kbit/s taken out first; never above `high`), `audio` (true), `from`, `to` (seconds), `captions` (`burn`, `file`, `both` or `none`; default `burn`), `framing` (`fit` or `fill`, for a size that is not 16:9; `fill` when no size is given, else `fit`), `focusX`, `focusY` (0 to 1, what `fill` keeps in view; the project frame's, 0.5 unless set), `motionBlur` (false), `loudness` (LUFS, -40 to -5, e.g. -14; left out: as mixed. The mix is measured first, ITU BS.1770, and every clip turned up or down by the same amount, at most 20 dB) | `{exporting: true, path, frames, captionsFile?, bitrate?}` (`bitrate` with `size`, in bits per second): returns at once; refused while an export runs. With `file` or `both`, the captions in the exported range go to a .srt next to the video, timed from the start of the export |
| `export.queue-shapes` | `shapes`: `[{width, height, framing (`fit` or `fill`; `fill`), suffix}]` | `{queued}`: while a video export runs, the running export and every one queued after it again in each shape, one after another, saved beside it with `suffix` added to the name and the bitrate scaled to the area (a size target is met by each file). Refused when no video export runs |
| `export.status` | none | `{exporting, frames, totalFrames, progress, lastFile, message}` |
| `export.cancel` | none | null: stops at the next frame, keeping what was written |
| `export.marker-frames` | `folder`, `width` (1920), `height` (1080) | `{exporting: true, folder, frames}`: saves the frame at every marker as `NN <label>.png` in the folder (made if missing; characters Windows refuses become spaces, an empty label becomes "Marker N"), in the background like an export; `export.status` counts the pictures. Refused with no markers or while an export runs |
| `plugins.list` | none | `[{name, title, description, builtin}]`: the built-in plugins next to the executable, then the user's own |
| `plugins.install` | `folder` (holding `manifest.json` and `main.js`) | `{name, title, folder}`: loads it once in the sandbox to check it, then copies those two files to `plugins/<folder name>` in the app's data folder. A built-in name is refused. The preview and the export look for a plugin next to the executable first, then there. In the app: Plugins ▾ on the toolbar |

## Preview commands

`PreviewItem` registers these once QML sets its `project`. They are not undoable. See [preview](preview.md).

| Command | Params | Returns |
| --- | --- | --- |
| `preview.play` | `muted` (optional) | `{playing, position, duration, muted, audio}`: `audio` is the output device, or why there is none |
| `preview.pause` | none | the same |
| `preview.seek` | `seconds` | the same |
| `preview.status` | none | the same |
| `editor.select` | `clip` (an id; empty or left out: none) | `{}`: selects the clip as a click on the timeline does, so the inspector shows its settings; not undoable |
| `preview.view` | any of `scale` (0.1 to 8; 1 fits the frame), `x`, `y` (the canvas point at the middle), `fit` | `{scale, x, y, canvasRect, frameRect}`: the editor's view only (rects in preview pixels); not undoable, not saved |

## Agent socket

Local programs and AI agents can drive a running app through the same bus. It's off by default. Switch it on with the "Agents" button in the Preview toolbar (remembered) or with `camawesome --agent` (this run only, and the app prints `agent: Listening on …` to stderr). The app then listens on the local socket `camawesome-agent`: a named pipe on Windows, a Unix socket in the temp folder elsewhere. Only the signed-in user's processes can connect. If another CamAwesome already answers on that name, the second one doesn't listen and says so. Why: [decision 0019](../../2nd/decisions/0019%20Agent%20socket.md).

The protocol is JSON-RPC 2.0, one request per line, answered one line per request (`core::rpc::handleLine`, `src/core/include/camawesome/core/Rpc.hpp`). The method is a command name, and `params` are its params. Requests run on the GUI thread one at a time, exactly as a click would, so they show up in the UI, the undo history and the autosave journal. Notifications (no `id`) and batches work. There are three extra methods: `commands.list` (each command's `name`, `summary`, `params` schema and whether it is `undoable`), `undo` and `redo`.

| `error.code` | Meaning | `error.data.code` |
|---|---|---|
| -32700 | the line is not JSON | |
| -32600 | not a JSON-RPC request, or a line over 4 MB | |
| -32601 | no such method | `unknown_command` |
| -32602 | params don't match the schema | `invalid_params` |
| -32000 | the command refused or failed (an overlap, a missing clip) | `failed` |
| -32001 / -32002 | nothing to undo / redo | `nothing_to_undo` / `nothing_to_redo` |

`camawesome-cli call METHOD [PARAMS]` sends one request and prints the result. It exits with 0 for a result, 1 when the command was refused, and 2 when nothing is listening or the arguments are wrong.

```sh
camawesome-cli call --list
camawesome-cli call project.get
camawesome-cli call clip.split '{"clip":"c3","at":1.5}'
camawesome-cli call undo
camawesome-cli call record.start '{"target":"display","fps":60}'
```

## MCP server

`camawesome-cli mcp` is a [Model Context Protocol](https://modelcontextprotocol.io) server on stdin and stdout, so MCP clients such as Claude Code or Claude Desktop can drive a running CamAwesome. It turns each command from `commands.list` into a tool, with `.` and `-` replaced by `_` (`clip.split` becomes `clip_split`, `project.add-files` becomes `project_add_files`), plus `undo` and `redo`. The tool's input schema is the command's params schema. A tool call goes to the agent socket on a fresh connection, so the app can start or restart while the client stays connected. A refused command comes back as a tool result with `isError: true` and the bus's message, which the model can read and correct.

```sh
claude mcp add camawesome -- camawesome-cli mcp
```

The app has to be running with agents allowed (`--agent`, or "Agents" on). Until it is, `tools/list` fails with a message saying so.

