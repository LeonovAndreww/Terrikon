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
#ifndef TERRIKON_MEDIA_FOLDERS_HPP
#define TERRIKON_MEDIA_FOLDERS_HPP

#include <QObject>
#include <QHash>
#include <QPointer>
#include "queue_selection.hpp"
#include <QUrl>
#include <QVariantList>

class QMenu;

namespace terrikon {

/* Folders worth putting in the media library, found on this computer:
 * where game recorders save (NVIDIA, Xbox Game Bar, OBS) and the Videos
 * folder, so that they can be added with one click. */
class MediaFolders : public QObject
{
    Q_OBJECT

    /* What is written under the covers of Videos (see VideoFields) */
    Q_PROPERTY(QStringList videoFields READ videoFields NOTIFY videoFieldsChanged FINAL)
    /* Terrikon: favourite stations, [{ name, mrl, art }], shown on the home page */
    Q_PROPERTY(QVariantList favourites READ favourites NOTIFY favouritesChanged FINAL)

public:
    explicit MediaFolders(QObject *parent = nullptr);

    QStringList videoFields() const;
    /* The captions menu, at a point of the screen */
    Q_INVOKABLE void popupCaptions(const QPoint &globalPoint);
    QVariantList favourites() const;
    Q_INVOKABLE bool isFavourite(const QString &mrl) const;
    Q_INVOKABLE void toggleFavourite(const QString &name, const QString &mrl, const QString &art);
    /* Puts local files on the clipboard as the explorer does (to paste in a
     * folder or a chat); false when none of them is a local file */
    Q_INVOKABLE bool copyFiles(const QList<QUrl> &urls) const;

signals:
    void favouritesChanged();
    void videoFieldsChanged();
    /* the answer to requestSuggestions() */
    void suggestionsReady(const QVariantList &suggestions);
    void dropClassified(quint64 request, const QVariantList &urls, const QVariantList &folders);

public:

    /* [{ title, url, path, videos }], only folders that exist and hold
     * videos (music for the Music folder), and are not in have (urls of
     * the folders in the media library); videos is how many, counted two
     * levels deep, at most 999 */

    /* The same, worked out on a thread of its own and sent with
     * suggestionsReady(): looking at folders can take a minute when one of
     * them is on a network drive that does not answer */
    Q_INVOKABLE void requestSuggestions(const QStringList &have);
private:
    /* the last request: an older answer, slower to come, is not shown over
     * it (asked before the library's folders were known, it offered them) */
    unsigned m_suggestSerial = 0;
    /* one look at the drives at a time: asked again meanwhile, it looks
     * once more with the last list when done */
    bool m_suggestBusy = false;
    bool m_suggestAgain = false;
    QStringList m_suggestHave;
    quint64 m_dropSerial = 0;
    QHash<quint64, PlaylistPlayIntent::Token> m_pendingDrops;
    QPointer<QMenu> m_dropMenu;
public:

    /* Asks for a folder; empty if cancelled */
    Q_INVOKABLE QUrl pickFolder() const;

    /* Which of the dropped urls are folders on this computer, looked at on a
     * thread of its own (a dead network drive holds the answer for a minute,
     * not the window) and sent with dropClassified(urls, folders) */
    Q_INVOKABLE quint64 beginDrop();
    Q_INVOKABLE void finishDrop(quint64 request, const QVariantList &urls, bool skippedFolders = false);
    Q_INVOKABLE bool isCurrentDrop(quint64 request) const { return request == m_dropSerial; }
    Q_INVOKABLE void classifyDrop(const QVariantList &urls, quint64 request);
    /* The folder of a file, the file selected in it */
    Q_INVOKABLE void revealFile(const QUrl &url) const;

    /* A menu at the pointer for folders dropped on the window: 0 to play
     * them, 1 to add them to the media library, -1 if dismissed,
     * -2 if closed by a newer drop */
    Q_INVOKABLE int askDropAction();
    /* the menu of a folder of the library: 0 show it in Videos, 1 take it
     * out of the library, -1 nothing (opening it in the file manager is done
     * here) */
    Q_INVOKABLE int folderMenu(const QUrl &folder) const;
};

}

#endif
