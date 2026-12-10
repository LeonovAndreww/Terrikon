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

    QtObject {
        id: playlist
        property var playlistOrderPreview: []
    }

    Player.MusicQueuePreview {
        id: preview
        source: playlist
        active: false
    }

    function test_hiddenAndReopened() {
        playlist.playlistOrderPreview = [{title: "Track A"}]
        compare(preview.entries, [])
        preview.active = true
        compare(preview.entries, [{title: "Track A"}])

        playlist.playlistOrderPreview = [{title: "Retagged"}]
        compare(preview.entries, [{title: "Retagged"}])

        preview.active = false
        playlist.playlistOrderPreview = [{title: "Track B"}]
        compare(preview.entries, [])
        preview.active = true
        compare(preview.entries, [{title: "Track B"}])

        playlist.playlistOrderPreview = []
        compare(preview.entries, [])
    }
}
