// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The keyboard shortcuts, grouped. Keep this list in step with the Shortcut items in Main.qml and
// RecorderPage.qml.
Dialog {
    id: shortcuts
    objectName: "shortcutsDialog"
    title: qsTr("Keyboard shortcuts")
    modal: true
    standardButtons: Dialog.Close
    width: Math.min(640, parent !== null ? parent.width - 80 : 640)
    height: Math.min(680, parent !== null ? parent.height - 80 : 680)
    anchors.centerIn: parent
    Overlay.modal: Rectangle { color: "#99000000" }

    readonly property var groups: [
        { name: qsTr("Anywhere"), keys: [
            [qsTr("Ctrl+Shift+R"), qsTr("Start or stop recording (works even when CamAwesome is in the background)")],
            [qsTr("Ctrl+Z"), qsTr("Undo")],
            [qsTr("Ctrl+Y or Ctrl+Shift+Z"), qsTr("Redo")],
            [qsTr("Ctrl+N"), qsTr("New project")],
            [qsTr("Ctrl+O"), qsTr("Open a project")],
            [qsTr("Ctrl+S"), qsTr("Save the project")],
            [qsTr("Ctrl+Shift+S"), qsTr("Save the project under another name")],
            [qsTr("Ctrl+I"), qsTr("Add media (video and sound files)")],
            [qsTr("Ctrl+E"), qsTr("Export the timeline to a video file")],
            [qsTr("F1"), qsTr("Show this list")]
        ] },
        { name: qsTr("Playback"), keys: [
            [qsTr("Space"), qsTr("Play or pause")],
            [qsTr("Left / Right"), qsTr("Step one frame back or forward")],
            [qsTr("Home / End"), qsTr("Jump to the start or the end")],
            [qsTr("Up / Down"), qsTr("Jump to the previous or next place a clip starts or ends")],
            [qsTr("M"), qsTr("Mute or unmute the preview")],
            [qsTr("I / O"), qsTr("Mark where the part to export starts / ends (Alt+X clears it)")],
            [qsTr("L"), qsTr("Loop playback: the marked part, or the whole timeline")]
        ] },
        { name: qsTr("Timeline"), keys: [
            [qsTr("S"), qsTr("Split at the playhead (the selected clip, or every track when nothing is selected)")],
            [qsTr("Delete or Backspace"), qsTr("Delete the selected clip")],
            [qsTr("Ctrl+C / Ctrl+V"), qsTr("Copy the selected clip; paste a copy at the playhead on its track")],
            [qsTr("Ctrl+D"), qsTr("Duplicate the selected clip right after itself")],
            [qsTr("Alt+Left / Alt+Right"), qsTr("Nudge the selected clip a frame earlier or later (with Shift, a second)")],
            [qsTr("Escape"), qsTr("Clear the selection")],
            [qsTr("= or Ctrl+="), qsTr("Zoom the timeline in")],
            [qsTr("- or Ctrl+-"), qsTr("Zoom the timeline out")],
            [qsTr("0 or Ctrl+0"), qsTr("Fit the whole timeline")],
            [qsTr("Mouse wheel over the picture"), qsTr("Zoom the canvas view in or out")],
            [qsTr("Ctrl+Shift+= / Ctrl+Shift+-"), qsTr("Zoom the canvas view in / out")],
            [qsTr("Ctrl+Shift+1"), qsTr("Fit the frame in the view")],
            [qsTr("Middle-drag, or drag off the frame"), qsTr("Move the canvas view")],
            [qsTr("Shift+Delete or Ctrl+Delete"), qsTr("Delete the selected clip and close the gap (ripple delete)")],
            [qsTr("Ctrl+Shift+X"), qsTr("Cut the part marked with I and O out of every track and close the gap")]
        ] },
        { name: qsTr("Add at the playhead"), keys: [
            [qsTr("C"), qsTr("Callout")],
            [qsTr("N"), qsTr("Numbered step")],
            [qsTr("H"), qsTr("Highlight")],
            [qsTr("A"), qsTr("Arrow")],
            [qsTr("B"), qsTr("Blur")],
            [qsTr("Z"), qsTr("Zoom")],
            [qsTr("T"), qsTr("Caption")],
            [qsTr("Ctrl+M"), qsTr("Marker (Ctrl+Left / Ctrl+Right jump between markers)")]
        ] }
    ]
    readonly property int count: {
        let n = 0
        for (const g of groups) n += g.keys.length
        return n
    }

    ScrollView {
        anchors.fill: parent
        clip: true
        contentWidth: availableWidth

        ColumnLayout {
            width: shortcuts.availableWidth - 16
            spacing: 14

            Repeater {
                model: shortcuts.groups
                delegate: ColumnLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 4

                    Label {
                        text: modelData.name
                        font.bold: true
                    }
                    Repeater {
                        model: modelData.keys
                        delegate: RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 16
                            Label {
                                Layout.preferredWidth: 170
                                Layout.alignment: Qt.AlignTop
                                text: modelData[0]
                                font.family: "Consolas"
                                color: "#fde68a"
                            }
                            Label {
                                Layout.fillWidth: true
                                Layout.maximumWidth: shortcuts.availableWidth - 16 - 170 - 16
                                wrapMode: Text.WordWrap
                                text: modelData[1]
                            }
                        }
                    }
                }
            }
        }
    }
}
