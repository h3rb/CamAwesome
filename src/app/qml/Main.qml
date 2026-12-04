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
    FileDialog {
        id: exportDialog
        title: qsTr("Export video")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mp4"
        nameFilters: [qsTr("MP4 video (*.mp4)"), qsTr("Matroska video (*.mkv)")]
        onAccepted: exporter.startUrl(selectedFile, 1920, 1080, 60)
    }
    // The selected clip when it is a callout ({id, plugin, params, start, in, duration}), else null.
    readonly property var selectedCallout: {
        const id = timeline.selectedClip
        if (id === "") return null
        for (const o of project.overlays)
            if (o.id === id) return o
        return null
    }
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
    onSelectedCalloutChanged: {
        const c = selectedCallout
        if (c !== null && (preview.position < c.start || preview.position >= c.start + c.duration))
            preview.seek(c.start + Math.min(1, c.duration / 2))
    }
    function addCallout() {
        const r = project.run("callout.add", { start: preview.position, duration: 3, text: qsTr("Note") })
        if (r !== undefined && r !== null) {
            timeline.selectedClip = r.id
            calloutText.forceActiveFocus()
            calloutText.selectAll()
        }
    }
    // The selected clip when it is a caption ({id, start, duration, text}), else null.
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
        TabBar {
            id: tabs
            width: parent.width
            currentIndex: window.initialFiles.length > 0 ? 1 : 0
            TabButton { text: qsTr("Record") }
            TabButton { text: qsTr("Preview") }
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
                RowLayout {
                    anchors.fill: parent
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
                    ToolButton {
                        objectName: "transcribeButton"
                        text: project.transcribing ? qsTr("Transcribing %1% (stop)").arg(project.transcribeProgress) : qsTr("Transcribe")
                        visible: project.transcribeAvailable && (project.transcribing || window.selectedSound !== null)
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
                        text: qsTr("Zoom")
                        enabled: project.tracks.length > 0
                        onClicked: window.addZoom()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Zoom in at the playhead for 3 s; drag the frame on the preview to aim it (Z)")
                    }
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
                    ToolSeparator {}
                    ToolButton {
                        text: qsTr("Export…")
                        visible: !exporter.exporting
                        enabled: project.duration > 0
                        onClicked: exportDialog.open()
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Render the timeline to an MP4 file: 1920×1080, 60 fps, with every clip's sound mixed")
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
                        Layout.fillWidth: true
                        horizontalAlignment: Text.AlignRight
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

            PreviewItem {
                id: preview
                objectName: "preview"
                Layout.fillWidth: true
                Layout.fillHeight: true
                hardware: window.hardware
                clips: project.clips
                cursors: project.cursors
                captions: project.captions
                overlays: project.overlays
                // A selected zoom is edited on the whole picture, with its frame drawn over it.
                zooms: window.selectedZoom !== null ? [] : project.zooms

                // Handles for the selected callout: drag the box or the arrow's tip. Positions are in the
                // 1920x1080 canvas, which the preview letterboxes into the item. Each drag is one callout.set.
                Item {
                    id: calloutEditor
                    objectName: "calloutEditor"
                    readonly property var callout: window.selectedCallout
                    readonly property real canvasWidth: Math.min(preview.width, preview.height * 16 / 9)
                    readonly property real k: canvasWidth / 1920
                    visible: callout !== null
                    x: (preview.width - canvasWidth) / 2
                    y: (preview.height - canvasWidth * 9 / 16) / 2
                    width: canvasWidth
                    height: canvasWidth * 9 / 16
                    // The plugin's defaults (plugins/callout/manifest.json) for params a callout leaves out.
                    function param(name, fallback) {
                        const v = callout !== null ? callout.params[name] : undefined
                        return v === undefined ? fallback : v
                    }
                    function place(xName, yName, item) {
                        const cx = Math.round(Math.max(0, Math.min(1920, (item.x + item.width / 2) / k)))
                        const cy = Math.round(Math.max(0, Math.min(1080, (item.y + item.height / 2) / k)))
                        const params = { clip: callout.id }
                        params[xName] = cx
                        params[yName] = cy
                        Qt.callLater(() => project.run("callout.set", params))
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
                        canvasX: calloutEditor.param("x", 760)
                        canvasY: calloutEditor.param("y", 300)
                        onDropped: calloutEditor.place("x", "y", boxHandle)
                    }
                    Handle {
                        id: tipHandle
                        objectName: "calloutTipHandle"
                        width: 14
                        height: 14
                        radius: 7
                        canvasX: calloutEditor.param("targetX", 960)
                        canvasY: calloutEditor.param("targetY", 540)
                        onDropped: calloutEditor.place("targetX", "targetY", tipHandle)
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
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Right"; onActivated: preview.stepFrames(1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "Left"; onActivated: preview.stepFrames(-1) }
    Shortcut { enabled: tabs.currentIndex === 1; sequence: "S"; onActivated: window.splitClips() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus; sequence: "C"; onActivated: window.addCallout() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus; sequence: "Z"; onActivated: window.addZoom() }
    Shortcut { enabled: tabs.currentIndex === 1 && !calloutText.activeFocus && !captionText.activeFocus; sequence: "T"; onActivated: window.addCaption() }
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
