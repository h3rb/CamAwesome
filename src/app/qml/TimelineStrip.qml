// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls

// The project's tracks as rows of clips under the preview. Click empty space to move the playhead and
// clear the selection; click a clip to select it. Drag a clip to move it (sideways in time, up or down
// to another track) and drag its edges to trim it. Each gesture is one undoable command when you let
// go. Moves and trims snap to the playhead, the markers and other clips' edges. Ctrl+wheel zooms around the
// pointer, the wheel scrolls; zoom 1 fits the whole project. A ruler on top shows the time.
Rectangle {
    id: strip
    required property ProjectController project
    required property real position     // playhead, seconds
    property string selectedClip: ""
    signal seekRequested(real seconds)
    // The marked part (I and O keys), in seconds; below 0: not set. Shaded on the ruler and the tracks.
    property real rangeIn: -1
    property real rangeOut: -1

    readonly property real span: Math.max(project.duration * 1.1, 10)
    // 1 shows the whole span; higher shows less of it, down to a few frames.
    property real zoom: 1
    readonly property real maxZoom: Math.max(1, span * 30 / Math.max(1, width - header)) // 30 px per frame at 30 fps
    // The time at the left edge of the clip area, seconds.
    property real scrollSeconds: 0
    readonly property real visibleSeconds: span / zoom
    readonly property real pxPerSecond: (width - header) / span * zoom
    readonly property int header: 120
    readonly property int rowHeight: 34
    readonly property int rulerHeight: 18
    readonly property int rowsTop: rulerHeight + 4
    // Off: moves and trims land where the pointer lets go.
    property bool snapping: true
    readonly property real snapPx: snapping ? 8 : 0

    color: "#151517"
    implicitHeight: rowsTop + Math.max(1, project.tracks.length) * rowHeight + 4
    clip: true

    function toSeconds(x) { return Math.max(0, scrollSeconds + (x - header) / pxPerSecond) }
    function timeX(t) { return header + (t - scrollSeconds) * pxPerSecond }
    function clampScroll(s) { return Math.max(0, Math.min(s, span - visibleSeconds)) }
    // Zoom by `factor`, keeping the time under x (a strip coordinate) where it is.
    function zoomAt(factor, x) {
        const t = toSeconds(x)
        zoom = Math.max(1, Math.min(maxZoom, zoom * factor))
        scrollSeconds = clampScroll(t - (x - header) / pxPerSecond)
    }
    function zoomIn() { zoomAt(1.5, Math.max(header, Math.min(width, timeX(position)))) }
    function zoomOut() { zoomAt(1 / 1.5, Math.max(header, Math.min(width, timeX(position)))) }
    function zoomToFit() { zoom = 1; scrollSeconds = 0 }
    onSpanChanged: scrollSeconds = clampScroll(scrollSeconds)
    onWidthChanged: scrollSeconds = clampScroll(scrollSeconds)
    // Keep the playhead in view while it moves (playing, or stepping frames).
    onPositionChanged: {
        if (zoom <= 1) return
        if (position < scrollSeconds || position > scrollSeconds + visibleSeconds * 0.95)
            scrollSeconds = clampScroll(position - visibleSeconds * 0.1)
    }

    // A ruler step that leaves at least 70 px between labels.
    function rulerStep() {
        const steps = [1 / 30, 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600]
        for (const s of steps)
            if (s * pxPerSecond >= 70) return s
        return 7200
    }
    function timeLabel(t, step) {
        const m = Math.floor(t / 60)
        const s = t - m * 60
        const sec = step < 1 ? s.toFixed(step < 0.1 ? 2 : 1) : Math.round(s).toString()
        return m > 0 ? m + ":" + (s < 10 ? "0" : "") + sec : sec + "s"
    }

    // The nearest snap point to `t` (seconds) within snapPx, or t itself. Points: 0, the playhead, the
    // markers, and every clip edge except those of the clip being edited.
    function snap(t, exceptClip) {
        let best = t
        let bestPx = snapPx
        const consider = p => {
            const d = Math.abs(p - t) * pxPerSecond
            if (d < bestPx) { bestPx = d; best = p }
        }
        consider(0)
        consider(position)
        for (const m of project.markers) consider(m.at)
        for (const track of project.tracks)
            for (const c of track.clips)
                if (c.id !== exceptClip) { consider(c.start); consider(c.start + c.duration) }
        return best
    }

    // A clip moving to `start`: snap whichever of its edges lands nearer a snap point.
    function snapMove(start, duration, clipId) {
        const s = snap(start, clipId)
        const e = snap(start + duration, clipId) - duration
        if (s === start) return e
        if (e === start) return s
        return Math.abs(s - start) <= Math.abs(e - start) ? s : e
    }

    function trackIndexAt(y) {
        return Math.max(0, Math.min(project.tracks.length - 1, Math.floor((y - rowsTop) / rowHeight)))
    }

    // Commands run after the gesture's handler returns: the change rebuilds these delegates.
    function runLater(name, params) {
        Qt.callLater(() => project.run(name, params))
    }

    MouseArea {
        anchors.fill: parent
        onPressed: mouse => {
            strip.selectedClip = ""
            strip.seekRequested(strip.toSeconds(mouse.x))
        }
        onPositionChanged: mouse => { if (pressed) strip.seekRequested(strip.toSeconds(mouse.x)) }
        onWheel: wheel => {
            if (wheel.modifiers & Qt.ControlModifier) {
                strip.zoomAt(Math.pow(1.0015, wheel.angleDelta.y), Math.max(strip.header, wheel.x))
            } else {
                const d = wheel.angleDelta.x !== 0 ? wheel.angleDelta.x : wheel.angleDelta.y
                strip.scrollSeconds = strip.clampScroll(strip.scrollSeconds - d / 120 * strip.visibleSeconds / 10)
            }
        }
    }

    // Time ruler.
    Item {
        id: ruler
        x: strip.header
        width: strip.width - strip.header
        height: strip.rulerHeight
        visible: strip.project.tracks.length > 0
        readonly property real step: strip.rulerStep()
        readonly property int first: Math.floor(strip.scrollSeconds / step)
        Repeater {
            model: Math.ceil(strip.visibleSeconds / ruler.step) + 2
            delegate: Item {
                required property int index
                readonly property real t: (ruler.first + index) * ruler.step
                x: (t - strip.scrollSeconds) * strip.pxPerSecond
                height: ruler.height
                visible: x >= -1 && x <= ruler.width
                Rectangle { width: 1; height: 6; anchors.bottom: parent.bottom; color: "#52525b" }
                Label {
                    x: 3
                    y: 1
                    font.pixelSize: 10
                    color: "#8a8a90"
                    text: strip.timeLabel(parent.t, ruler.step)
                }
            }
        }
    }

    // The marked part: a band on the ruler and a light wash over the tracks.
    Item {
        id: range
        objectName: "markedRange"
        readonly property real from: strip.rangeIn >= 0 ? strip.rangeIn : 0
        readonly property real to: strip.rangeOut >= 0 ? strip.rangeOut : strip.project.duration
        readonly property real leftX: Math.max(strip.header, strip.timeX(from))
        readonly property real rightX: Math.min(strip.width, strip.timeX(to))
        visible: strip.project.tracks.length > 0 && (strip.rangeIn >= 0 || strip.rangeOut >= 0) && to > from && rightX > leftX
        x: leftX
        width: rightX - leftX
        height: strip.height
        z: 1
        Rectangle { width: parent.width; height: strip.rulerHeight; color: "#3b82f6"; opacity: 0.35 }
        Rectangle { y: strip.rulerHeight; width: parent.width; height: parent.height - y; color: "#3b82f6"; opacity: 0.08 }
        Rectangle { visible: strip.rangeIn >= 0; width: 2; height: parent.height; color: "#60a5fa" }
        Rectangle { visible: strip.rangeOut >= 0; x: parent.width - 2; width: 2; height: parent.height; color: "#60a5fa" }
    }

    Label {
        anchors.centerIn: parent
        visible: strip.project.tracks.length === 0
        color: "#8a8a90"
        text: qsTr("Add media to start a timeline")
    }

    Column {
        y: strip.rowsTop
        width: parent.width
        Repeater {
            model: strip.project.tracks
            delegate: Item {
                id: row
                required property var modelData
                required property int index
                width: strip.width
                height: strip.rowHeight
                z: clipsRepeater.dragging ? 1 : 0

                // Track name, over any clip scrolled to the left of the clip area.
                Rectangle {
                    width: strip.header
                    height: parent.height
                    z: 3
                    color: strip.color
                }
                // Double-click the name to rename the track.
                Label {
                    id: trackName
                    z: 3
                    width: strip.header - 8 - toggles.width
                    x: 6
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    color: "#a1a1aa"
                    visible: !nameField.visible
                    text: row.modelData.name !== "" ? row.modelData.name : qsTr("Track %1").arg(row.index + 1)
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: mouse => {
                            if (mouse.button === Qt.RightButton) trackMenu.openFor(row.modelData, trackName)
                        }
                        onDoubleClicked: mouse => {
                            if (mouse.button !== Qt.LeftButton) return
                            nameField.text = row.modelData.name
                            nameField.visible = true
                            nameField.forceActiveFocus()
                            nameField.selectAll()
                        }
                        ToolTip.visible: containsMouse
                        ToolTip.text: qsTr("Double-click to rename; right-click for more")
                    }
                }
                TextField {
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("The track's name. Enter keeps it, Escape cancels")
                    id: nameField
                    objectName: "trackNameField"
                    z: 4
                    visible: false
                    x: 2
                    width: strip.header - 4 - toggles.width
                    height: parent.height - 6
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: 11
                    onAccepted: {
                        if (text !== row.modelData.name) strip.project.run("track.set", { track: row.modelData.id, name: text })
                        visible = false
                    }
                    onActiveFocusChanged: if (!activeFocus) visible = false
                    Keys.onEscapePressed: visible = false
                }
                // Hide (video, callout, caption and zoom tracks) and mute (tracks with sound), one undo step each.
                Row {
                    id: toggles
                    z: 3
                    x: strip.header - width - 4
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 2
                    readonly property bool canHide: row.modelData.kind !== "audio"
                    readonly property bool canMute: row.modelData.kind === "video" || row.modelData.kind === "audio"
                    Repeater {
                        model: [
                            { key: "hidden", shown: toggles.canHide, icon: "👁", tipOn: qsTr("Hide this track in the preview and the export"),
                              tipOff: qsTr("Hidden: show this track again") },
                            { key: "muted", shown: toggles.canMute, icon: "🔊", tipOn: qsTr("Mute this track's sound"),
                              tipOff: qsTr("Muted: turn this track's sound back on") }
                        ]
                        delegate: Rectangle {
                            id: toggle
                            required property var modelData
                            readonly property bool off: row.modelData[modelData.key] === true
                            objectName: "track-" + modelData.key
                            visible: modelData.shown
                            width: 18
                            height: 18
                            radius: 3
                            color: off ? "#7f1d1d" : toggleArea.containsMouse ? "#3f3f46" : "transparent"
                            Text {
                                anchors.centerIn: parent
                                text: toggle.modelData.icon
                                font.pixelSize: 11
                                opacity: toggle.off ? 0.45 : 0.85
                            }
                            // A slash over the icon while it is off.
                            Rectangle {
                                visible: toggle.off
                                anchors.centerIn: parent
                                width: 16
                                height: 2
                                rotation: -45
                                color: "#fca5a5"
                            }
                            MouseArea {
                                id: toggleArea
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: {
                                    const change = { track: row.modelData.id }
                                    change[toggle.modelData.key] = !toggle.off
                                    strip.project.run("track.set", change)
                                }
                                ToolTip.visible: containsMouse
                                ToolTip.text: toggle.off ? toggle.modelData.tipOff : toggle.modelData.tipOn
                            }
                        }
                    }
                }

                Repeater {
                    id: clipsRepeater
                    property bool dragging: false
                    model: row.modelData.clips
                    delegate: Rectangle {
                        id: clip
                        required property var modelData
                        readonly property bool selected: strip.selectedClip === modelData.id
                        // While a gesture runs, the clip shows where it will land.
                        property real liveStart: modelData.start
                        property real liveDuration: modelData.duration
                        property int trackOffset: 0
                        readonly property bool busy: move.active || leftEdge.active || rightEdge.active

                        x: strip.timeX(busy ? liveStart : modelData.start)
                        y: 3 + trackOffset * strip.rowHeight
                        z: busy ? 2 : 0
                        width: Math.max(2, (busy ? liveDuration : modelData.duration) * strip.pxPerSecond)
                        height: strip.rowHeight - 6
                        radius: 4
                        // Callouts in amber, media in blue.
                        readonly property bool callout: (modelData.plugin || "") !== ""
                        // Zooms in teal.
                        readonly property bool zoomClip: modelData.plugin === "zoom"
                        // Captions in violet.
                        readonly property bool captionClip: modelData.plugin === "caption"
                        color: zoomClip ? (busy ? "#1fb5a8" : selected ? "#17988d" : "#117a71")
                             : captionClip ? (busy ? "#9a6ee0" : selected ? "#8a5cd4" : "#6c43b0")
                             : callout ? (busy ? "#d99a1e" : selected ? "#c98a12" : "#a36f0c")
                                       : (busy ? "#4f7fd8" : selected ? "#4a72c0" : "#3a5f9f")
                        border.color: selected ? "#f4f4f5" : zoomClip ? "#2dd4bf" : captionClip ? "#b794f4" : callout ? "#f0b93a" : "#6b93e0"
                        border.width: selected ? 2 : 1
                        // A hidden track's clips are dimmed.
                        opacity: (move.active && trackOffset !== 0 ? 0.85 : 1) * (row.modelData.hidden ? 0.4 : 1)

                        function reset() {
                            liveStart = Qt.binding(() => modelData.start)
                            liveDuration = Qt.binding(() => modelData.duration)
                            trackOffset = 0
                        }

                        // Keyframes as small diamonds along the bottom edge, where they fall in the clip.
                        Repeater {
                            model: clip.modelData.keyframes || []
                            delegate: Rectangle {
                                required property var modelData
                                readonly property real at: (modelData.at - clip.modelData.in) / (clip.modelData.speed || 1) // seconds into the clip
                                visible: at >= 0 && at <= clip.modelData.duration
                                x: at * strip.pxPerSecond - width / 2
                                y: clip.height - height / 2 - 6
                                z: 3
                                width: 8
                                height: 8
                                rotation: 45
                                color: "#fbbf24"
                                border.color: "#1b1b1f"
                                border.width: 1
                            }
                        }
                        // Pictures of a video clip, one at the start of each tile, faded under the name and the sound.
                        // Only the tiles on screen are asked for; each is decoded once (image://thumbnails).
                        Item {
                            id: thumbs
                            objectName: "clipThumbnails"
                            readonly property real tile: Math.round((clip.height - 2) * 16 / 9)
                            readonly property real shownFrom: Math.max(0, strip.header - clip.x)
                            readonly property real shownTo: Math.min(clip.width, strip.width - clip.x)
                            readonly property bool wanted: !clip.callout && clip.modelData.video === true && row.modelData.kind === "video" && clip.modelData.path !== ""
                                                           && clip.width >= tile && shownTo > shownFrom
                            readonly property int first: Math.floor(shownFrom / tile)
                            // For the delegates, where `clip` is an Image's own property.
                            readonly property string path: clip.modelData.path || ""
                            readonly property real inPoint: clip.modelData.in
                            readonly property real speed: clip.modelData.freeze ? 0 : (clip.modelData.speed || 1)
                            anchors.fill: parent
                            anchors.margins: 1
                            clip: true
                            visible: wanted
                            opacity: clip.selected ? 0.7 : 0.5
                            Repeater {
                                model: thumbs.wanted ? Math.ceil(thumbs.shownTo / thumbs.tile) - thumbs.first : 0
                                delegate: Image {
                                    required property int index
                                    readonly property real at: (thumbs.first + index) * thumbs.tile
                                    x: at
                                    width: Math.min(thumbs.tile, thumbs.width - at)
                                    height: thumbs.height
                                    clip: true
                                    horizontalAlignment: Image.AlignLeft
                                    fillMode: Image.PreserveAspectCrop
                                    asynchronous: true
                                    sourceSize.height: Math.ceil(thumbs.height * Screen.devicePixelRatio)
                                    // Rounded to a tenth of a second, so zooming reuses pictures already made.
                                    source: "image://thumbnails/" + encodeURIComponent(thumbs.path) + "@"
                                            + Math.round((thumbs.inPoint + at / strip.pxPerSecond * thumbs.speed) * 10) * 100
                                }
                            }
                        }
                        // The clip's sound as a loudness outline. Only the part on screen is drawn, so a long clip
                        // zoomed in stays a small canvas.
                        Canvas {
                            id: wave
                            objectName: "clipWaveform"
                            readonly property real shownFrom: Math.max(0, strip.header - clip.x)
                            readonly property real shownTo: Math.min(clip.width, strip.width - clip.x)
                            readonly property bool wanted: !clip.callout && clip.modelData.audio === true && shownTo - shownFrom > 2
                            readonly property var peaks: {
                                strip.project.waveformVersion // asks again when a waveform is ready
                                if (!wanted) return []
                                const speed = clip.modelData.speed || 1
                                const from = clip.modelData.in + shownFrom / strip.pxPerSecond * speed
                                const to = clip.modelData.in + shownTo / strip.pxPerSecond * speed
                                return strip.project.peaks(clip.modelData.media, from, to, Math.max(1, Math.ceil((shownTo - shownFrom) / 2)))
                            }
                            x: shownFrom
                            y: 2
                            width: Math.max(0, shownTo - shownFrom)
                            height: parent.height - 4
                            visible: wanted && peaks.length > 0
                            onPeaksChanged: requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                if (peaks.length === 0) return
                                ctx.fillStyle = clip.selected ? "rgba(255,255,255,0.38)" : "rgba(255,255,255,0.26)"
                                const mid = height / 2
                                const w = width / peaks.length
                                // Shaped by the clip's volume and fades, as the export will sound.
                                const d = clip.modelData
                                const volume = d.volume === undefined ? 1 : d.volume
                                for (let i = 0; i < peaks.length; ++i) {
                                    const t = (shownFrom + (i + 0.5) * w) / strip.pxPerSecond // seconds into the clip
                                    let g = volume
                                    if (d.fadeIn > 0 && t < d.fadeIn) g *= t / d.fadeIn
                                    if (d.fadeOut > 0 && d.duration - t < d.fadeOut) g *= Math.max(0, d.duration - t) / d.fadeOut
                                    // A square root lifts quiet speech so it shows next to loud parts.
                                    const h = Math.max(0.5, Math.sqrt(Math.min(1, peaks[i] * g)) * mid)
                                    ctx.fillRect(i * w, mid - h, Math.max(1, w - 0.5), h * 2)
                                }
                            }
                        }

                        Label {
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            verticalAlignment: Text.AlignVCenter
                            elide: Text.ElideRight
                            color: "#f4f4f5"
                            font.pixelSize: 11
                            text: clip.modelData.freeze ? qsTr("Freeze: %1").arg(clip.modelData.name)
                                  : (clip.modelData.speed || 1) !== 1 ? clip.modelData.name + "  " + (clip.modelData.speed * 100).toFixed(0) + "%" : clip.modelData.name
                        }

                        // Takes the press, so the strip underneath does not seek or clear the selection; a
                        // drag below still takes over from it.
                        TapHandler {
                            gesturePolicy: TapHandler.WithinBounds
                            onTapped: strip.selectedClip = clip.modelData.id
                        }

                        // The body moves the clip; the grips at its edges trim it. Kept apart so a drag that
                        // starts on a grip never moves the clip.
                        Item {
                            anchors.fill: parent
                            anchors.leftMargin: Math.min(6, clip.width / 4)
                            anchors.rightMargin: Math.min(6, clip.width / 4)

                            DragHandler {
                                id: move
                                target: null
                                onActiveChanged: {
                                    clipsRepeater.dragging = active
                                    if (active) {
                                        strip.selectedClip = clip.modelData.id
                                        return
                                    }
                                    const params = { clip: clip.modelData.id, start: clip.liveStart }
                                    const to = row.index + clip.trackOffset
                                    if (clip.trackOffset !== 0) params.track = strip.project.tracks[to].id
                                    const changed = Math.abs(clip.liveStart - clip.modelData.start) > 1e-6 || clip.trackOffset !== 0
                                    clip.reset()
                                    if (changed) strip.runLater("clip.move", params)
                                }
                                onTranslationChanged: {
                                    const raw = Math.max(0, clip.modelData.start + translation.x / strip.pxPerSecond)
                                    clip.liveStart = Math.max(0, strip.snapMove(raw, clip.modelData.duration, clip.modelData.id))
                                    const rowY = row.y + clip.height / 2 + translation.y + strip.rowsTop
                                    clip.trackOffset = strip.trackIndexAt(rowY) - row.index
                                }
                            }
                        }

                        // Trim handles: a grip at each edge.
                        Rectangle {
                            width: 6
                            height: parent.height
                            radius: 2
                            color: leftEdge.active || leftHover.hovered ? "#f4f4f5" : "transparent"
                            HoverHandler { id: leftHover; cursorShape: Qt.SizeHorCursor }
                            DragHandler {
                                id: leftEdge
                                target: null
                                yAxis.enabled: false
                                onActiveChanged: {
                                    if (active) {
                                        strip.selectedClip = clip.modelData.id
                                        return
                                    }
                                    const to = clip.liveStart
                                    const changed = Math.abs(to - clip.modelData.start) > 1e-6
                                    clip.reset()
                                    if (changed) strip.runLater("clip.trim", { clip: clip.modelData.id, edge: "start", to: to })
                                }
                                onTranslationChanged: {
                                    const end = clip.modelData.start + clip.modelData.duration
                                    let t = strip.snap(clip.modelData.start + translation.x / strip.pxPerSecond, clip.modelData.id)
                                    t = Math.max(0, Math.min(t, end - 0.01))
                                    clip.liveStart = t
                                    clip.liveDuration = end - t
                                }
                            }
                        }
                        Rectangle {
                            width: 6
                            height: parent.height
                            anchors.right: parent.right
                            radius: 2
                            color: rightEdge.active || rightHover.hovered ? "#f4f4f5" : "transparent"
                            HoverHandler { id: rightHover; cursorShape: Qt.SizeHorCursor }
                            DragHandler {
                                id: rightEdge
                                target: null
                                yAxis.enabled: false
                                onActiveChanged: {
                                    if (active) {
                                        strip.selectedClip = clip.modelData.id
                                        return
                                    }
                                    const to = clip.modelData.start + clip.liveDuration
                                    const changed = Math.abs(clip.liveDuration - clip.modelData.duration) > 1e-6
                                    clip.reset()
                                    if (changed) strip.runLater("clip.trim", { clip: clip.modelData.id, edge: "end", to: to })
                                }
                                onTranslationChanged: {
                                    const end = strip.snap(clip.modelData.start + clip.modelData.duration + translation.x / strip.pxPerSecond,
                                                           clip.modelData.id)
                                    clip.liveDuration = Math.max(0.01, end - clip.modelData.start)
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Markers: a flag on the ruler and a faint line down the rows. Click a flag to move the playhead to it,
    // drag it along the ruler to move the marker, double-click it to rename it; right-click for more.
    Repeater {
        model: strip.project.markers
        delegate: Item {
            id: marker
            required property var modelData
            property real dragAt: -1 // while dragging: where it would land
            readonly property real at: dragAt >= 0 ? dragAt : modelData.at
            objectName: "marker-" + modelData.id
            x: strip.timeX(at)
            z: 2
            height: strip.height
            visible: strip.project.tracks.length > 0 && x >= strip.header - 1 && x <= strip.width

            Rectangle { y: strip.rulerHeight; width: 1; height: parent.height - y; color: "#38bdf8"; opacity: 0.4 }
            Rectangle {
                id: flag
                y: 1
                width: Math.min(flagLabel.implicitWidth, 110) + 8
                height: strip.rulerHeight - 2
                radius: 2
                color: flagMouse.containsMouse || marker.dragAt >= 0 ? "#075985" : "#0c4a6e"
                border.color: "#38bdf8"
                Label {
                    id: flagLabel
                    x: 4
                    width: parent.width - 8
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: 10
                    color: "#e0f2fe"
                    elide: Text.ElideRight
                    text: marker.modelData.label !== "" ? marker.modelData.label : "⚑"
                }
                MouseArea {
                    id: flagMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    cursorShape: marker.dragAt >= 0 ? Qt.SizeHorCursor : Qt.PointingHandCursor
                    property real pressX: 0
                    onPressed: mouse => {
                        pressX = mapToItem(strip, mouse.x, 0).x
                        if (mouse.button === Qt.RightButton) markerMenu.openFor(marker.modelData, flag)
                    }
                    onPositionChanged: mouse => {
                        if (!pressed || !(pressedButtons & Qt.LeftButton)) return
                        const sx = mapToItem(strip, mouse.x, 0).x
                        if (marker.dragAt < 0 && Math.abs(sx - pressX) < 4) return
                        marker.dragAt = strip.snap(Math.max(0, marker.modelData.at + (sx - pressX) / strip.pxPerSecond), "")
                    }
                    onReleased: mouse => {
                        if (mouse.button !== Qt.LeftButton) return
                        if (marker.dragAt >= 0) {
                            const to = marker.dragAt
                            marker.dragAt = -1
                            if (Math.abs(to - marker.modelData.at) > 1e-6) strip.runLater("marker.set", { marker: marker.modelData.id, at: to })
                        } else {
                            strip.seekRequested(marker.modelData.at)
                        }
                    }
                    onDoubleClicked: mouse => { if (mouse.button === Qt.LeftButton) markerEditor.openFor(marker.modelData, flag) }
                    ToolTip.visible: containsMouse && marker.dragAt < 0
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("%1 at %2. Click to go there, drag to move, double-click to rename, right-click for more")
                                      .arg(marker.modelData.label !== "" ? marker.modelData.label : qsTr("Marker"))
                                      .arg(strip.timeLabel(marker.modelData.at, 0.1))
                }
            }
        }
    }

    // Right-click a track's name.
    Menu {
        id: trackMenu
        objectName: "trackMenu"
        property var target: null
        function openFor(t, item) {
            target = t
            popup(item, 0, item.height)
        }
        MenuItem {
            text: qsTr("Close gaps")
            objectName: "closeGaps"
            onTriggered: strip.runLater("track.close-gaps", { track: trackMenu.target.id })
        }
        MenuSeparator {}
        // The strip lists the tracks in order, the one drawn at the back at the top: up is toward the back.
        MenuItem {
            text: qsTr("Move up")
            objectName: "trackUp"
            onTriggered: strip.runLater("track.move", { track: trackMenu.target.id, by: -1 })
        }
        MenuItem {
            text: qsTr("Move down")
            objectName: "trackDown"
            onTriggered: strip.runLater("track.move", { track: trackMenu.target.id, by: 1 })
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Delete track")
            objectName: "deleteTrack"
            onTriggered: strip.runLater("track.delete", { track: trackMenu.target.id })
        }
    }

    Menu {
        id: markerMenu
        property var target: null
        function openFor(m, item) {
            target = m
            popup(item, 0, item.height)
        }
        MenuItem { text: qsTr("Rename…"); onTriggered: markerEditor.openFor(markerMenu.target, null) }
        MenuItem { text: qsTr("Delete marker"); onTriggered: strip.runLater("marker.delete", { marker: markerMenu.target.id }) }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Copy markers as YouTube chapters")
            onTriggered: strip.project.copyChapters()
        }
    }

    Popup {
        id: markerEditor
        objectName: "markerEditor"
        property string markerId: ""
        function openFor(m, item) {
            markerId = m.id
            markerName.text = m.label
            x = Math.max(0, Math.min(strip.width - width, strip.timeX(m.at)))
            y = strip.rulerHeight
            open()
            markerName.selectAll()
            markerName.forceActiveFocus()
        }
        padding: 4
        TextField {
            ToolTip.visible: hovered
            ToolTip.text: qsTr("The marker's name: it names the chapter, the marker frame and the YouTube chapter. Enter keeps it")
            id: markerName
            objectName: "markerName"
            width: 200
            placeholderText: qsTr("Marker name")
            onAccepted: {
                strip.runLater("marker.set", { marker: markerEditor.markerId, label: text })
                markerEditor.close()
            }
            Keys.onEscapePressed: markerEditor.close()
        }
    }

    // Playhead.
    Rectangle {
        x: strip.timeX(strip.position) - 1
        width: 2
        height: parent.height
        z: 3
        color: "#f59e0b"
        visible: strip.project.tracks.length > 0 && x >= strip.header - 1
    }

    Label {
        anchors.left: parent.left
        anchors.leftMargin: 6
        y: 2
        font.pixelSize: 10
        color: "#8a8a90"
        visible: strip.project.tracks.length > 0
        text: strip.zoom > 1.001 ? qsTr("Zoom %1×").arg(strip.zoom.toFixed(1)) : qsTr("Fit")
    }
}
