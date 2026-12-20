// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

#include <functional>
#include <optional>

#include <mtx/common.hpp>

#include "MediaFilenameUtils.h"

namespace mtx::events::collections {
struct TimelineEvents;
}

namespace media_actions {
enum class CacheResult
{
    NotMxcUrl,
    InvalidMxcUrl,
    UnsupportedType,
    UnsafeMimeType,
    CacheDirectoryError,
    TempDirectoryError,
    UnsafePath,
    Delivered,
    Started,
};

//! Cache the decrypted attachment of an event in a private temp file.
CacheResult
cacheMedia(const mtx::events::collections::TimelineEvents &event,
           std::optional<media_filename::Kind> kind,
           const std::function<void(const QString &)> &callback,
           const std::function<void()> &failed = {});

enum class OpenDecision
{
    UnsupportedType,
    UnsafeMimeType,
    ConfirmationRequired,
    Allowed,
};

OpenDecision
classifyMediaForOpen(const QString &mimeType, std::optional<media_filename::Kind> kind);

//! Open a cached media file only if it is a regular file inside the private temp dir.
bool
openLocalMediaFile(const QString &filename, const QString &eventId = {});

void
openMediaConfirmed(const mtx::events::collections::TimelineEvents &event,
                   std::optional<media_filename::Kind> kind,
                   const std::function<void(bool)> &done = {});

enum class SaveStatus
{
    Ok,
    InvalidMxcUrl,
    UnsupportedType,
    UnsafeMimeType,
};

struct SavePlan
{
    QString mimeType;
    QString suffix;
    QString safeFilename;
};

SaveStatus
prepareSaveMedia(const mtx::events::collections::TimelineEvents &event,
                 std::optional<media_filename::Kind> kind,
                 SavePlan &plan);

bool
saveMediaToFile(const QString &mxcUrl,
                const std::optional<mtx::crypto::EncryptedFile> &encryptionInfo,
                const QString &filename,
                const std::function<void(bool)> &done = {});
}
