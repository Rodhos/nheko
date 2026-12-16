// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

#include <optional>
#include <string>

namespace mtx::crypto {
struct EncryptedFile;
}

namespace media_files {
//! Create (once per process) and return a private directory for decrypted media.
QString
privateTempDirectory();

//! Return the media cache directory, optionally with a subdirectory such as "media".
QString
mediaCacheDirectory(const QString &cacheLocation, const QString &subdirectory = {});

//! Return a stable, path-safe cache key for an MXC server/media id pair.
QString
mxcCacheKey(const QString &server, const QString &mediaId);

//! Create path if needed and restrict it to the current user (0700).
bool
ensurePrivateDirectory(const QString &path);

//! Restrict an existing file to the current user (0600).
bool
restrictFilePermissions(const QString &path);

//! Atomically write data with owner-only permissions. The temporary file is
//! restricted before any data is written; the parent directory should already
//! be private (0700).
bool
writePrivateFile(const QString &path, const QByteArray &data);

//! Read a regular, non-symlink file.
std::optional<QByteArray>
readPrivateFile(const QString &path);

//! Decrypt Matrix attachment bytes, or return a copy for unencrypted content.
//! Returns std::nullopt if decryption or validation fails.
std::optional<QByteArray>
decryptMedia(const QByteArray &data, const mtx::crypto::EncryptedFile *encryptionInfo);
std::optional<QByteArray>
decryptMedia(const std::string &data, const mtx::crypto::EncryptedFile *encryptionInfo);

//! Read and decrypt/validate a cached media file.
std::optional<QByteArray>
readMediaCacheFile(const QString &path, const mtx::crypto::EncryptedFile *encryptionInfo);

//! Remove decrypted media cached by older versions directly in media_cache/.
void
cleanupLegacyMediaCache(const QString &cacheLocation);

//! Return a filename suffix that isolates cached files by their encryption metadata.
//! Returns an empty string for unencrypted content.
QString
encryptionCacheSuffix(const mtx::crypto::EncryptedFile *encryptionInfo);
}
