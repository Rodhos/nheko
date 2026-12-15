// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

import Qt.labs.platform 1.1 as P
import QtQuick
import im.nheko

P.MessageDialog {
    id: confirmExternalOpenRoot

    required property string eventId
    property var room

    title: qsTr("Open in external program")
    text: qsTr("This file may contain active or malicious content. Opening it in an external program could execute untrusted code. Are you sure you want to continue?")
    modality: Qt.ApplicationModal
    buttons: P.MessageDialog.Ok | P.MessageDialog.Cancel

    onOkClicked: {
        if (room)
            room.openMediaConfirmed(eventId);
    }
}
