// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

namespace media_files {
//! Create (once per process) and return a private directory for decrypted media.
QString
privateTempDirectory();

//! Atomically write data with owner-only permissions.
bool
writePrivateFile(const QString &path, const QByteArray &data);

//! Remove decrypted media cached by older versions directly in media_cache/.
void
cleanupLegacyMediaCache(const QString &cacheLocation);
}
