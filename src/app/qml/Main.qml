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
    title: (project.filePath !== "" ? project.filePath.split("/").pop() + (project.modified ? " *" : "") + " - " : "")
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
        nameFilters: [qsTr("Video (*.mkv *.mp4 *.mov *.webm)"), qsTr("All files (*)")]
        onAccepted: project.addUrls(selectedFiles)
    }
    FileDialog {
        id: openDialog
        title: qsTr("Open project")
        nameFilters: [qsTr("CamAwesome projects (*.camawesome)"), qsTr("All files (*)")]
        onAccepted: project.loadUrl(selectedFile)
    }
    FileDialog {
        id: saveDialog
        title: qsTr("Save project")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "camawesome"
        nameFilters: [qsTr("CamAwesome projects (*.camawesome)")]
        onAccepted: project.saveUrl(selectedFile)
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
        title: qsTr("Export video")
        modal: true
        anchors.centerIn: parent
        standardButtons: Dialog.Ok | Dialog.Cancel
        Component.onCompleted: standardButton(Dialog.Ok).text = qsTr("Choose file…")
        onAccepted: exportDialog.open()

        Settings {
            category: "export"
            property alias shape: exportShape.currentIndex
            property alias fps: exportFps.currentIndex
            property alias motionBlur: exportBlur.checked
            property alias captions: exportCaptions.currentIndex
        }

        GridLayout {
            columns: 2
            columnSpacing: 16
            rowSpacing: 10

            Label { text: qsTr("Shape") }
            // Landscape as edited, or vertical and square for phones and feeds.
            ComboBox {
                id: exportShape
                objectName: "exportShape"
                Layout.preferredWidth: 240
                textRole: "text"
                model: [
                    { text: qsTr("Landscape 16:9"), width: 1920, height: 1080, framing: "fit" },
                    { text: qsTr("Vertical 9:16, cropped"), width: 1080, height: 1920, framing: "fill" },
                    { text: qsTr("Vertical 9:16, whole"), width: 1080, height: 1920, framing: "fit" },
                    { text: qsTr("Square 1:1, cropped"), width: 1080, height: 1080, framing: "fill" },
                    { text: qsTr("Square 1:1, whole"), width: 1080, height: 1080, framing: "fit" }
                ]
            }
            Item { Layout.preferredWidth: 1 }
            Label {
                Layout.preferredWidth: 240
                wrapMode: Text.Wrap
                opacity: 0.7
                text: qsTr("Cropped fills the frame and cuts off the sides of the picture; whole shows all of it with bars.")
            }

            Label { text: qsTr("Frame rate") }
            ComboBox {
                id: exportFps
                objectName: "exportFps"
                Layout.preferredWidth: 240
                model: ["30 fps", "60 fps", "120 fps"]
                currentIndex: 1
                ToolTip.visible: hovered
                ToolTip.text: qsTr("120 keeps every frame of a 120 fps recording")
            }

            Label { text: qsTr("Motion blur") }
            CheckBox {
                id: exportBlur
                objectName: "exportBlur"
                text: qsTr("Blur what moves, as a camera would")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Zooms, slides, keyframes and the cursor. Exports take several times longer")
            }

            Label { text: qsTr("Captions") }
            ComboBox {
                id: exportCaptions
                objectName: "exportCaptions"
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
        }
    }
    FileDialog {
        id: exportDialog
        title: qsTr("Export video")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mp4"
        nameFilters: [qsTr("MP4 video (*.mp4)"), qsTr("Matroska video (*.mkv)")]
        onAccepted: {
            const shape = exportShape.model[exportShape.currentIndex]
            exporter.startUrl(selectedFile, shape.width, shape.height, parseInt(exportFps.currentText), exportCaptions.currentValue, shape.framing,
                              exportBlur.checked)
        }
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
        const e = u * u * (3 - 2 * u)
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
    function addAnnotation(kind) {
        const r = project.run("annotation.add", { kind: kind, start: preview.position, duration: 3 })
        if (r !== undefined && r !== null) timeline.selectedClip = r.id
    }
    function addCallout() {
        const r = project.run("callout.add", { start: preview.position, duration: 3, text: qsTr("Note") })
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
    function deleteSelected() {
        if (timeline.selectedClip === "") return
        if (project.run("clip.delete", { clip: timeline.selectedClip }) !== undefined) timeline.selectedClip = ""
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
                Button { text: qsTr("Show report"); onClicked: crashReports.openFolder() }
                Button { text: qsTr("Dismiss"); onClicked: crashReports.dismiss() }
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
                    text: qsTr("Recover")
                    onClicked: {
                        timeline.selectedClip = ""
                        if (project.recover(recoveryBanner.item.path)) tabs.currentIndex = 1
                    }
                }
                Button { text: qsTr("Discard"); onClicked: project.discardRecovery(recoveryBanner.item.path) }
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
                    text: qsTr("Locate %1…").arg(missingBanner.item !== null ? missingBanner.item.name : "")
                    onClicked: relinkDialog.open()
                }
            }
            FileDialog {
                id: relinkDialog
                title: qsTr("Locate %1").arg(missingBanner.item !== null ? missingBanner.item.name : "")
                nameFilters: [qsTr("Video (*.mkv *.mp4 *.mov *.webm)"), qsTr("All files (*)")]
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
                TabButton { text: qsTr("Record") }
                TabButton { text: qsTr("Preview") }
            }
            ToolButton {
                objectName: "aboutButton"
                text: qsTr("About")
                onClicked: aboutDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Version, copyright and licenses")
            }
        }
    }

    AboutDialog { id: aboutDialog }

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
                    ToolButton { text: qsTr("New"); onClicked: { timeline.selectedClip = ""; project.newProject() } }
                    ToolButton { text: qsTr("Open…"); onClicked: openDialog.open() }
                    ToolButton { text: qsTr("Save"); onClicked: window.saveProject() }
                    ToolButton { text: qsTr("Save as…"); onClicked: saveDialog.open() }
                    ToolSeparator {}
                    ToolButton { text: qsTr("Add media…"); onClicked: addDialog.open() }
                    ToolButton {
                        text: qsTr("Split")
                        enabled: project.duration > 0
                        onClicked: window.splitClips()
                        ToolTip.visible: hovered
                        ToolTip.text: timeline.selectedClip !== "" ? qsTr("Split the selected clip at the playhead (S)")
                                                                   : qsTr("Split the clips under the playhead (S)")
                    }
                    ToolButton {
                        text: qsTr("Delete")
                        enabled: timeline.selectedClip !== ""
                        onClicked: window.deleteSelected()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Delete the selected clip (Delete)")
                    }
                    ToolButton {
                        text: qsTr("Caption")
                        enabled: project.tracks.length > 0
                        onClicked: window.addCaption()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Add a caption at the playhead, 3 s long (T)")
                    }
                    // No speech model yet: offer the base English one (the button below needs one).
                    ToolButton {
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
                        text: qsTr("Captions…")
                        onClicked: captionsMenu.open()
                        Menu {
                            id: captionsMenu
                            y: parent.height
                            MenuItem { text: qsTr("Open .srt…"); onTriggered: srtOpenDialog.open() }
                            MenuItem { text: qsTr("Save .srt…"); enabled: project.captions.length > 0; onTriggered: srtSaveDialog.open() }
                        }
                    }
                    ToolButton {
                        text: qsTr("Callout")
                        enabled: project.tracks.length > 0
                        onClicked: window.addCallout()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Add a callout at the playhead, 3 s long, on the Callouts track (C)")
                    }
                    ToolButton {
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
                        }
                    }
                    // The user's own plugins (plugins.install): add one at the playhead for 3 s, or add a plugin folder.
                    ToolButton {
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
                        text: qsTr("Zoom")
                        enabled: project.tracks.length > 0
                        onClicked: window.addZoom()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Zoom in at the playhead for 3 s; drag the frame on the preview to aim it (Z)")
                    }
                    ToolSeparator {}
                    ToolButton {
                        text: qsTr("Undo")
                        enabled: project.canUndo
                        onClicked: project.undo()
                        ToolTip.visible: hovered && project.canUndo
                        ToolTip.text: qsTr("Undo %1 (Ctrl+Z)").arg(project.undoText)
                    }
                    ToolButton {
                        text: qsTr("Redo")
                        enabled: project.canRedo
                        onClicked: project.redo()
                        ToolTip.visible: hovered && project.canRedo
                        ToolTip.text: qsTr("Redo %1 (Ctrl+Y)").arg(project.redoText)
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
                    ToolSeparator {}
                    ToolButton {
                        text: qsTr("Export…")
                        visible: !exporter.exporting
                        enabled: project.duration > 0
                        onClicked: exportOptions.open()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Render the timeline to a video file, with every clip's sound mixed: %1, %2%3")
                                      .arg(exportShape.currentText).arg(exportFps.currentText)
                                      .arg(exportBlur.checked ? qsTr(", motion blur") : "")
                    }
                    ProgressBar {
                        visible: exporter.exporting
                        Layout.preferredWidth: 140
                        value: exporter.progress
                    }
                    ToolButton {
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

            // The selected clip's settings, on a row of their own under the toolbar: what each kind of clip can
            // change (a video's motion and transitions, a sound's volume and noise, a caption's words, ...).
            ToolBar {
                id: clipBar
                objectName: "clipBar"
                Layout.fillWidth: true
                visible: timeline.selectedClip !== ""
                background: Rectangle { color: "#232328" }
                Flow {
                    width: parent.width
                    spacing: 4
                    ToolButton {
                        objectName: "autoZoomButton"
                        text: qsTr("Auto zoom")
                        visible: window.selectedClicks !== null
                        onClicked: project.run("zoom.auto", { clip: window.selectedClicks.id })
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Zoom in where this recording was clicked (one undo step)")
                    }
                    // How the selected recording's cursor is drawn; each change is one undo step.
                    RowLayout {
                        visible: window.selectedCursor !== null
                        spacing: 0
                        Repeater {
                            model: [{ param: "show", key: "show", label: qsTr("Cursor"), tip: qsTr("Draw the recorded cursor") },
                                    { param: "smooth", key: "smooth", label: qsTr("Smooth"), tip: qsTr("Smooth the cursor's path (averaged over a quarter second)") },
                                    { param: "clickRings", key: "clickRings", label: qsTr("Click rings"), tip: qsTr("Show a ring at each click") }]
                            delegate: CheckBox {
                                required property var modelData
                                objectName: "cursor_" + modelData.param
                                text: modelData.label
                                enabled: modelData.param === "show" || (window.selectedCursor !== null && window.selectedCursor.show)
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
                                                           ? window.selectedVideo["in"] + (preview.position - window.selectedVideo.start) : 0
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
                                const t = c.start + keys[i].at - c["in"]
                                if (t < c.start - 1e-6 || t > c.start + c.duration + 1e-6) continue
                                if (step < 0 && t < preview.position - 0.004) target = t
                                if (step > 0 && t > preview.position + 0.004 && target < 0) target = t
                            }
                            if (target >= 0) preview.seek(target)
                        }
                        Label { text: qsTr("Motion") }
                        ToolButton {
                            text: "\u25C0"
                            enabled: motionRow.keys.length > 0
                            onClicked: motionRow.seekKey(-1)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Go to the keyframe before the playhead")
                        }
                        ToolButton {
                            objectName: "keyframeButton"
                            text: motionRow.onKey >= 0 ? qsTr("\u25C6 Remove") : qsTr("\u25C7 Key")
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
                            text: "\u25B6"
                            enabled: motionRow.keys.length > 0
                            onClicked: motionRow.seekKey(1)
                            ToolTip.visible: hovered
                            ToolTip.text: qsTr("Go to the keyframe after the playhead")
                        }
                        ToolButton {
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
                    // The selected clip's sound: each release of the slider and each fade change is one undo step.
                    RowLayout {
                        visible: window.selectedSound !== null
                        spacing: 4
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
                        Repeater {
                            model: [{ param: "fadeIn", label: qsTr("Fade in") }, { param: "fadeOut", label: qsTr("out") }]
                            delegate: RowLayout {
                                id: fadeRow
                                required property var modelData
                                spacing: 4
                                Label { text: fadeRow.modelData.label }
                                SpinBox {
                                    id: fade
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
                    }
                }
            }

            PreviewItem {
                id: preview
                objectName: "preview"
                Layout.fillWidth: true
                Layout.fillHeight: true
                hardware: window.hardware
                clips: project.clips
                cursors: project.cursors
                captions: project.captions
                sounds: project.sounds
                project: project
                overlays: project.overlays
                // A selected zoom is edited on the whole picture, with its frame drawn over it.
                zooms: window.selectedZoom !== null ? [] : project.zooms

                // Handles for the selected callout: drag the box or the arrow's tip. Positions are in the
                // 1920x1080 canvas, which the preview letterboxes into the item. Each drag is one callout.set.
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
                        blur: { x: 760, y: 390, w: 400, h: 300 }
                    })
                    readonly property real canvasWidth: Math.min(preview.width, preview.height * 16 / 9)
                    readonly property real k: canvasWidth / 1920
                    visible: callout !== null
                    x: (preview.width - canvasWidth) / 2
                    y: (preview.height - canvasWidth * 9 / 16) / 2
                    width: canvasWidth
                    height: canvasWidth * 9 / 16
                    function param(name) {
                        const v = callout !== null ? callout.params[name] : undefined
                        if (v !== undefined) return v
                        const d = defaults[kind]
                        return d !== undefined && d[name] !== undefined ? d[name] : 0
                    }
                    // Where `item` was dropped, in canvas pixels.
                    function dropped(item) {
                        return { x: Math.round(Math.max(0, Math.min(1920, (item.x + item.width / 2) / k))),
                                 y: Math.round(Math.max(0, Math.min(1080, (item.y + item.height / 2) / k))) }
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
                        color: drag.active ? "#fde68a" : "#f59e0b"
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

                // The selected zoom's frame: what will fill the picture when it is zoomed in. Drag to aim it.
                Item {
                    id: zoomEditor
                    objectName: "zoomEditor"
                    readonly property var zoom: window.selectedZoom
                    readonly property real canvasWidth: Math.min(preview.width, preview.height * 16 / 9)
                    readonly property real k: canvasWidth / 1920
                    readonly property real viewW: zoom !== null ? 1920 / zoom.scale : 1920
                    readonly property real viewH: zoom !== null ? 1080 / zoom.scale : 1080
                    // The view's top-left for a centre, kept on the canvas (as core::zoomViewAt does).
                    function viewLeft(cx) { return Math.max(0, Math.min(1920 - viewW, cx - viewW / 2)) }
                    function viewTop(cy) { return Math.max(0, Math.min(1080 - viewH, cy - viewH / 2)) }
                    visible: zoom !== null
                    x: (preview.width - canvasWidth) / 2
                    y: (preview.height - canvasWidth * 9 / 16) / 2
                    width: canvasWidth
                    height: canvasWidth * 9 / 16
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

                Label {
                    anchors.centerIn: parent
                    visible: project.tracks.length === 0
                    color: "#c8c8cc"
                    horizontalAlignment: Text.AlignHCenter
                    text: qsTr("CamAwesome %1\n\nAdd media, open a project, or start with video files, one per track:\ncamawesome a.mkv b.mkv c.mkv d.mkv").arg(appVersion)
                }
            }

            TimelineStrip {
                id: timeline
                objectName: "timeline"
                Layout.fillWidth: true
                project: project
                position: preview.position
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
                        text: preview.playing ? qsTr("Pause") : qsTr("Play")
                        enabled: preview.duration > 0
                        onClicked: preview.playing ? preview.pause() : preview.play()
                    }
                    Button {
                        text: preview.muted ? "🔇" : "🔊"
                        checkable: true
                        checked: preview.muted
                        onToggled: preview.muted = checked
                        ToolTip.visible: hovered
                        ToolTip.text: preview.muted ? qsTr("Sound off (M)") : (preview.audioStatus !== "" ? qsTr("Sound on: %1 (M)").arg(preview.audioStatus) : qsTr("Sound on (M)"))
                    }
                    Button {
                        text: "◀"
                        enabled: preview.duration > 0
                        onClicked: preview.stepFrames(-1)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Previous frame")
                    }
                    Button {
                        text: "▶"
                        enabled: preview.duration > 0
                        onClicked: preview.stepFrames(1)
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Next frame")
                    }
                    Slider {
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
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Right"; onActivated: preview.stepFrames(1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Left"; onActivated: preview.stepFrames(-1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "S"; onActivated: window.splitClips() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "C"; onActivated: window.addCallout() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "N"; onActivated: window.addAnnotation("step") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "H"; onActivated: window.addAnnotation("highlight") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "A"; onActivated: window.addAnnotation("arrow") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "B"; onActivated: window.addAnnotation("blur") }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "Z"; onActivated: window.addZoom() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus && !stepText.activeFocus; sequence: "T"; onActivated: window.addCaption() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: [StandardKey.Delete, "Backspace"]; onActivated: window.deleteSelected() }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Escape"; onActivated: timeline.selectedClip = "" }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: [StandardKey.ZoomIn, "Ctrl+=", "="]; onActivated: timeline.zoomIn() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: [StandardKey.ZoomOut, "-"]; onActivated: timeline.zoomOut() }
    Shortcut { enabled: tabs.currentIndex === 1; sequences: ["Ctrl+0", "0"]; onActivated: timeline.zoomToFit() }
    Shortcut { sequences: [StandardKey.Undo]; onActivated: project.undo() }
    Shortcut { sequences: [StandardKey.Redo, "Ctrl+Y"]; onActivated: project.redo() }
    Shortcut { sequences: [StandardKey.Save]; onActivated: window.saveProject() }
    Shortcut { sequences: [StandardKey.Open]; onActivated: openDialog.open() }
}
