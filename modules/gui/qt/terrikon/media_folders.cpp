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
#include "media_folder_patterns.hpp"

#include "qt.hpp"
#include "folder_tree.hpp"
#include "media_tools.hpp"
#include "playlist/playlist_controller.hpp"
#include "dialogs/dialogs/dialogmodel.hpp"

#include <QCursor>
#include "windows_explorer.hpp"
#include <QDesktopServices>
#include <QDir>
#include <QGuiApplication>
#include <QClipboard>
#include <QMimeData>
#include <QMenu>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

#include <utility>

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
            if (!path.isEmpty() && !out.contains(path, localPathCaseSensitivity))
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
    const auto completed = [this] {
        m_suggestBusy = false;
        if (std::exchange(m_suggestAgain, false))
            requestSuggestions(m_suggestHave);
    };
    offThread(this, [have] { return collectSuggestions(have); },
              [this, serial, completed](const QVariantList &found) {
        completed();
        if (serial == m_suggestSerial)
            emit suggestionsReady(found);
    }, MediaTaskLane::Background, completed);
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
        const QString local = QUrl(url).toLocalFile();
        if (local.isEmpty())
            continue;
        const QString canonical = QFileInfo(local).canonicalFilePath();
        seen << localPathIdentity(canonical.isEmpty() ? local : canonical);
    }
    const auto covered = [&seen](const QString &path) {
        for (const QString &folder : seen)
            if (path == folder
                || path.startsWith(folder.endsWith(QLatin1Char('/')) ? folder : folder + QLatin1Char('/')))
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
        const QString identity = localPathIdentity(canonical);
        if (identity.isEmpty() || covered(identity) || offered.contains(identity))
            continue;
        offered << identity;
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
    startWindowsExplorer(path, ExplorerMode::Reveal);
#else
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

quint64 MediaFolders::beginDrop()
{
    // Capture the click before classification can block on a slow drive.
    const auto request = ++m_dropSerial;
    if (auto *playlist = THEMPL)
        m_pendingDrops.insert(request, playlist->beginPlaybackSelection());
    if (m_dropMenu)
        m_dropMenu->close();
    return request;
}

void MediaFolders::finishDrop(quint64 request, const QVariantList &urls, bool skippedFolders)
{
    const auto it = m_pendingDrops.find(request);
    if (it == m_pendingDrops.end())
        return;
    const auto selection = it.value();
    m_pendingDrops.erase(it);
    auto *playlist = THEMPL;
    if (!playlist || !playlist->acceptsPlaybackAppend(selection))
        return;
    if (!urls.isEmpty())
        playlist->appendForSelection(vlc::playlist::toMediaList(urls), selection);
    if (skippedFolders)
        if (auto *errors = DialogErrorModel::getInstance())
            errors->pushError(qtr("Folder choice canceled"),
                              qtr("Drop the folders again to choose what to do with them."));
}

void MediaFolders::classifyDrop(const QVariantList &urls, quint64 request)
{
    if (!m_pendingDrops.contains(request))
        return;
    offThread(this, [urls] {
        QVariantList folders;
        for (const QVariant &v : urls)
        {
            const QUrl url = v.toUrl();
            if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isDir())
                folders.append(v);
        }
        return folders;
    }, [this, urls, request](const QVariantList &folders) {
        if (m_pendingDrops.contains(request))
            emit dropClassified(request, urls, folders);
    }, MediaTaskLane::Drop, [this, request] {
        if (m_pendingDrops.remove(request))
            showMediaTasksBusy();
    });
}

int MediaFolders::askDropAction()
{
    QMenu menu;
    QAction *play = menu.addAction(qtr("Play"));
    QAction *add = menu.addAction(qtr("Add to the media library"));
    const auto request = m_dropSerial;
    m_dropMenu = &menu;
    QAction *picked = menu.exec(QCursor::pos());
    if (m_dropMenu == &menu)
        m_dropMenu.clear();
    return picked == play ? 0 : picked == add ? 1 : isCurrentDrop(request) ? -1 : -2;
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
            startWindowsExplorer(path, ExplorerMode::Open);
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
