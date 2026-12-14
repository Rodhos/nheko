// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick

Image {
    id: root

    required property string blurhash
    property string fallbackSource
    property string failedHash: ""
    readonly property bool usable: blurhash !== "" && failedHash !== blurhash

    source: usable ? "image://blurhash/" + encodeURIComponent(blurhash) : fallbackSource
    asynchronous: true
    fillMode: Image.PreserveAspectFit

    onStatusChanged: {
        // Invalid blurhashes (from other clients) must not leave a hole.
        if (status === Image.Error && blurhash !== "")
            failedHash = blurhash;
    }
}
