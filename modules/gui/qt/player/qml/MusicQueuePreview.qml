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
import QtQml

// A bounded, read-only snapshot. The full play queue owns all edits.
QtObject {
    id: root

    required property QtObject source
    readonly property int limit: 3
    readonly property var entries: _entries
    property var _entries: []

    function _refresh() {
        if (!source) {
            _entries = []
            return
        }

        const first = Math.max(0, source.currentIndex + 1)
        const end = Math.min(first + limit, source.count)
        const entries = []
        for (let index = first; index < end; ++index) {
            const item = source.itemAt(index)
            entries.push({ title: item.title, artist: item.artist, duration: item.duration })
        }
        _entries = entries
    }

    function _scheduleRefresh() {
        // Playlist updates can report both row changes and the current index.
        // Take the snapshot once both signals have arrived on the GUI thread.
        Qt.callLater(_refresh)
    }

    onSourceChanged: _scheduleRefresh()
    Component.onCompleted: _scheduleRefresh()

    property Connections _sourceConnections: Connections {
        target: root.source
        function onCurrentIndexChanged() { root._scheduleRefresh() }
        function onRowsInserted() { root._scheduleRefresh() }
        function onRowsRemoved() { root._scheduleRefresh() }
        function onRowsMoved() { root._scheduleRefresh() }
        function onDataChanged() { root._scheduleRefresh() }
        function onModelReset() { root._scheduleRefresh() }
    }
}
