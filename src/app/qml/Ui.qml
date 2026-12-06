// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick
import QtQuick.Controls
import QtCore

// Look-and-feel preferences shared by every page: whether buttons that suit it show an icon with its label or
// the icon alone (Preferences), and where the icons are (src/app/icons, drawn for CamAwesome).
QtObject {
    id: ui
    property Settings settings: Settings {
        category: "ui"
        property bool iconsOnly: false
    }
    readonly property bool iconsOnly: settings.iconsOnly
    function setIconsOnly(on) { settings.iconsOnly = on }
    // For a button that suits either: the icon alone, or the icon with its label beside it.
    readonly property int display: iconsOnly ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
    function icon(name) { return "qrc:/icons/" + name + ".svg" }
    // The icons' colours: the text's, and dimmer on a button that cannot be used now.
    readonly property color iconColor: "#e4e4e7"
    readonly property color iconDisabledColor: "#6b6b73"
}
