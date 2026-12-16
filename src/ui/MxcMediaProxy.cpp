// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MxcMediaProxy.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QStandardPaths>
#include <QUrl>

#include "ChatPage.h"
#include "EventAccessors.h"
#include "Logging.h"
#include "MatrixClient.h"
#include "MediaFileUtils.h"
#include "MediaFilenameUtils.h"
#include "MediaUrlUtils.h"
#include "Utils.h"
#include "timeline/RoomlistModel.h"
#include "timeline/TimelineModel.h"
#include "timeline/TimelineViewManager.h"

MxcMediaProxy::MxcMediaProxy(QObject *parent)
  : QMediaPlayer(parent)
{
    connect(
      this, &QMediaPlayer::errorOccurred, this, [](QMediaPlayer::Error error, QString errorString) {
          nhlog::ui()->debug("Media player error {} and errorStr {}",
                             static_cast<int>(error),
                             errorString.toStdString());
      });
    connect(
      this, &MxcMediaProxy::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
          nhlog::ui()->info("Media player status {} and error {}",
                            static_cast<int>(status),
                            static_cast<int>(this->error()));
      });
    connect(
      this, &MxcMediaProxy::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState status) {
          // We only set the output when starting the playback because otherwise the audio device
          // lookup takes about 500ms, which causes a lot of stutter...
          if (status == QMediaPlayer::PlayingState && !audioOutput()) {
              nhlog::ui()->debug("Set audio output");
              auto newOut = new QAudioOutput(this);
              newOut->setMuted(muted_);
              newOut->setVolume(QAudio::convertVolume(
                volume_, QAudio::LogarithmicVolumeScale, QAudio::LinearVolumeScale));
              setAudioOutput(newOut);
          }
      });
    connect(this, &MxcMediaProxy::metaDataChanged, [this]() { emit orientationChanged(); });

    connect(ChatPage::instance()->timelineManager()->rooms(),
            &RoomlistModel::currentRoomChanged,
            this,
            &MxcMediaProxy::pause);
}

int
MxcMediaProxy::orientation() const
{
    // nhlog::ui()->debug("metadata: {}",
    // availableMetaData().join(QStringLiteral(",")).toStdString());
    auto orientation = metaData().value(QMediaMetaData::Orientation).toInt();
    nhlog::ui()->debug("Video orientation: {}", orientation);
    return orientation;
}

void
MxcMediaProxy::startDownload(bool onlyCached)
{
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

    QString mxcUrl   = QString::fromStdString(mtx::accessors::url(*event));
    QString mimeType = QString::fromStdString(mtx::accessors::mimetype(*event));

    auto encryptionInfo = mtx::accessors::file(*event);

    // If the message is a link to a non mxcUrl, don't download it
    const auto parsedMxc = media_url::parseMxcUri(mxcUrl);
    if (!parsedMxc)
        return;

    const QString suffix = media_filename::safeCacheSuffix(mimeType);

    const auto url      = mxcUrl.toStdString();
    const auto cacheDir = media_files::mediaCacheDirectory(
      QStandardPaths::writableLocation(QStandardPaths::CacheLocation), QStringLiteral("media"));
    const auto encryptionSuffix =
      media_files::encryptionCacheSuffix(encryptionInfo ? &*encryptionInfo : nullptr);
    QFileInfo filename(
      cacheDir,
      QStringLiteral("%1%2.%3").arg(
        media_files::mxcCacheKey(parsedMxc->server, parsedMxc->mediaId), encryptionSuffix, suffix));
    if (QDir::cleanPath(filename.filePath()) != filename.filePath()) {
        nhlog::net()->warn("mxcUrl '{}' is not safe, not downloading file", url);
        return;
    }

    if (!media_files::ensurePrivateDirectory(filename.path())) {
        nhlog::net()->warn("Failed to prepare private media cache directory {}",
                           filename.path().toStdString());
        return;
    }

    QPointer<MxcMediaProxy> self = this;

    auto decodeData = [encryptionInfo](const QByteArray &ba, QByteArray &plain) -> bool {
        auto decrypted = media_files::decryptMedia(ba, encryptionInfo ? &*encryptionInfo : nullptr);
        if (!decrypted) {
            nhlog::net()->error("Failed to setup media buffer");
            return false;
        }
        plain = std::move(*decrypted);
        return true;
    };

    auto playData = [self, filename](QByteArray data) {
        utils::onGuiThread(self, [filename, data = std::move(data)](MxcMediaProxy *self) {
            self->buffer.setData(data);
            self->buffer.open(QIODevice::ReadOnly);
            self->buffer.reset();

            QTimer::singleShot(0, self, [self, filename] {
                nhlog::ui()->info("Playing buffer with size: {}, {}",
                                  self->buffer.bytesAvailable(),
                                  self->buffer.isOpen());
                self->setSourceDevice(&self->buffer, QUrl(filename.fileName()));
                emit self->loadedChanged();
            });
        })();
    };

    if (filename.exists()) {
        if (const auto raw = media_files::readPrivateFile(filename.filePath())) {
            QByteArray plain;
            if (decodeData(*raw, plain)) {
                playData(std::move(plain));
                return;
            }
        }
        QFile::remove(filename.filePath());
    }

    if (onlyCached)
        return;

    http::client()->download(
      url,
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
              const QByteArray raw(data.data(), static_cast<qsizetype>(data.size()));
              QByteArray plain;
              if (!decodeData(raw, plain)) {
                  QFile::remove(filename.filePath());
                  return;
              }

              if (media_files::writePrivateFile(filename.filePath(), raw)) {
                  utils::markFileAsFromWeb(filename.filePath());
              } else {
                  nhlog::net()->warn("Failed to write {}", filename.filePath().toStdString());
                  QFile::remove(filename.filePath());
              }

              playData(std::move(plain));
          } catch (const std::exception &e) {
              nhlog::net()->warn("Error while saving file to: {}", e.what());
              QFile::remove(filename.filePath());
          }
      });
}

#include "moc_MxcMediaProxy.cpp"
