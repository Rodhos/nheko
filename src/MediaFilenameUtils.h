// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

#include <optional>

namespace media_filename {
enum class Kind
{
    Image,
    Video,
    Audio,
    File,
};

//! Normalize a sender-provided mimetype for comparisons.
QString
normalizeMimeType(const QString &mimeType);

//! Return a safe filename suffix derived from an allowlisted mimetype.
//! Image, video and audio messages require a matching allowlisted mimetype.
//! File messages fall back to "bin" for unknown types.
std::optional<QString>
safeSuffixFor(const QString &mimeType, Kind kind);

//! Return a safe filename suffix for internal cache files, falling back to "bin".
QString
safeCacheSuffix(const QString &mimeType);

//! Files and non-media types require explicit user confirmation before opening externally.
bool
requiresExternalOpenConfirmation(const QString &mimeType, Kind kind);
}
