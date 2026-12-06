# Getting started with CamAwesome

CamAwesome records your screen, microphones, computer sound and webcam, and edits the recording on a timeline with callouts, zooms, captions and transitions. Everything runs on your computer: nothing is uploaded.

This guide covers Windows 10 and 11.

## Install

Pick one:

- **Installer**: run `CamAwesome-<version>-windows-x64.exe` and start CamAwesome from the Start menu. Settings, autosaves, plugins and speech models are kept in `%APPDATA%\CamAwesome`.
- **Portable**: unzip `CamAwesome-<version>-windows-x64-portable.zip` anywhere (a USB stick works) and run `CamAwesome.exe`. Nothing is installed, and everything the app keeps is in the `data` folder next to it. The window title ends in "(portable)".

Until releases are signed, Windows SmartScreen may warn that the app is unrecognised. Choose **More info › Run anyway** if you got the file from the project's releases page.

## Record

The **Record** tab is where a video starts.

1. **Screen**: a whole display, a region of it (drag a rectangle), a single window, or none (sound and webcam only).
2. **Frame rate**: 30, 60 or 120 fps. A warning appears when you ask for more than the display refreshes; 120 fps needs a 120 Hz display.
3. **Microphones**: tick any number. Each one is recorded on its own track, so you can fix or mute one later.
4. **Computer audio** records what the speakers play, on its own track. **Webcam** adds a camera on its own video track.
5. **Save to** and the format: `mkv` keeps each microphone's name on its track, `mp4` plays in more apps. Both survive a crash mid-recording.
6. Press **Record**. By default it counts down 3, 2, 1 first; it can also minimize the window until you stop.

**Ctrl+Shift+R** starts and stops recording from any app. The notification-area icon turns red while recording, and its menu can stop it too. When you stop, the recording is added to the end of the timeline (you can turn that off).

The choices on this tab are remembered for next time. If you plug in a microphone or camera, press **Refresh devices**.

If the app or the computer stops while recording, the next start offers to repair the file. It keeps everything up to the last second or so.

## Edit

The **Preview** tab holds the timeline: one row per track, the preview above it, and the transport (Play, mute, frame steps) below.

- **Add media…** brings in video and sound files; each goes on a track of its own. You can also drop files on the preview, or start with **Open project…**.
- **Select** a clip by clicking it. Its settings appear on the row under the toolbar.
- **Trim** by dragging a clip's left or right edge. **Move** it by dragging, also onto another track. Clips snap to each other and to the playhead; the **Snap** button under the timeline turns that off and on.
- **Split** with **S** at the playhead: the selected clip, or every track when nothing is selected. **Delete** removes the selected clip.
- **Undo** and **Redo** (Ctrl+Z, Ctrl+Y) cover every change.
- Zoom the timeline with **=** and **-**, and **0** fits it all.

Press **F1** (or **Shortcuts**) for every keyboard shortcut.

### Sound

A selected clip with sound shows **Volume**, **Fade in** and **Fade out**, and a **Noise** setting that takes steady background noise (fans, hum, hiss) out. Waveforms show on the timeline. The export limits loud peaks instead of clipping them.

### Callouts, annotations and blur

Each of these is added at the playhead for 3 seconds, on a track of its own, and can be dragged on the preview:

- **Callout** (C): a speech bubble with your text and a pointer.
- **Annotate**: step numbers (N), highlights (H), arrows (A) and blur (B), which pixelates whatever is under it.

### Zoom and the cursor

- **Zoom** (Z) adds a zoom clip: drag its box on the preview to choose what fills the frame. Zooms that touch pan from one to the next.
- A recording made with CamAwesome knows where you clicked. Select it and press **Auto zoom** to zoom in on each click.
- The recorded cursor is drawn smoothly, with rings on clicks. The recording's settings (**Cursor**, **Smooth**, **Click rings**) turn each of those off.

### Motion

A selected video clip has **Motion** settings: position, size, opacity and rotation. Set them at different points of the clip (**Key** adds a keyframe at the playhead) and the clip moves between them, smoothly, steadily or in jumps (**Ease**). You can also drag the picture on the preview. **Presets** has a slow zoom in or out and a pan left or right over the whole clip.

### Transitions

A selected video clip has **In** and **Out** transitions: dissolve, fade through black, slide, push and zoom.

### Captions

- **Caption** (T) adds a caption at the playhead. **Captions… › Open .srt…** brings in a SubRip file; **Save .srt…** writes one.
- **Transcribe** turns a clip's speech into captions on your computer. The first time, **Get speech model** downloads the speech model (142 MB) once.
- A transcribed caption shows its words. Pick some and press **Cut out** to remove them from the video, closing the gap.

### The look

**Look** sets the video on a background with rounded corners and a shadow (midnight, ocean, sunset, forest, graphite, paper), or **full frame** for none.

## Export

Press **Export…** and choose:

- **Shape**: landscape 16:9, or vertical 9:16 or square 1:1, either cropped to fill the frame or whole with bars.
- **Frame rate**: 30, 60 or 120 fps.
- **Motion blur**: blur what moves, as a camera would. Slower to export.
- **Captions**: in the picture, as a separate `.srt` file, both, or neither.

Then pick a file name. The export runs on the graphics card and the sound is mixed in.

### Pictures

- **Save frame…** saves the picture at the playhead as a PNG or JPEG, 1920 × 1080, as the export draws it.
- **Marker frames…** shows when the timeline has markers (Ctrl+M adds one at the playhead). It saves the picture at every marker as a PNG in a folder you pick, named in order after the marker: `01 Title screen.png`, `02 Settings menu.png` and so on. Use it for the steps of a how-to, store page screenshots or release notes.

## Save, recover and reopen

- **Save** (Ctrl+S) writes a `.camawesome` project. It stores where your media is both relative to the project and as a full path, so a project folder can be moved. If media has moved, a banner offers **Locate** for each missing file.
- CamAwesome asks before New, Open or closing the window throws away unsaved changes. The title shows a star (`*`) when there are any.
- Every change is also kept in an autosave journal. After a crash, the next start offers to recover the unsaved work, with its undo history. It may also offer the crash report it saved; nothing is sent anywhere.
- The start screen lists your recent projects.

## Plugins

Callouts, steps, highlights and arrows are plugins: small JavaScript programs that draw shapes and text, run in a sandbox with no access to your files or the network. **Plugins › Add plugin folder…** installs one you were given, and the Plugins menu adds its clips. Writing plugins: [docs/dev/plugins.md](../dev/plugins.md).

## AI agents

CamAwesome can be driven by an AI agent or a script on your computer: **Agents: off** in the toolbar turns on a local socket for it, and `camawesome-cli mcp` connects an MCP client such as Claude. It is off until you turn it on, and only programs running as you on this computer can connect. Commands: [docs/dev/commands.md](../dev/commands.md).
