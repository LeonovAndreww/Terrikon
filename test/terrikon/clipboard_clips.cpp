/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/clipboard_clips.hpp"
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <cassert>

static void writeFile(const QString &path, const QByteArray &bytes = "dummy clip")
{
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    assert(file.write(bytes) == bytes.size());
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QTemporaryDir sandbox;
    assert(sandbox.isValid());
    const QString root = sandbox.filePath(QStringLiteral("owned"));
    const auto makeCopy = [&](bool published = true) {
        auto dir = terrikon::createClipboardClipDirectory(root);
        assert(dir);
        const QString path = dir->filePath(QStringLiteral("clip.mp4"));
        writeFile(path);
        if (published)
            assert(terrikon::stampClipboardClip(*dir, path));
        else
            dir->setAutoRemove(false); // retained recovery copy, never stamped
        return path;
    };
    const QString current = makeCopy();
    const QString stale = makeCopy();
    const QString recovery = makeCopy(false);
    const QString changed = makeCopy();
    writeFile(changed, "user replacement");
    const QString extra = makeCopy();
    writeFile(QFileInfo(extra).dir().filePath(QStringLiteral("user-file.txt")));
    const QString ordinaryExport = sandbox.filePath(QStringLiteral("saved.mp4"));
    writeFile(ordinaryExport);
    const QString legacy = sandbox.filePath(QStringLiteral("old-copy.mp4"));
    writeFile(legacy);
    const auto now = QDateTime::currentDateTimeUtc();
    assert(!terrikon::pruneClipboardClips(root, {}, now));
    auto *mime = new QMimeData;
    mime->setUrls({QUrl::fromLocalFile(current)});
    app.clipboard()->setMimeData(mime);
    const auto urls = app.clipboard()->mimeData()->urls();
    assert(urls.size() == 1 && urls.front().toLocalFile() == current);
    assert(terrikon::pruneClipboardClips(root, urls, now.addDays(8)) == 1);
    assert(!QFile::exists(stale));
    assert(QFile::exists(current) && QFile::exists(recovery) && QFile::exists(changed)
           && QFile::exists(extra) && QFile::exists(ordinaryExport) && QFile::exists(legacy));
    QFile incoming(current);
    assert(incoming.open(QIODevice::ReadOnly) && incoming.readAll() == "dummy clip");
    incoming.close();
    app.clipboard()->clear();
    const auto empty = app.clipboard()->mimeData() ?
        app.clipboard()->mimeData()->urls() : QList<QUrl>{};
    assert(!terrikon::pruneClipboardClips(root, empty, now.addDays(8)));
    assert(QFile::exists(current));
    assert(terrikon::pruneClipboardClips(root, empty, now.addDays(16)) == 1);
    assert(!QFile::exists(current));
    assert(QFile::exists(recovery) && QFile::exists(ordinaryExport) && QFile::exists(legacy));
}
