// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// Portable mode: a portable.txt beside the executable, or one folder up (the portable ZIP's top folder),
// keeps settings and caches in a data folder next to it instead of the registry and the user profile.
#pragma once

#include <QString>

namespace camawesome::app {

// Folder that holds portable.txt, or empty for an installed copy.
QString portableRoot();

// Points QSettings and the QML disk cache at <root>/data. Call after the application object exists and
// before anything creates a QSettings or a QML engine. Returns the data folder, or empty when the app
// runs installed (no marker, or the folder cannot be written, e.g. read-only media).
QString enablePortableMode();

// The company name that versions before 0.0.2 put in the data and settings paths
// (%APPDATA%\Entergalactic LC\CamAwesome, HKCU\Software\Entergalactic LC\CamAwesome).
inline constexpr const char* kOldOrganization = "Entergalactic LC";

// Moves what an older version kept under the company's name to where this one looks: the data folder
// (autosaves, speech models, plugins, crash reports) and the settings, unless the new place already has
// them. Call after enablePortableMode() and before anything reads either. Returns what it moved, for the log.
QString moveOldAppData();

} // namespace camawesome::app
