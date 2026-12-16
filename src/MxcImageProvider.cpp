// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MxcImageProvider.h"

#include <optional>

#include <mtx/common.hpp>
#include <mtxclient/crypto/client.hpp>

#include <QBuffer>
#include <QByteArray>
#include <QCache>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrlQuery>

#include <cmath>

#include "Logging.h"
#include "MatrixClient.h"
#include "MediaFileUtils.h"
#include "MediaUrlUtils.h"
#include "Utils.h"

namespace {
std::optional<mtx::crypto::EncryptedFile>
toEncryptedFile(const media_url::ImageEncryption &info)
{
    mtx::crypto::EncryptedFile file;
    file.url              = info.url.toStdString();
    file.v                = "v2";
    file.key.kty          = "oct";
    file.key.alg          = "A256CTR";
    file.key.k            = info.key.toStdString();
    file.key.key_ops      = {"encrypt", "decrypt"};
    file.key.ext          = true;
    file.iv               = info.iv.toStdString();
    file.hashes["sha256"] = info.hash.toStdString();
    return file;
}

QString
encodeMxcComponent(QStringView value)
{
    constexpr char hex[] = "0123456789ABCDEF";
    QByteArray encoded;
    encoded.reserve(value.size());
    for (const auto c : value) {
        const auto u = c.unicode();
        if ((u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') ||
            u == '-' || u == '.' || u == '_' || u == '~') {
            encoded.append(static_cast<char>(u));
        } else {
            encoded.append('%');
            encoded.append(hex[(u >> 4) & 0xF]);
            encoded.append(hex[u & 0xF]);
        }
    }
    return QString::fromLatin1(encoded);
}

class MxcImageErrorResponse final : public QQuickImageResponse
{
public:
    explicit MxcImageErrorResponse(QString error)
      : m_error(std::move(error))
    {
        QTimer::singleShot(0, this, [this] { emit finished(); });
    }

    QQuickTextureFactory *textureFactory() const override { return nullptr; }
    QString errorString() const override { return m_error; }

private:
    QString m_error;
};
}

MxcImageProvider::MxcImageProvider()
  : QQuickAsyncImageProvider()
{
    auto timer = new QTimer(this);
    timer->setInterval(std::chrono::hours(1));
    connect(timer, &QTimer::timeout, this, [] {
        QThreadPool::globalInstance()->start([] {
            nhlog::net()->debug("Running media purge");
            QDir dir(media_files::mediaCacheDirectory(
                       QStandardPaths::writableLocation(QStandardPaths::CacheLocation)),
                     "",
                     QDir::SortFlags(QDir::Name | QDir::IgnoreCase),
                     QDir::Filter::Writable | QDir::Filter::NoDotAndDotDot | QDir::Filter::Files |
                       QDir::Filter::Dirs);

            auto handleFile = [](const QFileInfo &fileInfo) {
                if (fileInfo.fileTime(QFile::FileTime::FileAccessTime)
                      .daysTo(QDateTime::currentDateTime()) > 14) {
                    if (QFile::remove(fileInfo.absoluteFilePath()))
                        nhlog::net()->debug("Deleted stale media '{}'",
                                            fileInfo.absoluteFilePath().toStdString());
                    else
                        nhlog::net()->warn("Failed to delete stale media '{}'",
                                           fileInfo.absoluteFilePath().toStdString());
                }
            };

            auto files = dir.entryInfoList();
            for (const auto &fileInfo : std::as_const(files)) {
                if (fileInfo.isDir()) {
                    // handle one level of legacy directories
                    auto nestedDir = QDir(fileInfo.absoluteFilePath(),
                                          "",
                                          QDir::SortFlags(QDir::Name | QDir::IgnoreCase),
                                          QDir::Filter::Writable | QDir::Filter::NoDotAndDotDot |
                                            QDir::Filter::Files)
                                       .entryInfoList();
                    for (const auto &nestedFile : std::as_const(nestedDir)) {
                        handleFile(nestedFile);
                    }
                } else {
                    handleFile(fileInfo);
                }
            }
        });
    });
    timer->start();
}

QQuickImageResponse *
MxcImageProvider::requestImageResponse(const QString &id, const QSize &requestedSize)
{
    bool crop     = true;
    double radius = 0;
    auto size     = requestedSize;
    std::optional<mtx::crypto::EncryptedFile> encryptionInfo;

    if (requestedSize.width() == 0 && requestedSize.height() == 0)
        size = QSize();

    const auto request = media_url::parseImageProviderId(id);
    if (!request) {
        nhlog::ui()->warn("Rejecting invalid image request {}", id.toStdString());
        return new MxcImageErrorResponse(QStringLiteral("Invalid image URL"));
    }

    const auto &id_       = request->mxcUrl;
    const auto queryItems = QUrlQuery(request->query).queryItems(QUrl::FullyEncoded);
    for (const auto &item : queryItems) {
        const auto &key   = item.first;
        const auto &value = item.second;
        if (key == QLatin1String("scale")) {
            if (value.isEmpty())
                crop = false;
        } else if (key == QLatin1String("radius")) {
            bool ok      = false;
            const auto r = value.toDouble(&ok);
            if (ok && std::isfinite(r) && r >= 0)
                radius = r;
        } else if (key == QLatin1String("height")) {
            bool ok      = false;
            const auto h = value.toInt(&ok);
            if (ok && h > 0) {
                size.setHeight(h);
                size.setWidth(0);
            }
        } else if (key == QLatin1String("enc")) {
            const auto decoded = media_url::decodeImageEncryption(value, id_);
            if (decoded)
                encryptionInfo = toEncryptedFile(*decoded);
            else
                nhlog::ui()->warn("Ignoring invalid encryption info for image {}",
                                  id_.toStdString());
        }
    }

    if (size.width() < 0 || size.height() < 0)
        nhlog::ui()->trace("No source size for image {}", id.toStdString());

    return new MxcImageResponse(
      id_.mid(QStringLiteral("mxc://").size()), crop, radius, size, std::move(encryptionInfo));
}

void
MxcImageRunnable::run()
{
    MxcImageProvider::download(
      m_id,
      m_requestedSize,
      [this](QString id, QSize, QImage image, QString) {
          if (image.isNull()) {
              emit error(QStringLiteral("Failed to download image: %1").arg(id));
          } else {
              emit done(image);
          }
          this->deleteLater();
      },
      m_crop,
      m_radius,
      true,
      std::move(m_encryptionInfo));
}

static QImage
clipRadius(QImage img, double radius)
{
    if (img.isNull() || radius <= 0)
        return img;

    // With relative sizing 100% means half of the shorter side. If the corner
    // radius is below half a pixel, clipping cannot change the result.
    const auto radiusPx = (radius / 100.) * (qMin(img.width(), img.height()) / 2.);
    if (img.width() < 2 || img.height() < 2 || radiusPx < 0.5)
        return img;

    QImage out = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing, true);
    // Keep the pixels inside the rounded rectangle and make everything else
    // transparent in a single pass, instead of clipping and drawing the whole
    // image into a second buffer.
    painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawRoundedRect(out.rect(), radius, radius, Qt::SizeMode::RelativeSize);

    return out;
}

static QImage
scaleToRequestedSize(QImage img, const QSize &requestedSize)
{
    if (img.isNull() || (requestedSize.width() <= 0 && requestedSize.height() <= 0))
        return img;

    if (requestedSize.width() <= 0) {
        if (img.height() <= requestedSize.height())
            return img;
        return img.scaledToHeight(requestedSize.height(), Qt::SmoothTransformation);
    }

    if (requestedSize.height() <= 0) {
        if (img.width() <= requestedSize.width())
            return img;
        return img.scaledToWidth(requestedSize.width(), Qt::SmoothTransformation);
    }

    if (img.width() <= requestedSize.width() && img.height() <= requestedSize.height())
        return img;

    return img.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

static void
possiblyUpdateAccessTime(const QFileInfo &fileInfo)
{
    if (fileInfo.fileTime(QFile::FileTime::FileAccessTime).daysTo(QDateTime::currentDateTime()) >
        7) {
        nhlog::net()->debug("Updating file time for '{}'",
                            fileInfo.absoluteFilePath().toStdString());

        QFile f(fileInfo.absoluteFilePath());

        if (!f.open(QIODevice::ReadWrite) ||
            !f.setFileTime(QDateTime::currentDateTime(), QFile::FileTime::FileAccessTime)) {
            nhlog::net()->warn("Failed to update filetime for '{}'",
                               fileInfo.absoluteFilePath().toStdString());
        }
    }
}

void
MxcImageProvider::download(const QString &id,
                           const QSize &requestedSize,
                           std::function<void(QString, QSize, QImage, QString)> then,
                           bool crop,
                           double radius,
                           bool allowThumbnail,
                           std::optional<mtx::crypto::EncryptedFile> encryptionInfo)
{
    if (id.isEmpty()) {
        nhlog::net()->warn("Attempted to download image with empty ID");
        then(id, QSize{}, QImage{}, QString{});
        return;
    }

    const auto parsedId = media_url::parseMxcUri(QStringLiteral("mxc://") + id);
    if (!parsedId) {
        nhlog::net()->warn("Refusing to download image with invalid mxc ID '{}'", id.toStdString());
        then(id, QSize{}, QImage{}, QString{});
        return;
    }

    bool cropLocally = false;
    if (crop && requestedSize.width() > 96) {
        crop        = false;
        cropLocally = true;
    }

    nhlog::ui()->debug("Loading image {} at {}x{} (crop={}, radius={}, encrypted={})",
                       id.toStdString(),
                       requestedSize.width(),
                       requestedSize.height(),
                       crop,
                       radius,
                       encryptionInfo.has_value());

    const auto cacheKey = media_files::mxcCacheKey(parsedId->server, parsedId->mediaId);
    const auto cacheDir = media_files::mediaCacheDirectory(
      QStandardPaths::writableLocation(QStandardPaths::CacheLocation));

    if (allowThumbnail && requestedSize.width() > 0 && requestedSize.height() > 0 &&
        !encryptionInfo
        // Protect against synapse not following the spec:
        // https://github.com/matrix-org/synapse/issues/5302
        && requestedSize.height() <= 600 && requestedSize.width() <= 800) {
        QString fileName = QStringLiteral("%1_%2x%3_%4_radius%5")
                             .arg(cacheKey)
                             .arg(requestedSize.width())
                             .arg(requestedSize.height())
                             .arg(crop ? "crop" : "scale")
                             .arg(radius);
        QFileInfo fileInfo(cacheDir, fileName);
        if (!media_files::ensurePrivateDirectory(fileInfo.absolutePath())) {
            nhlog::net()->warn("Failed to prepare private media cache directory {}",
                               fileInfo.absolutePath().toStdString());
            then(id, QSize{}, QImage{}, QString{});
            return;
        }

        if (fileInfo.exists()) {
            const auto cached = media_files::readPrivateFile(fileInfo.absoluteFilePath());
            QImage image      = cached ? utils::readImage(*cached) : QImage{};
            if (!image.isNull()) {
                possiblyUpdateAccessTime(fileInfo);

                image =
                  image.scaled(requestedSize,
                               cropLocally ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio,
                               Qt::SmoothTransformation);
                if (cropLocally) {
                    image = image.copy((image.width() - requestedSize.width()) / 2,
                                       (image.height() - requestedSize.height()) / 2,
                                       requestedSize.width(),
                                       requestedSize.height());
                }

                if (radius != 0) {
                    image = clipRadius(std::move(image), radius);
                }

                if (!image.isNull()) {
                    then(id, requestedSize, image, fileInfo.absoluteFilePath());
                    return;
                }
            }
            QFile::remove(fileInfo.absoluteFilePath());
        }

        mtx::http::ThumbOpts opts;
        opts.mxc_url = ("mxc://" + encodeMxcComponent(parsedId->server) + "/" +
                        encodeMxcComponent(parsedId->mediaId))
                         .toStdString();
        opts.width   = static_cast<uint16_t>(requestedSize.width());
        opts.height  = static_cast<uint16_t>(requestedSize.height());
        opts.method  = crop ? "crop" : "scale";
        http::client()->get_thumbnail(
          opts,
          [fileInfo, requestedSize, radius, then, id, crop, cropLocally](
            const std::string &res, mtx::http::RequestErr err) {
              try {
                  if (err || res.empty()) {
                      nhlog::ui()->debug("Thumbnail request failed for {}, falling back to decoded "
                                         "original at {}x{}: {}",
                                         id.toStdString(),
                                         requestedSize.width(),
                                         requestedSize.height(),
                                         err ? err->matrix_error.error : std::string("empty"));
                      // Decode the original at the size we wanted to draw it at
                      // instead of at its full resolution. Never retry the
                      // thumbnail path here or we would recurse forever.
                      download(id, requestedSize, then, crop, radius, false);
                      return;
                  }

                  auto data    = QByteArray(res.data(), (int)res.size());
                  QImage image = utils::readImage(data);
                  if (!image.isNull()) {
                      possiblyUpdateAccessTime(fileInfo);

                      image = image.scaled(requestedSize,
                                           cropLocally ? Qt::KeepAspectRatioByExpanding
                                                       : Qt::KeepAspectRatio,
                                           Qt::SmoothTransformation);
                      if (cropLocally) {
                          image = image.copy((image.width() - requestedSize.width()) / 2,
                                             (image.height() - requestedSize.height()) / 2,
                                             requestedSize.width(),
                                             requestedSize.height());
                      }

                      if (radius != 0) {
                          image = clipRadius(std::move(image), radius);
                      }
                  }
                  image.setText(QStringLiteral("mxc url"), "mxc://" + id);

                  QString cachePath;
                  QByteArray png;
                  QBuffer pngBuffer(&png);
                  if (!image.isNull() && pngBuffer.open(QIODevice::WriteOnly) &&
                      image.save(&pngBuffer, "PNG") &&
                      media_files::writePrivateFile(fileInfo.absoluteFilePath(), png)) {
                      utils::markFileAsFromWeb(fileInfo.absoluteFilePath());
                      cachePath = fileInfo.absoluteFilePath();
                      nhlog::ui()->debug("Wrote: {}", fileInfo.absoluteFilePath().toStdString());
                  } else {
                      QFile::remove(fileInfo.absoluteFilePath());
                      nhlog::ui()->debug("Failed to write thumbnail: {}",
                                         fileInfo.absoluteFilePath().toStdString());
                  }

                  then(id, requestedSize, image, cachePath);
              } catch (const std::exception &e) {
                  nhlog::net()->error(
                    "Exception while processing thumbnail {}: {}", id.toStdString(), e.what());
                  QFile::remove(fileInfo.absoluteFilePath());
                  then(id, QSize(), QImage{}, QString{});
              }
          },
          false);
    } else {
        try {
            QString fileName = QStringLiteral("%1_radius%2%3")
                                 .arg(cacheKey)
                                 .arg(radius)
                                 .arg(media_files::encryptionCacheSuffix(
                                   encryptionInfo ? &*encryptionInfo : nullptr));

            QFileInfo fileInfo(cacheDir, fileName);
            if (!media_files::ensurePrivateDirectory(fileInfo.absolutePath())) {
                nhlog::net()->warn("Failed to prepare private media cache directory {}",
                                   fileInfo.absolutePath().toStdString());
                then(id, QSize{}, QImage{}, QString{});
                return;
            }

            if (fileInfo.exists()) {
                const auto cached = media_files::readMediaCacheFile(
                  fileInfo.absoluteFilePath(), encryptionInfo ? &*encryptionInfo : nullptr);
                QImage image = cached ? utils::readImage(*cached, requestedSize) : QImage{};
                image        = scaleToRequestedSize(std::move(image), requestedSize);
                if (!image.isNull()) {
                    image.setText(QStringLiteral("mxc url"), "mxc://" + id);
                    possiblyUpdateAccessTime(fileInfo);
                    if (radius != 0) {
                        image = clipRadius(std::move(image), radius);
                    }

                    then(id, requestedSize, image, fileInfo.absoluteFilePath());
                    return;
                }
                QFile::remove(fileInfo.absoluteFilePath());
            }

            http::client()->download(
              "mxc://" + id.toStdString(),
              [fileInfo, requestedSize, then, id, radius, encryptionInfo](
                const std::string &res,
                const std::string &,
                const std::string &originalFilename,
                mtx::http::RequestErr err) {
                  if (err) {
                      nhlog::net()->error("Failed to download {}: {}", id.toStdString(), *err);
                      then(id, QSize(), {}, QLatin1String(""));
                      return;
                  }

                  try {
                      const QByteArray raw(res.data(), static_cast<qsizetype>(res.size()));
                      const auto plain =
                        media_files::decryptMedia(raw, encryptionInfo ? &*encryptionInfo : nullptr);
                      if (!plain) {
                          nhlog::net()->error("Failed to decrypt downloaded media {}",
                                              id.toStdString());
                          QFile::remove(fileInfo.absoluteFilePath());
                          then(id, QSize(), QImage{}, QString{});
                          return;
                      }

                      QImage image = utils::readImage(*plain, requestedSize);
                      image        = scaleToRequestedSize(std::move(image), requestedSize);
                      if (radius != 0) {
                          image = clipRadius(std::move(image), radius);
                      }

                      image.setText(QStringLiteral("original filename"),
                                    QString::fromStdString(originalFilename));
                      image.setText(QStringLiteral("mxc url"), "mxc://" + id);

                      QString cachePath;
                      if (!image.isNull()) {
                          if (media_files::writePrivateFile(fileInfo.absoluteFilePath(), raw)) {
                              utils::markFileAsFromWeb(fileInfo.absoluteFilePath());
                              cachePath = fileInfo.absoluteFilePath();
                          } else {
                              nhlog::net()->warn("Failed to cache media {} at {}",
                                                 id.toStdString(),
                                                 fileInfo.absoluteFilePath().toStdString());
                              QFile::remove(fileInfo.absoluteFilePath());
                          }
                      } else {
                          QFile::remove(fileInfo.absoluteFilePath());
                      }

                      then(id, requestedSize, image, cachePath);
                  } catch (const std::exception &e) {
                      nhlog::net()->error("Exception while processing downloaded media {}: {}",
                                          id.toStdString(),
                                          e.what());
                      QFile::remove(fileInfo.absoluteFilePath());
                      then(id, QSize(), QImage{}, QString{});
                  }
              });
        } catch (std::exception &e) {
            nhlog::net()->error("Exception while downloading media: {}", e.what());
            then(id, QSize(), QImage{}, QString{});
        }
    }
}

#include "moc_MxcImageProvider.cpp"
