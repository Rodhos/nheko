// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

namespace mtx::crypto {
struct EncryptedFile;
}

namespace media_files {
//! Create (once per process) and return a private directory for decrypted media.
QString
privateTempDirectory();

//! Create path if needed and restrict it to the current user (0700).
bool
ensurePrivateDirectory(const QString &path);

//! Restrict an existing file to the current user (0600).
bool
restrictFilePermissions(const QString &path);

//! Atomically write data with owner-only permissions.
bool
writePrivateFile(const QString &path, const QByteArray &data);

//! Remove decrypted media cached by older versions directly in media_cache/.
void
cleanupLegacyMediaCache(const QString &cacheLocation);

//! Return a filename suffix that isolates cached files by their encryption metadata.
//! Returns an empty string for unencrypted content.
QString
encryptionCacheSuffix(const mtx::crypto::EncryptedFile *encryptionInfo);
}
