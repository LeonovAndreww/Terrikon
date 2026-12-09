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
import QtQuick
import QtTest
import "../player/qml" as Player

TestCase {
    name: "MusicQueuePreview"

    ListModel {
        id: playlist
        property int currentIndex: -1
        property int itemReads: 0

        function itemAt(row) {
            ++itemReads
            return get(row)
        }
    }

    Player.MusicQueuePreview {
        id: preview
        source: playlist
    }

    function init() {
        playlist.clear()
        playlist.currentIndex = -1
        tryCompare(preview, "entries", [])
        playlist.itemReads = 0
    }

    function appendTracks(first, count) {
        for (let index = first; index < first + count; ++index)
            playlist.append({title: "Track " + index, artist: "Artist", duration: index})
    }

    function titles() {
        return preview.entries.map(item => item.title)
    }

    function test_keepsOnlyThreeRows() {
        appendTracks(0, 3000)
        playlist.currentIndex = 21
        tryCompare(preview, "entries", [
            {title: "Track 22", artist: "Artist", duration: 22},
            {title: "Track 23", artist: "Artist", duration: 23},
            {title: "Track 24", artist: "Artist", duration: 24}
        ])
        compare(playlist.itemReads, 3)
    }

    function test_tailRemovalAndAppend() {
        appendTracks(0, 12)
        playlist.currentIndex = 2
        tryVerify(() => titles().join() === "Track 3,Track 4,Track 5")

        playlist.remove(5, 7)
        tryVerify(() => titles().join() === "Track 3,Track 4")

        playlist.currentIndex = 4
        tryCompare(preview, "entries", [])
        appendTracks(5, 1)
        tryVerify(() => titles().join() === "Track 5")
    }

    function test_refreshesAfterMoveAndMetadataUpdate() {
        appendTracks(0, 6)
        playlist.currentIndex = 0
        tryVerify(() => titles().join() === "Track 1,Track 2,Track 3")

        playlist.move(4, 1, 1)
        tryVerify(() => titles().join() === "Track 4,Track 1,Track 2")

        playlist.setProperty(1, "title", "Retagged")
        tryVerify(() => titles().join() === "Retagged,Track 1,Track 2")
    }
}
