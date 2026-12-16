// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QStringView>

#include <optional>

namespace media_url {
//! Parsed components of a Matrix content URI.
struct MxcUri
{
    QString server;
    QString mediaId;
};

//! Encryption fields needed to decrypt a Matrix v2 attachment.
struct ImageEncryption
{
    QString url;
    QString key;
    QString iv;
    QString hash;
};

//! An image provider request split into its mxc URI and query string.
struct ImageProviderRequest
{
    QString mxcUrl;
    QString query;
};

//! Parse a strict mxc://<server>/<media-id> URI.
std::optional<MxcUri>
parseMxcUri(QStringView url);

//! Return true for a valid mxc:// URI.
bool
isValidMxcUri(const QString &url);

//! Return the URL if it is a valid mxc:// URI, otherwise an empty string.
QString
sanitizeMxcUri(const QString &url);

//! Build an image://MxcImage/ URL from an mxc:// URI.
//! Returns an empty string for every other scheme.
QString
toImageUrl(const QString &url, const QString &query = {});

//! Split an image provider ID into a validated mxc URI and its query string.
std::optional<ImageProviderRequest>
parseImageProviderId(QStringView id);

//! Encode attachment encryption data for the image provider query string.
//! Returns an empty string if the data is invalid.
QString
encodeImageEncryption(const ImageEncryption &info);

//! Decode attachment encryption data from an image provider query string.
//! Returns std::nullopt if the data is invalid or does not belong to expectedUrl.
std::optional<ImageEncryption>
decodeImageEncryption(const QString &encoded, const QString &expectedUrl);
}
