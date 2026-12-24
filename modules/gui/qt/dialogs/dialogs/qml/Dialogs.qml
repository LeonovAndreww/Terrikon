/*****************************************************************************
 * Copyright (C) 2019 VLC authors and VideoLAN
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
import VLC.Dialogs
import VLC.Widgets as Widgets
import VLC.Util
import VLC.Style

Item {
    id: root

    //---------------------------------------------------------------------------------------------
    // Properties
    //---------------------------------------------------------------------------------------------

    property Item bgContent: null
    property bool compactMode: false
    readonly property Item popupParent: compactMode ? compactWindow.contentItem : root
    readonly property real popupWidth: Math.min(popupParent.width - 2 * VLCStyle.margin_large,
                                                VLCStyle.dp(440, VLCStyle.scale))
    property bool _showCompact: false
    property ModalDialog _popup: null
    property var _request: ({})

    //---------------------------------------------------------------------------------------------
    // Signal
    //---------------------------------------------------------------------------------------------

    signal restoreFocus();

    //---------------------------------------------------------------------------------------------
    // Events
    //---------------------------------------------------------------------------------------------

    onCompactModeChanged: _showCompact = compactMode && _popup !== null

    Component.onCompleted: {
        updateErrorPopup()
        showCurrent()
    }

    function updateErrorPopup() {
        if (MainCtx.nativeVideoChild || !DialogErrorModel.repeatedMessageCount) {
            hideErrorPopupTimer.stop()
            errorPopup.state = "hidden"
        } else {
            hideErrorPopupTimer.restart()
            errorPopup.state = "visible"
        }
    }

    function showCurrent() {
        const request = VLCDialogModel.current
        const next = request.kind === VLCDialogModel.Login ? loginDialog
                   : request.kind === VLCDialogModel.Question ? questionDialog
                   : request.kind === VLCDialogModel.Progress ? progressDialog : null
        const previous = _popup
        const changed = _request.token !== request.token
        _popup = next
        if (previous && previous !== next)
            previous.close()
        _request = request

        if (next === loginDialog && changed) {
            username.text = request.defaultUser
            password.clear()
            savePassword.checked = false
        } else if (next !== loginDialog && previous === loginDialog) {
            username.clear()
            password.clear()
            savePassword.checked = false
        }
        if (next) {
            if (compactMode)
                _showCompact = true
            // visible stays true while the previous request is exiting.
            if (!next.opened)
                next.open()
        }
    }

    function popupHiding(popup) {
        if (popup !== _popup)
            return // Transition between dialogs, not a user dismissal.
        const token = _request.token
        if (token)
            Qt.callLater(root.dismiss, token)
    }

    function dismiss(token) {
        VLCDialogModel.dismiss(token)
    }

    function ask(text, acceptCb, rejectCb, buttons) {
        customDialog.ask(text, acceptCb, rejectCb, buttons)
    }

    // A user-resized PiP can be shorter than the progress buttons. Use a
    // transient modal window instead of clipping the popup to the video.
    Window {
        id: compactWindow
        transientParent: root.Window.window
        flags: Qt.Dialog | Qt.WindowTitleHint | Qt.WindowCloseButtonHint
        modality: Qt.WindowModal
        visible: root.compactMode && root._showCompact && !!transientParent?.visible
        title: root._request.title ?? ""
        color: compactTheme.bg.primary
        width: VLCStyle.dp(360, VLCStyle.scale)
        height: Math.max(VLCStyle.dp(180, VLCStyle.scale),
                         (root._popup?.implicitHeight ?? 0) + 2 * VLCStyle.margin_large)

        ColorContext {
            id: compactTheme
            palette: VLCStyle.palette
            colorSet: ColorContext.Window
        }

        onClosing: event => {
            if (!root._request.token)
                return
            event.accepted = false
            if (root._request.kind !== VLCDialogModel.Progress || root._request.cancel)
                root.dismiss(root._request.token)
        }
    }

    Connections {
        target: VLCDialogModel
        function onCurrentChanged() { root.showCurrent() }
    }

    Connections
    {
        target: DialogErrorModel

        function onCountChanged() { root.updateErrorPopup() }
    }

    Connections {
        target: MainCtx
        function onNativeVideoChildChanged() { root.updateErrorPopup() }
    }

    //---------------------------------------------------------------------------------------------
    // Childs
    //---------------------------------------------------------------------------------------------

    Widgets.DrawerExt {
        id: errorPopup

        property string messageText
        property int repeatedMessageCount: 0

        anchors {
            bottom: parent.bottom
            horizontalCenter: parent.horizontalCenter
            bottomMargin: VLCStyle.margin_small
        }

        edge: Widgets.DrawerExt.Edges.Bottom
        width: contentItem?.layoutWidth ?? 0
        height: contentItem?.height ?? 0
        z: 10

        ColorContext {
            id: errorMsgTheme
            palette: VLCStyle.palette
            colorSet: ColorContext.Window
        }

        component: Rectangle {
            color: errorMsgTheme.bg.negative

            height: messageText.implicitHeight + VLCStyle.margin_normal
            radius: VLCStyle.fontHeight_normal / 2

            property real layoutWidth: layout.width

            Accessible.role: Accessible.AlertMessage
            Accessible.name: qsTr("error popup")

            RowLayout {
                id: layout

                spacing: VLCStyle.margin_xsmall
                anchors.top: parent.top
                anchors.bottom: parent.bottom

                Widgets.IconLabel {
                    text: VLCIcons.info
                    color: errorMsgTheme.fg.primary
                    Layout.leftMargin: VLCStyle.margin_xxsmall
                }

                T.Label {
                    id: messageText

                    Layout.maximumWidth: root.width * 0.5
                    Layout.leftMargin: VLCStyle.margin_xxsmall
                    Layout.rightMargin: VLCStyle.margin_xxsmall

                    text: (DialogErrorModel.repeatedMessageCount > 1 ? '[' + DialogErrorModel.repeatedMessageCount + '] ' : '')
                          + DialogErrorModel.notificationText

                    wrapMode: Text.WrapAnywhere
                    font.pixelSize: VLCStyle.fontSize_normal
                    font.bold: true
                    color: errorMsgTheme.fg.primary
                }

                Widgets.TextToolButton {
                    id: detailsBtn

                    text: qsTr("Show Details")

                    colorContext.colorSet: ColorContext.ButtonAccent

                    onClicked: {
                        hideErrorPopupTimer.stop()
                        errorPopup.state = "hidden"
                        DialogErrorModel.resetRepeatedMessageCount()
                        DialogsProvider.messagesDialog(1)
                    }
                }

                Widgets.IconToolButton {
                    id: closeBtn
                    font.pixelSize: VLCStyle.icon_normal
                    text: VLCIcons.clear
                    description: qsTr("Dismiss")
                    Layout.rightMargin: VLCStyle.margin_xxsmall

                    color: closeBtn.colorContext.fg.primary
                    backgroundColor: closeBtn.colorContext.bg.negative

                    onClicked: {
                        hideErrorPopupTimer.stop()
                        errorPopup.state = "hidden"
                        DialogErrorModel.resetRepeatedMessageCount()
                    }
                }
            }

            Widgets.RoundedRectangleShadow {
                yOffset: VLCStyle.dp(4, VLCStyle.scale)
                blurRadius: VLCStyle.dp(3, VLCStyle.scale)

                opacity: 0.2

                visible: (color.a > 0.0)

                color: Qt.darker(parent.color)
            }
        }

        state: "hidden"

        Timer {
            id: hideErrorPopupTimer
            interval: 5000
            repeat: false
            onTriggered: {
                errorPopup.state = "hidden"
                DialogErrorModel.resetRepeatedMessageCount()
            }
        }
    }

    ModalDialog {
        id: loginDialog

        objectName: "coreLoginDialog"
        title: root._request.title ?? ""
        width: Math.max(1, root.popupWidth)
        parent: root.popupParent
        popupType: T.Popup.Item
        rootWindow: root.bgContent
        onAboutToHide: root.popupHiding(loginDialog)
        onClosed: if (root._popup === null) root._showCompact = false

        contentItem: GridLayout {
            columns: 2

            Text {
                Layout.columnSpan: 2
                Layout.fillWidth: true
                text: root._request.text ?? ""
                visible: text.length > 0
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: loginDialog.colorContext.fg.primary
                font.pixelSize: VLCStyle.fontSize_normal
            }
            Text {
                text: qsTr("User")
                color: loginDialog.colorContext.fg.primary
                font.pixelSize: VLCStyle.fontSize_normal
            }

            Widgets.TextFieldExt {
                id: username

                focus: true

                Layout.fillWidth:true

                Navigation.downItem: password
                Keys.priority: Keys.AfterItem
                Keys.onPressed: (event) => Navigation.defaultKeyAction(event)
            }

            Text {
                text: qsTr("Password")
                color: loginDialog.colorContext.fg.primary
                font.pixelSize: VLCStyle.fontSize_normal
            }

            Widgets.TextFieldExt {
                id: password

                echoMode: TextInput.Password
                font.pixelSize: VLCStyle.fontSize_normal
                Layout.fillWidth:true

                Navigation.upItem: username
                Navigation.downItem: savePassword.visible ? savePassword : loginButtons
                Keys.priority: Keys.AfterItem
                Keys.onPressed: (event) => Navigation.defaultKeyAction(event)
            }

            Text {
                text: qsTr("Save password")
                visible: savePassword.visible
                color: loginDialog.colorContext.fg.primary
                font.pixelSize: VLCStyle.fontSize_normal
            }
            Widgets.CheckBoxExt {
                id: savePassword
                visible: root._request.askStore ?? false

                Navigation.upItem: password
                Navigation.downItem: loginButtons
                Keys.priority: Keys.AfterItem
                Keys.onPressed: (event) => Navigation.defaultKeyAction(event)
            }
        }

        footer: FocusScope {
            id: loginButtons
            implicitHeight: VLCStyle.icon_normal + (MainCtx.glassEffects ? VLCStyle.margin_small : 0)

            Rectangle {
                // Terrikon: glass dialogs: transparent footer, space under the buttons
                color: MainCtx.glassEffects ? "transparent" : loginDialog.colorContext.bg.primary
                anchors.fill: parent
                anchors.bottomMargin: MainCtx.glassEffects ? VLCStyle.margin_small : 0

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: VLCStyle.margin_xxsmall
                    anchors.rightMargin: VLCStyle.margin_xxsmall

                    Widgets.TextToolButton {
                        id: loginCancel
                        Layout.fillWidth: true
                        text: qsTr("cancel")

                        Navigation.upItem: savePassword.visible ? savePassword : password
                        Navigation.rightItem: loginOk
                        Keys.priority: Keys.AfterItem
                        Keys.onPressed: (event) => Navigation.defaultKeyAction(event)

                        onClicked: root.dismiss(root._request.token)
                    }

                    Widgets.TextToolButton {
                        id: loginOk
                        Layout.fillWidth: true
                        text: qsTr("Ok")
                        focus: true

                        Navigation.upItem: savePassword.visible ? savePassword : password
                        Navigation.leftItem: loginCancel
                        Keys.priority: Keys.AfterItem
                        Keys.onPressed: (event) => Navigation.defaultKeyAction(event)

                        onClicked: VLCDialogModel.replyLogin(root._request.token, username.text,
                                                             password.text, savePassword.checked)
                    }
                }
            }
        }

    }

    ModalDialog {
        id: progressDialog

        objectName: "coreProgressDialog"
        readonly property string cancelTxt: root._request.cancel ?? ""

        title: root._request.title ?? ""
        width: Math.max(1, root.popupWidth)
        parent: root.popupParent
        popupType: T.Popup.Item
        closePolicy: cancelTxt.length ? T.Popup.CloseOnEscape : T.Popup.NoAutoClose
        onAboutToHide: root.popupHiding(progressDialog)
        onClosed: if (root._popup === null) root._showCompact = false
        rootWindow: root.bgContent

        contentItem:  ColumnLayout {

            Text {
                focus: false
                font.pixelSize: VLCStyle.fontSize_normal
                color: progressDialog.colorContext.fg.primary
                Layout.fillWidth: true
                text: root._request.text ?? ""
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
            }

            Widgets.ProgressBarExt {
                Layout.fillWidth:true

                from: 0.0
                to: 1.0

                indeterminate: root._request.indeterminate ?? false
                value: root._request.position ?? 0
            }
        }


        footer: FocusScope {
            focus: true
            implicitHeight: VLCStyle.icon_normal + (MainCtx.glassEffects ? VLCStyle.margin_small : 0)

            Rectangle {
                // Terrikon: glass dialogs: transparent footer, space under the buttons
                color: MainCtx.glassEffects ? "transparent" : progressDialog.colorContext.bg.primary
                anchors.fill: parent
                anchors.bottomMargin: MainCtx.glassEffects ? VLCStyle.margin_small : 0
                anchors.leftMargin: VLCStyle.margin_xxsmall
                anchors.rightMargin: VLCStyle.margin_xxsmall

                Widgets.TextToolButton {
                    anchors.right: parent.right
                    focus: true
                    visible: text !== ""
                    text: progressDialog.cancelTxt
                    objectName: "coreProgressCancel"
                    onClicked: root.dismiss(root._request.token)
                }
            }
        }
    }

    ModalDialog {
        id: questionDialog

        objectName: "coreQuestionDialog"
        title: root._request.title ?? ""
        width: Math.max(1, root.popupWidth)
        parent: root.popupParent
        popupType: T.Popup.Item
        rootWindow: root.bgContent
        onAboutToHide: root.popupHiding(questionDialog)
        onClosed: if (root._popup === null) root._showCompact = false

        contentItem: Text {
            focus: false
            text: root._request.text ?? ""
            textFormat: Text.PlainText
            font.pixelSize: VLCStyle.fontSize_normal
            color: questionDialog.colorContext.fg.primary
            wrapMode: Text.Wrap
        }

        footer: FocusScope {
            focus: true
            id: questionButtons
            implicitHeight: VLCStyle.icon_normal + (MainCtx.glassEffects ? VLCStyle.margin_small : 0)

            Rectangle {
                // Terrikon: glass dialogs: transparent footer, space under the buttons
                color: MainCtx.glassEffects ? "transparent" : questionDialog.colorContext.bg.primary
                anchors.fill: parent
                anchors.bottomMargin: MainCtx.glassEffects ? VLCStyle.margin_small : 0
                anchors.leftMargin: VLCStyle.margin_xxsmall
                anchors.rightMargin: VLCStyle.margin_xxsmall

                RowLayout {
                    anchors.fill: parent

                    Widgets.TextToolButton {
                        id: cancel

                        focus: true
                        text: root._request.cancel ?? ""
                        visible: text !== ""

                        Layout.fillWidth: true

                        Navigation.rightItem: action1
                        Keys.priority: Keys.AfterItem
                        Keys.onPressed: (event) => Navigation.defaultKeyAction(event)

                        onClicked: root.dismiss(root._request.token)
                    }

                    Widgets.TextToolButton {
                        id: action1

                        text: root._request.action1 ?? ""
                        visible: text !== ""

                        Layout.fillWidth: true

                        Navigation.leftItem: cancel
                        Navigation.rightItem: action2
                        Keys.priority: Keys.AfterItem
                        Keys.onPressed: (event) => Navigation.defaultKeyAction(event)

                        onClicked: VLCDialogModel.replyQuestion(root._request.token, 1)
                    }

                    Widgets.TextToolButton {
                        id: action2
                        text: root._request.action2 ?? ""
                        visible: text !== ""

                        Layout.fillWidth: true

                        Navigation.leftItem: action1
                        Keys.priority: Keys.AfterItem
                        Keys.onPressed: (event) => Navigation.defaultKeyAction(event)

                        onClicked: VLCDialogModel.replyQuestion(root._request.token, 2)
                    }
                }
            }
        }
    }

    CustomDialog {
        id: customDialog
        rootWindow: root.bgContent
        onAboutToHide: restoreFocus()
    }

    Loader {
        id: toolbarEditorDialogLoader
        active: false
        source: "qrc:///qt/qml/VLC/Dialogs/ToolbarEditorDialog.qml"

        Connections {
            target: DialogsProvider

            function onShowToolbarEditorDialog() {
                toolbarEditorDialogLoader.active = true
                toolbarEditorDialogLoader.item.open()
            }
        }
    }
}
