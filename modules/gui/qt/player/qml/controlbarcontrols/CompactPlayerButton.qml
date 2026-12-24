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

import VLC.Widgets as Widgets
import VLC.Style
import VLC.Player
import VLC.Util
import VLC.Terrikon
import VLC.MainInterface

// Picture in picture
Widgets.ImageToolButton {
    id: pipBtn

    sourceSize: Qt.size(VLCStyle.icon_toolbar, VLCStyle.icon_toolbar)

    // a video goes to picture in picture; music to its mini window
    readonly property bool _music: Player.videoTracks.count === 0 && Player.isStarted
    enabled: (Player.hasVideoOutput && !MainCtx.nativeVideoChild) || _music
    imageSource: SVGColorImage.colorize("qrc:///icons/compact_player.svg")
                     .color1(pipBtn.colorContext.fg.primary).uri()
    // as bright as the font icons next to it
    opacity: enabled ? 0.72 : 0.4
    description: qsTr("Picture in picture") + TerrikonActions.hint("pip-toggle")

    onClicked: {
        // music: the player goes away and its mini window comes, as a
        // video goes to picture in picture; back with its button
        if (pipBtn._music) {
            Visualizer.miniDismissed = false
            Visualizer.miniAsked = true
            MainCtx.intfMainWindow.showMinimized()
        } else
            CompactPlayer.toggle()
    }

    AccessibleCompat.id: "compactPlayerButton"
}
