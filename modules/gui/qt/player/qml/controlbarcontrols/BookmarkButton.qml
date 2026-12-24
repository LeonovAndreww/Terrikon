/*****************************************************************************
 * Copyright (C) 2021 VLC authors and VideoLAN
 *
 * Authors: Benjamin Arnaud <bunjee@omega.gg>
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
import QtQuick.Layouts
import QtQuick.Templates as T

import VLC.MainInterface
import VLC.Player
import VLC.Widgets as Widgets
import VLC.Style
import VLC.Util
import VLC.Dialogs

Widgets.IconToolButton {
    id: root

    signal requestLockUnlockAutoHide(bool lock)

    text: VLCIcons.bookmark
    description: qsTr("Bookmarks")

    AccessibleCompat.id: "bookmarkButton"

    // Terrikon: a panel over the button, as the sound and the settings ones
    // (it was a menu of the system); the button again closes it
    property double _closedAt: 0
    onClicked: {
        if (popup.opened)
            popup.close()
        else if (Date.now() - _closedAt > 300)
            popup.open()
    }

    enabled: !paintOnly && (Player.hasChapters || Player.hasTitles || MainCtx.mediaLibraryAvailable)

    T.Popup {
        id: popup
        popupType: MainCtx.nativeVideoChild && MainCtx.hasEmbededVideo ? T.Popup.Window : T.Popup.Item

        parent: root
        x: 0
        y: -height - VLCStyle.margin_small
        width: VLCStyle.dp(300, VLCStyle.scale)
        height: Math.min(implicitContentHeight + topPadding + bottomPadding,
                         VLCStyle.dp(420, VLCStyle.scale))
        padding: VLCStyle.margin_xsmall
        focus: true
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutsideParent

        onOpened: root.requestLockUnlockAutoHide(true)
        onClosed: {
            root._closedAt = Date.now()
            root.requestLockUnlockAutoHide(false)
        }

        enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: VLCStyle.playerSurfaces.panelFadeIn } }
        exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: VLCStyle.playerSurfaces.panelFadeOut } }

        background: PlayerSurface {
            tokens: VLCStyle.playerSurfaces
            backdrop: VLCStyle.playerBackdrop
            forceSolid: VLCStyle.playerPopoverHighContrast
            solidFill: VLCStyle.playerPopoverContext.bg.primary
            solidOutline: VLCStyle.playerPopoverContext.fg.primary
        }

        component Section: Text {
            Layout.fillWidth: true
            leftPadding: VLCStyle.margin_small
            topPadding: VLCStyle.margin_xsmall
            bottomPadding: VLCStyle.margin_xxsmall
            color: VLCStyle.playerPopoverSecondaryText
            font.pixelSize: VLCStyle.fontSize_small
            font.weight: Font.DemiBold
        }

        component Row: T.ItemDelegate {
            id: row
            property bool current: false
            property string value: ""
            readonly property color selectedFill: VLCStyle.playerPopoverHighContrast
                ? VLCStyle.playerPopoverContext.fg.primary : VLCStyle.playerSurfaces.optionSelectedFill
            readonly property color selectedInk: VLCStyle.playerPopoverHighContrast
                ? VLCStyle.playerPopoverContext.bg.primary : VLCStyle.playerSurfaces.optionSelectedText
            Layout.fillWidth: true
            implicitHeight: VLCStyle.dp(34, VLCStyle.scale)
            leftPadding: VLCStyle.margin_small
            rightPadding: VLCStyle.margin_small
            background: Rectangle {
                radius: VLCStyle.dp(6, VLCStyle.scale)
                color: row.current ? row.selectedFill : "transparent"
                border.width: row.visualFocus || (!row.current && row.hovered) ? 1 : 0
                border.color: row.current ? row.selectedInk : VLCStyle.playerPopoverPrimaryText
            }
            contentItem: RowLayout {
                spacing: VLCStyle.margin_small
                Text {
                    Layout.fillWidth: true
                    text: row.text
                    color: row.current ? row.selectedInk : VLCStyle.playerPopoverPrimaryText
                    elide: Text.ElideRight
                    font.pixelSize: VLCStyle.fontSize_normal
                    font.weight: row.current ? Font.DemiBold : Font.Normal
                }
                Text {
                    visible: row.value !== ""
                    text: row.value
                    color: row.current ? row.selectedInk : VLCStyle.playerPopoverSecondaryText
                    font.pixelSize: VLCStyle.fontSize_normal
                }
            }
            HoverHandler { cursorShape: VLCStyle.pointerCursor }
        }

        contentItem: Flickable {
            implicitHeight: column.implicitHeight
            contentHeight: column.implicitHeight
            clip: contentHeight > height
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: column
                width: parent.width
                spacing: 0

                Section { text: qsTr("Titles"); visible: Player.hasTitles }
                Repeater {
                    model: Player.hasTitles ? Player.titles : null
                    delegate: Row {
                        // checked, display and index are the button's own: the
                        // roles through the delegate's context (model, index)
                        text: model.display
                        current: model.checked === true || model.checked === Qt.Checked
                        onClicked: {
                            Player.titles.setData(Player.titles.index(index, 0), true, Qt.CheckStateRole)
                            popup.close()
                        }
                    }
                }

                Section { text: qsTr("Chapters"); visible: Player.hasChapters }
                Repeater {
                    model: Player.hasChapters ? Player.chapters : null
                    delegate: Row {
                        text: model.display
                        value: model.time
                        current: model.checked === true || model.checked === Qt.Checked
                        onClicked: {
                            Player.chapters.setData(Player.chapters.index(index, 0), true, Qt.CheckStateRole)
                            popup.close()
                        }
                    }
                }

                Section { text: qsTr("Bookmarks"); visible: MainCtx.mediaLibraryAvailable }
                Loader {
                    Layout.fillWidth: true
                    active: popup.visible && MainCtx.mediaLibraryAvailable
                    sourceComponent: ColumnLayout {
                        id: bookmarkList
                        spacing: 0
                        // made here: the module of the media library is
                        // there only with it, an import would break the button
                        readonly property var bookmarks: Qt.createQmlObject(
                            "import VLC.MediaLibrary\nimport VLC.Player\n"
                            + "MLBookmarkModel { player: Player; ml: MediaLib }", bookmarkList)
                        Repeater {
                            model: bookmarkList.bookmarks
                            delegate: Row {
                                text: model.name
                                value: model.time
                                onClicked: {
                                    bookmarkList.bookmarks.select(bookmarkList.bookmarks.index(index, 0))
                                    popup.close()
                                }
                            }
                        }
                    }
                }
                Row {
                    visible: MainCtx.mediaLibraryAvailable
                    text: qsTr("Manage")
                    value: "Ctrl+B"
                    onClicked: {
                        popup.close()
                        DialogsProvider.bookmarksDialog()
                    }
                }
            }
        }
    }

    function forceUnlock() {
        popup.close()
    }
}
