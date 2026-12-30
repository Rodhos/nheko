// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import im.nheko

ApplicationWindow {
    id: logoutRoot

    title: qsTr("Log out")
    modality: Qt.WindowModal
    flags: Qt.Dialog | Qt.WindowCloseButtonHint | Qt.WindowTitleHint
    color: palette.window
    width: 500
    height: content.implicitHeight + 2 * Nheko.paddingMedium + footer.implicitHeight

    Shortcut {
        sequences: [StandardKey.Cancel]
        // We don't want this to steal the focus from other dialogs!
        // Workaround for https://qt-project.atlassian.net/browse/QTBUG-141691
        id: cancelShortcut
        enabled: Nheko.focusWindow == Nheko.findWindow(cancelShortcut)
        onActivated: logoutRoot.close()
    }

    ColumnLayout {
        id: content
        spacing: Nheko.paddingMedium
        anchors.margins: Nheko.paddingMedium
        anchors.fill: parent

        Label {
            text: CallManager.isOnCall ? qsTr("A call is in progress. Log out?") : qsTr("Are you sure you want to log out?")
            color: palette.text
            font.bold: true
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: warningLayout.implicitHeight + 2 * Nheko.paddingMedium
            color: Qt.rgba(Nheko.theme.error.r, Nheko.theme.error.g, Nheko.theme.error.b, 0.08)
            border.color: Nheko.theme.error
            border.width: 1
            radius: 4

            ColumnLayout {
                id: warningLayout
                spacing: Nheko.paddingSmall
                anchors.margins: Nheko.paddingMedium
                anchors.fill: parent

                Label {
                    text: qsTr("Encryption keys will be deleted")
                    color: Nheko.theme.error
                    font.bold: true
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }

                Label {
                    text: qsTr("Logging out deletes all encryption keys stored on this device. If you do not have a backup of those keys, you will lose access to your encrypted messages. You can regain access later only by importing a backup of the keys or by restoring them from an online key backup using your recovery key.")
                    color: palette.text
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                }
            }
        }

        Label {
            text: qsTr("Use \"Export keys\" to save a backup before logging out. You can import it later from Settings → Encryption → Session Keys.")
            color: palette.text
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        CheckBox {
            id: confirmCheckBox
            Layout.fillWidth: true
            padding: 0
            text: qsTr("I understand that I will lose access to my encrypted messages if I do not have a backup of the keys")

            contentItem: Label {
                text: confirmCheckBox.text
                color: palette.text
                wrapMode: Text.Wrap
                leftPadding: confirmCheckBox.indicator.width + confirmCheckBox.spacing
            }
        }
    }

    footer: DialogButtonBox {
        id: buttons

        onAccepted: {
            logoutRoot.close()
            Nheko.logout()
        }
        onRejected: logoutRoot.close()

        Button {
            text: qsTr("Export keys")
            DialogButtonBox.buttonRole: DialogButtonBox.ActionRole
            onClicked: UserSettingsModel.exportSessionKeys()
        }

        Button {
            id: cancelButton
            text: qsTr("Cancel")
            focus: true
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }

        Button {
            id: logoutButton
            text: qsTr("Log out")
            enabled: confirmCheckBox.checked
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
    }
}
