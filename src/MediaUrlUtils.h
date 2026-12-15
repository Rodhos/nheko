// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

namespace media_url {
//! Return true for a non-empty mxc:// URI.
bool
isValidMxcUri(const QString &url);

//! Return the URL if it is a valid mxc:// URI, otherwise an empty string.
QString
sanitizeMxcUri(const QString &url);

//! Build an image://MxcImage/ URL from an mxc:// URI.
//! Returns an empty string for every other scheme.
QString
toImageUrl(const QString &url, const QString &query = {});
}
