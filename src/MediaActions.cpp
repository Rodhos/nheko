// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaActions.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>

#include <mtx/events/collections.hpp>

#include "EventAccessors.h"
#include "Logging.h"
#include "MatrixClient.h"
#include "MediaFileUtils.h"
#include "MediaUrlUtils.h"
#include "Utils.h"

namespace media_actions {
namespace {
QString
eventIdString(const mtx::events::collections::TimelineEvents &event)
{
    return QString::fromStdString(mtx::accessors::event_id(event));
}
}

CacheResult
cacheMedia(const mtx::events::collections::TimelineEvents &event,
           std::optional<media_filename::Kind> kind,
           const std::function<void(const QString &)> &callback,
           const std::function<void()> &failed)
{
    auto notifyFailed = [failed] {
        if (!failed)
            return;
        utils::runOnGuiThread([failed] { failed(); });
    };

    const QString eventId = eventIdString(event);
    QString mxcUrl        = QString::fromStdString(mtx::accessors::url(event));
    QString mimeType      = QString::fromStdString(mtx::accessors::mimetype(event));
    auto encryptionInfo   = mtx::accessors::file(event);

    // If the message is a link to a non mxcUrl, don't download it
    if (!mxcUrl.startsWith(QLatin1String("mxc://"))) {
        notifyFailed();
        return CacheResult::NotMxcUrl;
    }
    const auto parsedMxc = media_url::parseMxcUri(mxcUrl);
    if (!parsedMxc) {
        nhlog::net()->warn("Refusing to cache media with invalid mxc URI");
        notifyFailed();
        return CacheResult::InvalidMxcUrl;
    }

    if (!kind) {
        nhlog::net()->warn("Refusing to cache media for event {} with unsupported type",
                           eventId.toStdString());
        notifyFailed();
        return CacheResult::UnsupportedType;
    }

    const auto suffix = media_filename::safeSuffixFor(mimeType, *kind);
    if (!suffix) {
        nhlog::net()->warn("Refusing to open media for event {} with unsafe mimetype '{}'",
                           eventId.toStdString(),
                           mimeType.toStdString());
        notifyFailed();
        return CacheResult::UnsafeMimeType;
    }

    const auto url     = mxcUrl.toStdString();
    const auto encoded = media_files::mxcCacheKey(parsedMxc->server, parsedMxc->mediaId);
    const auto encryptionSuffix =
      media_files::encryptionCacheSuffix(encryptionInfo ? &*encryptionInfo : nullptr);
    const QString cacheDir = media_files::mediaCacheDirectory(
      QStandardPaths::writableLocation(QStandardPaths::CacheLocation), QStringLiteral("encrypted"));
    if (!media_files::ensurePrivateDirectory(cacheDir)) {
        nhlog::net()->warn("Failed to prepare private media cache directory {}",
                           cacheDir.toStdString());
        notifyFailed();
        return CacheResult::CacheDirectoryError;
    }

    const QString tempDir = media_files::privateTempDirectory();
    if (tempDir.isEmpty()) {
        nhlog::net()->warn("Failed to create private media temp directory");
        notifyFailed();
        return CacheResult::TempDirectoryError;
    }

    const auto fileName     = QStringLiteral("%1%2.%3").arg(encoded, encryptionSuffix, *suffix);
    const QString cachePath = QDir(cacheDir).filePath(fileName);
    const QString tempPath  = QDir(tempDir).filePath(fileName);
    if (QDir::cleanPath(cachePath) != cachePath || QDir::cleanPath(tempPath) != tempPath) {
        nhlog::net()->warn("mxcUrl '{}' is not safe, not downloading file", url);
        notifyFailed();
        return CacheResult::UnsafePath;
    }

    auto deliver = [callback](const QString &path) {
        utils::runOnGuiThread([callback, path] {
            if (callback)
                callback(path);
        });
    };

    const QFileInfo tempInfo(tempPath);
    if (tempInfo.exists() && tempInfo.isFile() && !tempInfo.isSymLink() && tempInfo.isReadable()) {
        deliver(tempPath);
        return CacheResult::Delivered;
    }

    auto decryptRaw = [encryptionInfo](const QByteArray &raw) {
        return media_files::decryptMedia(raw, encryptionInfo ? &*encryptionInfo : nullptr);
    };

    auto writeTemp = [](const QByteArray &plain, const QString &path) {
        if (!media_files::writePrivateFile(path, plain))
            return false;
        utils::markFileAsFromWeb(path);
        return true;
    };

    const QFileInfo cacheInfo(cachePath);
    if (cacheInfo.exists() && cacheInfo.isFile() && !cacheInfo.isSymLink() &&
        cacheInfo.isReadable()) {
        QThreadPool::globalInstance()->start(
          [cachePath, tempPath, decryptRaw, writeTemp, deliver, notifyFailed] {
              const auto raw = media_files::readPrivateFile(cachePath);
              if (!raw) {
                  nhlog::net()->warn("Failed to read cached media {}", cachePath.toStdString());
                  QFile::remove(cachePath);
                  notifyFailed();
                  return;
              }
              const auto plain = decryptRaw(*raw);
              if (!plain) {
                  nhlog::ui()->warn("Error while decrypting cached media {}",
                                    cachePath.toStdString());
                  QFile::remove(cachePath);
                  notifyFailed();
                  return;
              }
              if (writeTemp(*plain, tempPath))
                  deliver(tempPath);
              else
                  notifyFailed();
          });
        return CacheResult::Started;
    }
    if (cacheInfo.exists() || cacheInfo.isSymLink())
        QFile::remove(cachePath);

    http::client()->download(
      url,
      [cachePath, tempPath, url, decryptRaw, writeTemp, deliver, notifyFailed](
        const std::string &data,
        const std::string &,
        const std::string &,
        mtx::http::RequestErr err) {
          if (err) {
              nhlog::net()->warn("failed to retrieve image {}: {} {}",
                                 url,
                                 err->matrix_error.error,
                                 static_cast<int>(err->status_code));
              notifyFailed();
              return;
          }

          const QByteArray raw(data.data(), static_cast<qsizetype>(data.size()));
          if (media_files::writePrivateFile(cachePath, raw))
              utils::markFileAsFromWeb(cachePath);
          else
              nhlog::net()->warn("Failed to cache media {} at {}", url, cachePath.toStdString());

          const auto plain = decryptRaw(raw);
          if (!plain) {
              nhlog::ui()->warn("Error while decrypting media {}", url);
              QFile::remove(cachePath);
              notifyFailed();
              return;
          }
          if (writeTemp(*plain, tempPath))
              deliver(tempPath);
          else
              notifyFailed();
      });
    return CacheResult::Started;
}

OpenDecision
classifyMediaForOpen(const QString &mimeType, std::optional<media_filename::Kind> kind)
{
    if (!kind)
        return OpenDecision::UnsupportedType;
    if (!media_filename::safeSuffixFor(mimeType, *kind))
        return OpenDecision::UnsafeMimeType;
    if (media_filename::requiresExternalOpenConfirmation(mimeType, *kind))
        return OpenDecision::ConfirmationRequired;
    return OpenDecision::Allowed;
}

bool
openLocalMediaFile(const QString &filename, const QString &eventId)
{
    const auto tempRoot = media_files::privateTempDirectory();
    if (tempRoot.isEmpty()) {
        nhlog::ui()->warn("Refusing to open media for event {}: private temp directory unavailable",
                          eventId.toStdString());
        return false;
    }

    const QFileInfo info(filename);
    const QString tempDir = QDir(tempRoot).canonicalPath();
    if (!info.exists() || !info.isFile() || info.isSymLink() || tempDir.isEmpty() ||
        !info.canonicalFilePath().startsWith(tempDir + QLatin1Char('/'))) {
        nhlog::ui()->warn("Refusing to open invalid media file for event {}: {}",
                          eventId.toStdString(),
                          filename.toStdString());
        return false;
    }
    return QDesktopServices::openUrl(QUrl::fromLocalFile(info.canonicalFilePath()));
}

void
openMediaConfirmed(const mtx::events::collections::TimelineEvents &event,
                   std::optional<media_filename::Kind> kind,
                   const std::function<void(bool)> &done)
{
    const QString eventId = eventIdString(event);
    cacheMedia(
      event,
      kind,
      [eventId, done](const QString &filename) {
          const bool opened = openLocalMediaFile(filename, eventId);
          if (done)
              done(opened);
      },
      [done] {
          if (done)
              done(false);
      });
}

SaveStatus
prepareSaveMedia(const mtx::events::collections::TimelineEvents &event,
                 std::optional<media_filename::Kind> kind,
                 SavePlan &plan)
{
    const QString eventId = eventIdString(event);
    QString mxcUrl        = QString::fromStdString(mtx::accessors::url(event));
    QString originalName  = QString::fromStdString(mtx::accessors::filename(event));
    QString mimeType      = QString::fromStdString(mtx::accessors::mimetype(event));

    if (!media_url::isValidMxcUri(mxcUrl)) {
        nhlog::net()->warn("Refusing to save media with invalid mxc URI");
        return SaveStatus::InvalidMxcUrl;
    }

    if (!kind) {
        nhlog::net()->warn("Refusing to save media for event {} with unsupported type",
                           eventId.toStdString());
        return SaveStatus::UnsupportedType;
    }

    const auto suffix = media_filename::safeSuffixFor(mimeType, *kind);
    if (!suffix) {
        nhlog::net()->warn("Refusing to save media for event {} with unsafe mimetype '{}'",
                           eventId.toStdString(),
                           mimeType.toStdString());
        return SaveStatus::UnsafeMimeType;
    }

    plan.mimeType     = mimeType;
    plan.suffix       = *suffix;
    plan.safeFilename = media_filename::safeSaveFilename(originalName, *suffix);
    return SaveStatus::Ok;
}

bool
saveMediaToFile(const QString &mxcUrl,
                const std::optional<mtx::crypto::EncryptedFile> &encryptionInfo,
                const QString &filename,
                const std::function<void(bool)> &done)
{
    auto finish = [done](bool ok) {
        if (done)
            done(ok);
    };

    if (filename.isEmpty() || !media_url::isValidMxcUri(mxcUrl)) {
        nhlog::net()->warn("Refusing to save media with invalid mxc URI");
        finish(false);
        return false;
    }

    const auto url = mxcUrl.toStdString();

    http::client()->download(
      url,
      [filename, url, encryptionInfo, finish](const std::string &data,
                                              const std::string &,
                                              const std::string &,
                                              mtx::http::RequestErr err) {
          if (err) {
              nhlog::net()->warn("failed to retrieve image {}: {} {}",
                                 url,
                                 err->matrix_error.error,
                                 static_cast<int>(err->status_code));
              finish(false);
              return;
          }

          try {
              const auto plain =
                media_files::decryptMedia(data, encryptionInfo ? &*encryptionInfo : nullptr);
              if (!plain) {
                  nhlog::ui()->warn("Error while decrypting media to save");
                  finish(false);
                  return;
              }

              if (!media_files::writePrivateFile(filename, *plain)) {
                  nhlog::ui()->warn("Error while saving file to: {}", filename.toStdString());
                  finish(false);
                  return;
              }
              utils::markFileAsFromWeb(filename);
              finish(true);
          } catch (const std::exception &e) {
              nhlog::ui()->warn("Error while saving file to: {}", e.what());
              finish(false);
          }
      });
    return true;
}
}
