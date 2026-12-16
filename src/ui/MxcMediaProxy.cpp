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

    QPointer<MxcMediaProxy> self = this;

    auto decodeData = [encryptionInfo](const QByteArray &ba, QByteArray &plain) -> bool {
        try {
            if (encryptionInfo) {
                std::string temp(ba.constData(), ba.size());
                temp =
                  mtx::crypto::to_string(mtx::crypto::decrypt_file(temp, encryptionInfo.value()));
                plain = QByteArray(temp.data(), static_cast<int>(temp.size()));
            } else {
                plain = ba;
            }
            return true;
        } catch (const std::exception &e) {
            nhlog::net()->error("Failed to setup media buffer: {}", e.what());
            return false;
        }
    };

    auto playData = [self, filename](QByteArray data) {
        utils::runOnGuiThread([self, filename, data = std::move(data)] {
            // The proxy is destroyed on the GUI thread, so this check cannot race.
            if (!self)
                return;

            self->buffer.setData(data);
            self->buffer.open(QIODevice::ReadOnly);
            self->buffer.reset();

            QTimer::singleShot(0, self.data(), [self, filename] {
                if (!self)
                    return;

                nhlog::ui()->info("Playing buffer with size: {}, {}",
                                  self->buffer.bytesAvailable(),
                                  self->buffer.isOpen());
                self->setSourceDevice(&self->buffer, QUrl(filename.fileName()));
                emit self->loadedChanged();
            });
        });
    };

    if (filename.isReadable()) {
        QFile f(filename.filePath());
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray plain;
            if (decodeData(f.readAll(), plain)) {
                playData(std::move(plain));
                return;
            }
            f.close();
            QFile::remove(filename.filePath());
        }
    }

    if (onlyCached)
        return;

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
                                     if (!decodeData(raw, plain)) {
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

                                     playData(std::move(plain));
                                 } catch (const std::exception &e) {
                                     nhlog::net()->warn("Error while saving file to: {}", e.what());
                                     QFile::remove(filename.filePath());
                                 }
                             });
}

#include "moc_MxcMediaProxy.cpp"
