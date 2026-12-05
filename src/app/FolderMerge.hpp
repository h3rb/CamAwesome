// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
// Moving a folder's contents into another that may already exist, for moving app data to a new place.
#pragma once

#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QStringList>

namespace camawesome::app {

// Moves everything in `from` into `to`, folder by folder: an entry `to` lacks is moved whole, a folder both
// have is merged the same way, and a file both have stays where it is (the one in `to` wins). Folders left
// empty in `from` are removed, `from` too. Appends each moved path to `moved`. Returns true when `from` is gone.
inline bool mergeFolder(const QString& from, const QString& to, QStringList& moved)
{
    if (!QFileInfo(to).exists()) {
        QDir().mkpath(QFileInfo(to).absolutePath());
        if (QDir().rename(from, to)) {
            moved << QDir::toNativeSeparators(from);
            return true;
        }
        if (!QDir().mkpath(to)) return false;
    }
    if (!QFileInfo(to).isDir()) return false;
    const QDir source(from);
    for (const QFileInfo& entry : source.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
        const QString target = QDir(to).filePath(entry.fileName());
        if (entry.isDir() && !entry.isSymLink()) {
            mergeFolder(entry.absoluteFilePath(), target, moved);
        } else if (!QFileInfo::exists(target) && QDir().rename(entry.absoluteFilePath(), target)) {
            moved << QDir::toNativeSeparators(entry.absoluteFilePath());
        }
    }
    // Only succeeds once the folder is empty.
    return QDir(QFileInfo(from).absolutePath()).rmdir(QFileInfo(from).fileName());
}

} // namespace camawesome::app
