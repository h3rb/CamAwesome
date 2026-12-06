// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// The recorder: pick what to record, record, and get the file. One recording at a time.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtCore
import QtQuick.Dialogs
import CamAwesome

Pane {
    id: page
    signal openInPreview(string path)
    // Where finished recordings go, and whose command bus gets record.start / record.stop.
    property ProjectController project: null

    padding: 16
    background: Rectangle { color: "#18181b" }

    RecorderController {
        id: rec
        objectName: "recorder"
        project: page.project
        onRecordingFinished: path => {
            if (addToTimelineBox.checked && page.project !== null && !page.project.hasMedia(path))
                page.project.appendFile(path)
        }
    }

    function clock(seconds) {
        const s = Math.max(0, Math.floor(seconds))
        const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60
        return (h > 0 ? h + ":" : "") + String(m).padStart(2, "0") + ":" + String(s % 60).padStart(2, "0")
    }

    // The region picked on the chosen display, [x, y, width, height] in physical pixels, or [] for all of it.
    property var region: []
    property bool startAfterPick: false

    function screenFor(display) {
        const screens = Qt.application.screens
        for (let i = 0; i < screens.length; ++i)
            if (screens[i].name === display.name) return screens[i]
        // Fall back to position: screens report logical pixels, displays physical ones.
        for (let i = 0; i < screens.length; ++i) {
            const s = screens[i]
            if (Math.abs(s.virtualX * s.devicePixelRatio - display.x) < 2 && Math.abs(s.virtualY * s.devicePixelRatio - display.y) < 2)
                return s
        }
        return screens.length > 0 ? screens[0] : null
    }

    function selectedMics() {
        const ids = []
        for (let i = 0; i < micRepeater.count; ++i) {
            const box = micRepeater.itemAt(i)
            if (box.checked) ids.push(box.deviceId)
        }
        return ids
    }

    // Before-recording preferences, kept between runs.
    Settings {
        id: saved
        category: "recorder"
        property alias countdown: countdownBox.checked
        property alias minimize: minimizeBox.checked
        property alias addToTimeline: addToTimelineBox.checked
        property alias fps: fpsBox.currentIndex
        property alias systemAudio: systemAudio.checked
        property alias format: formatBox.currentIndex
        property alias replay: replayBox.checked
        property alias replayLength: replayLength.currentIndex
        property string source: "display"
        // Microphone ids, comma-separated; empty until the first recording, when the default microphone is used.
        property string microphones: ""
        property string camera: ""
    }

    // What to record, as the radio buttons show it.
    function sourceKind() {
        return sourceRegion.checked ? "region" : sourceWindow.checked ? "window" : sourceNone.checked ? "none" : "display"
    }

    // Remembers the choices that are not plain properties: the source, which microphones, which webcam.
    function remember() {
        saved.source = sourceKind()
        saved.microphones = selectedMics().join(",")
        saved.camera = cameraBox.currentIndex > 0 ? cameraBox.currentText : ""
    }

    // The refresh rate of the display being recorded, or 0 when it is not a display.
    readonly property real displayHz: (sourceDisplay.checked || sourceRegion.checked) && displayBox.currentIndex >= 0
                                      && displayBox.currentIndex < rec.displays.length
                                      ? rec.displays[displayBox.currentIndex].refreshHz : 0

    // Brings the window back once the file is closed, if it was minimized for the recording.
    property bool minimizedForRecording: false
    Connections {
        target: rec
        function onRecordingChanged() {
            if (rec.recording || !page.minimizedForRecording) return
            page.minimizedForRecording = false
            page.showWindow()
        }
    }

    property var pendingConfig: null

    function begin(config) {
        if (!rec.start(config)) return
        if (minimizeBox.checked) {
            page.minimizedForRecording = true
            page.Window.window.showMinimized()
        }
    }

    function toggle() {
        if (countdown.running) {
            countdown.cancel()
            page.pendingConfig = null
            return
        }
        if (rec.recording) {
            rec.stop()
            return
        }
        const target = sourceDisplay.checked || sourceRegion.checked ? "display" : sourceWindow.checked ? "window" : "none"
        if (sourceRegion.checked && page.region.length !== 4) {
            page.startAfterPick = true
            regionPicker.targetScreen = page.screenFor(rec.displays[displayBox.currentIndex])
            regionPicker.open()
            return
        }
        page.remember()
        const config = {
            target: target,
            display: displayBox.currentIndex >= 0 ? rec.displays[displayBox.currentIndex].index : 0,
            region: sourceRegion.checked ? page.region : [],
            window: windowBox.currentIndex >= 0 && rec.windows.length > 0 ? rec.windows[windowBox.currentIndex].handle : "0",
            fps: parseInt(fpsBox.currentText),
            microphones: selectedMics(),
            systemAudio: systemAudio.checked,
            camera: cameraBox.currentIndex > 0 ? rec.cameras[cameraBox.currentIndex - 1].id : "",
            format: formatBox.currentText,
            replay: replayBox.checked ? replayLength.currentValue : 0
        }
        // Instant replay keeps only the last seconds, so there is nothing to count down to.
        if (!countdownBox.checked || replayBox.checked) {
            page.begin(config)
            return
        }
        page.pendingConfig = config
        countdown.targetScreen = target === "none" ? page.Window.window.screen
                                                   : page.screenFor(rec.displays[Math.max(0, displayBox.currentIndex)])
        countdown.start()
    }

    Countdown {
        id: countdown
        objectName: "countdown"
        onFinished: {
            const config = page.pendingConfig
            page.pendingConfig = null
            if (config) page.begin(config)
        }
    }

    function showWindow() {
        const w = page.Window.window
        w.showNormal()
        w.raise()
        w.requestActivate()
    }

    RecordTray {
        id: tray
        objectName: "tray"
        recording: rec.recording
        seconds: rec.seconds
        onToggleRequested: page.toggle()
        onShowRequested: page.showWindow()
        // Quitting mid-recording still closes the file: the controller stops the session on its way out.
        onQuitRequested: Qt.quit()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 12
        enabled: true

        // Recordings a crash or power cut left without their ending.
        Frame {
            Layout.fillWidth: true
            visible: rec.unfinished.length > 0 && !rec.recording
            background: Rectangle { color: "#3a2e12"; radius: 6 }
            RowLayout {
                anchors.fill: parent
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: "#f5d78e"
                    text: (rec.unfinished.length === 1
                           ? qsTr("A recording stopped without being closed (the app or the computer stopped).")
                           : qsTr("%1 recordings stopped without being closed (the app or the computer stopped).").arg(rec.unfinished.length))
                          + " " + qsTr("They play, but show no length and seek slowly until repaired.")
                }
                Button { icon.source: Ui.icon("repair"); icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor; display: AbstractButton.TextBesideIcon; ToolTip.visible: hovered; ToolTip.text: qsTr("Repair the recording that was cut off: keep everything up to the last second or so"); text: qsTr("Repair"); onClicked: rec.recoverUnfinished() }
            }
        }

        // The settings scroll when the window is short (many audio devices make a long list); the Record
        // row below them always stays in view. (The form inside keeps its old indentation.)
        ScrollView {
            id: formScroll
            objectName: "recorderForm"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: form.implicitHeight
            Layout.maximumHeight: form.implicitHeight
            Layout.minimumHeight: Math.min(form.implicitHeight, 160)
            contentWidth: availableWidth
            contentHeight: form.implicitHeight
            clip: true
        GridLayout {
            id: form
            width: formScroll.availableWidth
            columns: 2
            columnSpacing: 16
            rowSpacing: 8
            enabled: !rec.recording
            Layout.fillWidth: true

            Label { text: qsTr("Screen") }
            RowLayout {
                RadioButton { id: sourceDisplay; text: qsTr("Display"); checked: saved.source === "display"; ToolTip.visible: hovered; ToolTip.text: qsTr("Record a whole display") }
                RadioButton { id: sourceRegion; text: qsTr("Region"); checked: saved.source === "region"; ToolTip.visible: hovered; ToolTip.text: qsTr("Record a rectangle you drag on a display") }
                RadioButton { id: sourceWindow; text: qsTr("Window"); checked: saved.source === "window"; ToolTip.visible: hovered; ToolTip.text: qsTr("Record one window, even when others cover it") }
                RadioButton { id: sourceNone; text: qsTr("None"); checked: saved.source === "none"; ToolTip.visible: hovered; ToolTip.text: qsTr("Record no screen: only microphones, computer sound and the webcam") }
            }

            Label { text: sourceWindow.checked ? qsTr("Window") : qsTr("Display"); visible: !sourceNone.checked }
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Which display, or which window, to record")
                id: displayBox
                visible: sourceDisplay.checked || sourceRegion.checked
                onActivated: page.region = []
                Layout.fillWidth: true
                Layout.maximumWidth: 640
                model: rec.displays
                textRole: "label"
                Component.onCompleted: {
                    for (let i = 0; i < rec.displays.length; ++i)
                        if (rec.displays[i].label.indexOf(", main") >= 0) currentIndex = i
                }
            }
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Which window to record")
                id: windowBox
                visible: sourceWindow.checked
                Layout.fillWidth: true
                Layout.maximumWidth: 640
                model: rec.windows
                textRole: "label"
            }

            Label { text: qsTr("Region"); visible: sourceRegion.checked }
            RowLayout {
                visible: sourceRegion.checked
                Button {
                    icon.source: Ui.icon("region")
                    icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                    display: AbstractButton.TextBesideIcon
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Drag a rectangle on the screen to record just that part")
                    text: page.region.length === 4 ? qsTr("Choose again…") : qsTr("Choose region…")
                    onClicked: {
                        regionPicker.targetScreen = page.screenFor(rec.displays[displayBox.currentIndex])
                        regionPicker.open()
                    }
                }
                Label {
                    text: page.region.length === 4
                          ? qsTr("%1 × %2 at %3, %4").arg(page.region[2]).arg(page.region[3]).arg(page.region[0]).arg(page.region[1])
                          : qsTr("Not chosen yet: Record asks for it")
                    color: "#8a8a90"
                }
            }

            Label { text: qsTr("Frame rate"); visible: !sourceNone.checked }
            RowLayout {
                visible: !sourceNone.checked
                spacing: 12
                ComboBox {
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Frames per second. 120 needs a display that refreshes at 120 Hz or more")
                    id: fpsBox
                    objectName: "fpsBox"
                    model: ["30 fps", "60 fps", "120 fps"]
                    currentIndex: 1
                }
                // Windows hands over one frame per refresh, so a 60 Hz display cannot give 120 fps.
                Label {
                    objectName: "fpsWarning"
                    visible: page.displayHz > 0 && parseInt(fpsBox.currentText) > Math.round(page.displayHz) + 1
                    text: qsTr("This display refreshes at %1 Hz, so the recording gets at most %1 frames a second.")
                          .arg(Math.round(page.displayHz))
                    color: "#ffb35c"
                }
            }

            Label { text: qsTr("Microphones"); Layout.alignment: Qt.AlignTop }
            ColumnLayout {
                spacing: 0
                Repeater {
                    id: micRepeater
                    model: rec.microphones
                    CheckBox {
                        required property var modelData
                        property string deviceId: modelData.id
                        text: modelData.label
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Record this microphone, on a track of its own so you can fix or mute it later")
                        // The ones chosen last time; the default microphone before anything was chosen.
                        checked: saved.microphones === "" ? modelData.isDefault : saved.microphones.split(",").indexOf(modelData.id) >= 0
                    }
                }
                Label { visible: rec.microphones.length === 0; text: qsTr("No microphones found"); color: "#8a8a90" }
                // Next to the lists it refreshes (displays, windows, microphones and cameras).
                Button {
                    icon.source: Ui.icon("refresh")
                    icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                    display: AbstractButton.TextBesideIcon
                    objectName: "refreshDevices"
                    text: qsTr("Refresh devices")
                    flat: true
                    enabled: !rec.recording
                    onClicked: rec.refresh()
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Look again for displays, windows, microphones and cameras, after plugging one in")
                }
            }

            Label { text: qsTr("Computer audio") }
            CheckBox { id: systemAudio; text: qsTr("Record what the speakers play, on its own track"); ToolTip.visible: hovered; ToolTip.text: qsTr("Record what plays through the speakers, such as a game or a call, on a track of its own") }

            Label { text: qsTr("Webcam") }
            ComboBox {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("The webcam to record with the screen, in the same file; it goes on a track of its own when edited")
                id: cameraBox
                Layout.fillWidth: true
                Layout.maximumWidth: 640
                model: [qsTr("None")].concat(rec.cameras.map(c => c.label))
                // The webcam chosen last time, while it is plugged in.
                onModelChanged: currentIndex = Math.max(0, model.indexOf(saved.camera))
            }

            Label { text: qsTr("When I press Record") }
            RowLayout {
                CheckBox { id: countdownBox; text: qsTr("Count down 3, 2, 1"); checked: true; ToolTip.visible: hovered; ToolTip.text: qsTr("Count down 3, 2, 1 on screen before recording starts") }
                CheckBox { id: minimizeBox; text: qsTr("Minimize this window until I stop"); ToolTip.visible: hovered; ToolTip.text: qsTr("Get CamAwesome out of the way while recording. Ctrl+Shift+R or the notification-area icon stops it") }
            }

            Label { text: qsTr("When I stop") }
            CheckBox { id: addToTimelineBox; text: qsTr("Add the recording to the end of the timeline"); checked: true; ToolTip.visible: hovered; ToolTip.text: qsTr("Put the recording at the end of the timeline when you stop, ready to edit") }

            Label { text: qsTr("Instant replay") }
            RowLayout {
                CheckBox {
                    id: replayBox
                    objectName: "replayBox"
                    text: qsTr("Keep only the last")
                    ToolTip.visible: hovered
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Record all session long without filling the disk: only the last stretch is kept, in memory. When something worth keeping happens, press Save replay or Ctrl+Shift+F9 and that stretch becomes a file of its own.")
                }
                ComboBox {
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("How much to keep: the last 15 seconds to 2 minutes, in memory")
                    id: replayLength
                    objectName: "replayLength"
                    enabled: replayBox.checked
                    textRole: "text"
                    valueRole: "value"
                    model: [{ text: qsTr("15 seconds"), value: 15 }, { text: qsTr("30 seconds"), value: 30 },
                            { text: qsTr("1 minute"), value: 60 }, { text: qsTr("2 minutes"), value: 120 }]
                    currentIndex: 1
                    implicitWidth: 140
                }
                Label {
                    text: qsTr("and save it when something good happens")
                    color: "#8b8b93"
                    enabled: replayBox.checked
                }
            }

            Label { text: qsTr("Save to") }
            RowLayout {
                Layout.fillWidth: true
                Layout.maximumWidth: 640
                TextField {
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Where recordings are saved")
                    id: folderField
                    Layout.fillWidth: true
                    // Shown with the system's separators (C:\Users\...); either kind works when typed.
                    text: Qt.platform.os === "windows" ? rec.outputFolder.replace(/\//g, "\\") : rec.outputFolder
                    onEditingFinished: rec.outputFolder = text
                }
                Button {
                    icon.source: Ui.icon("folder")
                    icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                    display: AbstractButton.TextBesideIcon
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Pick the folder recordings are saved to")
                    text: qsTr("Browse…")
                    onClicked: folderDialog.open()
                }
                ComboBox {
                    id: formatBox
                    model: ["mkv", "mp4"]
                    implicitWidth: 90
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("mkv keeps each microphone's name on its track; mp4 plays in more apps. Both survive a crash mid-recording.")
                }
                FolderDialog {
                    id: folderDialog
                    title: qsTr("Choose where recordings are saved")
                    currentFolder: "file:///" + rec.outputFolder
                    onAccepted: {
                        // A file URL: file:///C:/... on Windows, file:///home/... elsewhere.
                        const url = selectedFolder.toString()
                        rec.outputFolder = decodeURIComponent(url.replace(/^file:\/\/\/(?=[A-Za-z]:)/, "").replace(/^file:\/\//, ""))
                    }
                }
            }
        }
        }

        RowLayout {
            spacing: 16
            Button {
                ToolTip.visible: hovered
                ToolTip.text: rec.recording ? qsTr("Stop recording (Ctrl+Shift+R from any app)") : replayBox.checked ? qsTr("Start keeping the last stretch in memory; Save replay keeps it") : qsTr("Start recording (Ctrl+Shift+R from any app)")
                icon.source: Ui.icon(rec.recording || rec.saving ? "stop" : "record")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: AbstractButton.TextBesideIcon
                id: recordButton
                text: rec.saving ? qsTr("Saving…") : rec.recording ? qsTr("Stop")
                      : replayBox.checked ? qsTr("Start replay") : qsTr("Record")
                enabled: !rec.saving
                highlighted: !rec.recording
                font.pixelSize: 18
                implicitWidth: 140
                implicitHeight: 48
                onClicked: page.toggle()
            }
            Label {
                text: page.clock(rec.seconds)
                font.pixelSize: 28
                font.family: "monospace"
                color: rec.recording ? "#ff6b6b" : "#c8c8cc"
                visible: rec.recording || rec.seconds > 0
            }
            Button {
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Save the last stretch as a recording and put it on the timeline (Ctrl+Shift+F9 from any app). Recording goes on")
                icon.source: Ui.icon("save-replay")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: AbstractButton.TextBesideIcon
                id: saveReplayButton
                objectName: "saveReplayButton"
                text: rec.savingReplay ? qsTr("Saving replay…") : qsTr("Save replay")
                visible: rec.replay
                enabled: rec.replay && !rec.savingReplay && !rec.saving
                font.pixelSize: 18
                implicitHeight: 48
                onClicked: rec.saveReplay()
            }
            Button {
                icon.source: Ui.icon("marker")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: AbstractButton.TextBesideIcon
                id: markerButton
                objectName: "markerButton"
                text: rec.markers > 0 ? qsTr("Marker (%1)").arg(rec.markers) : qsTr("Marker")
                visible: rec.recording && !rec.replay
                enabled: !rec.saving
                font.pixelSize: 18
                implicitHeight: 48
                ToolTip.visible: hovered
                ToolTip.delay: 600
                ToolTip.text: qsTr("Mark this moment (Ctrl+Shift+F8 from any app). Markers go on the timeline with the recording, so you can jump back to them.")
                onClicked: rec.addMarker()
            }
            Label {
                text: rec.recording && !rec.replay ? (markerHotkey.registered ? qsTr("Ctrl+Shift+F8 from any app marks this moment")
                                                                              : qsTr("Ctrl+Shift+F8 marks this moment"))
                      : rec.replay ? (replayHotkey.registered ? qsTr("Ctrl+Shift+F9 from any app saves the replay")
                                                            : qsTr("Ctrl+Shift+F9 saves the replay"))
                                 : hotkey.registered ? qsTr("Ctrl+Shift+R from any app") : qsTr("Ctrl+Shift+R")
                color: "#8b8b93"
            }
            Button {
                icon.source: Ui.icon("preview")
                icon.color: enabled ? Ui.iconColor : Ui.iconDisabledColor
                display: AbstractButton.TextBesideIcon
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Open the last recording on the Preview tab to edit it")
                text: qsTr("Open in preview")
                visible: !rec.recording && rec.lastFile !== ""
                onClicked: page.openInPreview(rec.lastFile)
            }
        }

        // Live tracks: frames written, frames dropped, and how loud each audio track has been.
        Repeater {
            model: rec.tracks
            RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 12
                Label { text: modelData.kind; color: "#8a8a90"; Layout.preferredWidth: 60 }
                Label { text: modelData.title; Layout.preferredWidth: 320; elide: Text.ElideRight }
                Label {
                    visible: modelData.kind === "screen" || modelData.kind === "webcam"
                    text: qsTr("%1 frames, %2 dropped").arg(modelData.frames).arg(modelData.dropped)
                    color: modelData.dropped > 0 ? "#ffb35c" : "#c8c8cc"
                }
                ProgressBar {
                    visible: modelData.kind === "mic" || modelData.kind === "system"
                    from: -60; to: 0
                    value: Math.max(-60, modelData.peakDb)
                    Layout.preferredWidth: 200
                    Accessible.name: qsTr("Loudest so far")
                }
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: rec.message
            color: "#c8c8cc"
        }
        Item { Layout.fillHeight: true; Layout.preferredHeight: 0 } // takes what the form does not need
    }

    RegionPicker {
        id: regionPicker
        objectName: "regionPicker"
        onPicked: (x, y, w, h) => {
            page.region = [x, y, w, h]
            if (page.startAfterPick) {
                page.startAfterPick = false
                page.toggle()
            }
        }
        onCancelled: page.startAfterPick = false
    }

    // Starts and stops recording from any application; the window shortcut covers platforms without one.
    GlobalShortcut {
        id: hotkey
        objectName: "recordHotkey"
        sequence: "Ctrl+Shift+R"
        onActivated: page.toggle()
    }
    Shortcut { sequence: "Ctrl+Shift+R"; enabled: !hotkey.registered; onActivated: page.toggle() }
    // Saves the instant replay; held only while one runs, so the keys stay free for other apps otherwise.
    GlobalShortcut {
        id: replayHotkey
        objectName: "replayHotkey"
        sequence: "Ctrl+Shift+F9"
        enabled: rec.replay
        onActivated: rec.saveReplay()
    }
    Shortcut { sequence: "Ctrl+Shift+F9"; enabled: rec.replay && !replayHotkey.registered; onActivated: rec.saveReplay() }
    // Drops a marker; held only while recording.
    GlobalShortcut {
        id: markerHotkey
        objectName: "markerHotkey"
        sequence: "Ctrl+Shift+F8"
        enabled: rec.recording && !rec.replay
        onActivated: rec.addMarker()
    }
    Shortcut { sequence: "Ctrl+Shift+F8"; enabled: rec.recording && !rec.replay && !markerHotkey.registered; onActivated: rec.addMarker() }
}
