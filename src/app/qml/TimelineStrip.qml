// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls

// The project's tracks as rows of clips under the preview. Click empty space to move the playhead and
// clear the selection; click a clip to select it. Drag a clip to move it (sideways in time, up or down
// to another track) and drag its edges to trim it. Each gesture is one undoable command when you let
// go. Moves and trims snap to the playhead and to other clips' edges. Ctrl+wheel zooms around the
// pointer, the wheel scrolls; zoom 1 fits the whole project. A ruler on top shows the time.
Rectangle {
    id: strip
    required property ProjectController project
    required property real position     // playhead, seconds
    property string selectedClip: ""
    signal seekRequested(real seconds)

    readonly property real span: Math.max(project.duration * 1.1, 10)
    // 1 shows the whole span; higher shows less of it, down to a few frames.
    property real zoom: 1
    readonly property real maxZoom: Math.max(1, span * 30 / Math.max(1, width - header)) // 30 px per frame at 30 fps
    // The time at the left edge of the clip area, seconds.
    property real scrollSeconds: 0
    readonly property real visibleSeconds: span / zoom
    readonly property real pxPerSecond: (width - header) / span * zoom
    readonly property int header: 96
    readonly property int rowHeight: 34
    readonly property int rulerHeight: 18
    readonly property int rowsTop: rulerHeight + 4
    readonly property real snapPx: 8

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

    // The nearest snap point to `t` (seconds) within snapPx, or t itself. Points: 0, the playhead, and
    // every clip edge except those of the clip being edited.
    function snap(t, exceptClip) {
        let best = t
        let bestPx = snapPx
        const consider = p => {
            const d = Math.abs(p - t) * pxPerSecond
            if (d < bestPx) { bestPx = d; best = p }
        }
        consider(0)
        consider(position)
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
                Label {
                    z: 3
                    width: strip.header - 8
                    x: 6
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    color: "#a1a1aa"
                    text: row.modelData.name !== "" ? row.modelData.name : qsTr("Track %1").arg(row.index + 1)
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
                        opacity: move.active && trackOffset !== 0 ? 0.85 : 1

                        function reset() {
                            liveStart = Qt.binding(() => modelData.start)
                            liveDuration = Qt.binding(() => modelData.duration)
                            trackOffset = 0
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
                                const from = clip.modelData.in + shownFrom / strip.pxPerSecond
                                const to = clip.modelData.in + shownTo / strip.pxPerSecond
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
                            text: clip.modelData.name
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
