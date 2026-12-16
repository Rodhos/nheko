// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MxcAnimatedImage.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QStandardPaths>
#include <QTimer>

#include "EventAccessors.h"
#include "Logging.h"
#include "MatrixClient.h"
#include "MediaFileUtils.h"
#include "MediaFilenameUtils.h"
#include "MediaUrlUtils.h"
#include "Utils.h"
#include "timeline/TimelineModel.h"

void
MxcAnimatedImage::startDownload()
{
    // Forget the previous event before any early return, otherwise a stale
    // frame can stay visible when switching from an animation to an image.
    movieStartTimer_.stop();
    pendingMovieStart_ = false;
    if (buffer.isOpen()) {
        movie.stop();
        movie.setDevice(nullptr);
        buffer.close();
    }
    setLoaded(false);
    naturalSize_ = {};

    if (animatable_) {
        animatable_ = false;
        emit animatableChanged();
    }

    if (!room_)
        return;
    if (eventId_.isEmpty())
        return;

    auto event = room_->eventById(eventId_);
    if (!event) {
        nhlog::ui()->error("Failed to load media for event {}, event not found.",
                           eventId_.toStdString());
        return;
    }

    QByteArray mimeType = QString::fromStdString(mtx::accessors::mimetype(*event)).toUtf8();

    static const auto formats = QMovie::supportedFormats();
    animatable_               = formats.contains(mimeType.split('/').back());
    if (animatable_)
        emit animatableChanged();

    if (!animatable_)
        return;

    QString mxcUrl = QString::fromStdString(mtx::accessors::url(*event));

    auto encryptionInfo = mtx::accessors::file(*event);

    // If the message is a link to a non mxcUrl, don't download it
    const auto parsedMxc = media_url::parseMxcUri(mxcUrl);
    if (!parsedMxc)
        return;

    const QString suffix = media_filename::safeCacheSuffix(mimeType);

    const auto url              = mxcUrl.toStdString();
    const auto name             = parsedMxc->server + u'/' + parsedMxc->mediaId;
    const auto encryptionSuffix = media_files::encryptionCacheSuffix(
      encryptionInfo ? &*encryptionInfo : nullptr);
    QFileInfo filename(QStringLiteral("%1/media_cache/media/%2%3.%4")
                         .arg(QStandardPaths::writableLocation(QStandardPaths::CacheLocation),
                              QString::fromUtf8(name.toUtf8().toBase64(
                                QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals)),
                              encryptionSuffix,
                              suffix));
    if (QDir::cleanPath(filename.filePath()) != filename.filePath()) {
        nhlog::net()->warn("mxcUrl '{}' is not safe, not downloading file", url);
        return;
    }

    if (!media_files::ensurePrivateDirectory(filename.path())) {
        nhlog::net()->warn("Failed to prepare private media cache directory {}",
                           filename.path().toStdString());
        return;
    }

    QPointer<MxcAnimatedImage> self = this;
    const QString requestedEventId  = eventId_;

    auto decodeData =
      [encryptionInfo](const QByteArray &ba, QByteArray &plain, QSize &naturalSize) -> bool {
        try {
            if (encryptionInfo) {
                std::string temp(ba.constData(), ba.size());
                temp =
                  mtx::crypto::to_string(mtx::crypto::decrypt_file(temp, encryptionInfo.value()));
                plain = QByteArray(temp.data(), static_cast<int>(temp.size()));
            } else {
                plain = ba;
            }

            QBuffer localBuffer(&plain);
            localBuffer.open(QIODevice::ReadOnly);
            QImageReader reader(&localBuffer);
            naturalSize = reader.size();
            return true;
        } catch (const std::exception &e) {
            nhlog::net()->error("Failed to setup animated image buffer: {}", e.what());
            return false;
        }
    };

    auto playData = [self, requestedEventId, mimeType](QByteArray data, QSize naturalSize) {
        utils::runOnGuiThread(
          [self, requestedEventId, mimeType, data = std::move(data), naturalSize] {
              // The item is destroyed on the GUI thread, so this check cannot race.
              if (!self || self->eventId_ != requestedEventId)
                  return;

              self->pendingMovieStart_ = false;
              if (self->buffer.isOpen()) {
                  self->movie.stop();
                  self->movie.setDevice(nullptr);
                  self->buffer.close();
              }
              self->setLoaded(false);
              self->naturalSize_ = naturalSize;

              self->buffer.setData(data);
              self->buffer.open(QIODevice::ReadOnly);
              self->buffer.reset();

              self->movieStartTimer_.stop();
              self->movieMimeType_     = mimeType;
              self->pendingMovieStart_ = true;
              // Wait for the item geometry before handing the buffer to QMovie. If it
              // is still unlaid out, QMovie would decode the first frame at the
              // natural resolution, which can be tens of MB for single-frame images.
              QTimer::singleShot(0, self.data(), [self, requestedEventId] {
                  if (self && self->eventId_ == requestedEventId)
                      self->startMovie();
              });
              // Safety net: if the item never gets a size, start anyway rather than
              // leaving the image invisible forever.
              self->movieStartTimer_.start();
          });
    };

    if (filename.isReadable()) {
        QFile f(filename.filePath());
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray plain;
            QSize naturalSize;
            if (decodeData(f.readAll(), plain, naturalSize)) {
                playData(std::move(plain), naturalSize);
                return;
            }
            f.close();
            QFile::remove(filename.filePath());
        }
    }

    http::client()->download(url,
                             [filename, url, decodeData, playData](const std::string &data,
                                                                   const std::string &,
                                                                   const std::string &,
                                                                   mtx::http::RequestErr err) {
                                 if (err) {
                                     nhlog::net()->warn("failed to retrieve media {}: {} {}",
                                                        url,
                                                        err->matrix_error.error,
                                                        static_cast<int>(err->status_code));
                                     return;
                                 }

                                 try {
                                     QByteArray raw(data.data(), static_cast<int>(data.size()));
                                     QByteArray plain;
                                     QSize naturalSize;
                                     if (!decodeData(raw, plain, naturalSize)) {
                                         QFile::remove(filename.filePath());
                                         return;
                                     }

                                     QFile file(filename.filePath());
                                     if (file.open(QIODevice::WriteOnly)) {
                                         if (file.write(raw) != static_cast<qint64>(raw.size())) {
                                             nhlog::net()->warn("Failed to write {}",
                                                                filename.filePath().toStdString());
                                             file.close();
                                             QFile::remove(filename.filePath());
                                         } else {
                                             file.close();
                                             if (!media_files::restrictFilePermissions(
                                                   filename.filePath())) {
                                                 nhlog::net()->warn(
                                                   "Failed to restrict permissions on {}",
                                                   filename.filePath().toStdString());
                                                 QFile::remove(filename.filePath());
                                             }
                                         }
                                     } else {
                                         nhlog::net()->warn("Failed to write {}: {}",
                                                            filename.filePath().toStdString(),
                                                            file.errorString().toStdString());
                                     }

                                     playData(std::move(plain), naturalSize);
                                 } catch (const std::exception &e) {
                                     nhlog::net()->warn("Error while saving file to: {}", e.what());
                                     QFile::remove(filename.filePath());
                                 }
                             });
}

void
MxcAnimatedImage::startMovie(bool force)
{
    movieStartTimer_.stop();

    if (!pendingMovieStart_ || !buffer.isOpen())
        return;

    // Wait until the item is laid out. Starting earlier makes QMovie decode
    // the first frame at its natural size, which can be tens of MB.
    if (!force && (width() < 1. || height() < 1.))
        return;

    pendingMovieStart_ = false;

    nhlog::ui()->info(
      "Playing movie with size: {}, {}", buffer.bytesAvailable(), buffer.isOpen());
    movie.setFormat(movieMimeType_);
    movie.setDevice(&buffer);

    // Parse the header first so frameRect() is available for formats where
    // QImageReader could not report the natural size.
    const auto frameCount = movie.frameCount();

    const auto sourceSize = naturalSize_.isValid() ? naturalSize_ : movie.frameRect().size();
    if (sourceSize.isValid()) {
        if (width() >= 1. && height() >= 1.) {
            movie.setScaledSize(
              sourceSize.scaled(this->size().toSize(), Qt::KeepAspectRatio));
        } else {
            // Bound the decoded frame when falling back without layout geometry.
            static constexpr QSize maxFallbackSize(1920, 1080);
            const auto targetSize =
              (sourceSize.width() > maxFallbackSize.width() ||
               sourceSize.height() > maxFallbackSize.height())
                ? sourceSize.scaled(maxFallbackSize, Qt::KeepAspectRatio)
                : sourceSize;
            movie.setScaledSize(targetSize);
        }
    }

    const auto frameSize = movie.scaledSize().isValid()
                             ? movie.scaledSize()
                             : (naturalSize_.isValid() ? naturalSize_ : movie.frameRect().size());
    const qint64 decodedBytes = qint64(frameCount) * frameSize.width() * frameSize.height() * 4;
    // CacheAll keeps every decoded frame in RAM. Small animations are
    // cheap to cache, but large GIFs can otherwise use hundreds of MB.
    constexpr qint64 maxCachedAnimationBytes = 16LL * 1024 * 1024;
    const bool cacheAll = frameCount > 1 && frameSize.isValid() && decodedBytes > 0 &&
                          decodedBytes <= maxCachedAnimationBytes;
    movie.setCacheMode(cacheAll ? QMovie::CacheAll : QMovie::CacheNone);
    nhlog::ui()->debug("Animation with {} frames, frame size {}x{}, estimated {} bytes, "
                       "cache mode {}",
                       frameCount,
                       frameSize.width(),
                       frameSize.height(),
                       decodedBytes,
                       movie.cacheMode() == QMovie::CacheAll ? "all" : "none");
    if (play_ && frameCount > 1)
        movie.start();
    else {
        movie.jumpToFrame(0);
        movie.setPaused(true);
    }
    if (!movie.currentImage().isNull())
        setLoaded(true);
    update();
}

void
MxcAnimatedImage::setLoaded(bool value)
{
    if (loaded_ == value)
        return;

    loaded_ = value;
    emit loadedChanged();
}

void
MxcAnimatedImage::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);

    if (pendingMovieStart_ && width() >= 1. && height() >= 1.)
        QTimer::singleShot(0, this, [this] { startMovie(); });

    if (newGeometry.size() != oldGeometry.size()) {
        const auto sourceSize = naturalSize_.isValid() ? naturalSize_ : movie.frameRect().size();
        if (height() != 0 && width() != 0 && sourceSize.isValid()) {
            movie.setScaledSize(sourceSize.scaled(newGeometry.size().toSize(),
                                                  Qt::KeepAspectRatio));
            imageDirty = true;
            update();
        }
    }
}

QSGNode *
MxcAnimatedImage::updatePaintNode(QSGNode *oldNode, QQuickItem::UpdatePaintNodeData *)
{
    if (!imageDirty)
        return oldNode;

    // If the image is offscreen, just return the old node (if it exists) to save on animation CPU
    // use. Don't return null here, or you will never be called again.
    if (clipRect().isEmpty() && oldNode)
        return oldNode;

    imageDirty      = false;
    QSGImageNode *n = static_cast<QSGImageNode *>(oldNode);
    if (!n) {
        n = window()->createImageNode();
        n->setOwnsTexture(true);
        // n->setFlags(QSGNode::OwnedByParent | QSGNode::OwnsGeometry |
        // GSGNode::OwnsMaterial);
        n->setFlags(QSGNode::OwnedByParent);
    }

    auto img = movie.currentImage();
    n->setSourceRect(img.rect());
    if (!img.isNull())
        n->setTexture(window()->createTextureFromImage(std::move(img)));
    else {
        delete n;
        return nullptr;
    }

    QSizeF r = img.size();
    r.scale(size(), Qt::KeepAspectRatio);

    n->setRect((width() - r.width()) / 2, (height() - r.height()) / 2, r.width(), r.height());
    n->setFiltering(QSGTexture::Linear);
    n->setMipmapFiltering(QSGTexture::None);

    return n;
}

#include "moc_MxcAnimatedImage.cpp"
