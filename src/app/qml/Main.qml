// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import CamAwesome

ApplicationWindow {
    id: window
    required property list<string> initialFiles
    property string hardware: "software"
    // --agent turns the agent socket on for this run, whatever the saved setting says.
    property bool agentSocket: false

    visible: true
    color: "#121214"
    palette {
        window: "#18181b"
        windowText: "#e4e4e7"
        base: "#232327"
        alternateBase: "#2a2a2e"
        text: "#e4e4e7"
        button: "#2a2a2e"
        buttonText: "#e4e4e7"
        highlight: "#3b82f6"
        highlightedText: "#ffffff"
        placeholderText: "#8a8a90"
        mid: "#3a3a40"
        dark: "#101012"
        light: "#3a3a40"
    }
    // "name.camawesome * - CamAwesome 1.0": the star marks unsaved changes, also in a project never saved.
    title: (project.filePath !== "" ? project.filePath.split("/").pop() + (project.modified ? " *" : "") + " - "
                                    : project.modified ? qsTr("Untitled") + " * - " : "")
           + qsTr("CamAwesome %1").arg(appVersion) + (portableMode ? qsTr(" (portable)") : "")

    ProjectController {
        id: project
        objectName: "project"
    }

    Settings {
        id: agentSettings
        category: "agent"
        property bool enabled: false
    }
    // Lines drawn over the preview only (never exported): thirds, safe areas, and what a vertical or square
    // cropped export keeps.
    Settings {
        id: guides
        category: "guides"
        property bool thirds: false
        property bool safe: false
        property bool vertical: false
        property bool square: false
    }
    // JSON-RPC for agents and camawesome-cli call: off unless switched on (toolbar) or --agent.
    AgentServer {
        id: agent
        objectName: "agent"
        project: project
        enabled: window.agentSocket || agentSettings.enabled
    }
    // Renders the timeline to a video file in the background (also export.start on the bus).
    ExportController {
        id: exporter
        objectName: "exporter"
        project: project
    }
    // camawesome project.camawesome opens the project; camawesome a.mkv b.mkv makes a timeline from the files.
    Component.onCompleted: {
        if (initialFiles.length === 1 && initialFiles[0].toLowerCase().endsWith(".camawesome"))
            project.load(initialFiles[0])
        else if (initialFiles.length > 0)
            project.addFiles(initialFiles)
    }

    FileDialog {
        id: addDialog
        title: qsTr("Add media")
        fileMode: FileDialog.OpenFiles
        nameFilters: [qsTr("Media (*.mkv *.mp4 *.mov *.webm *.mp3 *.wav *.m4a *.flac *.ogg *.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff *.gif)"), qsTr("Video (*.mkv *.mp4 *.mov *.webm)"), qsTr("Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff *.gif)"), qsTr("Sound (*.mp3 *.wav *.m4a *.flac *.ogg)"), qsTr("All files (*)")]
        onAccepted: project.addUrls(selectedFiles)
    }
    FileDialog {
        id: openDialog
        title: qsTr("Open project")
        nameFilters: [qsTr("CamAwesome projects (*.camawesome)"), qsTr("All files (*)")]
        onAccepted: project.loadUrl(selectedFile)
    }
    // Unsaved changes are asked about before New, Open and closing the window: a clean exit drops the
    // autosave journal, so without this they would be gone.
    property var afterSave: null // what to do once the Save dialog has saved, or null
    property bool closeAnyway: false
    // Runs `action` now if nothing is unsaved, else after the user saves or chooses not to.
    function whenSaved(action) {
        if (!project.modified) {
            action()
            return
        }
        savePrompt.action = action
        savePrompt.open()
    }
    function askNew() {
        window.whenSaved(() => { timeline.selectedClip = ""; project.newProject() })
    }
    function askOpen() {
        window.whenSaved(() => openDialog.open())
    }
    onClosing: (close) => {
        if (window.closeAnyway || !project.modified) return
        close.accepted = false
        window.whenSaved(() => { window.closeAnyway = true; window.close() })
    }
    Dialog {
        id: savePrompt
        objectName: "savePrompt"
        property var action: null
        title: qsTr("Save changes?")
        modal: true
        anchors.centerIn: parent
        Overlay.modal: Rectangle { color: "#99000000" }
        standardButtons: Dialog.Save | Dialog.Discard | Dialog.Cancel
        Component.onCompleted: standardButton(Dialog.Discard).text = qsTr("Don't save")
        Label {
            text: project.filePath !== ""
                  ? qsTr("Save the changes to %1 first?").arg(project.filePath.split("/").pop())
                  : qsTr("This project hasn't been saved. Save it first?")
        }
        function proceed() {
            const a = savePrompt.action
            savePrompt.action = null
            if (a !== null) a()
        }
        onAccepted: {
            if (project.filePath === "") {
                window.afterSave = savePrompt.action
                savePrompt.action = null
                saveDialog.open()
            } else if (project.save(project.filePath)) {
                proceed()
            }
        }
        onDiscarded: {
            close()
            proceed()
        }
        onRejected: action = null
    }
    FileDialog {
        id: saveDialog
        title: qsTr("Save project")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "camawesome"
        nameFilters: [qsTr("CamAwesome projects (*.camawesome)")]
        onAccepted: {
            const then = window.afterSave
            window.afterSave = null
            if (project.saveUrl(selectedFile) && then !== null) then()
        }
        onRejected: window.afterSave = null
    }
    FileDialog {
        id: srtOpenDialog
        title: qsTr("Open captions")
        nameFilters: [qsTr("SubRip captions (*.srt)"), qsTr("All files (*)")]
        onAccepted: project.run("captions.open", { path: window.localPath(selectedFile) })
    }
    FileDialog {
        id: srtSaveDialog
        title: qsTr("Save captions")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "srt"
        nameFilters: [qsTr("SubRip captions (*.srt)")]
        onAccepted: project.run("captions.save", { path: window.localPath(selectedFile) })
    }
    // Export settings, kept between runs. Export… on the toolbar opens this, then the file dialog.
    Dialog {
        id: exportOptions
        objectName: "exportOptions"
        title: qsTr("Export")
        modal: true
        anchors.centerIn: parent
        Overlay.modal: Rectangle { color: "#99000000" }
        standardButtons: Dialog.Ok | Dialog.Cancel
        Component.onCompleted: standardButton(Dialog.Ok).text = qsTr("Choose file…")
        onAccepted: {
            exporter.fromSeconds = exportRange.checked ? Math.max(window.rangeIn, 0) : 0
            exporter.toSeconds = exportRange.checked && window.rangeOut >= 0 ? window.rangeOut : -1
            exporter.loudness = exportOptions.gif ? 0 : exportLoudness.currentValue
            exporter.targetMB = exportSizeMB.value
            exporter.splitChapters = exportChapters.visible && exportChapters.checked
            exportDialog.open()
        }

        Settings {
            category: "export"
            property alias allShapes: exportAllShapes.checked
            property alias chapters: exportChapters.checked
            property alias shape: exportShape.currentIndex
            property alias fps: exportFps.currentIndex
            property alias motionBlur: exportBlur.checked
            property alias captions: exportCaptions.currentIndex
            property alias format: exportFormat.currentIndex
            property alias gifWidth: gifWidth.currentIndex
            property alias gifFps: gifFps.currentIndex
            property alias codec: exportCodec.currentIndex
            property alias quality: exportQuality.currentIndex
            property alias sizeMB: exportSizeMB.value
            property alias loudness: exportLoudness.currentIndex
        }
        readonly property bool gif: exportFormat.currentIndex === 1
        readonly property bool wav: exportFormat.currentIndex === 2

        GridLayout {
            columns: 2
            columnSpacing: 16
            rowSpacing: 10

            Label { text: qsTr("Format") }
            ComboBox {
                id: exportFormat
                objectName: "exportFormat"
                Layout.preferredWidth: 240
                model: [qsTr("Video (MP4 or MKV)"), qsTr("Animated GIF (no sound)"), qsTr("Sound only (WAV)")]
                ToolTip.visible: hovered
                ToolTip.text: exportOptions.wav ? qsTr("The mix as the video would sound, for a podcast or an audio editor")
                                                : qsTr("A GIF plays anywhere a picture can go, such as chats, issues and docs. Keep it short and small")
            }

            Label { text: qsTr("Shape"); visible: !exportOptions.wav }
            // Landscape as edited, or vertical and square for phones and feeds.
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("The shape and size of the video. The project frame is what you see in the preview; the others crop the picture to fill the frame, show all of it with bars, or follow the recorded cursor")
                id: exportShape
                objectName: "exportShape"
                visible: !exportOptions.wav
                Layout.preferredWidth: 240
                textRole: "text"
                model: [
                    // The project's frame (project.set-canvas): its size and its part of the canvas.
                    { text: project.canvas.width === 1920 && project.canvas.height === 1080 ? qsTr("Landscape 16:9 (the project frame)")
                                                                                         : qsTr("Project frame, %1 × %2").arg(project.canvas.width).arg(project.canvas.height),
                      width: project.canvas.width, height: project.canvas.height, framing: "fill" },
                    { text: qsTr("Vertical 9:16, cropped"), width: 1080, height: 1920, framing: "fill" },
                    { text: qsTr("Vertical 9:16, whole"), width: 1080, height: 1920, framing: "fit" },
                    { text: qsTr("Square 1:1, cropped"), width: 1080, height: 1080, framing: "fill" },
                    { text: qsTr("Square 1:1, whole"), width: 1080, height: 1080, framing: "fit" },
                    { text: qsTr("Vertical 9:16, follows the cursor"), width: 1080, height: 1920, framing: "follow" },
                    { text: qsTr("Square 1:1, follows the cursor"), width: 1080, height: 1080, framing: "follow" },
                    { text: qsTr("Landscape 16:9, the whole canvas"), width: 1920, height: 1080, framing: "fit" }
                ]
            }
            Item { Layout.preferredWidth: 1; visible: !exportOptions.wav }
            Label {
                visible: !exportOptions.wav
                Layout.preferredWidth: 240
                wrapMode: Text.Wrap
                opacity: 0.7
                text: qsTr("Cropped fills the frame and cuts off the sides of the picture; whole shows all of it with bars; follows the cursor crops like cropped, but moves with the recorded cursor.")
            }

            Label { text: qsTr("GIF size"); visible: exportOptions.gif }
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("How wide the GIF is (the longer side, for a tall one). Smaller loads faster in chats and docs")
                id: gifWidth
                objectName: "gifWidth"
                visible: exportOptions.gif
                Layout.preferredWidth: 240
                model: [qsTr("Small (480 px)"), qsTr("Medium (640 px)"), qsTr("Large (960 px)")]
                currentIndex: 1
                readonly property int pixels: [480, 640, 960][currentIndex]
            }
            Label { text: qsTr("GIF frame rate"); visible: exportOptions.gif }
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Frames per second in the GIF. Fewer makes a smaller file; motion looks less smooth")
                id: gifFps
                objectName: "gifFps"
                visible: exportOptions.gif
                Layout.preferredWidth: 240
                model: ["10 fps", "15 fps", "20 fps"]
                currentIndex: 1
            }

            Label { text: qsTr("Frame rate"); visible: !exportOptions.gif && !exportOptions.wav }
            ComboBox {
                visible: !exportOptions.gif && !exportOptions.wav
                id: exportFps
                objectName: "exportFps"
                Layout.preferredWidth: 240
                model: ["30 fps", "60 fps", "120 fps"]
                currentIndex: 1
                ToolTip.visible: hovered
                ToolTip.text: qsTr("120 keeps every frame of a 120 fps recording")
            }

            Label { text: qsTr("Codec"); visible: !exportOptions.gif && !exportOptions.wav }
            ComboBox {
                id: exportCodec
                objectName: "exportCodec"
                visible: !exportOptions.gif && !exportOptions.wav
                Layout.preferredWidth: 240
                textRole: "text"
                valueRole: "value"
                model: [{ text: qsTr("H.264 (plays everywhere)"), value: "h264" },
                        { text: qsTr("HEVC (smaller files)"), value: "hevc" }]
                ToolTip.visible: hovered
                ToolTip.text: qsTr("HEVC looks the same in about two thirds of the size, but some older players and sites cannot play it")
            }
            Label { text: qsTr("Quality"); visible: !exportOptions.gif && !exportOptions.wav }
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("How many bits the video gets: smaller file, standard, high, or picked so the file fits under a size")
                id: exportQuality
                objectName: "exportQuality"
                visible: !exportOptions.gif && !exportOptions.wav
                Layout.preferredWidth: 240
                textRole: "text"
                valueRole: "value"
                model: [{ text: qsTr("Smaller file"), value: "small" },
                        { text: qsTr("Standard"), value: "standard" },
                        { text: qsTr("High (sharper text, bigger file)"), value: "high" },
                        { text: qsTr("Fit under a file size"), value: "size" }]
                currentIndex: 1
            }
            Label {
                text: qsTr("Largest file")
                visible: exportSizeMB.visible
            }
            SpinBox {
                id: exportSizeMB
                objectName: "exportSizeMB"
                visible: !exportOptions.gif && !exportOptions.wav && exportQuality.currentValue === "size"
                Layout.preferredWidth: 160
                from: 1
                to: 4000
                value: 10
                editable: true
                textFromValue: (v, locale) => qsTr("%1 MB").arg(v)
                valueFromText: (text, locale) => parseInt(text) || 1
                ToolTip.visible: hovered
                ToolTip.text: qsTr("For sites and chats with an upload limit: the bitrate is picked so the whole video stays under this size. A long video in a small size looks soft.")
            }

            Label { text: qsTr("Motion blur"); visible: !exportOptions.wav }
            CheckBox {
                id: exportBlur
                objectName: "exportBlur"
                visible: !exportOptions.wav
                text: qsTr("Blur what moves, as a camera would")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Zooms, slides, keyframes and the cursor. Exports take several times longer")
            }

            Label { text: qsTr("Captions"); visible: !exportOptions.wav }
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Captions drawn into the picture, saved beside it as an .srt file that players and sites can turn on and off, both, or neither")
                id: exportCaptions
                objectName: "exportCaptions"
                visible: !exportOptions.wav
                // A GIF can only carry them in the picture.
                enabled: !exportOptions.gif
                Layout.preferredWidth: 240
                textRole: "text"
                valueRole: "value"
                model: [
                    { text: qsTr("In the picture"), value: "burn" },
                    { text: qsTr("As a .srt file beside it"), value: "file" },
                    { text: qsTr("Both"), value: "both" },
                    { text: qsTr("Left out"), value: "none" }
                ]
            }

            Label { text: qsTr("Loudness"); visible: !exportOptions.gif }
            ComboBox {
                id: exportLoudness
                objectName: "exportLoudness"
                visible: !exportOptions.gif
                Layout.preferredWidth: 240
                textRole: "text"
                valueRole: "value"
                model: [
                    { text: qsTr("As mixed"), value: 0 },
                    { text: qsTr("-14 LUFS (YouTube, Spotify)"), value: -14 },
                    { text: qsTr("-16 LUFS (podcasts)"), value: -16 },
                    { text: qsTr("-23 LUFS (broadcast)"), value: -23 }
                ]
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Measure the sound first and turn all of it up or down to this loudness, so it is neither too quiet nor turned down by the site")
            }

            Label { text: qsTr("Part") }
            CheckBox {
                id: exportRange
                objectName: "exportRange"
                enabled: window.hasRange
                checked: window.hasRange
                text: window.hasRange ? qsTr("Only the marked part, %1 to %2").arg(window.timecode(Math.max(window.rangeIn, 0)))
                                                .arg(window.timecode(window.rangeOut >= 0 ? window.rangeOut : project.duration))
                                      : qsTr("Whole timeline (mark a part with I and O)")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("I marks where the part starts and O where it ends, at the playhead; Alt+X clears them")
            }

            Label { text: qsTr("Every shape"); visible: !exportOptions.gif && !exportOptions.wav }
            CheckBox {
                id: exportAllShapes
                objectName: "exportAllShapes"
                visible: !exportOptions.gif && !exportOptions.wav
                text: qsTr("Also save the other shapes, one after another")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("One edit for every site: landscape 16:9, vertical 9:16 and square 1:1, each beside the file you pick with (16x9), (9x16) or (1x1) added to its name. The vertical and square ones are cropped, or whole with bars if you picked a whole shape.")
            }

            Label { text: qsTr("Chapters"); visible: exportChapters.visible }
            CheckBox {
                id: exportChapters
                objectName: "exportChapters"
                visible: project.markers.length > 0
                text: qsTr("One file per chapter, cut at the markers")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("A file for each part between markers, named after the file you pick, a number and the marker: \"Lesson - 02 Setting up.mp4\". The part before the first marker is the intro. Good for a course in lessons or a playthrough in clips.")
            }
        }

        // The shapes queueShapes adds for "Every shape": the two that are not the one picked.
        function otherShapes(picked) {
            const framing = picked.framing === "fit" && picked.width !== 1920 ? "fit" : "fill"
            const all = [{ width: 1920, height: 1080, framing: "fit", suffix: " (16x9)" },
                         { width: 1080, height: 1920, framing: framing, suffix: " (9x16)" },
                         { width: 1080, height: 1080, framing: framing, suffix: " (1x1)" }]
            return all.filter(s => s.width * picked.height !== s.height * picked.width)
        }
    }
    FileDialog {
        id: exportDialog
        title: qsTr("Export video")
        fileMode: FileDialog.SaveFile
        defaultSuffix: exportOptions.wav ? "wav" : exportOptions.gif ? "gif" : "mp4"
        nameFilters: exportOptions.wav ? [qsTr("WAV sound (*.wav)")]
                     : exportOptions.gif ? [qsTr("Animated GIF (*.gif)")] : [qsTr("MP4 video (*.mp4)"), qsTr("Matroska video (*.mkv)")]
        onAccepted: {
            const shape = exportShape.model[exportShape.currentIndex]
            if (exportOptions.wav) {
                exporter.startUrl(selectedFile, shape.width, shape.height, 30, "none", shape.framing, false)
            } else if (exportOptions.gif) {
                // The longer side at the chosen size, the other in proportion (even, as encoders like).
                const k = gifWidth.pixels / Math.max(shape.width, shape.height)
                const even = v => Math.max(16, Math.round(v * k / 2) * 2)
                exporter.startUrl(selectedFile, even(shape.width), even(shape.height), parseInt(gifFps.currentText),
                                  exportCaptions.currentValue === "none" ? "none" : "burn", shape.framing, exportBlur.checked)
            } else {
                if (exporter.startUrl(selectedFile, shape.width, shape.height, parseInt(exportFps.currentText), exportCaptions.currentValue, shape.framing,
                                      exportBlur.checked, exportCodec.currentValue, exportQuality.currentValue) && exportAllShapes.checked)
                    exporter.queueShapes(exportOptions.otherShapes(shape))
            }
        }
    }
    // Save frame…: the picture at the playhead as the export draws it, at 1920 x 1080.
    FileDialog {
        id: frameDialog
        title: qsTr("Save frame")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "png"
        nameFilters: [qsTr("PNG picture (*.png)"), qsTr("JPEG picture (*.jpg)")]
        onAccepted: exporter.saveFrameUrl(selectedFile, preview.position)
    }
    // Marker frames…: the picture at every marker, as PNGs in a folder.
    FolderDialog {
        id: markerFramesDialog
        title: qsTr("Choose a folder for the marker frames")
        onAccepted: exporter.saveMarkerFramesUrl(selectedFolder)
    }
    // The selected clip when it is an annotation: a callout, step number, highlight or arrow
    // ({id, plugin, params, start, in, duration}), else null.
    readonly property var selectedAnnotation: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const o of project.overlays)
            if (o.id === id) return o
        return null
    }
    readonly property var selectedTitle: selectedAnnotation !== null && (selectedAnnotation.plugin === "title" || selectedAnnotation.plugin === "lower-third")
                                         ? selectedAnnotation : null
    readonly property var selectedCallout: selectedAnnotation !== null && selectedAnnotation.plugin === "callout" ? selectedAnnotation : null
    // The selected clip when it is a zoom ({id, start, duration, scale, x, y, ease}), else null.
    readonly property var selectedZoom: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const z of project.zooms)
            if (z.id === id) return z
        return null
    }
    // A zoom selected while the playhead is outside it: show its moment, unzoomed, to place it.
    onSelectedZoomChanged: {
        const z = selectedZoom
        if (z !== null && (preview.position < z.start || preview.position >= z.start + z.duration))
            preview.seek(z.start + z.duration / 2)
    }
    // The selected clip when it is a recording with its clicks saved, for Auto zoom; else null.
    readonly property var selectedClicks: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const t of project.tracks)
            for (const c of t.clips)
                if (c.id === id) return c.clicks === true ? c : null
        return null
    }
    // The selected clip when its recording saved the cursor ({id, show, scale, smooth, clickRings, ...}), else null.
    readonly property var selectedCursor: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const c of project.cursors)
            if (c.id === id) return c
        return null
    }
    // The selected clip when it is a video clip ({id, duration, transition, transitionDuration, ...}), else null.
    readonly property var selectedVideo: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const c of project.clips)
            if (c.id === id) return c
        return null
    }
    // Loop playback: the marked part (I and O) over and over, or the whole timeline when nothing is marked.
    property bool looping: false
    readonly property real loopStart: hasRange ? Math.max(rangeIn, 0) : 0
    readonly property real loopEnd: hasRange && rangeOut >= 0 ? Math.min(rangeOut, preview.duration) : preview.duration
    Connections {
        target: preview
        function onPositionChanged() {
            // Before the end of the timeline: jump back while playing. At the end the preview stops by itself.
            if (window.looping && preview.playing && window.loopEnd < preview.duration && preview.position >= window.loopEnd)
                preview.seek(window.loopStart)
        }
        function onPlayingChanged() {
            if (!window.looping) return
            if (preview.playing) {
                // Started outside the loop: start at its beginning.
                if (preview.position < window.loopStart - 0.001 || preview.position >= window.loopEnd)
                    preview.seek(window.loopStart)
            } else if (preview.position >= window.loopEnd - 0.05) {
                // Stopped at the end of the timeline: go round again.
                preview.seek(window.loopStart)
                preview.play()
            }
        }
    }
    // The marked part of the timeline (I and O), in seconds; -1: not set. Export can render just that part.
    property real rangeIn: -1
    property real rangeOut: -1
    readonly property bool hasRange: (rangeIn >= 0 || rangeOut >= 0) && (rangeOut < 0 || rangeOut > Math.max(rangeIn, 0))
    function markIn() {
        rangeIn = preview.position
        if (rangeOut >= 0 && rangeOut <= rangeIn) rangeOut = -1
    }
    function markOut() {
        rangeOut = preview.position
        if (rangeIn >= rangeOut) rangeIn = -1
    }
    // Cuts the marked part out of every track and closes the gap; the playhead goes to where it was.
    function cutRange() {
        if (!hasRange) return
        const from = Math.max(rangeIn, 0)
        const to = rangeOut >= 0 ? rangeOut : project.duration
        if (to <= from) return
        if (project.run("timeline.cut", { from: from, to: to }) !== undefined) {
            rangeIn = -1
            rangeOut = -1
            preview.seek(from)
        }
    }
    // The motion keyframes give at `t` seconds into the clip's file: eased between keyframes, held outside
    // (as core::motionAt does).
    function motionAt(keys, t) {
        const none = { x: 0, y: 0, scale: 1, opacity: 1, rotation: 0 }
        if (!keys || keys.length === 0) return none
        if (t <= keys[0].at) return keys[0]
        if (t >= keys[keys.length - 1].at) return keys[keys.length - 1]
        let i = 1
        while (keys[i].at < t) ++i
        const a = keys[i - 1], b = keys[i]
        const u = (t - a.at) / Math.max(b.at - a.at, 1e-6)
        const e = a.ease === "hold" ? 0 : a.ease === "linear" ? u : u * u * (3 - 2 * u)
        const mix = (p, q) => p + (q - p) * e
        return { x: mix(a.x, b.x), y: mix(a.y, b.y), scale: mix(a.scale, b.scale), opacity: mix(a.opacity, b.opacity), rotation: mix(a.rotation, b.rotation) }
    }
    // Sets a keyframe on the selected video clip at the playhead (changing one already there).
    function setKeyframe(values) {
        if (selectedVideo === null) return false
        const r = project.run("clip.set-keyframe", Object.assign({ clip: selectedVideo.id, at: preview.position }, values))
        return r !== undefined && r !== null
    }
    function setTransition(type, seconds, at) {
        const r = project.run("clip.set-transition", { clip: window.selectedVideo.id, type: type, duration: seconds, at: at || "start" })
        return r !== undefined && r !== null
    }
    function addZoom() {
        const r = project.run("zoom.add", { start: preview.position, duration: 3 })
        if (r !== undefined && r !== null) timeline.selectedClip = r.id
    }
    // The selected clip when it is media with sound ({id, volume, fadeIn, fadeOut, duration, ...}), else null.
    readonly property var selectedSound: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const t of project.tracks)
            for (const c of t.clips)
                if (c.id === id) return c.plugin === "" && c.audio === true ? c : null
        return null
    }
    // One clip.set-audio step for the selected clip; false (and the project's error) when it is refused.
    // A marker at the playhead, named "Marker N", unless one is already there.
    function addMarker() {
        for (const m of project.markers)
            if (Math.abs(m.at - preview.position) < 0.001) return
        project.run("marker.add", { at: preview.position, label: qsTr("Marker %1").arg(project.markers.length + 1) })
    }
    // Moves the playhead to the next marker (direction 1) or the previous one (-1).
    function jumpToMarker(direction) {
        const here = preview.position
        let best = -1
        for (const m of project.markers) {
            if (direction > 0 && m.at > here + 0.001 && (best < 0 || m.at < best)) best = m.at
            if (direction < 0 && m.at < here - 0.001 && (best < 0 || m.at > best)) best = m.at
        }
        if (best >= 0) preview.seek(best)
    }
    // Up / Down: the playhead to the previous or next place a clip starts or ends, on any track.
    function jumpToEdit(direction) {
        const here = preview.position
        let best = -1
        for (const t of project.tracks) {
            for (const c of t.clips) {
                for (const at of [c.start, c.start + c.duration]) {
                    if (direction > 0 && at > here + 0.001 && (best < 0 || at < best)) best = at
                    if (direction < 0 && at < here - 0.001 && (best < 0 || at > best)) best = at
                }
            }
        }
        if (best >= 0) preview.seek(best)
    }
    // Alt+Left / Alt+Right: the selected clip a frame (1/60 s) earlier or later; with Shift, a second. One
    // clip.move each; refused where it would overlap or go before 0.
    function nudgeSelected(seconds) {
        const id = timeline.selectedClip
        if (id === "") return
        for (const t of project.tracks) {
            for (const c of t.clips) {
                if (c.id !== id) continue
                const start = Math.max(0, Math.round((c.start + seconds) * 1e6) / 1e6)
                if (start !== c.start) project.run("clip.move", { clip: id, start: start })
                return
            }
        }
    }
    function setSound(params) {
        if (selectedSound === null) return false
        const r = project.run("clip.set-audio", Object.assign({ clip: selectedSound.id }, params))
        return r !== undefined && r !== null
    }
    // A callout selected while the playhead is outside it: show it (after its pop-in) so it can be placed.
    onSelectedAnnotationChanged: {
        const c = selectedAnnotation
        if (c !== null && (preview.position < c.start || preview.position >= c.start + c.duration))
            preview.seek(c.start + Math.min(1, c.duration / 2))
    }
    // Adds a step number, highlight or arrow at the playhead, 3 s long, and selects it so its handles show.
    // Where a callout or annotation added "at the playhead" starts: a little before it, so the frame on screen
    // shows it fully drawn instead of at the first instant of its pop-in animation, when it is still invisible.
    function overlayStart() {
        return Math.max(0, preview.position - 0.4)
    }
    function addAnnotation(kind) {
        const r = project.run("annotation.add", { kind: kind, start: window.overlayStart(), duration: 3 })
        if (r !== undefined && r !== null) timeline.selectedClip = r.id
    }
    // A title card or lower third, 4 s long, with its first line ready to type over.
    function addTitle(kind) {
        const params = kind === "title" ? { text: qsTr("Title"), subtitle: "" } : { text: qsTr("Your name"), subtitle: qsTr("What you do") }
        const r = project.run("annotation.add", { kind: kind, start: window.overlayStart(), duration: 4, params: params })
        if (r !== undefined && r !== null) {
            timeline.selectedClip = r.id
            titleText.forceActiveFocus()
            titleText.selectAll()
        }
    }
    function addCallout() {
        const r = project.run("callout.add", { start: window.overlayStart(), duration: 3, text: qsTr("Note") })
        if (r !== undefined && r !== null) {
            timeline.selectedClip = r.id
            calloutText.forceActiveFocus()
            calloutText.selectAll()
        }
    }
    // Words picked in the selected caption (indexes into its words, first to last), or -1.
    property int wordFrom: -1
    property int wordTo: -1
    onSelectedCaptionChanged: { wordFrom = -1; wordTo = -1 }
    // The selected clip when it is a caption ({id, start, duration, text, words}), else null.
    readonly property var selectedCaption: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const c of project.captions)
            if (c.id === id) return c
        return null
    }
    function addCaption() {
        const r = project.run("caption.add", { start: preview.position, duration: 3, text: qsTr("Caption") })
        if (r !== undefined && r !== null) {
            timeline.selectedClip = r.id
            captionText.forceActiveFocus()
            captionText.selectAll()
        }
    }
    // A file dialog's URL as a local path.
    function localPath(url) {
        return decodeURIComponent(url.toString().replace(/^file:\/\//, "").replace(/^\/([A-Za-z]:)/, "$1"))
    }
    // S: the selected clip if there is one, else every clip under the playhead.
    function splitClips() {
        if (timeline.selectedClip !== "")
            project.run("clip.split", { clip: timeline.selectedClip, at: preview.position })
        else
            project.splitAt(preview.position)
    }
    function deleteSelected() { removeSelected(false) }
    // Also moves the clips after it on its track earlier, closing the gap.
    function rippleDeleteSelected() { removeSelected(true) }
    function removeSelected(ripple) {
        if (timeline.selectedClip === "") return
        if (project.run("clip.delete", { clip: timeline.selectedClip, ripple: ripple }) !== undefined) timeline.selectedClip = ""
    }
    // Copy and paste of clips: Ctrl+C remembers the selected clip, Ctrl+V puts a copy of it at the playhead
    // on its track, Ctrl+D puts one right after it. The copy is selected.
    property string copiedClip: ""
    function typing() {
        const f = window.activeFocusItem
        return f !== null && f.selectedText !== undefined // a text field has the keys
    }
    function copyClip() {
        if (timeline.selectedClip !== "") copiedClip = timeline.selectedClip
    }
    function pasteClip() {
        if (copiedClip === "") return
        const r = project.run("clip.duplicate", { clip: copiedClip, start: preview.position })
        if (r !== undefined) timeline.selectedClip = r.id
    }
    function duplicateClip() {
        if (timeline.selectedClip === "") return
        const r = project.run("clip.duplicate", { clip: timeline.selectedClip })
        if (r !== undefined) timeline.selectedClip = r.id
    }
    function saveProject() {
        if (project.filePath !== "") project.save(project.filePath)
        else saveDialog.open()
    }

    function timecode(seconds) {
        const fps = 60
        const total = Math.max(0, Math.floor(seconds * fps + 1e-6))
        const f = total % fps
        const s = Math.floor(total / fps) % 60
        const m = Math.floor(total / fps / 60)
        return m + ":" + String(s).padStart(2, "0") + "." + String(f).padStart(2, "0")
    }

    header: Column {
        // A crash report from an earlier run: say where it is, so it can go with a bug report. Nothing is sent.
        Rectangle {
            id: crashBanner
            objectName: "crashBanner"
            visible: crashReports.fresh.length > 0
            width: parent.width
            height: visible ? 44 : 0
            color: "#3f1d1d"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 8
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    color: "#fecaca"
                    text: qsTr("CamAwesome crashed last time. A crash report was saved on this computer; nothing was sent. Attach it to a bug report to help fix it.")
                }
                Button { icon.source: Ui.icon("about"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: AbstractButton.TextBesideIcon; ToolTip.visible: hovered; ToolTip.text: qsTr("Open the folder with the crash report CamAwesome saved. Nothing is sent anywhere"); text: qsTr("Show report"); onClicked: crashReports.openFolder() }
                Button { icon.source: Ui.icon("close"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: AbstractButton.TextBesideIcon; ToolTip.visible: hovered; ToolTip.text: qsTr("Hide this notice; the report stays in its folder"); text: qsTr("Dismiss"); onClicked: crashReports.dismiss() }
            }
        }
        // Unsaved changes from a run that crashed or was killed: offered once, newest first.
        Rectangle {
            id: recoveryBanner
            readonly property var item: project.recoverable.length > 0 ? project.recoverable[0] : null
            visible: item !== null
            width: parent.width
            height: visible ? 44 : 0
            color: "#3b2f12"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 8
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    color: "#fde68a"
                    text: recoveryBanner.item === null ? ""
                          : qsTr("CamAwesome closed before %n change(s) to %1 were saved.", "", recoveryBanner.item.entries)
                                .arg(recoveryBanner.item.file !== "" ? recoveryBanner.item.file.split("/").pop() : qsTr("an unsaved project"))
                }
                Button {
                    icon.source: Ui.icon("check")
                    icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                    display: AbstractButton.TextBesideIcon
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Bring back the unsaved work from before the app stopped, with its undo history")
                    text: qsTr("Recover")
                    onClicked: {
                        timeline.selectedClip = ""
                        if (project.recover(recoveryBanner.item.path)) tabs.currentIndex = 1
                    }
                }
                Button { icon.source: Ui.icon("delete"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: AbstractButton.TextBesideIcon; ToolTip.visible: hovered; ToolTip.text: qsTr("Throw the unsaved work away and start fresh. This cannot be undone"); text: qsTr("Discard"); onClicked: project.discardRecovery(recoveryBanner.item.path) }
            }
        }
        // Media files that are not where the project says: locate one, and others in the same folder follow.
        Rectangle {
            id: missingBanner
            objectName: "missingBanner"
            readonly property var item: project.missingMedia.length > 0 ? project.missingMedia[0] : null
            visible: item !== null
            width: parent.width
            height: visible ? 44 : 0
            color: "#3f1d1d"
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 8
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    color: "#fecaca"
                    text: missingBanner.item === null ? ""
                          : project.missingMedia.length === 1 ? qsTr("Can't find %1").arg(missingBanner.item.path)
                          : qsTr("Can't find %1 and %n other media file(s)", "", project.missingMedia.length - 1).arg(missingBanner.item.name)
                }
                Button {
                    icon.source: Ui.icon("locate")
                    icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                    display: AbstractButton.TextBesideIcon
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Find where this file went; any other missing files in the same new folder are found with it")
                    text: qsTr("Locate %1…").arg(missingBanner.item !== null ? missingBanner.item.name : "")
                    onClicked: relinkDialog.open()
                }
            }
            FileDialog {
                id: relinkDialog
                title: qsTr("Locate %1").arg(missingBanner.item !== null ? missingBanner.item.name : "")
                nameFilters: [qsTr("Media (*.mkv *.mp4 *.mov *.webm *.mp3 *.wav *.m4a *.flac *.ogg *.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff *.gif)"), qsTr("Video (*.mkv *.mp4 *.mov *.webm)"), qsTr("Pictures (*.png *.jpg *.jpeg *.bmp *.webp *.tif *.tiff *.gif)"), qsTr("Sound (*.mp3 *.wav *.m4a *.flac *.ogg)"), qsTr("All files (*)")]
                onAccepted: if (missingBanner.item !== null) project.relinkUrl(missingBanner.item.id, selectedFile)
            }
        }
        RowLayout {
            width: parent.width
            spacing: 0
            TabBar {
                id: tabs
                Layout.fillWidth: true
                currentIndex: window.initialFiles.length > 0 ? 1 : 0
                TabButton { text: qsTr("Record"); icon.source: Ui.icon("record"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; ToolTip.visible: hovered; ToolTip.text: qsTr("Record the screen, microphones, computer sound and webcam") }
                TabButton { text: qsTr("Preview"); icon.source: Ui.icon("preview"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; ToolTip.visible: hovered; ToolTip.text: qsTr("Edit on the timeline, see the result and export it") }
            }
            ToolButton {
                icon.source: Ui.icon("shortcuts")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: Ui.display
                objectName: "shortcutsButton"
                text: qsTr("Shortcuts")
                onClicked: shortcutsDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Keyboard shortcuts (F1)")
            }
            ToolButton {
                icon.source: Ui.icon("settings")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: Ui.display
                objectName: "preferencesButton"
                text: qsTr("Preferences")
                onClicked: preferencesDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("How CamAwesome looks: buttons with an icon and a label, or the icon alone")
                Dialog {
                    id: preferencesDialog
                    objectName: "preferencesDialog"
                    parent: Overlay.overlay
                    anchors.centerIn: parent
                    title: qsTr("Preferences")
                    modal: true
                    Overlay.modal: Rectangle { color: "#99000000" }
                    standardButtons: Dialog.Close
                    ColumnLayout {
                        spacing: 6
                        Label { text: qsTr("Buttons"); font.bold: true }
                        RadioButton {
                            objectName: "iconsAndLabels"
                            text: qsTr("Icon and label")
                            checked: !Ui.iconsOnly
                            onToggled: if (checked) Ui.setIconsOnly(false)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Each button shows its icon and what it does: easiest to learn")
                        }
                        RadioButton {
                            objectName: "iconsOnly"
                            text: qsTr("Icon only")
                            checked: Ui.iconsOnly
                            onToggled: if (checked) Ui.setIconsOnly(true)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Buttons show just their icon, so the toolbar fits in one row; hover over one to see what it does. Buttons that show a state, such as Agents: on, keep their label")
                        }
                    }
                }
            }
            ToolButton {
                icon.source: Ui.icon("about")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: Ui.display
                objectName: "aboutButton"
                text: qsTr("About")
                onClicked: aboutDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Version, copyright and licenses")
            }
        }
    }

    AboutDialog { id: aboutDialog }
    ShortcutsDialog { id: shortcutsDialog }
    // Media…: every file in the project, how many clips use it, and a way to put it at the playhead again.
    Dialog {
        id: mediaDialog
        objectName: "mediaDialog"
        title: qsTr("Media")
        modal: true
        anchors.centerIn: parent
        width: Math.min(parent.width - 80, 640)
        Overlay.modal: Rectangle { color: "#99000000" }
        standardButtons: Dialog.Close
        ColumnLayout {
            width: mediaDialog.availableWidth
            spacing: 8
            Label {
                visible: project.mediaFiles.length === 0
                text: qsTr("No media yet. Add media… or record to bring some in.")
            }
            ListView {
                id: mediaList
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 360)
                clip: true
                model: project.mediaFiles
                delegate: RowLayout {
                    required property var modelData
                    width: mediaList.width
                    spacing: 8
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle
                        text: modelData.name
                        color: modelData.missing ? "#e07070" : palette.text
                        ToolTip.visible: nameHover.hovered
                        ToolTip.text: modelData.path
                        HoverHandler { id: nameHover }
                    }
                    Label {
                        text: (modelData.video ? (modelData.audio ? qsTr("video + sound") : qsTr("video")) : qsTr("sound"))
                              + "  " + window.timecode(modelData.duration)
                        opacity: 0.7
                    }
                    Label {
                        text: modelData.missing ? qsTr("missing")
                                                : modelData.uses === 0 ? qsTr("unused")
                                                                       : modelData.uses === 1 ? qsTr("1 clip") : qsTr("%1 clips").arg(modelData.uses)
                        opacity: 0.7
                    }
                    Button {
                        icon.source: Ui.icon("add-media")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Put this file on the timeline again, at the playhead")
                        text: qsTr("Add at playhead")
                        enabled: !modelData.missing
                        onClicked: project.placeMedia(modelData.id, preview.position)
                    }
                    Button {
                        icon.source: Ui.icon("remove")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Take this unused file out of the project. The file itself stays on disk")
                        text: qsTr("Remove")
                        enabled: modelData.uses === 0
                        onClicked: project.run("media.remove", { media: modelData.id })
                    }
                }
            }
            Button {
                icon.source: Ui.icon("delete")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: AbstractButton.TextBesideIcon
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Take every file no clip uses out of the project. The files stay on disk")
                text: qsTr("Remove unused")
                enabled: project.mediaFiles.some(f => f.uses === 0)
                onClicked: project.removeUnusedMedia()
            }
        }
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: tabs.currentIndex

        RecorderPage {
            objectName: "recorderPage"
            project: project
            onOpenInPreview: path => {
                if (!project.hasMedia(path)) project.appendFile(path)
                tabs.currentIndex = 1
            }
        }

        ColumnLayout {
            spacing: 0

            // Project and edit actions.
            ToolBar {
                Layout.fillWidth: true
                // Wraps onto a second row when the window is too narrow for every control.
                Flow {
                    width: parent.width
                    spacing: 4
                    ToolButton { icon.source: Ui.icon("new"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: Ui.display; ToolTip.visible: hovered; ToolTip.text: qsTr("Start a new, empty project (Ctrl+N). If this one has unsaved changes, you are asked first"); text: qsTr("New"); onClicked: window.askNew() }
                    ToolButton { icon.source: Ui.icon("open"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: Ui.display; ToolTip.visible: hovered; ToolTip.text: qsTr("Open a saved .camawesome project (Ctrl+O). If this one has unsaved changes, you are asked first"); text: qsTr("Open…"); onClicked: window.askOpen() }
                    ToolButton { icon.source: Ui.icon("save"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: Ui.display; ToolTip.visible: hovered; ToolTip.text: qsTr("Save the project (Ctrl+S). The media stays where it is; the project remembers where"); text: qsTr("Save"); onClicked: window.saveProject() }
                    ToolButton { icon.source: Ui.icon("save-as"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: Ui.display; ToolTip.visible: hovered; ToolTip.text: qsTr("Save the project under another name or in another folder (Ctrl+Shift+S)"); text: qsTr("Save as…"); onClicked: saveDialog.open() }
                    ToolSeparator {}
                    ToolButton { icon.source: Ui.icon("add-media"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: Ui.display; ToolTip.visible: hovered; ToolTip.text: qsTr("Bring in video, sound and picture files, each on a track of its own (Ctrl+I). You can also drop files on the picture"); text: qsTr("Add media…"); onClicked: addDialog.open() }
                    ToolButton {
                        icon.source: Ui.icon("media")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Every file in the project: how many clips use it and whether it is missing. Put one on the timeline again or remove unused ones")
                        text: qsTr("Media (%1)…").arg(project.mediaFiles.length)
                        enabled: project.mediaFiles.length > 0
                        onClicked: mediaDialog.open()
                    }
                    ToolButton {
                        icon.source: Ui.icon("split")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Split")
                        enabled: project.duration > 0
                        onClicked: window.splitClips()
                        ToolTip.visible: hovered
                        ToolTip.text: timeline.selectedClip !== "" ? qsTr("Split the selected clip at the playhead (S)")
                                                                   : qsTr("Split the clips under the playhead (S)")
                    }
                    ToolButton {
                        icon.source: Ui.icon("delete")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Delete")
                        enabled: timeline.selectedClip !== ""
                        onClicked: window.deleteSelected()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Delete the selected clip (Delete). Shift+Delete also closes the gap it leaves")
                    }
                    ToolButton {
                        icon.source: Ui.icon("cut")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "cutRangeButton"
                        text: qsTr("Cut range")
                        visible: window.hasRange
                        onClicked: window.cutRange()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Cut the part marked with I and O out of every track and close the gap (Ctrl+Shift+X)")
                    }
                    ToolButton {
                        icon.source: Ui.icon("insert-time")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "insertTimeButton"
                        text: qsTr("Insert time…")
                        enabled: project.duration > 0 && preview.position < project.duration
                        onClicked: insertTimeDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Put a gap into every track at the playhead: what plays there is split, and everything later moves later")
                        Dialog {
                            id: insertTimeDialog
                            objectName: "insertTimeDialog"
                            parent: Overlay.overlay
                            anchors.centerIn: parent
                            title: qsTr("Insert time")
                            modal: true
                            Overlay.modal: Rectangle { color: "#99000000" }
                            standardButtons: Dialog.Ok | Dialog.Cancel
                            onAccepted: project.run("timeline.insert", { at: preview.position, duration: insertSeconds.value / 10 })
                            RowLayout {
                                Label { text: qsTr("Seconds to put in at %1").arg(window.timecode(preview.position)) }
                                SpinBox {
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("How much time to put in, in seconds")
                                    id: insertSeconds
                                    objectName: "insertSeconds"
                                    // Tenths of a second.
                                    from: 1
                                    to: 6000
                                    value: 20
                                    stepSize: 5
                                    editable: true
                                    textFromValue: (v, locale) => Number(v / 10).toLocaleString(locale, "f", 1) + " s"
                                    valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text.replace(/\s*s$/, "")) * 10)
                                }
                            }
                        }
                    }
                    ToolButton {
                        icon.source: Ui.icon("caption")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Caption")
                        enabled: project.tracks.length > 0
                        onClicked: window.addCaption()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Add a caption at the playhead, 3 s long (T)")
                    }
                    // No speech model yet: offer the base English one (the button below needs one).
                    ToolButton {
                        icon.source: Ui.icon("download")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon
                        objectName: "speechModelButton"
                        text: project.modelDownloading ? qsTr("Downloading speech model %1% (stop)").arg(project.modelProgress)
                                                       : qsTr("Get speech model (142 MB)")
                        visible: project.transcribeAvailable && project.speechModel === ""
                                 && (project.modelDownloading || window.selectedSound !== null)
                        onClicked: project.modelDownloading ? project.run("speech.download-cancel")
                                                            : project.run("speech.download", { name: "base.en" })
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Download whisper's base English model once, to transcribe speech on this computer")
                    }
                    ToolButton {
                        icon.source: Ui.icon("transcribe")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: project.transcribing ? AbstractButton.TextBesideIcon : Ui.display
                        objectName: "transcribeButton"
                        text: project.transcribing ? qsTr("Transcribing %1% (stop)").arg(project.transcribeProgress) : qsTr("Transcribe")
                        visible: project.transcribeAvailable && project.speechModel !== ""
                                 && (project.transcribing || window.selectedSound !== null)
                        onClicked: project.transcribing ? project.run("captions.transcribe-cancel")
                                                        : project.run("captions.transcribe", { clip: window.selectedSound.id })
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Turn the selected clip's speech into captions, on this computer")
                    }
                    ToolButton {
                        icon.source: Ui.icon("captions")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Open or save .srt caption files, cut filler words out, and set how captions look")
                        text: qsTr("Captions…")
                        onClicked: captionsMenu.open()
                        Dialog {
                            id: fillersDialog
                            objectName: "fillersDialog"
                            property var found: null
                            parent: Overlay.overlay
                            anchors.centerIn: parent
                            width: 460
                            modal: true
                            title: qsTr("Cut filler words")
                            standardButtons: found !== null && found.count > 0 ? Dialog.Ok | Dialog.Cancel : Dialog.Close
                            onAboutToShow: {
                                const ok = standardButton(Dialog.Ok)
                                if (ok) ok.text = qsTr("Cut them")
                            }
                            Label {
                                width: fillersDialog.availableWidth
                                wrapMode: Text.WordWrap
                                text: fillersDialog.found === null ? project.error
                                    : fillersDialog.found.count === 0
                                      ? qsTr("No um, uh, erm or other filler words were found in the captions' word timings. Captions made by Transcribe have word timings; speech recognition sometimes leaves fillers out.")
                                      : (fillersDialog.found.count === 1 ? qsTr("Found 1 filler word, %1 s with its pause.").arg(fillersDialog.found.seconds.toFixed(1))
                                                                         : qsTr("Found %1 filler words, %2 s in all.").arg(fillersDialog.found.count).arg(fillersDialog.found.seconds.toFixed(1)))
                                        + " " + qsTr("Cutting them takes that time out of every track, so everything stays in step. It is one step to undo.")
                            }
                            onAccepted: project.run("captions.cut-fillers", {})
                        }
                        Menu {
                            id: captionsMenu
                            y: parent.height
                            MenuItem { text: qsTr("Open .srt…"); onTriggered: srtOpenDialog.open() }
                            MenuItem { text: qsTr("Save .srt…"); enabled: project.captions.length > 0; onTriggered: srtSaveDialog.open() }
                            MenuItem {
                                objectName: "cutFillers"
                                text: qsTr("Cut filler words…")
                                enabled: project.captions.length > 0
                                onTriggered: {
                                    const r = project.run("captions.cut-fillers", { dryRun: true })
                                    fillersDialog.found = r !== undefined ? r : null
                                    fillersDialog.open()
                                }
                            }
                            MenuSeparator {}
                            // How every caption looks; each change is one undo step (project.set-look).
                            Menu {
                                title: qsTr("Caption style")
                                MenuItem {
                                    text: qsTr("Small text")
                                    checkable: true
                                    checked: Math.round(project.look.captionSize !== undefined ? project.look.captionSize : 46) === 36
                                    onTriggered: project.run("project.set-look", { captionSize: 36 })
                                }
                                MenuItem {
                                    text: qsTr("Medium text")
                                    checkable: true
                                    checked: Math.round(project.look.captionSize !== undefined ? project.look.captionSize : 46) === 46
                                    onTriggered: project.run("project.set-look", { captionSize: 46 })
                                }
                                MenuItem {
                                    text: qsTr("Large text")
                                    checkable: true
                                    checked: Math.round(project.look.captionSize !== undefined ? project.look.captionSize : 46) === 60
                                    onTriggered: project.run("project.set-look", { captionSize: 60 })
                                }
                                MenuSeparator {}
                                MenuItem {
                                    objectName: "captionTop"
                                    text: qsTr("At the top")
                                    checkable: true
                                    checked: project.look.captionPosition === "top"
                                    onTriggered: project.run("project.set-look", { captionPosition: checked ? "top" : "bottom" })
                                }
                                MenuItem {
                                    objectName: "captionBox"
                                    text: qsTr("Dark box behind")
                                    checkable: true
                                    checked: project.look.captionBox !== false
                                    onTriggered: project.run("project.set-look", { captionBox: checked })
                                }
                                MenuItem {
                                    objectName: "captionYellow"
                                    text: qsTr("Yellow text")
                                    checkable: true
                                    checked: project.look.captionColor === "#ffd60a"
                                    onTriggered: project.run("project.set-look", { captionColor: checked ? "#ffd60a" : "#ffffff" })
                                }
                            }
                        }
                    }
                    ToolButton {
                        icon.source: Ui.icon("callout")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Callout")
                        enabled: project.tracks.length > 0
                        onClicked: window.addCallout()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Add a callout at the playhead, 3 s long, on the Callouts track (C)")
                    }
                    ToolButton {
                        icon.source: Ui.icon("annotate")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        id: annotateButton
                        text: qsTr("Annotate \u25BE")
                        enabled: project.tracks.length > 0
                        onClicked: annotateMenu.open()
                        ToolTip.visible: hovered && !annotateMenu.visible
                        ToolTip.text: qsTr("Add a step number, highlight or arrow at the playhead, 3 s long")
                        Menu {
                            id: annotateMenu
                            y: parent.height
                            MenuItem { text: qsTr("Step number (N)"); onTriggered: window.addAnnotation("step") }
                            MenuItem { text: qsTr("Highlight (H)"); onTriggered: window.addAnnotation("highlight") }
                            MenuItem { text: qsTr("Arrow (A)"); onTriggered: window.addAnnotation("arrow") }
                            MenuItem { text: qsTr("Blur (B)"); onTriggered: window.addAnnotation("blur") }
                            MenuSeparator {}
                            MenuItem { text: qsTr("Title"); onTriggered: window.addTitle("title") }
                            MenuItem { text: qsTr("Lower third"); onTriggered: window.addTitle("lower-third") }
                        }
                    }
                    // The user's own plugins (plugins.install): add one at the playhead for 3 s, or add a plugin folder.
                    ToolButton {
                        icon.source: Ui.icon("plugins")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "pluginsButton"
                        text: qsTr("Plugins \u25BE")
                        enabled: project.tracks.length > 0
                        onClicked: pluginsMenu.open()
                        ToolTip.visible: hovered && !pluginsMenu.visible
                        ToolTip.text: qsTr("Your own plugins: add one at the playhead, or add a plugin folder")
                        Menu {
                            id: pluginsMenu
                            y: parent.height
                            property var userPlugins: []
                            onAboutToShow: {
                                const all = project.run("plugins.list")
                                userPlugins = all !== undefined && all !== null ? all.filter(x => !x.builtin) : []
                            }
                            Instantiator {
                                model: pluginsMenu.userPlugins
                                delegate: MenuItem {
                                    required property var modelData
                                    text: modelData.title
                                    onTriggered: {
                                        const r = project.run("overlay.add", { plugin: modelData.name, start: preview.position, duration: 3 })
                                        if (r !== undefined && r !== null) timeline.selectedClip = r.id
                                    }
                                }
                                onObjectAdded: (index, object) => pluginsMenu.insertItem(index, object)
                                onObjectRemoved: (index, object) => pluginsMenu.removeItem(object)
                            }
                            MenuSeparator { visible: pluginsMenu.userPlugins.length > 0 }
                            MenuItem { text: qsTr("Add plugin folder…"); onTriggered: pluginFolderDialog.open() }
                        }
                        FolderDialog {
                            id: pluginFolderDialog
                            title: qsTr("Choose a plugin folder (with manifest.json and main.js)")
                            onAccepted: project.run("plugins.install", { folder: window.localPath(selectedFolder) })
                        }
                    }
                    ToolButton {
                        icon.source: Ui.icon("zoom")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Zoom")
                        enabled: project.tracks.length > 0
                        onClicked: window.addZoom()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Zoom in at the playhead for 3 s; drag the frame on the preview to aim it (Z)")
                    }
                    ToolSeparator {}
                    ToolButton {
                        icon.source: Ui.icon("undo")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Undo")
                        enabled: project.canUndo
                        onClicked: project.undo()
                        ToolTip.visible: hovered && project.canUndo
                        ToolTip.text: qsTr("Undo %1 (Ctrl+Z)").arg(project.undoText)
                    }
                    ToolButton {
                        icon.source: Ui.icon("redo")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Redo")
                        enabled: project.canRedo
                        onClicked: project.redo()
                        ToolTip.visible: hovered && project.canRedo
                        ToolTip.text: qsTr("Redo %1 (Ctrl+Y)").arg(project.redoText)
                    }
                    ToolButton {
                        icon.source: Ui.icon("guides")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "guidesButton"
                        text: qsTr("Guides ▾")
                        font.bold: guides.thirds || guides.safe || guides.vertical || guides.square
                        onClicked: guidesMenu.popup()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Lines over the preview to frame shots by; they are never exported")
                        Menu {
                            id: guidesMenu
                            MenuItem { text: qsTr("Thirds"); checkable: true; checked: guides.thirds; onToggled: guides.thirds = checked }
                            MenuItem { text: qsTr("Safe areas"); checkable: true; checked: guides.safe; onToggled: guides.safe = checked }
                            MenuItem { text: qsTr("Vertical 9:16 crop"); checkable: true; checked: guides.vertical; onToggled: guides.vertical = checked }
                            MenuItem { text: qsTr("Square 1:1 crop"); checkable: true; checked: guides.square; onToggled: guides.square = checked }
                        }
                    }
                    // The look of the whole video: the picture on a background, with rounded corners and a shadow.
                    ComboBox {
                        id: lookBox
                        objectName: "lookBox"
                        Layout.preferredWidth: 150
                        enabled: project.tracks.length > 0
                        textRole: "text"
                        model: [
                            { text: qsTr("Look: full frame"), value: "" },
                            { text: qsTr("Look: midnight"), value: "midnight" },
                            { text: qsTr("Look: ocean"), value: "ocean" },
                            { text: qsTr("Look: sunset"), value: "sunset" },
                            { text: qsTr("Look: forest"), value: "forest" },
                            { text: qsTr("Look: graphite"), value: "graphite" },
                            { text: qsTr("Look: paper"), value: "paper" }
                        ]
                        currentIndex: {
                            const l = project.look
                            if (l.padding === undefined || l.padding <= 0) return 0
                            for (let i = 1; i < model.length; ++i)
                                if (model[i].value === l.background) return i
                            return 0
                        }
                        onActivated: index => {
                            const v = model[index].value
                            project.run("project.set-look", v === "" ? { padding: 0, radius: 0, shadow: false }
                                                                     : { padding: 0.06, radius: 22, shadow: true, background: v })
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Set the picture in on a background with rounded corners and a shadow, in the preview and the export (one undo step)")
                    }
                    // The project's frame: the size it exports at, and so the part of the canvas that is the picture.
                    ComboBox {
                        id: frameBox
                        objectName: "frameBox"
                        width: 210
                        textRole: "text"
                        readonly property var presets: [
                            { text: qsTr("HD 1920 × 1080 (16:9)"), width: 1920, height: 1080 },
                            { text: qsTr("720p 1280 × 720 (16:9)"), width: 1280, height: 720 },
                            { text: qsTr("1440p 2560 × 1440 (16:9)"), width: 2560, height: 1440 },
                            { text: qsTr("4K 3840 × 2160 (16:9)"), width: 3840, height: 2160 },
                            { text: qsTr("Vertical 1080 × 1920 (9:16)"), width: 1080, height: 1920 },
                            { text: qsTr("Square 1080 × 1080 (1:1)"), width: 1080, height: 1080 },
                            { text: qsTr("Portrait 1080 × 1350 (4:5)"), width: 1080, height: 1350 },
                            { text: qsTr("Ultrawide 2560 × 1080 (21:9)"), width: 2560, height: 1080 }
                        ]
                        readonly property int preset: {
                            for (let i = 0; i < presets.length; ++i)
                                if (presets[i].width === project.canvas.width && presets[i].height === project.canvas.height) return i
                            return -1
                        }
                        model: presets.concat([{ text: preset < 0 ? qsTr("Custom %1 × %2…").arg(project.canvas.width).arg(project.canvas.height)
                                                                  : qsTr("Custom size…"), width: 0, height: 0 }])
                        currentIndex: preset < 0 ? presets.length : preset
                        displayText: qsTr("Frame: %1 × %2").arg(project.canvas.width).arg(project.canvas.height)
                        onActivated: index => {
                            if (index < presets.length) project.run("project.set-canvas", { width: presets[index].width, height: presets[index].height })
                            else canvasFrameDialog.open()
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The project's frame: the size Export makes, and so the part of the 1920 × 1080 canvas that is the picture. A vertical or square frame takes that shape out of the canvas; the rest is pasteboard, shown dimmed and not exported (one undo step)")
                        Dialog {
                            id: canvasFrameDialog
                            objectName: "canvasFrameDialog"
                            parent: Overlay.overlay
                            anchors.centerIn: parent
                            title: qsTr("Frame")
                            modal: true
                            Overlay.modal: Rectangle { color: "#99000000" }
                            standardButtons: Dialog.Ok | Dialog.Cancel
                            onAboutToShow: {
                                canvasFrameWidth.value = project.canvas.width
                                canvasFrameHeight.value = project.canvas.height
                                canvasFrameAcross.value = Math.round(project.canvas.focusX * 100)
                                canvasFrameDown.value = Math.round(project.canvas.focusY * 100)
                            }
                            onAccepted: project.run("project.set-canvas", { width: canvasFrameWidth.value, height: canvasFrameHeight.value,
                                                                           focusX: canvasFrameAcross.value / 100, focusY: canvasFrameDown.value / 100 })
                            GridLayout {
                                columns: 2
                                Label { text: qsTr("Width (pixels)") }
                                SpinBox { id: canvasFrameWidth; objectName: "frameWidth"; from: 16; to: 7680; editable: true
                                          ToolTip.visible: hovered; ToolTip.text: qsTr("How wide the exported video is, 16 to 7680 pixels") }
                                Label { text: qsTr("Height (pixels)") }
                                SpinBox { id: canvasFrameHeight; objectName: "frameHeight"; from: 16; to: 4320; editable: true
                                          ToolTip.visible: hovered; ToolTip.text: qsTr("How tall the exported video is, 16 to 4320 pixels") }
                                Label { text: qsTr("Across the canvas") }
                                Slider { id: canvasFrameAcross; objectName: "frameAcross"; from: 0; to: 100; stepSize: 1
                                         ToolTip.visible: hovered; ToolTip.text: qsTr("For a frame narrower than the canvas: where it sits, from the left edge (0) to the right (100)") }
                                Label { text: qsTr("Down the canvas") }
                                Slider { id: canvasFrameDown; objectName: "frameDown"; from: 0; to: 100; stepSize: 1
                                         ToolTip.visible: hovered; ToolTip.text: qsTr("For a frame wider than 16:9: where it sits, from the top (0) to the bottom (100)") }
                            }
                        }
                    }
                    ToolSeparator {}
                    ToolButton {
                        icon.source: Ui.icon("export")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: qsTr("Export…")
                        visible: !exporter.exporting
                        enabled: project.duration > 0
                        onClicked: exportOptions.open()
                        ToolTip.visible: hovered
                        ToolTip.text: (exportOptions.gif ? qsTr("Render the timeline to an animated GIF: %1, %2%3 (Ctrl+E)")
                                                         .arg(gifWidth.currentText).arg(gifFps.currentText)
                                                       : qsTr("Render the timeline to a video file, with every clip's sound mixed: %1, %2%3 (Ctrl+E)")
                                                         .arg(exportShape.currentText).arg(exportFps.currentText))
                                      .arg(exportBlur.checked ? qsTr(", motion blur") : "")
                    }
                    ToolButton {
                        icon.source: Ui.icon("save-frame")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "saveFrame"
                        text: qsTr("Save frame…")
                        visible: !exporter.exporting
                        enabled: project.duration > 0
                        onClicked: frameDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Save the picture at the playhead as a PNG or JPEG, 1920 x 1080, as the export draws it")
                    }
                    ToolButton {
                        icon.source: Ui.icon("marker-frames")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "saveMarkerFrames"
                        text: qsTr("Marker frames…")
                        visible: !exporter.exporting && project.markers.length > 0
                        enabled: project.duration > 0
                        onClicked: markerFramesDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Save the picture at every marker as a PNG, 1920 x 1080, named by the marker: pictures for a how-to, a store page or release notes")
                    }
                    ProgressBar {
                        visible: exporter.exporting
                        Layout.preferredWidth: 140
                        value: exporter.progress
                    }
                    ToolButton {
                        icon.source: Ui.icon("cancel")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Stop the export, and any shapes or chapters queued after it. The file keeps what was rendered so far")
                        visible: exporter.exporting
                        text: qsTr("Cancel export")
                        onClicked: exporter.cancel()
                    }
                    Label {
                        visible: exporter.status !== ""
                        Layout.maximumWidth: 320
                        elide: Text.ElideMiddle
                        opacity: 0.8
                        text: exporter.exporting ? qsTr("%1%").arg(Math.round(exporter.progress * 100)) : exporter.status
                        ToolTip.visible: statusArea.containsMouse
                        ToolTip.text: exporter.status
                        MouseArea {
                            id: statusArea
                            anchors.fill: parent
                            hoverEnabled: true
                        }
                    }
                    Label {
                        visible: text !== ""
                        width: Math.min(implicitWidth, 420)
                        elide: Text.ElideLeft
                        color: "#f87171"
                        text: project.error
                    }
                    ToolSeparator {}
                    ToolButton {
                        icon.source: Ui.icon("agents")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon
                        text: agent.listening ? (agent.clients > 0 ? qsTr("Agents: %1 connected").arg(agent.clients) : qsTr("Agents: on"))
                                              : qsTr("Agents: off")
                        checkable: true
                        checked: agent.enabled
                        enabled: !window.agentSocket
                        onToggled: agentSettings.enabled = checked
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Let local programs and AI agents edit this project through the command bus " +
                                           "(camawesome-cli call). Only your user account can connect.\n%1").arg(agent.status)
                    }
                }
            }

            PreviewItem {
                id: preview
                objectName: "preview"
                Layout.fillWidth: true
                Layout.fillHeight: true
                hardware: window.hardware
                // Hidden tracks show nothing and muted ones are silent (track.set).
                clips: project.clips.filter(c => !c.hidden)
                cursors: project.cursors.filter(c => !c.hidden)
                captions: project.captions.filter(c => !c.hidden)
                sounds: project.sounds.filter(c => !c.muted)
                project: project
                overlays: project.overlays.filter(c => !c.hidden)
                // A selected zoom is edited on the whole picture, with its frame drawn over it.
                zooms: window.selectedZoom !== null ? [] : project.zooms.filter(c => !c.hidden)

                // The view: the wheel zooms about the pointer (out to a tenth, in to 8x), the middle button
                // or a drag on the pasteboard moves it. What lies off the frame is dimmed: it is not exported.
                WheelHandler {
                    objectName: "viewWheel"
                    acceptedModifiers: Qt.NoModifier
                    onWheel: event => {
                        const steps = event.angleDelta.y / 120
                        if (steps !== 0) preview.zoomAt(Math.pow(1.15, steps), point.position.x, point.position.y)
                    }
                }
                DragHandler {
                    id: viewPan
                    objectName: "viewPan"
                    target: null
                    acceptedButtons: Qt.MiddleButton
                    property point last
                    onActiveChanged: if (active) last = centroid.position
                    onCentroidChanged: if (active) {
                        preview.panBy(centroid.position.x - last.x, centroid.position.y - last.y)
                        last = centroid.position
                    }
                }
                Item {
                    objectName: "pasteboardPan"
                    anchors.fill: parent
                    readonly property rect f: preview.frameRect
                    visible: f.x > 0.5 || f.y > 0.5 || f.x + f.width < width - 0.5 || f.y + f.height < height - 0.5
                    DragHandler {
                        id: pasteboardDrag
                        target: null
                        property point last
                        property bool onFrame: false
                        // Only a drag that starts off the frame moves the view; on the frame, the editors have it.
                        onActiveChanged: if (active) {
                            last = centroid.position
                            const f = preview.frameRect
                            const p = centroid.pressPosition
                            onFrame = p.x >= f.x && p.y >= f.y && p.x < f.x + f.width && p.y < f.y + f.height
                        }
                        onCentroidChanged: if (active && !onFrame) {
                            preview.panBy(centroid.position.x - last.x, centroid.position.y - last.y)
                            last = centroid.position
                        }
                    }
                }
                Item {
                    id: pasteboard
                    objectName: "pasteboard"
                    anchors.fill: parent
                    readonly property rect frame: preview.frameRect
                    readonly property color dim: "#a6101012"
                    Rectangle { color: pasteboard.dim; x: 0; y: 0; width: parent.width; height: Math.max(0, pasteboard.frame.y) }
                    Rectangle { color: pasteboard.dim; x: 0; y: pasteboard.frame.y + pasteboard.frame.height; width: parent.width; height: Math.max(0, parent.height - y) }
                    Rectangle { color: pasteboard.dim; x: 0; y: Math.max(0, pasteboard.frame.y); width: Math.max(0, pasteboard.frame.x)
                                height: Math.max(0, Math.min(parent.height, pasteboard.frame.y + pasteboard.frame.height) - y) }
                    Rectangle { color: pasteboard.dim; x: pasteboard.frame.x + pasteboard.frame.width; y: Math.max(0, pasteboard.frame.y)
                                width: Math.max(0, parent.width - x); height: Math.max(0, Math.min(parent.height, pasteboard.frame.y + pasteboard.frame.height) - y) }
                    // The frame's edge: what is exported.
                    Rectangle {
                        visible: pasteboard.frame.x > 0.5 || pasteboard.frame.y > 0.5 || pasteboard.frame.x + pasteboard.frame.width < pasteboard.width - 0.5
                                 || pasteboard.frame.y + pasteboard.frame.height < pasteboard.height - 0.5
                        x: pasteboard.frame.x - 1
                        y: pasteboard.frame.y - 1
                        width: pasteboard.frame.width + 2
                        height: pasteboard.frame.height + 2
                        color: "transparent"
                        border.color: "#6b7280"
                        border.width: 1
                    }
                }
                // Zoom out, the zoom (click: fit), zoom in.
                Rectangle {
                    objectName: "viewZoomBar"
                    z: 10
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 8
                    visible: project.tracks.length > 0
                    width: viewZoomRow.implicitWidth + 8
                    height: viewZoomRow.implicitHeight + 4
                    radius: 6
                    color: "#d91b1b1f"
                    border.color: "#3f3f46"
                    RowLayout {
                        id: viewZoomRow
                        anchors.centerIn: parent
                        spacing: 0
                        ToolButton {
                            icon.source: Ui.icon("zoom-out")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: AbstractButton.IconOnly
                            objectName: "viewZoomOut"
                            text: qsTr("Zoom out")
                            font.pixelSize: 16
                            enabled: preview.viewScale > 0.1001
                            onClicked: preview.zoomAt(1 / 1.25, preview.width / 2, preview.height / 2)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Zoom the view out to see around the frame, down to 10%. Things placed off the frame are dimmed: they are not exported. Mouse wheel or Ctrl+Shift+-")
                        }
                        ToolButton {
                            objectName: "viewZoomFit"
                            text: qsTr("%1%").arg(Math.round(preview.viewScale * 100))
                            font.pixelSize: 12
                            Layout.preferredWidth: 56
                            onClicked: preview.fitView()
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("How large the view is, 100% being the whole frame as large as fits. Click to fit the frame again. Ctrl+Shift+1")
                        }
                        ToolButton {
                            icon.source: Ui.icon("zoom-in")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: AbstractButton.IconOnly
                            objectName: "viewZoomIn"
                            text: qsTr("Zoom in")
                            font.pixelSize: 16
                            enabled: preview.viewScale < 7.999
                            onClicked: preview.zoomAt(1.25, preview.width / 2, preview.height / 2)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Zoom the view in for detail, up to 800%. This changes only what you see here, not the video. Mouse wheel or Ctrl+Shift+=")
                        }
                    }
                }

                // Guides (the Guides menu), over the 1920x1080 canvas, where the preview shows it (canvasRect).
                Item {
                    id: guideLayer
                    objectName: "guideLayer"
                    // Over the project's frame (what is exported), not the whole canvas.
                    x: preview.frameRect.x
                    y: preview.frameRect.y
                    width: preview.frameRect.width
                    height: preview.frameRect.height
                    // Thirds: where the eye goes; put the subject on a line or where two cross.
                    Repeater {
                        model: guides.thirds ? [1, 2] : []
                        Rectangle {
                            required property int modelData
                            x: guideLayer.width * modelData / 3
                            width: 1
                            height: guideLayer.height
                            color: "#99ffffff"
                        }
                    }
                    Repeater {
                        model: guides.thirds ? [1, 2] : []
                        Rectangle {
                            required property int modelData
                            y: guideLayer.height * modelData / 3
                            width: guideLayer.width
                            height: 1
                            color: "#99ffffff"
                        }
                    }
                    // Safe areas: action within 90%, text within 80%, clear of TV overscan and player controls.
                    Repeater {
                        model: guides.safe ? [0.9, 0.8] : []
                        Rectangle {
                            required property real modelData
                            anchors.centerIn: parent
                            width: guideLayer.width * modelData
                            height: guideLayer.height * modelData
                            color: "transparent"
                            border.width: 1
                            border.color: modelData > 0.85 ? "#99ffffff" : "#99ffd060"
                        }
                    }
                    // What a cropped vertical or square export keeps: the middle, full height.
                    Repeater {
                        model: [guides.vertical ? 9 / 16 : 0, guides.square ? 1 : 0].filter(r => r > 0)
                        Rectangle {
                            required property real modelData
                            anchors.centerIn: parent
                            width: guideLayer.height * modelData
                            height: guideLayer.height
                            color: "transparent"
                            border.width: 2
                            border.color: modelData < 1 ? "#cc60c0ff" : "#cc80ff90"
                        }
                    }
                    // Outside a single crop guide is dimmed, so what is cut off reads at a glance.
                    Repeater {
                        model: guides.vertical !== guides.square ? [0, 1] : []
                        Rectangle {
                            required property int modelData
                            readonly property real keep: guideLayer.height * (guides.vertical ? 9 / 16 : 1)
                            x: modelData === 0 ? 0 : (guideLayer.width + keep) / 2
                            width: (guideLayer.width - keep) / 2
                            height: guideLayer.height
                            color: "#66000000"
                        }
                    }
                }

                // Handles for the selected callout: drag the box or the arrow's tip. Positions are in the
                // 1920x1080 canvas, where the preview shows it (canvasRect). Each drag is one callout.set.
                Item {
                    id: calloutEditor
                    objectName: "calloutEditor"
                    readonly property var callout: window.selectedAnnotation
                    readonly property string kind: callout !== null ? callout.plugin : ""
                    // Each plugin's own defaults (plugins/<name>/manifest.json) for the params a clip leaves out.
                    readonly property var defaults: ({
                        callout: { x: 760, y: 300, targetX: 960, targetY: 540 },
                        step: { x: 960, y: 540 },
                        highlight: { x: 660, y: 340, w: 600, h: 400 },
                        arrow: { x: 700, y: 300, targetX: 960, targetY: 540 },
                        blur: { x: 760, y: 390, w: 400, h: 300 },
                        title: { x: 960, y: 540 },
                        "lower-third": { x: 96, y: 820 }
                    })
                    readonly property real canvasWidth: preview.canvasRect.width
                    readonly property real k: canvasWidth / 1920
                    visible: callout !== null
                    x: preview.canvasRect.x
                    y: preview.canvasRect.y
                    width: canvasWidth
                    height: preview.canvasRect.height
                    function param(name) {
                        const v = callout !== null ? callout.params[name] : undefined
                        if (v !== undefined) return v
                        const d = defaults[kind]
                        return d !== undefined && d[name] !== undefined ? d[name] : 0
                    }
                    // Where `item` was dropped, in canvas pixels.
                    function dropped(item) {
                        // Off the frame is fine: zoomed out, a callout can wait on the pasteboard.
                        return { x: Math.round(Math.max(-1920, Math.min(3840, (item.x + item.width / 2) / k))),
                                 y: Math.round(Math.max(-1080, Math.min(2160, (item.y + item.height / 2) / k))) }
                    }
                    function place(xName, yName, item) {
                        const at = dropped(item)
                        const params = {}
                        params[xName] = at.x
                        params[yName] = at.y
                        const id = callout.id
                        Qt.callLater(() => project.run("annotation.set", { clip: id, params: params }))
                    }
                    // The highlight's corner: its size, never below 20 px.
                    function resize(item) {
                        const at = dropped(item)
                        const id = callout.id
                        const params = { w: Math.max(20, at.x - param("x")), h: Math.max(20, at.y - param("y")) }
                        Qt.callLater(() => project.run("annotation.set", { clip: id, params: params }))
                    }

                    component Handle: Rectangle {
                        id: handle
                        required property real canvasX
                        required property real canvasY
                        signal dropped()
                        width: 18
                        height: 18
                        radius: 9
                        // See-through, so what it sits on (a step's number) still shows.
                        color: drag.active ? "#99fde68a" : "#80f59e0b"
                        border.color: "#1b1b1f"
                        border.width: 2
                        x: canvasX * calloutEditor.k - width / 2
                        y: canvasY * calloutEditor.k - height / 2
                        DragHandler {
                            id: drag
                            target: handle
                            onActiveChanged: {
                                if (!active) {
                                    handle.dropped()
                                    // Back to the bound position; the command moves it for real.
                                    handle.x = Qt.binding(() => handle.canvasX * calloutEditor.k - handle.width / 2)
                                    handle.y = Qt.binding(() => handle.canvasY * calloutEditor.k - handle.height / 2)
                                }
                            }
                        }
                        HoverHandler { cursorShape: Qt.SizeAllCursor }
                    }

                    // A line from the box to the tip while either is dragged.
                    Canvas {
                        id: guide
                        visible: tipHandle.visible
                        anchors.fill: parent
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            ctx.strokeStyle = "#f59e0b"
                            ctx.setLineDash([4, 4])
                            ctx.lineWidth = 1.5
                            ctx.beginPath()
                            ctx.moveTo(boxHandle.x + boxHandle.width / 2, boxHandle.y + boxHandle.height / 2)
                            ctx.lineTo(tipHandle.x + tipHandle.width / 2, tipHandle.y + tipHandle.height / 2)
                            ctx.stroke()
                        }
                        Connections {
                            target: boxHandle
                            function onXChanged() { guide.requestPaint() }
                            function onYChanged() { guide.requestPaint() }
                        }
                        Connections {
                            target: tipHandle
                            function onXChanged() { guide.requestPaint() }
                            function onYChanged() { guide.requestPaint() }
                        }
                    }
                    Handle {
                        id: boxHandle
                        objectName: "calloutBoxHandle"
                        canvasX: calloutEditor.param("x")
                        canvasY: calloutEditor.param("y")
                        onDropped: calloutEditor.place("x", "y", boxHandle)
                    }
                    Handle {
                        id: tipHandle
                        objectName: "calloutTipHandle"
                        width: 14
                        height: 14
                        radius: 7
                        visible: calloutEditor.kind === "callout" || calloutEditor.kind === "arrow"
                        canvasX: calloutEditor.param("targetX")
                        canvasY: calloutEditor.param("targetY")
                        onDropped: calloutEditor.place("targetX", "targetY", tipHandle)
                    }
                    Handle {
                        id: cornerHandle
                        objectName: "highlightCornerHandle"
                        width: 14
                        height: 14
                        radius: 3
                        visible: calloutEditor.kind === "highlight" || calloutEditor.kind === "blur"
                        canvasX: calloutEditor.param("x") + calloutEditor.param("w")
                        canvasY: calloutEditor.param("y") + calloutEditor.param("h")
                        onDropped: calloutEditor.resize(cornerHandle)
                    }
                }

                // The selected video clip's motion: drag anywhere on the picture to move it. Letting go sets a
                // keyframe at the playhead with the new X and Y (one undo step), as the X and Y boxes do.
                Item {
                    id: motionEditor
                    objectName: "motionEditor"
                    readonly property real canvasWidth: preview.canvasRect.width
                    readonly property real k: canvasWidth / 1920
                    visible: window.selectedVideo !== null && motionRow.inside
                    x: preview.canvasRect.x
                    y: preview.canvasRect.y
                    width: canvasWidth
                    height: preview.canvasRect.height
                    // Canvas pixels moved in this drag; kept after release, when activeTranslation is back to zero.
                    property real dx: 0
                    property real dy: 0

                    DragHandler {
                        id: motionDrag
                        target: null
                        onActiveChanged: {
                            if (active) {
                                motionEditor.dx = 0
                                motionEditor.dy = 0
                                return
                            }
                            if (window.selectedVideo === null || (motionEditor.dx === 0 && motionEditor.dy === 0)) return
                            const m = motionRow.motion
                            const x = Math.max(-3840, Math.min(3840, Math.round(m.x + motionEditor.dx)))
                            const y = Math.max(-2160, Math.min(2160, Math.round(m.y + motionEditor.dy)))
                            Qt.callLater(() => window.setKeyframe({ x: x, y: y }))
                        }
                        onActiveTranslationChanged: if (active) {
                            motionEditor.dx = Math.round(activeTranslation.x / motionEditor.k)
                            motionEditor.dy = Math.round(activeTranslation.y / motionEditor.k)
                        }
                    }
                    HoverHandler { cursorShape: motionDrag.active ? Qt.ClosedHandCursor : Qt.OpenHandCursor }

                    // While dragging: an arrow from where the drag began to where it is, and how far that is.
                    Canvas {
                        id: motionGuide
                        anchors.fill: parent
                        visible: motionDrag.active
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            if (!motionDrag.active) return
                            const p = motionDrag.centroid.pressPosition
                            const q = motionDrag.centroid.position
                            ctx.strokeStyle = "#f59e0b"
                            ctx.lineWidth = 2
                            ctx.setLineDash([6, 4])
                            ctx.beginPath()
                            ctx.moveTo(p.x, p.y)
                            ctx.lineTo(q.x, q.y)
                            ctx.stroke()
                        }
                        Connections {
                            target: motionDrag
                            function onActiveTranslationChanged() { motionGuide.requestPaint() }
                            function onActiveChanged() { motionGuide.requestPaint() }
                        }
                    }
                    Label {
                        visible: motionDrag.active
                        x: Math.min(parent.width - width - 4, motionDrag.centroid.position.x + 12)
                        y: Math.max(4, motionDrag.centroid.position.y - height - 8)
                        padding: 4
                        background: Rectangle { color: "#cc1b1b1f"; radius: 4 }
                        color: "#fde68a"
                        text: qsTr("X %1, Y %2").arg(Math.round(motionRow.motion.x + motionEditor.dx)).arg(Math.round(motionRow.motion.y + motionEditor.dy))
                    }
                }

                // The selected zoom's frame: what will fill the picture when it is zoomed in. Drag to aim it.
                Item {
                    id: zoomEditor
                    objectName: "zoomEditor"
                    readonly property var zoom: window.selectedZoom
                    readonly property real canvasWidth: preview.canvasRect.width
                    readonly property real k: canvasWidth / 1920
                    readonly property real viewW: zoom !== null ? 1920 / zoom.scale : 1920
                    readonly property real viewH: zoom !== null ? 1080 / zoom.scale : 1080
                    // The view's top-left for a centre, kept on the canvas (as core::zoomViewAt does).
                    function viewLeft(cx) { return Math.max(0, Math.min(1920 - viewW, cx - viewW / 2)) }
                    function viewTop(cy) { return Math.max(0, Math.min(1080 - viewH, cy - viewH / 2)) }
                    visible: zoom !== null
                    x: preview.canvasRect.x
                    y: preview.canvasRect.y
                    width: canvasWidth
                    height: preview.canvasRect.height
                    clip: true

                    Rectangle {
                        id: zoomFrame
                        objectName: "zoomFrame"
                        color: "#2a7dd3f7"
                        border.color: zoomDrag.active ? "#bae6fd" : "#38bdf8"
                        border.width: 2
                        width: zoomEditor.viewW * zoomEditor.k
                        height: zoomEditor.viewH * zoomEditor.k
                        x: zoomEditor.zoom !== null ? zoomEditor.viewLeft(zoomEditor.zoom.x) * zoomEditor.k : 0
                        y: zoomEditor.zoom !== null ? zoomEditor.viewTop(zoomEditor.zoom.y) * zoomEditor.k : 0
                        DragHandler {
                            id: zoomDrag
                            target: zoomFrame
                            xAxis.minimum: 0
                            xAxis.maximum: zoomEditor.width - zoomFrame.width
                            yAxis.minimum: 0
                            yAxis.maximum: zoomEditor.height - zoomFrame.height
                            onActiveChanged: {
                                if (active || zoomEditor.zoom === null) return
                                const cx = Math.round((zoomFrame.x + zoomFrame.width / 2) / zoomEditor.k)
                                const cy = Math.round((zoomFrame.y + zoomFrame.height / 2) / zoomEditor.k)
                                const id = zoomEditor.zoom.id
                                zoomFrame.x = Qt.binding(() => zoomEditor.zoom !== null ? zoomEditor.viewLeft(zoomEditor.zoom.x) * zoomEditor.k : 0)
                                zoomFrame.y = Qt.binding(() => zoomEditor.zoom !== null ? zoomEditor.viewTop(zoomEditor.zoom.y) * zoomEditor.k : 0)
                                Qt.callLater(() => project.run("zoom.set", { clip: id, x: cx, y: cy }))
                            }
                        }
                        HoverHandler { cursorShape: Qt.SizeAllCursor }
                        Label {
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.margins: 4
                            color: "#e0f2fe"
                            font.pixelSize: 11
                            text: zoomEditor.zoom !== null ? qsTr("Zoom %1\u00d7").arg(Number(zoomEditor.zoom.scale).toFixed(2)) : ""
                        }
                    }
                }

                // Nothing on the timeline yet: the ways to start, as buttons.
                ColumnLayout {
                    objectName: "emptyState"
                    anchors.centerIn: parent
                    visible: project.tracks.length === 0
                    spacing: 14
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Start a video")
                        font.pixelSize: 26
                        color: "#e4e4e7"
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Record your screen, or bring in recordings and clips you already have.")
                        color: "#a1a1aa"
                    }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: 6
                        spacing: 12
                        Button {
                            icon.source: Ui.icon("record")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: AbstractButton.TextBesideIcon
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Go to the Record tab to record the screen, microphones, computer sound and webcam")
                            text: qsTr("Record…")
                            highlighted: true
                            onClicked: tabs.currentIndex = 0
                        }
                        Button { text: qsTr("Add media…"); icon.source: Ui.icon("add-media"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; onClicked: addDialog.open(); ToolTip.visible: hovered; ToolTip.text: qsTr("Bring in video, sound and picture files, each on a track of its own (Ctrl+I)") }
                        Button { icon.source: Ui.icon("open"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: AbstractButton.TextBesideIcon; ToolTip.visible: hovered; ToolTip.text: qsTr("Open a saved .camawesome project"); text: qsTr("Open project…"); onClicked: window.askOpen() }
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: qsTr("Or drop video files here.")
                        color: "#71717a"
                    }
                    // Projects saved or opened lately, newest first.
                    ColumnLayout {
                        objectName: "recentProjects"
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: 12
                        spacing: 0
                        visible: project.recentProjects.length > 0
                        Label {
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Recent projects")
                            color: "#a1a1aa"
                            font.bold: true
                        }
                        Repeater {
                            model: project.recentProjects.slice(0, 5)
                            delegate: ToolButton {
                                required property string modelData
                                Layout.alignment: Qt.AlignHCenter
                                text: modelData.split("/").pop().replace(/\.camawesome$/i, "")
                                onClicked: project.load(modelData)
                                ToolTip.visible: hovered
                                ToolTip.text: Qt.platform.os === "windows" ? modelData.replace(/\//g, "\\") : modelData
                            }
                        }
                    }
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: 18
                        text: qsTr("CamAwesome %1").arg(appVersion)
                        color: "#52525b"
                        font.pixelSize: 11
                    }
                }

                // Files dropped on the preview: a project opens; videos and sounds each go on a new track.
                DropArea {
                    id: fileDrop
                    objectName: "fileDrop"
                    anchors.fill: parent
                    keys: ["text/uri-list"]
                    onDropped: drop => {
                        if (!drop.hasUrls) return
                        const saved = drop.urls.find(u => u.toString().toLowerCase().endsWith(".camawesome"))
                        if (saved !== undefined) project.loadUrl(saved)
                        else project.addUrls(drop.urls)
                        drop.acceptProposedAction()
                    }
                }
                Rectangle {
                    anchors.fill: parent
                    visible: fileDrop.containsDrag
                    color: "#3338bdf8"
                    border.color: "#38bdf8"
                    border.width: 2
                    Label {
                        anchors.centerIn: parent
                        text: qsTr("Drop to add to the timeline")
                        color: "#e0f2fe"
                        font.pixelSize: 18
                    }
                }
            }

            // The inspector: the selected clip's settings, between the picture and the timeline, so the eye stays
            // low. What each kind of clip can change (a video's motion and transitions, a sound's volume and noise, a
            // caption's words, ...). It keeps its place when nothing is selected, so the picture never jumps.
            ToolBar {
                id: clipBar
                objectName: "clipBar"
                Layout.fillWidth: true
                // At least one row tall, selected or not, and as tall as it has needed since the window last changed
                // width: picking clips of other kinds does not move the picture up and down.
                property real tallest: 0
                onImplicitHeightChanged: tallest = Math.max(tallest, implicitHeight)
                onWidthChanged: tallest = implicitHeight
                Layout.minimumHeight: 44
                Layout.preferredHeight: Math.max(44, tallest)
                background: Rectangle {
                    color: "#232328"
                    Rectangle { width: parent.width; height: 1; color: "#3f3f46" }
                    Rectangle { width: parent.width; height: 1; y: parent.height - 1; color: "#3f3f46" }
                }
                Flow {
                    width: parent.width
                    spacing: 4
                    Label {
                        objectName: "inspectorEmpty"
                        visible: timeline.selectedClip === ""
                        height: 32
                        verticalAlignment: Text.AlignVCenter
                        leftPadding: 6
                        opacity: 0.55
                        text: project.tracks.length > 0 ? qsTr("Select a clip on the timeline to change it here")
                                                        : qsTr("Clip settings show here once something is on the timeline")
                    }
                    // What is selected, as the strip names it ("Step 1", "Arrow", the file's name), so a lone box
                    // such as the step's label says what it belongs to.
                    Label {
                        objectName: "selectionName"
                        readonly property string clipName: {
                            const id = timeline.selectedClip
                            for (const t of project.tracks)
                                for (const c of t.clips)
                                    if (c.id === id) return c.name
                            return ""
                        }
                        visible: clipName !== ""
                        height: 32
                        verticalAlignment: Text.AlignVCenter
                        leftPadding: 6
                        rightPadding: 6
                        width: Math.min(implicitWidth, 260)
                        elide: Text.ElideMiddle
                        font.bold: true
                        text: clipName
                    }
                    ToolSeparator {}
                    ToolButton {
                        icon.source: Ui.icon("auto-zoom")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "autoZoomButton"
                        text: qsTr("Auto zoom")
                        visible: window.selectedClicks !== null
                        onClicked: project.run("zoom.auto", { clip: window.selectedClicks.id })
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Zoom in where this recording was clicked (one undo step)")
                    }
                    ToolButton {
                        icon.source: Ui.icon("key-callouts")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "keyCalloutsButton"
                        text: qsTr("Key callouts")
                        visible: window.selectedCursor !== null
                        onClicked: project.run("clip.key-callouts", { clip: window.selectedCursor.id })
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Show the keyboard shortcuts (such as Ctrl + S) and game controller buttons (such as A B LT) pressed in this recording as key caps (one undo step)")
                    }
                    // How the selected recording's cursor is drawn; each change is one undo step.
                    RowLayout {
                        visible: window.selectedCursor !== null
                        spacing: 0
                        Repeater {
                            model: [{ param: "show", key: "show", label: qsTr("Cursor"), tip: qsTr("Draw the recorded cursor") },
                                    { param: "smooth", key: "smooth", label: qsTr("Smooth"), tip: qsTr("Smooth the cursor's path (averaged over a quarter second)") },
                                    { param: "clickRings", key: "clickRings", label: qsTr("Click rings"), tip: qsTr("Show a ring at each click") },
                                    { param: "highlight", key: "highlight", label: qsTr("Highlight"), tip: qsTr("Draw a soft yellow disc behind the pointer so viewers can find it") },
                                    { param: "spotlight", key: "spotlight", label: qsTr("Spotlight"), tip: qsTr("Dim the picture except a circle round the pointer") },
                                    { param: "clickSound", key: "clickSound", label: qsTr("Click sound"), tip: qsTr("Add a click to the sound at each mouse click, in the preview and the export") }]
                            delegate: CheckBox {
                                required property var modelData
                                objectName: "cursor_" + modelData.param
                                text: modelData.label
                                enabled: modelData.param === "show" || modelData.param === "clickSound" || (window.selectedCursor !== null && window.selectedCursor.show)
                                checked: window.selectedCursor !== null && (modelData.param === "smooth" ? window.selectedCursor.smooth > 0
                                                                                                        : window.selectedCursor[modelData.key] === true)
                                onToggled: {
                                    const a = { clip: window.selectedCursor.id }
                                    a[modelData.param] = modelData.param === "smooth" ? (checked ? 0.25 : 0) : checked
                                    project.run("clip.set-cursor", a)
                                }
                                ToolTip.visible: hovered
                                ToolTip.text: modelData.tip
                            }
                        }
                    }
                    RowLayout {
                        visible: window.selectedZoom !== null
                        spacing: 4
                        Label { text: qsTr("Scale") }
                        SpinBox {
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("How far the zoom goes in: 2x shows half the width of the picture")
                            id: zoomScale
                            objectName: "zoomScaleBox"
                            // Hundredths: 1.1x to 8x.
                            from: 110
                            to: 800
                            stepSize: 25
                            editable: true
                            Layout.preferredWidth: 100
                            value: window.selectedZoom !== null ? Math.round(window.selectedZoom.scale * 100) : 200
                            textFromValue: (v, locale) => Number(v / 100).toLocaleString(locale, "f", 2) + "\u00d7"
                            valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text.replace(/\s*[x\u00d7]$/, "")) * 100)
                            onValueModified: project.run("zoom.set", { clip: window.selectedZoom.id, scale: value / 100 })
                        }
                    }
                    // Edit by transcript: take the selected caption's words out of the video, closing the gap.
                    ToolButton {
                        icon.source: Ui.icon("cut")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "cutCaptionButton"
                        visible: window.selectedCaption !== null
                        text: qsTr("Cut out")
                        onClicked: {
                            const c = window.selectedCaption
                            timeline.selectedClip = ""
                            project.run("timeline.cut", { from: c.start, to: c.start + c.duration })
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Remove this caption's time from every track and close the gap (one undo step)")
                    }
                    // Edit by transcript, word by word: pick words (Shift+click for a run of them), then cut them out.
                    Row {
                        id: captionWords
                        objectName: "captionWords"
                        readonly property var words: window.selectedCaption !== null && window.selectedCaption.words !== undefined
                                                     ? window.selectedCaption.words : []
                        visible: words.length > 0
                        spacing: 2
                        Label { text: qsTr("Words:"); anchors.verticalCenter: parent.verticalCenter; rightPadding: 2 }
                        Repeater {
                            model: captionWords.words
                            delegate: ToolButton {
                                required property var modelData
                                required property int index
                                text: modelData.text
                                checkable: true
                                // Chips, so the words read as the caption's text rather than as more toolbar buttons.
                                background: Rectangle {
                                    radius: 4
                                    color: parent.checked ? "#b45309" : parent.hovered ? "#3a3a44" : "#2a2a32"
                                    border.color: parent.checked ? "#f59e0b" : "#4a4a55"
                                }
                                checked: window.wordFrom >= 0 && index >= window.wordFrom && index <= window.wordTo
                                onClicked: {
                                    const shift = (Qt.application.keyboardModifiers & Qt.ShiftModifier) !== 0
                                    if (shift && window.wordFrom >= 0) {
                                        window.wordFrom = Math.min(window.wordFrom, index)
                                        window.wordTo = Math.max(window.wordTo, index)
                                    } else if (window.wordFrom === index && window.wordTo === index) {
                                        window.wordFrom = -1
                                        window.wordTo = -1
                                    } else {
                                        window.wordFrom = index
                                        window.wordTo = index
                                    }
                                    preview.seek(modelData.start)
                                }
                                ToolTip.visible: hovered
                                ToolTip.text: qsTr("%1 s to %2 s. Click to pick, Shift+click to pick a run of words")
                                                  .arg(modelData.start.toFixed(2)).arg(modelData.end.toFixed(2))
                            }
                        }
                    }
                    ToolButton {
                        icon.source: Ui.icon("cut-word")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        objectName: "cutWordsButton"
                        visible: captionWords.visible
                        enabled: window.wordFrom >= 0
                        text: window.wordFrom >= 0 && window.wordTo > window.wordFrom ? qsTr("Cut words") : qsTr("Cut word")
                        onClicked: {
                            const w = captionWords.words
                            const from = w[window.wordFrom].start
                            // Word end times run early; take the short pause up to the next word too, so no
                            // tail of the word is left behind.
                            const next = window.wordTo + 1 < w.length ? w[window.wordTo + 1].start : w[window.wordTo].end
                            const to = next - w[window.wordTo].end <= 0.6 ? Math.max(next, w[window.wordTo].end) : w[window.wordTo].end
                            const keep = timeline.selectedClip
                            window.wordFrom = -1
                            window.wordTo = -1
                            project.run("timeline.cut", { from: from, to: to })
                            // The caption stays (with the rest of its words) unless every word went.
                            timeline.selectedClip = project.captions.some(c => c.id === keep) ? keep : ""
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Remove the picked words' time from every track and close the gap (one undo step)")
                    }
                    TextField {
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The caption's words. Enter keeps them (one undo step)")
                        id: captionText
                        objectName: "captionText"
                        visible: window.selectedCaption !== null
                        Layout.preferredWidth: 320
                        placeholderText: qsTr("Caption text")
                        selectByMouse: true
                        text: window.selectedCaption !== null ? window.selectedCaption.text : ""
                        // Each finished edit is one undo step; an empty caption is refused (delete it instead).
                        onEditingFinished: {
                            if (window.selectedCaption !== null && text !== "" && text !== window.selectedCaption.text)
                                project.run("caption.set", { clip: window.selectedCaption.id, text: text })
                        }
                    }
                    // The selected step number's label: usually a number, a letter works too. One undo step per edit.
                    TextField {
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The step's label: usually a number, a letter works too")
                        id: stepText
                        objectName: "stepText"
                        visible: window.selectedAnnotation !== null && window.selectedAnnotation.plugin === "step"
                        Layout.preferredWidth: 60
                        placeholderText: qsTr("Step")
                        selectByMouse: true
                        maximumLength: 4
                        text: visible ? (window.selectedAnnotation.params.number || "") : ""
                        onEditingFinished: {
                            const a = window.selectedAnnotation
                            if (a !== null && a.plugin === "step" && text !== "" && text !== (a.params.number || ""))
                                project.run("annotation.set", { clip: a.id, params: { number: text } })
                        }
                    }
                    TextField {
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The words in the callout. Enter keeps them (one undo step)")
                        id: calloutText
                        visible: window.selectedCallout !== null
                        Layout.preferredWidth: 220
                        placeholderText: qsTr("Callout text")
                        selectByMouse: true
                        text: window.selectedCallout !== null ? (window.selectedCallout.params.text || "") : ""
                        // Each finished edit is one undo step.
                        onEditingFinished: {
                            if (window.selectedCallout !== null && text !== (window.selectedCallout.params.text || ""))
                                project.run("callout.set", { clip: window.selectedCallout.id, text: text })
                        }
                    }
                    // A title card's or lower third's two lines. Each finished edit is one undo step. Typed letters
                    // go to the box, not to the single-key shortcuts (N, H, A...).
                    TextField {
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The title's words, or the name on a lower third")
                        id: titleText
                        objectName: "titleText"
                        readonly property var title: window.selectedTitle
                        visible: title !== null
                        Layout.preferredWidth: 220
                        placeholderText: qsTr("Title")
                        selectByMouse: true
                        text: title !== null ? (title.params.text || "") : ""
                        Keys.onShortcutOverride: event => event.accepted = event.text !== ""
                        onEditingFinished: if (title !== null && text !== (title.params.text || ""))
                                               project.run("annotation.set", { clip: title.id, params: { text: text } })
                    }
                    TextField {
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("The second line: a subtitle, or the person's role on a lower third")
                        id: titleSub
                        objectName: "titleSubtitle"
                        readonly property var title: window.selectedTitle
                        visible: title !== null
                        Layout.preferredWidth: 220
                        placeholderText: qsTr("Line under it")
                        selectByMouse: true
                        text: title !== null ? (title.params.subtitle || "") : ""
                        Keys.onShortcutOverride: event => event.accepted = event.text !== ""
                        onEditingFinished: if (title !== null && text !== (title.params.subtitle || ""))
                                               project.run("annotation.set", { clip: title.id, params: { subtitle: text } })
                    }
                    // Keyframes: the selected video clip's picture at the playhead. Changing a value sets a keyframe
                    // there (one undo step); between keyframes the picture eases from one to the next.
                    RowLayout {
                        id: motionRow
                        objectName: "motionRow"
                        visible: window.selectedVideo !== null
                        spacing: 4
                        readonly property var keys: window.selectedVideo !== null && window.selectedVideo.keyframes !== undefined
                                                    ? window.selectedVideo.keyframes : []
                        readonly property bool inside: window.selectedVideo !== null && preview.position >= window.selectedVideo.start
                                                       && preview.position <= window.selectedVideo.start + window.selectedVideo.duration
                        // Where the playhead is in the clip's file, which is how keyframes are timed.
                        readonly property real sourceTime: window.selectedVideo !== null
                                                           ? window.selectedVideo["in"] + (preview.position - window.selectedVideo.start) * (window.selectedVideo.speed || 1) : 0
                        readonly property var motion: window.motionAt(keys, sourceTime)
                        readonly property int onKey: {
                            for (let i = 0; i < keys.length; ++i)
                                if (Math.abs(keys[i].at - sourceTime) < 0.004) return i
                            return -1
                        }
                        function seekKey(step) {
                            const c = window.selectedVideo
                            let target = -1
                            for (let i = 0; i < keys.length; ++i) {
                                const t = c.start + (keys[i].at - c["in"]) / (c.speed || 1)
                                if (t < c.start - 1e-6 || t > c.start + c.duration + 1e-6) continue
                                if (step < 0 && t < preview.position - 0.004) target = t
                                if (step > 0 && t > preview.position + 0.004 && target < 0) target = t
                            }
                            if (target >= 0) preview.seek(target)
                        }
                        Label { text: qsTr("Motion") }
                        ToolButton {
                            icon.source: Ui.icon("key-prev")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: AbstractButton.IconOnly
                            text: qsTr("Previous keyframe")
                            enabled: motionRow.keys.length > 0
                            onClicked: motionRow.seekKey(-1)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Go to the keyframe before the playhead")
                        }
                        ToolButton {
                            icon.source: Ui.icon("keyframe")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: Ui.display
                            objectName: "keyframeButton"
                            text: motionRow.onKey >= 0 ? qsTr("Remove key") : qsTr("Key")
                            enabled: motionRow.inside
                            onClicked: {
                                if (motionRow.onKey >= 0)
                                    project.run("clip.delete-keyframe", { clip: window.selectedVideo.id, at: preview.position })
                                else
                                    window.setKeyframe({})
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: motionRow.onKey >= 0 ? qsTr("Remove the keyframe at the playhead")
                                                               : qsTr("Add a keyframe at the playhead with the picture as it is now")
                        }
                        ToolButton {
                            icon.source: Ui.icon("key-next")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: AbstractButton.IconOnly
                            text: qsTr("Next keyframe")
                            enabled: motionRow.keys.length > 0
                            onClicked: motionRow.seekKey(1)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Go to the keyframe after the playhead")
                        }
                        ToolButton {
                            icon.source: Ui.icon("presets")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: Ui.display
                            objectName: "motionPresetButton"
                            text: qsTr("Presets \u25BE")
                            onClicked: motionPresetMenu.open()
                            ToolTip.visible: hovered && !motionPresetMenu.visible
                            ToolTip.text: qsTr("A ready-made motion over the whole clip; replaces its keyframes (one undo step)")
                            Menu {
                                id: motionPresetMenu
                                y: parent.height
                                MenuItem { text: qsTr("Slow zoom in"); onTriggered: project.run("clip.motion-preset", { clip: window.selectedVideo.id, preset: "zoom-in" }) }
                                MenuItem { text: qsTr("Slow zoom out"); onTriggered: project.run("clip.motion-preset", { clip: window.selectedVideo.id, preset: "zoom-out" }) }
                                MenuItem { text: qsTr("Pan left"); onTriggered: project.run("clip.motion-preset", { clip: window.selectedVideo.id, preset: "pan-left" }) }
                                MenuItem { text: qsTr("Pan right"); onTriggered: project.run("clip.motion-preset", { clip: window.selectedVideo.id, preset: "pan-right" }) }
                                MenuSeparator {}
                                MenuItem {
                                    text: qsTr("No motion")
                                    enabled: motionRow.keys.length > 0
                                    onTriggered: project.run("clip.delete-keyframe", { clip: window.selectedVideo.id, all: true })
                                }
                            }
                        }
                        // Mirror or turn over the picture. One undo step.
                        ComboBox {
                            objectName: "flipBox"
                            Layout.preferredWidth: 150
                            textRole: "text"
                            valueRole: "value"
                            model: [{ text: qsTr("Flip: none"), value: "" },
                                    { text: qsTr("Flip: mirror"), value: "h" },
                                    { text: qsTr("Flip: upside down"), value: "v" },
                                    { text: qsTr("Flip: both"), value: "hv" }]
                            readonly property string current: window.selectedVideo !== null && window.selectedVideo.flip !== undefined
                                                              ? window.selectedVideo.flip : ""
                            currentIndex: count > 0 ? indexOfValue(current) : -1
                            onActivated: {
                                if (currentValue !== current && window.selectedVideo !== null)
                                    project.run("clip.set-flip", { clip: window.selectedVideo.id,
                                                                   horizontal: currentValue.indexOf("h") >= 0,
                                                                   vertical: currentValue.indexOf("v") >= 0 })
                                currentIndex = Qt.binding(() => indexOfValue(current)) // follows undo too
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Mirror the picture left to right (a webcam as in a mirror) or turn it upside down")
                        }
                        // The picture's outline; a circle makes a webcam bubble. One undo step.
                        ComboBox {
                            objectName: "shapeBox"
                            Layout.preferredWidth: 140
                            textRole: "text"
                            valueRole: "value"
                            model: [{ text: qsTr("Shape: as is"), value: "rect" },
                                    { text: qsTr("Shape: rounded"), value: "rounded" },
                                    { text: qsTr("Shape: circle"), value: "circle" }]
                            readonly property string current: window.selectedVideo !== null && window.selectedVideo.shape !== undefined
                                                              ? window.selectedVideo.shape : "rect"
                            currentIndex: count > 0 ? indexOfValue(current) : -1
                            onActivated: {
                                if (currentValue !== current && window.selectedVideo !== null)
                                    project.run("clip.set-shape", { clip: window.selectedVideo.id, shape: currentValue })
                                currentIndex = Qt.binding(() => indexOfValue(current)) // follows undo too
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Draw the picture as it is, with rounded corners, or as a circle from its middle (a webcam bubble; crop it to choose what is in the circle)")
                        }
                        // A line inside the picture's edge, following its shape. One undo step.
                        ComboBox {
                            objectName: "borderBox"
                            Layout.preferredWidth: 150
                            textRole: "text"
                            model: [{ text: qsTr("Border: none"), width: 0, color: "#ffffff" },
                                    { text: qsTr("Border: thin white"), width: 0.02, color: "#ffffff" },
                                    { text: qsTr("Border: thick white"), width: 0.05, color: "#ffffff" },
                                    { text: qsTr("Border: thin black"), width: 0.02, color: "#000000" },
                                    { text: qsTr("Border: blue"), width: 0.03, color: "#3b82f6" }]
                            readonly property real currentWidth: window.selectedVideo !== null && window.selectedVideo.border !== undefined
                                                                 ? window.selectedVideo.border[3] : 0
                            readonly property string currentColor: window.selectedVideo !== null && window.selectedVideo.borderColor !== undefined
                                                                   ? window.selectedVideo.borderColor.toLowerCase() : "#ffffff"
                            function find() {
                                for (let i = 0; i < model.length; ++i)
                                    if (Math.abs(model[i].width - currentWidth) < 1e-6 && (currentWidth === 0 || model[i].color === currentColor)) return i
                                return -1
                            }
                            currentIndex: find()
                            displayText: currentIndex >= 0 ? currentText : qsTr("Border: custom")
                            onActivated: index => {
                                if (window.selectedVideo !== null && index !== find())
                                    project.run("clip.set-border", { clip: window.selectedVideo.id, width: model[index].width, color: model[index].color })
                                currentIndex = Qt.binding(() => find()) // follows undo too
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Draw a line round the picture, following its shape: a ring round a webcam bubble")
                        }
                        // Green screen: a colour taken out of the picture. One undo step.
                        ComboBox {
                            objectName: "keyBox"
                            Layout.preferredWidth: 170
                            textRole: "text"
                            valueRole: "value"
                            model: [{ text: qsTr("Background: keep"), value: "none" },
                                    { text: qsTr("Remove green screen"), value: "#00ff00" },
                                    { text: qsTr("Remove blue screen"), value: "#0000ff" }]
                            readonly property string current: window.selectedVideo !== null && window.selectedVideo.keyColor !== undefined
                                                              ? window.selectedVideo.keyColor : "none"
                            currentIndex: count > 0 ? indexOfValue(current) : -1
                            displayText: currentIndex >= 0 ? currentText : qsTr("Remove %1").arg(current)
                            onActivated: {
                                if (currentValue !== current && window.selectedVideo !== null)
                                    project.run("clip.set-key", { clip: window.selectedVideo.id, color: currentValue })
                                currentIndex = Qt.binding(() => indexOfValue(current)) // follows undo too
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Make a green or blue backdrop see-through, so the tracks below show behind the person")
                        }
                        ToolButton {
                            icon.source: Ui.icon("crop")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: AbstractButton.TextBesideIcon
                            objectName: "cropButton"
                            readonly property var crop: window.selectedVideo !== null && window.selectedVideo.crop !== undefined
                                                        ? window.selectedVideo.crop : null
                            text: crop !== null ? qsTr("Crop ✓") : qsTr("Crop…")
                            onClicked: cropDialog.open()
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Cut away the edges of this clip's picture; what is left stays where it was (one undo step)")
                            Dialog {
                                id: cropDialog
                                objectName: "cropDialog"
                                parent: Overlay.overlay
                                anchors.centerIn: parent
                                title: qsTr("Crop")
                                modal: true
                                Overlay.modal: Rectangle { color: "#99000000" }
                                standardButtons: Dialog.Ok | Dialog.Cancel | Dialog.Reset
                                onAboutToShow: {
                                    const c = window.selectedVideo === null || window.selectedVideo.crop === undefined
                                              ? [0, 0, 0, 0] : window.selectedVideo.crop
                                    for (let i = 0; i < 4; ++i) cropEdges.itemAt(i).value = Math.round(c[i] * 100)
                                }
                                onReset: { for (let i = 0; i < 4; ++i) cropEdges.itemAt(i).value = 0 }
                                onAccepted: {
                                    if (window.selectedVideo === null) return
                                    project.run("clip.set-crop", { clip: window.selectedVideo.id,
                                                                   left: cropEdges.itemAt(0).value / 100, top: cropEdges.itemAt(1).value / 100,
                                                                   right: cropEdges.itemAt(2).value / 100, bottom: cropEdges.itemAt(3).value / 100 })
                                }
                                ColumnLayout {
                                    Label { text: qsTr("How much to cut from each edge, as a share of the picture") }
                                    Repeater {
                                        id: cropEdges
                                        model: [qsTr("Left"), qsTr("Top"), qsTr("Right"), qsTr("Bottom")]
                                        delegate: RowLayout {
                                            required property string modelData
                                            required property int index
                                            property alias value: edgeBox.value
                                            Label {
                                                text: parent.modelData
                                                Layout.preferredWidth: 60
                                            }
                                            SpinBox {
                                                ToolTip.visible: hovered
                                                ToolTip.text: qsTr("How much of this edge to cut away, in percent of the picture")
                                                id: edgeBox
                                                objectName: "crop_" + parent.index
                                                from: 0
                                                to: 90
                                                editable: true
                                                textFromValue: (v) => v + "%"
                                                valueFromText: (t) => parseInt(t)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        ToolButton {
                            icon.source: Ui.icon("colour")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: AbstractButton.TextBesideIcon
                            objectName: "colorButton"
                            readonly property var adjust: window.selectedVideo !== null && window.selectedVideo.adjust !== undefined
                                                          ? window.selectedVideo.adjust : null
                            text: adjust !== null ? qsTr("Colour ✓") : qsTr("Colour…")
                            onClicked: colorDialog.open()
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Brightness, contrast and saturation of this clip's picture (one undo step)")
                            Dialog {
                                id: colorDialog
                                objectName: "colorDialog"
                                parent: Overlay.overlay
                                anchors.centerIn: parent
                                title: qsTr("Colour")
                                modal: true
                                Overlay.modal: Rectangle { color: "#99000000" }
                                standardButtons: Dialog.Ok | Dialog.Cancel | Dialog.Reset
                                onAboutToShow: {
                                    const a = window.selectedVideo === null || window.selectedVideo.adjust === undefined
                                              ? [0, 0, 0] : window.selectedVideo.adjust
                                    for (let i = 0; i < 3; ++i) colorSliders.itemAt(i).value = Math.round(a[i] * 100)
                                }
                                onReset: { for (let i = 0; i < 3; ++i) colorSliders.itemAt(i).value = 0 }
                                onAccepted: {
                                    if (window.selectedVideo === null) return
                                    project.run("clip.set-color", { clip: window.selectedVideo.id,
                                                                    brightness: colorSliders.itemAt(0).value / 100,
                                                                    contrast: colorSliders.itemAt(1).value / 100,
                                                                    saturation: colorSliders.itemAt(2).value / 100 })
                                }
                                ColumnLayout {
                                    Label { text: qsTr("0 is as recorded. Saturation all the way down is black and white.") }
                                    Repeater {
                                        id: colorSliders
                                        model: [qsTr("Brightness"), qsTr("Contrast"), qsTr("Saturation")]
                                        delegate: RowLayout {
                                            required property string modelData
                                            required property int index
                                            property alias value: colorSlider.value
                                            Label {
                                                text: parent.modelData
                                                Layout.preferredWidth: 80
                                            }
                                            Slider {
                                                ToolTip.visible: hovered
                                                ToolTip.text: qsTr("-100 to 100; 0 is as recorded")
                                                id: colorSlider
                                                objectName: "color_" + parent.index
                                                from: -100
                                                to: 100
                                                stepSize: 1
                                                Layout.preferredWidth: 200
                                            }
                                            Label {
                                                text: (colorSlider.value > 0 ? "+" : "") + Math.round(colorSlider.value)
                                                Layout.preferredWidth: 40
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        // How the picture leaves the keyframe at the playhead for the next one.
                        ComboBox {
                            id: easeBox
                            objectName: "keyframeEase"
                            visible: motionRow.onKey >= 0 && motionRow.onKey < motionRow.keys.length - 1
                            Layout.preferredWidth: 130
                            textRole: "text"
                            valueRole: "value"
                            model: [{ text: qsTr("Ease: smooth"), value: "smooth" },
                                    { text: qsTr("Ease: steady"), value: "linear" },
                                    { text: qsTr("Ease: hold"), value: "hold" }]
                            readonly property string current: motionRow.onKey >= 0 && motionRow.keys[motionRow.onKey].ease !== undefined
                                                              ? motionRow.keys[motionRow.onKey].ease : "smooth"
                            currentIndex: count > 0 ? indexOfValue(current) : -1
                            onActivated: if (currentValue !== current && !window.setKeyframe({ ease: currentValue }))
                                             currentIndex = Qt.binding(() => indexOfValue(current))
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("How the picture goes to the next keyframe: eased in and out, at an even speed, or staying put and then jumping")
                        }
                        Repeater {
                            model: [{ param: "x", label: qsTr("X"), from: -1920, to: 1920, step: 10, k: 1, suffix: "" },
                                    { param: "y", label: qsTr("Y"), from: -1080, to: 1080, step: 10, k: 1, suffix: "" },
                                    { param: "scale", label: qsTr("Size"), from: 5, to: 1000, step: 5, k: 100, suffix: "%" },
                                    { param: "opacity", label: qsTr("Opacity"), from: 0, to: 100, step: 5, k: 100, suffix: "%" },
                                    { param: "rotation", label: qsTr("Turn"), from: -360, to: 360, step: 5, k: 1, suffix: "\u00B0" }]
                            delegate: RowLayout {
                                id: motionField
                                required property var modelData
                                spacing: 2
                                Label { text: motionField.modelData.label }
                                SpinBox {
                                    id: motionBox
                                    objectName: "motion_" + motionField.modelData.param
                                    readonly property real current: motionRow.motion[motionField.modelData.param] * motionField.modelData.k
                                    enabled: motionRow.inside
                                    editable: true
                                    from: motionField.modelData.from
                                    to: motionField.modelData.to
                                    stepSize: motionField.modelData.step
                                    Layout.preferredWidth: 92
                                    value: Math.round(current)
                                    textFromValue: (v, locale) => v + motionField.modelData.suffix
                                    valueFromText: (text, locale) => Math.round(Number(text.replace(/[^0-9.+-]/g, "")))
                                    onValueModified: {
                                        const p = {}
                                        p[motionField.modelData.param] = value / motionField.modelData.k
                                        if (!window.setKeyframe(p)) value = Qt.binding(() => Math.round(motionBox.current))
                                    }
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Sets a keyframe at the playhead")
                                }
                            }
                        }
                    }
                    // The selected video clip's transitions, in (from the clip before it when they touch, else from what
                    // is below) and out (to what is below, unless the next clip comes in). One undo step per change.
                    RowLayout {
                        visible: window.selectedVideo !== null
                        spacing: 4
                        Repeater {
                            model: [{ at: "start", label: qsTr("In"), type: "transition", length: "transitionDuration" },
                                    { at: "end", label: qsTr("Out"), type: "outSetting", length: "outSettingDuration" }]
                            delegate: RowLayout {
                                id: transitionRow
                                required property var modelData
                                spacing: 4
                                Label { text: transitionRow.modelData.label }
                                ComboBox {
                                    id: transitionType
                                    objectName: "transitionType_" + transitionRow.modelData.at
                                    textRole: "text"
                                    valueRole: "value"
                                    Layout.preferredWidth: 150
                                    model: [
                                        { text: qsTr("None"), value: "none" },
                                        { text: qsTr("Dissolve"), value: "dissolve" },
                                        { text: qsTr("Fade through black"), value: "fade" },
                                        { text: qsTr("Slide"), value: "slide" },
                                        { text: qsTr("Push"), value: "push" },
                                        { text: qsTr("Zoom"), value: "zoom" }
                                    ]
                                    readonly property string current: window.selectedVideo !== null && window.selectedVideo[transitionRow.modelData.type] !== undefined
                                                                      ? window.selectedVideo[transitionRow.modelData.type] : "none"
                                    // count: so the binding runs again once the model is in (before, the box showed nothing).
                                    currentIndex: count > 0 ? indexOfValue(current) : -1
                                    onActivated: if (currentValue !== current && !window.setTransition(currentValue, transitionLength.value / 10, transitionRow.modelData.at))
                                                     currentIndex = Qt.binding(() => indexOfValue(current))
                                    ToolTip.visible: hovered
                                    ToolTip.text: transitionRow.modelData.at === "start"
                                                  ? qsTr("How the clip comes in: from the clip before it when they touch, else from what is below it")
                                                  : qsTr("How the clip goes out to what is below it (black on the first track), unless the next clip has a transition in")
                                }
                                SpinBox {
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("How long the transition takes, in seconds")
                                    id: transitionLength
                                    visible: transitionType.current !== "none"
                                    readonly property real current: window.selectedVideo !== null && window.selectedVideo[transitionRow.modelData.length] !== undefined
                                                                    ? window.selectedVideo[transitionRow.modelData.length] : 0.5
                                    // Tenths of a second.
                                    from: 1
                                    to: 50
                                    editable: true
                                    Layout.preferredWidth: 96
                                    value: Math.round(current * 10)
                                    textFromValue: (v, locale) => Number(v / 10).toLocaleString(locale, "f", 1) + " s"
                                    valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text.replace(/\s*s$/, "")) * 10)
                                    onValueModified: if (!window.setTransition(transitionType.current, value / 10, transitionRow.modelData.at))
                                                         value = Qt.binding(() => Math.round(transitionLength.current * 10))
                                }
                            }
                        }
                    }
                    // The selected media clip's speed: one clip.set-speed step. A freeze frame has none.
                    RowLayout {
                        readonly property var media: window.selectedVideo !== null ? window.selectedVideo : window.selectedSound
                        visible: media !== null
                        spacing: 4
                        ComboBox {
                            id: speedBox
                            objectName: "speedBox"
                            visible: parent.media !== null && parent.media.speed !== 0
                            Layout.preferredWidth: 110
                            readonly property real current: parent.media !== null && parent.media.speed !== undefined ? parent.media.speed : 1
                            readonly property var speeds: [0.25, 0.5, 0.75, 1, 1.25, 1.5, 2, 3, 4, 8, 16]
                            model: speeds.map(v => qsTr("Speed %1%").arg(Math.round(v * 100)))
                            currentIndex: speeds.indexOf(current)
                            displayText: qsTr("Speed %1%").arg(Math.round(current * 100))
                            onActivated: index => {
                                if (parent.media !== null && project.run("clip.set-speed", { clip: parent.media.id, speed: speeds[index] }) === undefined)
                                    currentIndex = Qt.binding(() => speeds.indexOf(current))
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Play the selected clip faster or slower. Its length changes and the clips after it on its track move with it; the sound changes pitch")
                        }
                        // Hold the picture at the playhead for 2 s: one clip.freeze step.
                        ToolButton {
                            icon.source: Ui.icon("freeze")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: Ui.display
                            objectName: "freezeFrame"
                            readonly property var video: window.selectedVideo
                            visible: video !== null
                            enabled: video !== null && preview.position > video.start && preview.position < video.start + video.duration
                            text: qsTr("Freeze frame")
                            onClicked: project.run("clip.freeze", { clip: video.id, at: preview.position, duration: 2 })
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Hold the picture at the playhead for 2 seconds. Everything after it moves 2 seconds later, so sound and picture stay together")
                        }
                    }
                    // The selected clip's sound: each release of the slider and each fade change is one undo step.
                    RowLayout {
                        visible: window.selectedSound !== null
                        spacing: 4
                        ToolButton {
                            icon.source: Ui.icon("separate-audio")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: Ui.display
                            objectName: "separateAudio"
                            text: qsTr("Separate audio")
                            visible: window.selectedVideo !== null && window.selectedSound !== null && window.selectedSound.volume > 0
                            onClicked: {
                                const r = project.run("clip.separate-audio", { clip: window.selectedSound.id })
                                if (r !== undefined) timeline.selectedClip = r.clip
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Put this clip's sound on an audio track of its own, to move or trim it apart from the picture")
                        }
                        Label { text: qsTr("Volume") }
                        Slider {
                            id: volumeSlider
                            objectName: "volumeSlider"
                            Layout.preferredWidth: 110
                            from: 0
                            to: 2
                            stepSize: 0.05
                            value: window.selectedSound !== null ? window.selectedSound.volume : 1
                            // Mouse: on release. Keys: each step.
                            onPressedChanged: if (!pressed && window.selectedSound !== null && Math.abs(value - window.selectedSound.volume) > 1e-6)
                                                  window.setSound({ volume: value })
                            onMoved: if (!pressed) window.setSound({ volume: value })
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Volume of the selected clip in exports (100% is as recorded)")
                        }
                        Label { text: Math.round(volumeSlider.value * 100) + "%"; Layout.preferredWidth: 38 }
                        ToolButton {
                            icon.source: Ui.icon("normalize")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: Ui.display
                            objectName: "normalizeButton"
                            text: qsTr("Normalize")
                            onClicked: if (window.selectedSound !== null) project.run("clip.normalize", { clip: window.selectedSound.id })
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Set the volume so the loudest moment of this clip is just under full scale (-1 dB): quiet recordings come up, loud ones come down")
                        }
                        Repeater {
                            model: [{ param: "fadeIn", label: qsTr("Fade in") }, { param: "fadeOut", label: qsTr("out") }]
                            delegate: RowLayout {
                                id: fadeRow
                                required property var modelData
                                spacing: 4
                                Label { text: fadeRow.modelData.label }
                                SpinBox {
                                    id: fade
                                    ToolTip.visible: hovered
                                    ToolTip.text: fadeRow.modelData.param === "fadeIn" ? qsTr("Seconds the sound takes to come up from silence at the clip's start")
                                                                                       : qsTr("Seconds the sound takes to go down to silence at the clip's end")
                                    objectName: fadeRow.modelData.param + "Box"
                                    readonly property real current: window.selectedSound !== null ? window.selectedSound[fadeRow.modelData.param] : 0
                                    // Tenths of a second.
                                    from: 0
                                    to: 100
                                    stepSize: 5
                                    editable: true
                                    Layout.preferredWidth: 96
                                    value: Math.round(current * 10)
                                    textFromValue: (v, locale) => Number(v / 10).toLocaleString(locale, "f", 1) + " s"
                                    valueFromText: (text, locale) => Math.round(Number.fromLocaleString(locale, text.replace(/\s*s$/, "")) * 10)
                                    onValueModified: {
                                        const p = {}
                                        p[fadeRow.modelData.param] = value / 10
                                        // Refused (longer than the clip): back to the clip's value.
                                        if (!window.setSound(p)) value = Qt.binding(() => Math.round(fade.current * 10))
                                    }
                                }
                            }
                        }
                        CheckBox {
                            objectName: "duckBox"
                            text: qsTr("Duck")
                            checked: window.selectedSound !== null && window.selectedSound.duck === true
                            onToggled: window.setSound({ duck: checked })
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Turn this clip down while other sound is heard, such as music under a voice-over")
                        }
                        // Steady background noise (fans, hum, hiss) taken out, measured from the clip's own pauses.
                        ComboBox {
                            id: denoiseBox
                            objectName: "denoiseBox"
                            Layout.preferredWidth: 140
                            textRole: "text"
                            model: [
                                { text: qsTr("Noise: kept"), value: 0 },
                                { text: qsTr("Noise: reduced"), value: 0.5 },
                                { text: qsTr("Noise: removed"), value: 1 }
                            ]
                            readonly property real current: window.selectedSound !== null && window.selectedSound.denoise !== undefined ? window.selectedSound.denoise : 0
                            currentIndex: current <= 0 ? 0 : current < 0.75 ? 1 : 2
                            onActivated: index => window.setSound({ denoise: model[index].value })
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Take steady background noise (fans, hum, hiss) out of the selected clip's sound, in the preview and in exports")
                        }
                        // Voice clarity: an EQ for speech (rumble out, mud down, presence up).
                        ComboBox {
                            id: clarityBox
                            objectName: "clarityBox"
                            Layout.preferredWidth: 140
                            textRole: "text"
                            model: [
                                { text: qsTr("Voice: as is"), value: 0 },
                                { text: qsTr("Voice: clearer"), value: 0.5 },
                                { text: qsTr("Voice: clearest"), value: 1 }
                            ]
                            readonly property real current: window.selectedSound !== null && window.selectedSound.clarity !== undefined ? window.selectedSound.clarity : 0
                            currentIndex: current <= 0 ? 0 : current < 0.75 ? 1 : 2
                            onActivated: index => window.setSound({ clarity: model[index].value })
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Make a voice easier to follow: rumble taken out, boominess turned down and the consonants brought forward")
                        }
                        // Cut pauses: looks first (dryRun), then asks.
                        ToolButton {
                            icon.source: Ui.icon("pauses")
                            icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                            display: Ui.display
                            objectName: "cutPauses"
                            text: qsTr("Cut pauses…")
                            onClicked: {
                                const r = project.run("clip.cut-pauses", { clip: window.selectedSound.id, dryRun: true })
                                pausesDialog.clipId = window.selectedSound.id
                                pausesDialog.found = r !== undefined ? r : null
                                pausesDialog.open()
                            }
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Find the pauses in the selected clip's speech and cut them out of every track")
                        }
                        Dialog {
                            id: pausesDialog
                            objectName: "pausesDialog"
                            property string clipId: ""
                            property var found: null
                            parent: Overlay.overlay
                            anchors.centerIn: parent
                            width: 440
                            modal: true
                            title: qsTr("Cut pauses")
                            standardButtons: found !== null && found.count > 0 ? Dialog.Ok | Dialog.Cancel : Dialog.Close
                            onAboutToShow: {
                                const ok = standardButton(Dialog.Ok)
                                if (ok) ok.text = qsTr("Cut them")
                            }
                            Label {
                                width: pausesDialog.availableWidth
                                wrapMode: Text.WordWrap
                                text: pausesDialog.found === null ? project.error
                                    : pausesDialog.found.count === 0 ? qsTr("No pauses of 0.7 s or more were found in this clip.")
                                    : (pausesDialog.found.count === 1 ? qsTr("Found 1 pause, %1 s long.").arg(pausesDialog.found.seconds.toFixed(1))
                                                                      : qsTr("Found %1 pauses, %2 s in all.").arg(pausesDialog.found.count).arg(pausesDialog.found.seconds.toFixed(1)))
                                      + " " + qsTr("Cutting them takes that time out of every track, so everything stays in step. It is one step to undo.")
                            }
                            onAccepted: project.run("clip.cut-pauses", { clip: clipId })
                        }
                    }
                }
            }

            Connections {
                target: project
                function onSelectRequested(clip) { timeline.selectedClip = clip }
            }
            TimelineStrip {
                id: timeline
                objectName: "timeline"
                Layout.fillWidth: true
                project: project
                position: preview.position
                rangeIn: window.rangeIn
                rangeOut: window.rangeOut
                snapping: snapButton.checked
                onSeekRequested: seconds => preview.seek(seconds)
            }

            // Transport.
            Pane {
                Layout.fillWidth: true
                padding: 8

                RowLayout {
                    anchors.fill: parent
                    spacing: 8

                    Button {
                        icon.source: Ui.icon(preview.playing ? "pause" : "play")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: Ui.display
                        text: preview.playing ? qsTr("Pause") : qsTr("Play")
                        enabled: preview.duration > 0
                        onClicked: preview.playing ? preview.pause() : preview.play()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Play or pause (Space). Home and End jump to the start and the end.")
                    }
                    Button {
                        icon.source: Ui.icon("loop")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon // the ✓ says whether it is on
                        objectName: "loopButton"
                        // The style draws a checked button much like any other: say it.
                        text: window.looping ? qsTr("Loop ✓") : qsTr("Loop")
                        checkable: true
                        checked: window.looping
                        onToggled: window.looping = checked
                        ToolTip.visible: hovered
                        ToolTip.text: window.hasRange ? qsTr("Play the part marked with I and O over and over (L)")
                                                      : qsTr("Play the whole timeline over and over; mark a part with I and O to loop just that (L)")
                    }
                    Button {
                        icon.source: Ui.icon(preview.muted ? "sound-off" : "sound-on")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.IconOnly
                        text: preview.muted ? qsTr("Sound off") : qsTr("Sound on")
                        checkable: true
                        checked: preview.muted
                        onToggled: preview.muted = checked
                        ToolTip.visible: hovered
                        ToolTip.text: preview.muted ? qsTr("Sound off (M)") : (preview.audioStatus !== "" ? qsTr("Sound on: %1 (M)").arg(preview.audioStatus) : qsTr("Sound on (M)"))
                    }
                    Button {
                        icon.source: Ui.icon("frame-back")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.IconOnly
                        text: qsTr("Previous frame")
                        enabled: preview.duration > 0
                        onClicked: preview.stepFrames(-1)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Previous frame (Left arrow)")
                    }
                    Button {
                        icon.source: Ui.icon("frame-forward")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.IconOnly
                        text: qsTr("Next frame")
                        enabled: preview.duration > 0
                        onClicked: preview.stepFrames(1)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Next frame (Right arrow)")
                    }
                    Button {
                        icon.source: Ui.icon("snap")
                        icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                        display: AbstractButton.TextBesideIcon // the ✓ says whether it is on
                        id: snapButton
                        objectName: "snapButton"
                        // The style draws a checked button much like any other: say it.
                        text: checked ? qsTr("Snap ✓") : qsTr("Snap off")
                        checkable: true
                        checked: true
                        Settings {
                            category: "timeline"
                            property alias snapping: snapButton.checked
                        }
                        ToolTip.visible: hovered
                        ToolTip.text: checked ? qsTr("Moves and trims snap to the playhead and clip edges. Click to turn snapping off")
                                              : qsTr("Snapping is off: clips land where you let go. Click to turn it on")
                    }
                    Slider {
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Drag to move the playhead through the timeline")
                        id: scrubber
                        Layout.fillWidth: true
                        from: 0
                        to: Math.max(preview.duration, 0.001)
                        value: preview.position
                        enabled: preview.duration > 0
                        onMoved: preview.seek(value)
                        Accessible.name: qsTr("Timeline position")
                    }
                    Label {
                        text: window.timecode(preview.position) + " / " + window.timecode(preview.duration)
                        font.family: "monospace"
                    }
                }
            }
        }
    }

    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Space"; onActivated: preview.playing ? preview.pause() : preview.play() }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "M"; onActivated: preview.muted = !preview.muted }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "L"; onActivated: window.looping = !window.looping }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "I"; onActivated: window.markIn() }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "O"; onActivated: window.markOut() }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Alt+X"; onActivated: { window.rangeIn = -1; window.rangeOut = -1 } }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Ctrl+Shift+X"; onActivated: window.cutRange() }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Right"; onActivated: preview.stepFrames(1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Left"; onActivated: preview.stepFrames(-1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Home"; onActivated: preview.seek(0) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "End"; onActivated: preview.seek(preview.duration) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Ctrl+M"; onActivated: window.addMarker() }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Ctrl+Left"; onActivated: window.jumpToMarker(-1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Ctrl+Right"; onActivated: window.jumpToMarker(1) }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequence: "Up"; onActivated: window.jumpToEdit(-1) }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequence: "Down"; onActivated: window.jumpToEdit(1) }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequence: "Alt+Left"; onActivated: window.nudgeSelected(-1 / 60) }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequence: "Alt+Right"; onActivated: window.nudgeSelected(1 / 60) }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequence: "Alt+Shift+Left"; onActivated: window.nudgeSelected(-1) }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequence: "Alt+Shift+Right"; onActivated: window.nudgeSelected(1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "S"; onActivated: window.splitClips() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "C"; onActivated: window.addCallout() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "N"; onActivated: window.addAnnotation("step") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "H"; onActivated: window.addAnnotation("highlight") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "A"; onActivated: window.addAnnotation("arrow") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "B"; onActivated: window.addAnnotation("blur") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "Z"; onActivated: window.addZoom() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "T"; onActivated: window.addCaption() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: [StandardKey.Delete, "Backspace"]; onActivated: window.deleteSelected() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: ["Shift+Delete", "Ctrl+Delete"]; onActivated: window.rippleDeleteSelected() }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Escape"; onActivated: timeline.selectedClip = "" }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequences: [StandardKey.Copy]; onActivated: window.copyClip() }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequences: [StandardKey.Paste]; onActivated: window.pasteClip() }
    Shortcut { enabled: tabs.currentIndex === 1 && !window.typing(); sequence: "Ctrl+D"; onActivated: window.duplicateClip() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: [StandardKey.ZoomIn, "Ctrl+=", "="]; onActivated: timeline.zoomIn() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: [StandardKey.ZoomOut, "-"]; onActivated: timeline.zoomOut() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: ["Ctrl+0", "0"]; onActivated: timeline.zoomToFit() }
    // The canvas view (the preview): zoom about its middle, and fit.
    Shortcut { enabled: tabs.currentIndex === 1; sequences: ["Ctrl+Shift+=", "Ctrl+Shift++"]; onActivated: preview.zoomAt(1.25, preview.width / 2, preview.height / 2) }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: ["Ctrl+Shift+-", "Ctrl+Shift+_"]; onActivated: preview.zoomAt(1 / 1.25, preview.width / 2, preview.height / 2) }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: ["Ctrl+Shift+1", "Ctrl+Shift+!"]; onActivated: preview.fitView() }
    Shortcut { sequences: [StandardKey.HelpContents, "F1"]; onActivated: shortcutsDialog.open() }
    Shortcut { sequences: [StandardKey.Undo]; onActivated: project.undo() }
    Shortcut { sequences: [StandardKey.Redo, "Ctrl+Y"]; onActivated: project.redo() }
    Shortcut { sequences: [StandardKey.Save]; onActivated: window.saveProject() }
    Shortcut { sequences: [StandardKey.Open]; onActivated: window.askOpen() }
    Shortcut { sequences: [StandardKey.New]; onActivated: window.askNew() }
    Shortcut { sequences: [StandardKey.SaveAs, "Ctrl+Shift+S"]; onActivated: saveDialog.open() }
    Shortcut { sequences: ["Ctrl+I"]; onActivated: addDialog.open() }
    Shortcut { enabled: project.duration > 0 && !exporter.exporting; sequences: ["Ctrl+E"]; onActivated: exportOptions.open() }
}
