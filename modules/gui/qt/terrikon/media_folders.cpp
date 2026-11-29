/*****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "media_folders.hpp"

#include "qt.hpp"
#include "folder_tree.hpp"
#include "media_tools.hpp"

#include <QCursor>
#include <QProcess>
#include <QDesktopServices>
#include <QDir>
#include <thread>
#include <QGuiApplication>
#include <QClipboard>
#include <QMimeData>
#include <QPointer>
#include <QMenu>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace terrikon {

MediaFolders::MediaFolders(QObject *parent)
    : QObject(parent)
{
    connect(VideoFields::instance(), &VideoFields::changed, this, &MediaFolders::videoFieldsChanged);
}

static QSettings &favouriteSettings()
{
    static QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                              QStringLiteral("terrikon"), QStringLiteral("library"));
    return settings;
}

QVariantList MediaFolders::favourites() const
{
    return favouriteSettings().value(QStringLiteral("Favourites/stations")).toList();
}

bool MediaFolders::isFavourite(const QString &mrl) const
{
    for (const QVariant &v : favourites())
        if (v.toMap().value(QStringLiteral("mrl")).toString() == mrl)
            return true;
    return false;
}

void MediaFolders::toggleFavourite(const QString &name, const QString &mrl, const QString &art)
{
    QVariantList list = favourites();
    bool removed = false;
    for (int i = 0; i < list.size(); ++i)
        if (list[i].toMap().value(QStringLiteral("mrl")).toString() == mrl)
        {
            list.removeAt(i);
            removed = true;
            break;
        }
    if (!removed)
        list.append(QVariantMap{ { QStringLiteral("name"), name },
                                 { QStringLiteral("mrl"), mrl },
                                 { QStringLiteral("art"), art } });
    favouriteSettings().setValue(QStringLiteral("Favourites/stations"), list);
    emit favouritesChanged();
}

void MediaFolders::popupCaptions(const QPoint &globalPoint)
{
    auto *menu = new QMenu;
    menu->setAttribute(Qt::WA_DeleteOnClose);
    VideoFields::fillMenu(menu);
    menu->popup(globalPoint);
}

bool MediaFolders::copyFiles(const QList<QUrl> &urls) const
{
    QList<QUrl> files;
    for (const QUrl &url : urls)
        // no QFileInfo::exists here: this runs in the GUI thread and a
        // stat on a dead SMB share would freeze the window (TR-007)
        if (url.isLocalFile())
            files << url;
    if (files.isEmpty())
        return false;
    auto data = new QMimeData;
    data->setUrls(files);
    QGuiApplication::clipboard()->setMimeData(data);
    return true;
}

QStringList MediaFolders::videoFields() const
{
    return VideoFields::instance()->fields();
}

const QStringList &videoPatterns()
{
    static const QStringList patterns = {
        QStringLiteral("*.mp4"), QStringLiteral("*.mkv"), QStringLiteral("*.mov"),
        QStringLiteral("*.avi"), QStringLiteral("*.webm"), QStringLiteral("*.flv"),
        QStringLiteral("*.ts"), QStringLiteral("*.m4v"), QStringLiteral("*.wmv"),
    };
    return patterns;
}

const QStringList &audioPatterns()
{
    static const QStringList patterns = {
        QStringLiteral("*.mp3"), QStringLiteral("*.flac"), QStringLiteral("*.ogg"),
        QStringLiteral("*.opus"), QStringLiteral("*.m4a"), QStringLiteral("*.wav"),
        QStringLiteral("*.aac"), QStringLiteral("*.wma"),
    };
    return patterns;
}

static int countIn(const QString &path, int depth, const QStringList &patterns = videoPatterns())
{
    QDir dir(path);
    int count = dir.entryList(patterns, QDir::Files).size();
    if (depth > 0)
        for (const QString &sub : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
        {
            count += countIn(dir.filePath(sub), depth - 1, patterns);
            if (count >= 999)
                break;
        }
    return std::min(count, 999);
}

/* Where OBS records, from the settings of each of its profiles */
static QStringList obsFolders()
{
    QStringList out;
    const QString profiles = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation))
                                 .filePath(QStringLiteral("obs-studio/basic/profiles"));
    for (const QString &profile : QDir(profiles).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
    {
        QSettings ini(QDir(profiles).filePath(profile + QStringLiteral("/basic.ini")), QSettings::IniFormat);
        for (const char *key : { "SimpleOutput/FilePath", "AdvOut/RecFilePath" })
        {
            const QString path = QDir::fromNativeSeparators(ini.value(QLatin1String(key)).toString());
            if (!path.isEmpty() && !out.contains(path, Qt::CaseInsensitive))
                out << path;
        }
    }
    return out;
}

static QVariantList collectSuggestions(const QStringList &have);

void MediaFolders::requestSuggestions(const QStringList &have)
{
    const unsigned serial = ++m_suggestSerial;
    m_suggestHave = have;
    /* a drive that does not answer holds its thread: no second one behind */
    if (m_suggestBusy)
    {
        m_suggestAgain = true;
        return;
    }
    m_suggestBusy = true;
    QPointer<MediaFolders> self(this);
    /* the thread may outlive the interface: the code it comes back to stays */
    terrikon::keepPluginLoaded();
    std::thread([self, have, serial] {
        const QVariantList found = collectSuggestions(have);
        /* back on the interface thread, if it is still there */
        QMetaObject::invokeMethod(qApp, [self, found, serial] {
            if (!self)
                return;
            self->m_suggestBusy = false;
            if (self->m_suggestAgain)
            {
                self->m_suggestAgain = false;
                --self->m_suggestSerial;
                self->requestSuggestions(self->m_suggestHave);
            }
            else if (serial == self->m_suggestSerial)
                emit self->suggestionsReady(found);
        }, Qt::QueuedConnection);
    }).detach();
}

static QVariantList collectSuggestions(const QStringList &have)
{
    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    const QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    QList<QPair<QString, QString>> candidates = {
        { qtr("NVIDIA recordings"), QDir(videos).filePath(QStringLiteral("NVIDIA")) },
        { qtr("Xbox Game Bar recordings"), QDir(videos).filePath(QStringLiteral("Captures")) },
    };
    for (const QString &obs : obsFolders())
        candidates.append({ qtr("OBS recordings"), obs });
    candidates.append({ qtr("Videos"), videos });
    candidates.append({ qtr("Music"), music });

    QVariantList out;
    /* the library's folders come as "file:///c:%5CUsers%5C...": compared
     * as real paths, and what is inside one is in the library already */
    QStringList seen;
    for (const QString &url : have)
    {
        QString local = QUrl(url).toLocalFile();
        if (local.isEmpty())
            local = QUrl::fromPercentEncoding(url.toUtf8()).remove(QStringLiteral("file:///"));
        local = QDir::cleanPath(QDir::fromNativeSeparators(local));
        const QString canonical = QFileInfo(local).canonicalFilePath();
        if (!local.isEmpty())
            seen << (canonical.isEmpty() ? local : canonical);
    }
    const auto covered = [&seen](const QString &path) {
        for (const QString &folder : seen)
            if (path.compare(folder, Qt::CaseInsensitive) == 0
                || path.startsWith(folder + QLatin1Char('/'), Qt::CaseInsensitive))
                return true;
        return false;
    };
    QStringList offered;
    for (const auto &[title, path] : candidates)
    {
        const QFileInfo info(path);
        if (path.isEmpty() || !info.isDir())
            continue;
        const QString canonical = info.canonicalFilePath();
        if (covered(canonical) || offered.contains(canonical, Qt::CaseInsensitive))
            continue;
        offered << canonical;
        const int count = countIn(canonical, 2, path == music ? audioPatterns() : videoPatterns());
        if (count == 0)
            continue;
        out << QVariantMap{
            { QStringLiteral("title"), title },
            { QStringLiteral("url"), QUrl::fromLocalFile(canonical) },
            { QStringLiteral("path"), QDir::toNativeSeparators(canonical) },
            { QStringLiteral("videos"), count },
        };
    }
    return out;
}

void MediaFolders::revealFile(const QUrl &url) const
{
    if (!url.isLocalFile())
        return;
    const QString path = url.toLocalFile();
#ifdef _WIN32
    /* Explorer wants the path quoted after the comma, not the whole
     * argument, so bypass QProcess quoting */
    QProcess explorer;
    explorer.setProgram(QStringLiteral("explorer.exe"));
    explorer.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(path)));
    explorer.startDetached();
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

void MediaFolders::classifyDrop(const QVariantList &urls)
{
    QPointer<MediaFolders> self(this);
    terrikon::keepPluginLoaded();
    std::thread([self, urls] {
        QVariantList folders;
        for (const QVariant &v : urls)
        {
            const QUrl url = v.toUrl();
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir())
                folders.append(v);
        }
        QMetaObject::invokeMethod(qApp, [self, urls, folders] {
            if (self)
                emit self->dropClassified(urls, folders);
        }, Qt::QueuedConnection);
    }).detach();
}

int MediaFolders::askDropAction() const
{
    QMenu menu;
    QAction *play = menu.addAction(qtr("Play"));
    QAction *add = menu.addAction(qtr("Add to the media library"));
    QAction *picked = menu.exec(QCursor::pos());
    return picked == play ? 0 : picked == add ? 1 : -1;
}

int MediaFolders::folderMenu(const QUrl &folder) const
{
    QMenu menu;
    QAction *show = menu.addAction(qtr("Show in Videos"));
    QAction *open = menu.addAction(qtr("Open folder"));
    menu.addSeparator();
    QAction *remove = menu.addAction(qtr("Remove from the media library"));
    QAction *picked = menu.exec(QCursor::pos());
    if (picked == open)
    {
        /* the file manager on the folder itself (opening the URL showed
         * "This PC" for some of the library's) */
        const QString path = QDir::toNativeSeparators(folder.toLocalFile());
#ifdef _WIN32
        if (!path.isEmpty())
            QProcess::startDetached(QStringLiteral("explorer.exe"), { path });
#else
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#endif
        return -1;
    }
    return picked == show ? 0 : picked == remove ? 1 : -1;
}

QUrl MediaFolders::pickFolder() const
{
    const QString path = QFileDialog::getExistingDirectory(
        nullptr, qtr("Choose a folder with videos"),
        QStandardPaths::writableLocation(QStandardPaths::MoviesLocation));
    return path.isEmpty() ? QUrl() : QUrl::fromLocalFile(path);
}

}
