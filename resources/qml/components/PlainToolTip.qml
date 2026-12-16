// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls

ToolTip {
    id: control

    contentItem: Text {
        text: control.text
        font: control.font
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: control.palette.toolTipText
    }
}
