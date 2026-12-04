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
| `track.add` | `kind` (`video` or `audio`), `name`, `at` (index) | `{id, index}` |
| `clip.add` | `track`, `media`, `start`, `in` (0), `duration` (rest of the media) | the clip |
| `clip.move` | `clip`, `start`, `track` (optional, to change track) | the clip |
| `clip.trim` | `clip`, `edge` (`start` or `end`), `to` (timeline seconds) | the clip |
| `clip.split` | `clip`, `at` | `{left, right}` |
| `clip.delete` | `clip` | null |
| `caption.add` | `start`, `duration` (3), `text` | the caption, on the caption track (made when needed) |
| `caption.set` | `clip`, `text` | the caption |
| `captions.import` | `srt` (SubRip text), `offset` (seconds, 0), `replace` (false) | `{added, skipped, track}`: one undo step; captions that land on an existing one are skipped |
| `captions.srt` | none | `{srt, count}`: the captions as SubRip text |
| `captions.open` | `path` (a .srt file), `offset`, `replace` | as `captions.import` (app only) |
| `captions.transcribe` | `clip` (with sound), `model` (a ggml file; default: found as in building.md), `language` (`auto`) | `{started, model}`: turns the clip's speech into captions in the background, added as one undo step when done (app only; needs a build with whisper.cpp) |
| `captions.transcribe-status` | none | `{running, progress, added, skipped, error, cancelled}` for the last transcription |
| `captions.transcribe-cancel` | none | `{running}`: stops it; what was found so far is added |
| `captions.save` | `path` | `{path, count}`: writes the captions as a .srt file (app only) |
| `clip.set-cursor` | `clip` (a recording), any of `show`, `scale` (0.25 to 8, 1 as recorded), `smooth` (seconds averaged, 0 to 1; 0 off), `clickRings` | the clip |
| `clip.set-audio` | `clip`, any of `volume` (0 to 4, 1 as recorded), `fadeIn`, `fadeOut` (seconds; together no longer than the clip) | the clip |
| `callout.add` | `start`, `duration` (3), `text` ("Note"), `x`, `y`, `targetX`, `targetY` (canvas pixels, 1920×1080), `color`, `textColor`, `size`, `track` (optional) | the clip, plus `track` |
| `callout.set` | `clip`, then any of the `callout.add` params except `start`, `duration`, `track` | the clip |
| `zoom.add` | `start`, `duration` (3), `scale` (2, 1 to 8), `x`, `y` (960, 540: the point zoomed on, canvas units), `ease` (0.4 s) | the clip, plus `track` |
| `zoom.set` | `clip`, then any of `scale`, `x`, `y`, `ease` | the clip |
| `project.get` | none | the project document, plus `duration` |

A **callout** is a plugin clip: instead of media it names a plugin (`callout`) and its params, and it lives on an `overlay` track, drawn above every video track. `clip.move`, `clip.trim`, `clip.split` and `clip.delete` work on callouts too. A callout's `in` is the animation time at its start, so the second half of a split carries on mid-animation. `callout.add` without `track` picks the lowest overlay track with room, or adds one on top, so callouts at the same time stack. Callouts and media never share a track. In the app, the selected callout shows two handles on the preview: drag the round one to move the box and the small one to move the arrow's tip. Each drag is one `callout.set`. Selecting a callout moves the playhead into it if it is outside.

A **zoom** is a clip on the zoom track (made on first use, one per project, since zooms never overlap). For its length the picture shows part of the canvas, `scale` times larger around `x`, `y`, easing in from the whole picture and back out over `ease` seconds; callouts zoom with it. `clip.move`, `clip.trim`, `clip.split` and `clip.delete` work on zooms. In the app, Zoom (Z) adds one at the playhead; a selected zoom shows the whole picture with its frame drawn on it, to drag, and a Scale box on the toolbar. **Auto zoom** (`zoom.auto`, or the Auto zoom button on a selected recording with its clicks saved) groups left clicks that come within 2.5 s of each other and fit in one zoomed view, and zooms on the middle of each group from 0.7 s before its first click to 1.5 s after its last. Why: [decision 0023](../../2nd/decisions/0023%20Zoom%20clips.md).

A **caption** is a clip on the caption track (one per project, since captions follow one another) with `plugin: "caption"` and its `text`. It is drawn at the bottom of the frame, over everything, up to three lines wrapped at about 44 characters, and is never zoomed. `captions.open` and `captions.save` read and write SubRip (.srt) files, the format video sites take. **Transcribe** (`captions.transcribe`, or the Transcribe button on a selected clip with sound) runs whisper.cpp on the clip's sound on this computer and adds a caption per sentence or so, starting where the speech does; nothing leaves the machine. Why: [decision 0026](../../2nd/decisions/0026%20On-device%20transcription.md). In the app, Caption (T) adds one at the playhead with its text ready to type, and the Captions… menu opens and saves .srt files. Why: [decision 0025](../../2nd/decisions/0025%20Captions.md).

A recording's **cursor** is not in its video: the recorder saves its path and clicks in `<video>.input.jsonl`, and the editor draws it over the clip in the preview and the export, as a white arrow with a ring at each left click. `clip.set-cursor` hides it, sizes it, smooths its path or turns the rings off; the settings live in the clip's params, so a split keeps them on both halves. In the app, selecting such a recording shows Cursor, Smooth and Click rings boxes on the toolbar. Why: [decision 0024](../../2nd/decisions/0024%20Cursor%20drawn%20by%20the%20editor.md).

A clip's **sound** has a volume and a fade in and fade out (`clip.set-audio`), used by the export. A split keeps the volume on both halves, the fade in on the left one and the fade out on the right one. In the app, selecting a clip with sound shows a Volume slider and Fade in and out boxes on the toolbar, and its waveform on the strip takes the shape of the volume and fades. Why: [decision 0021](../../2nd/decisions/0021%20Callouts%20as%20plugin%20clips.md).

Clips on a track never overlap; a change that would overlap is refused and changes nothing. Trimming the start edge moves the clip's start and in point together, so the end stays put. Each change is one undo step that restores the whole project as it was. That's simple and always correct, and per-command inverses can replace it if large projects make snapshots slow.

## Recording commands

`RecorderController` registers these on the project's bus once QML sets its `project`. They change no project state, so they are not undoable and leave the history alone.

| Command | Params | Returns |
|---|---|---|
| `record.start` | `target` (`display`, `window` or `none`), `display` (index), `region` ([x, y, w, h], physical pixels), `window` (handle), `fps` (1 to 240, 60), `microphones` (ids), `systemAudio`, `camera` (id), `format` (`mkv` or `mp4`) | `{recording: true}`; refused while recording |
| `record.stop` | none | `{saving: true}`: returns at once while the file closes |
| `record.status` | none | `{recording, saving, seconds, lastFile, message}` |

When a recording closes without an error, the Record tab puts it at the end of the first video track (`ProjectController::appendFile`, one undo step), unless "Add the recording to the end of the timeline" is off. `camawesome --record SECONDS` starts and stops through these commands and checks that the recording landed on the timeline.

## In the app

`ProjectController` (`src/app`, a QML element) owns the `Project` and the bus. QML calls `run(name, params)`, `undo()`, `redo()`, and helpers built on commands: `addFiles` (probes each file with FFmpeg, then `media.add`, `track.add` and `clip.add` as one step) and `splitAt` (every clip under the playhead, one step). It exposes `clips` for the preview, `tracks` for the timeline strip, and `canUndo`, `undoText`, `modified`, `filePath` and `error`. `save` and `load` write and read the project document; loading clears the history. The timeline strip (`TimelineStrip.qml`) turns each gesture into one command when the mouse is released: `clip.move` (with `track` when dropped on another row) and `clip.trim`. It runs the command on the next event-loop turn, because the change rebuilds the delegate that handled the gesture. The strip has a time ruler and zooms: Ctrl+wheel zooms around the pointer, the wheel scrolls, and `=`, `-` and `0` (or Ctrl+=, Ctrl+- and Ctrl+0) zoom in, zoom out and fit. While zoomed, it scrolls to keep the playhead in view. Zoom and scroll are view state, not commands. Clips with sound show a loudness outline: `Waveforms` decodes each file once on a worker thread into 100 peaks per second, and the strip asks `peaks(media, from, to, count)` for the part on screen only. `camawesome --strip-test FILE a.mp4 b.mp4` drives the strip with synthetic mouse input: select, split, trim, move, a refused move, delete, a move to another track, a click and a drag at 4× zoom, scrolled, then undo everything. `camawesome --edit-test FILE a.mp4 b.mp4` runs a split, a move, a refused overlap, undo, redo, save and open, and prints each step.

The saved form is `Project::toJson()` (`"format": "camawesome-project/0"`). `Project::fromJson()` refuses unknown media and overlapping clips.

## Autosave journal

`core::Journal` (`src/core/include/camawesome/core/Journal.hpp`) records every undoable change the bus makes, so a crash loses nothing. `ProjectController` owns one per run, in `<app data>/autosave` (or the portable data folder), and restarts it on New, Open and Save. At startup it offers journals left by runs that are gone (their `QLockFile` is free) through `recoverable`, and `recover(path)` replays one, undo history included. Why: [decision 0018](../../2nd/decisions/0018%20Autosave%20journal.md).

`camawesome --journal-crash FILE a.mp4 b.mp4` edits, writes the project to FILE and exits without cleaning up. `camawesome --journal-recover FILE` then recovers the newest journal and checks that it matches FILE and that undo still works.

## Project commands

`ProjectController` registers these. They are not undoable themselves. A saved project stores each media path absolute and relative to the project file; opening falls back to the relative one when a file has moved (decision 0022). `project.add-files` and `project.append` run timeline commands as one undo step, and `project.open` and `project.new` clear the history.

| Command | Params | Returns |
|---|---|---|
| `media.probe` | `path` | `{path, duration, video, audio}`, read with FFmpeg |
| `project.add-files` | `paths` | the project document: each file on a new track from 0 s |
| `project.append` | `path` | `{clip}`: at the end of the first video track |
| `project.save` | `path` (optional after the first save) | `{path}` |
| `project.open` | `path` | `{path}` |
| `project.new` | none | null |
| `zoom.auto` | `clip` (a recording), `scale` (2) | `{clicks, added, skipped, zooms}`: zooms where the recording was left-clicked, from `<video>.input.jsonl`, as one undo step; places that already have a zoom are skipped |
| `project.missing-media` | none | `[{id, path, name}]`, media whose file is gone |
| `project.relink` | `media`, `path` | `{missing}`: probes the file, runs `media.relink`, then relinks other missing files found by name in the same folder, as one undo step |

## Export commands

`ExportController` registers these once QML sets its `project`. They are not undoable. How export works: [export](export.md).

| Command | Params | Returns |
|---|---|---|
| `export.start` | `path` (.mp4 or .mkv), `width` (1920), `height` (1080), `fps` (60), `codec` (`h264` or `hevc`), `audio` (true), `from`, `to` (seconds) | `{exporting: true, path, frames}`: returns at once; refused while an export runs |
| `export.status` | none | `{exporting, frames, totalFrames, progress, lastFile, message}` |
| `export.cancel` | none | null: stops at the next frame, keeping what was written |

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

