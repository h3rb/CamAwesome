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
4. **Computer audio** records what the speakers play, on its own track. **Webcam** records the camera with the screen, in the same file. When the recording goes on the timeline (or you add it with Add media…), the camera is copied into a file of its own beside it, "<name> webcam.mkv", and placed on a video track above the screen, in the bottom right corner. Move, resize or reshape it like any clip.
5. **Save to** and the format: `mkv` keeps each microphone's name on its track, `mp4` plays in more apps. Both survive a crash mid-recording.
6. Press **Record**. By default it counts down 3, 2, 1 first; it can also minimize the window until you stop.

**Ctrl+Shift+R** starts and stops recording from any app. The notification-area icon turns red while recording, and its menu can stop it too. When you stop, the recording is added to the end of the timeline (you can turn that off).

While recording, press **Marker** or **Ctrl+Shift+F8** from any app to mark a moment worth coming back to, such as a bug as it happens. The markers go on the timeline with the recording, named Marker 1, Marker 2 and so on, so you can jump to them and rename them. They're saved next to the recording as it goes (`<recording>.markers.json`), so they come back when you add the file again, even after a crash.

### Instant replay

To catch a moment you didn't know was coming, such as a bug or a great play, tick **Instant replay: Keep only the last** and pick 15 seconds, 30 seconds, 1 minute or 2 minutes, then press **Start replay**. CamAwesome records as usual but keeps only that last stretch, in memory, so it can run all session without filling the disk. When something worth keeping happens, press **Save replay** or **Ctrl+Shift+F9** from any app. The stretch is saved as "Replay" with the date and time in your recordings folder, and added to the timeline like a recording. Recording goes on, so you can save again later. **Stop** ends it; anything not saved is thrown away.

A replay starts on the last keyframe before the stretch, so it can run up to a second or two longer than you picked. Webcam, microphones and computer audio are kept too; cursor data for auto-zoom is not.

The choices on this tab are remembered for next time. If you plug in a microphone or camera, press **Refresh devices**.

If the app or the computer stops while recording, the next start offers to repair the file. It keeps everything up to the last second or so.

## Edit

The **Preview** tab has, from the top: the toolbar, the picture, the **inspector**, the timeline (one row per track) and the transport (Play, mute, frame steps).

- **Add media…** brings in video and sound files; each goes on a track of its own. You can also drop files on the preview, or start with **Open project…**.
- **Select** a clip by clicking it. Its settings appear in the inspector, the bar between the picture and the timeline. The inspector stays in place when nothing is selected, so the picture does not move.
- **Trim** by dragging a clip's left or right edge. **Move** it by dragging, also onto another track. Clips snap to each other and to the playhead; the **Snap** button under the timeline turns that off and on.
- **Split** with **S** at the playhead: the selected clip, or every track when nothing is selected. **Delete** removes the selected clip, and **Shift+Delete** also closes the gap it leaves.
- **Copy and paste** with Ctrl+C and Ctrl+V (a copy at the playhead on its track), **Ctrl+D** duplicates a clip right after itself, and **Alt+Left / Alt+Right** nudge it a frame (with Shift, a second).
- **Mark a part** with **I** and **O** at the playhead (Alt+X clears it). **Cut range** (Ctrl+Shift+X) takes it out of every track and closes the gap, **Loop** (L) plays it over and over, and Export can export only that part.
- **Insert time…** puts a gap into every track at the playhead, and everything later moves later.
- **Tracks**: the eye hides a track and the speaker mutes it. Double-click a track's name to rename it; right-click it to close its gaps, move it up or down, or delete it.
- **Markers**: **Ctrl+M** adds one at the playhead (Ctrl+Left and Ctrl+Right jump between them). Click a marker to go there, drag it to move it, double-click to rename it, and right-click to delete it or **Copy markers as YouTube chapters**.
- **Media (N)…** lists every file in the project, how many clips use it, and whether it is missing. **Add at playhead** puts one on the timeline again; **Remove** takes an unused one out.
- **Guides** draws lines over the picture to frame shots by: thirds, safe areas, and the vertical 9:16 and square 1:1 crops. They are never exported.
- **Undo** and **Redo** (Ctrl+Z, Ctrl+Y) cover every change.
- Zoom the timeline with **=** and **-**, and **0** fits it all.
- Zoom the **canvas view** with the mouse wheel over the picture, or the **−** and **+** buttons at its bottom right (Ctrl+Shift+= and Ctrl+Shift+-), from 10% to 800%. Zoomed out, you see the pasteboard around the frame: callouts, pictures and clips can wait there, dimmed, and are not exported until they move onto the frame. Drag off the frame or with the middle button to move the view; click the percentage (Ctrl+Shift+1) to fit the frame again. This changes only what you see, never the video.
- **Frame** in the toolbar sets the project's size: HD, 720p, 1440p, 4K, vertical 9:16, square, 4:5, ultrawide, or a custom size. Export makes that size by default. A frame of another shape than 16:9 is that shape taken out of the canvas (**Custom size…** also sets where); the rest of the canvas is pasteboard, dimmed and not exported, and guides follow the frame.

Press **F1** (or **Shortcuts**) for every keyboard shortcut. Every button and box says what it does when you hover over it.

**Preferences** (top right) sets how buttons look: **Icon and label**, or **Icon only**, which fits the toolbar in one row. Buttons that show a state, such as **Agents: on**, **Loop ✓** and **Media (3)…**, keep their label either way.

### Sound

A selected clip with sound shows, in the inspector:

- **Volume**, **Fade in** and **Fade out**. **Normalize** sets the volume so the loudest moment is just under full scale.
- **Duck**: turns this clip down while other sound plays, such as music under a voice-over.
- **Noise**: takes steady background noise (fans, hum, hiss) out, kept, reduced or removed.
- **Voice**: makes speech clearer: rumble out, boominess down, consonants forward.
- **Cut pauses…** finds the pauses in the clip's speech, says how many and how long, and cuts them out of every track on your OK.
- **Separate audio** puts a video's sound on an audio track of its own, to move or trim apart from the picture.

Waveforms show on the timeline. The export limits loud peaks instead of clipping them, and can bring the whole mix to a set loudness.

### Callouts, annotations and blur

Each of these is added at the playhead for 3 seconds, on a track of its own, and can be dragged on the preview:

- **Callout** (C): a speech bubble with your text and a pointer.
- **Annotate**: step numbers (N), highlights (H), arrows (A) and blur (B), which pixelates whatever is under it, and a **Title** or **Lower third** (a name and role along the bottom).

### Zoom and the cursor

- **Zoom** (Z) adds a zoom clip: drag its box on the preview to choose what fills the frame. Zooms that touch pan from one to the next.
- A recording made with CamAwesome knows where you clicked. Select it and press **Auto zoom** to zoom in on each click.
- The recorded cursor is drawn smoothly, with rings on clicks. The recording's settings (**Cursor**, **Smooth**, **Click rings**) turn each of those off.
- **Key callouts** shows the keyboard shortcuts pressed in a recording (such as Ctrl + S) as key caps, and the buttons pressed on an Xbox or other XInput game controller (A, B, LT, D-pad ↑). Buttons pressed less than a quarter second apart show together as a combo, such as "A B LT". With two or more controllers, each is labelled P1, P2 and so on. Typing is never recorded.

### Motion

A selected video clip has **Motion** settings: position, size, opacity and rotation. Set them at different points of the clip (**Key** adds a keyframe at the playhead, and the arrows beside it jump between keyframes) and the clip moves between them, smoothly, steadily or in jumps (**Ease**). You can also drag the picture on the preview. **Presets** has a slow zoom in or out and a pan left or right over the whole clip.

Its picture can also be changed:

- **Flip**: mirror it left to right (a webcam as in a mirror) or turn it upside down.
- **Shape**: rounded corners, or a circle from its middle (a webcam bubble; crop it to choose what is in the circle). **Border** draws a line round it, following its shape.
- **Background**: makes a green or blue backdrop see-through, so the tracks below show behind the person.
- **Crop…** cuts away its edges, and **Colour…** sets brightness, contrast and saturation.
- **Speed** plays it faster or slower (the clips after it on its track move with it; the sound changes pitch), and **Freeze frame** holds the picture at the playhead for 2 seconds.

Pictures (PNG, JPEG, WebP, BMP, TIFF and animated GIF) work the same way: add one with **Add media…** and it goes on a track of its own, above the video, in a corner. Its see-through parts stay see-through, so a logo shows without a box round it, and an animated GIF plays over and over for as long as its clip. Place, size, turn and animate it with Motion.

### Transitions

A selected video clip has **In** and **Out** transitions: dissolve, fade through black, slide, push and zoom.

### Captions

- **Caption** (T) adds a caption at the playhead. **Captions… › Open .srt…** brings in a SubRip file; **Save .srt…** writes one.
- **Transcribe** turns a clip's speech into captions on your computer. The first time, **Get speech model** downloads the speech model (142 MB) once.
- A transcribed caption shows its words. Pick some and press **Cut out** to remove them from the video, closing the gap.
- **Captions… › Cut filler words…** finds "um", "uh" and the like in transcribed captions and, on your OK, cuts them out of every track.
- **Captions… › Caption style** sets their size, place (bottom or top), box and colour.

### The look

**Look** sets the video on a background with rounded corners and a shadow (midnight, ocean, sunset, forest, graphite, paper), or **full frame** for none.

## Export

Press **Export…** and choose:

- **Shape**: landscape 16:9, or vertical 9:16 or square 1:1, either cropped to fill the frame or whole with bars. **Follows the cursor** crops too, but moves with the recorded cursor like a camera operator: it holds still while the pointer moves about the middle and glides after it when it nears an edge. Where no recording with a cursor is on screen, the crop stays where it was.
- **Frame rate**: 30, 60 or 120 fps.
- **Codec**: H.264 plays everywhere; HEVC looks the same in about two thirds of the size, but some older players and sites cannot play it.
- **Quality**: smaller file, standard or high, or **Fit under a file size** for a chat or site with an upload limit. With that one, set **Largest file** (10 MB unless you change it) and the bitrate is picked so the whole video stays under it. A long video squeezed into a small size looks soft, so trim it or lower the size and frame rate first.
- **Motion blur**: blur what moves, as a camera would. Slower to export.
- **Captions**: in the picture, as a separate `.srt` file, both, or neither.
- **Loudness**: as mixed, or measured and brought to -14 LUFS (YouTube, Spotify), -16 (podcasts) or -23 (broadcast), so the site does not turn it down.
- **Part**: only the part marked with I and O, or the whole timeline.
- **Every shape**: to post one edit everywhere. After the shape you picked, CamAwesome saves the other two beside it, named with (16x9), (9x16) or (1x1). Cancel stops the rest.
- **Chapters** (when the timeline has markers): one file per part between markers, named after your file, a number and the marker, such as `Lesson - 02 Setting up.mp4`. The part before the first marker is the intro. With **Every shape** too, each chapter comes in every shape.

Then pick a file name. The export runs on the graphics card and the sound is mixed in. Besides MP4 and MKV video, the same dialog makes an **animated GIF** (no sound; small, medium or large) or a **WAV** of the sound only, for a podcast or an audio editor.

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
