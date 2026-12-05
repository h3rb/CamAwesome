// SPDX-FileCopyrightText: 2026 Entergalactic LC
// SPDX-License-Identifier: GPL-3.0-or-later
#include "FolderMerge.hpp"

#include <catch2/catch_test_macros.hpp>

#include <QFile>
#include <QTemporaryDir>

using camawesome::app::mergeFolder;

namespace {

void write(const QString& path, const QByteArray& text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(text);
}

QByteArray read(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

TEST_CASE("an old data folder moves whole when the new one does not exist")
{
    QTemporaryDir root;
    const QString from = root.filePath(QStringLiteral("Company/App"));
    const QString to = root.filePath(QStringLiteral("App"));
    write(from + QStringLiteral("/autosave/a.journal"), "a");
    write(from + QStringLiteral("/models/m.bin"), "m");
    QStringList moved;
    CHECK(mergeFolder(from, to, moved));
    CHECK(moved.size() == 1);
    CHECK(read(to + QStringLiteral("/autosave/a.journal")) == "a");
    CHECK(read(to + QStringLiteral("/models/m.bin")) == "m");
    CHECK_FALSE(QFileInfo::exists(from));
}

TEST_CASE("an old data folder merges into a new one that already has some of it")
{
    QTemporaryDir root;
    const QString from = root.filePath(QStringLiteral("Company/App"));
    const QString to = root.filePath(QStringLiteral("App"));
    write(from + QStringLiteral("/autosave/old.journal"), "old");
    write(from + QStringLiteral("/crashes/one.dmp"), "1");
    write(from + QStringLiteral("/crashes/both.dmp"), "from old");
    write(to + QStringLiteral("/crashes/both.dmp"), "from new"); // the new version already wrote here
    QStringList moved;
    CHECK_FALSE(mergeFolder(from, to, moved)); // both.dmp stays behind, so the old folder does too
    CHECK(read(to + QStringLiteral("/autosave/old.journal")) == "old");
    CHECK(read(to + QStringLiteral("/crashes/one.dmp")) == "1");
    CHECK(read(to + QStringLiteral("/crashes/both.dmp")) == "from new");
    CHECK(read(from + QStringLiteral("/crashes/both.dmp")) == "from old");
    CHECK_FALSE(QFileInfo::exists(from + QStringLiteral("/autosave")));
}

TEST_CASE("empty old folders are removed")
{
    QTemporaryDir root;
    const QString from = root.filePath(QStringLiteral("Company/App"));
    const QString to = root.filePath(QStringLiteral("App"));
    QDir().mkpath(from + QStringLiteral("/autosave"));
    QDir().mkpath(to + QStringLiteral("/autosave"));
    QStringList moved;
    CHECK(mergeFolder(from, to, moved));
    CHECK(moved.isEmpty());
    CHECK_FALSE(QFileInfo::exists(from));
}
