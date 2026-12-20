// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QBuffer>
#include <QByteArray>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QImage>
#include <QMap>
#include <QSet>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

#include <mtx/common.hpp>
#include <mtx/events.hpp>
#include <mtx/events/collections.hpp>
#include <mtxclient/crypto/utils.hpp>

#include "MatrixClient.h"
#include "MediaFileUtils.h"

namespace test_media {
struct HttpResponse
{
    int status             = 200;
    QByteArray contentType = QByteArrayLiteral("application/octet-stream");
    QByteArray body;
};

class FakeMatrixServer final : public QObject
{
public:
    using Handler = std::function<HttpResponse(const QByteArray &target,
                                               const QMap<QByteArray, QByteArray> &headers)>;

    explicit FakeMatrixServer(Handler handler)
      : handler_(std::move(handler))
    {
        connect(&server_, &QTcpServer::newConnection, this, [this] { onConnection(); });
    }

    ~FakeMatrixServer() override { close(); }

    bool listen() { return server_.listen(QHostAddress::LocalHost, 0); }

    quint16 port() const { return server_.serverPort(); }

    void close()
    {
        server_.close();
        const auto sockets = sockets_;
        sockets_.clear();
        buffers_.clear();
        for (auto *socket : sockets) {
            socket->abort();
            socket->deleteLater();
        }
    }

    int requestCount() const { return requestCount_.load(std::memory_order_acquire); }

    QList<QByteArray> targets() const
    {
        std::lock_guard<std::mutex> lock(targetsMutex_);
        return targets_;
    }

private:
    void onConnection()
    {
        while (auto *socket = server_.nextPendingConnection()) {
            sockets_.insert(socket);
            connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
                sockets_.remove(socket);
                buffers_.remove(socket);
                socket->deleteLater();
            });
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { readRequest(socket); });
            if (socket->bytesAvailable() > 0)
                readRequest(socket);
        }
    }

    void readRequest(QTcpSocket *socket)
    {
        auto &buffer = buffers_[socket];
        buffer.append(socket->readAll());

        const qsizetype headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0)
            return;

        const QByteArray headerBlock = buffer.left(headerEnd);
        const auto lines             = headerBlock.split('\n');
        if (lines.isEmpty()) {
            socket->abort();
            return;
        }

        const auto requestLine  = lines.first().trimmed().split(' ');
        const QByteArray target = requestLine.size() >= 2 ? requestLine.at(1) : QByteArray();

        QMap<QByteArray, QByteArray> headers;
        for (qsizetype i = 1; i < lines.size(); ++i) {
            const auto line       = lines.at(i).trimmed();
            const qsizetype colon = line.indexOf(':');
            if (colon <= 0)
                continue;
            headers.insert(line.left(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
        }

        const qsizetype contentLength =
          headers.value(QByteArrayLiteral("content-length"), QByteArrayLiteral("0")).toLongLong();
        if (buffer.size() < headerEnd + 4 + contentLength)
            return;

        buffer.clear();
        requestCount_.fetch_add(1, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lock(targetsMutex_);
            targets_.append(target);
        }

        const auto response     = handler_(target, headers);
        const QByteArray reason = response.status == 200   ? QByteArrayLiteral("OK")
                                  : response.status == 404 ? QByteArrayLiteral("Not Found")
                                                           : QByteArrayLiteral("Error");

        QByteArray out;
        out += "HTTP/1.1 " + QByteArray::number(response.status) + ' ' + reason + "\r\n";
        out += "Content-Type: " + response.contentType + "\r\n";
        out += "Content-Length: " + QByteArray::number(response.body.size()) + "\r\n";
        out += "Connection: close\r\n\r\n";
        out += response.body;

        socket->write(out);
        socket->flush();
        socket->disconnectFromHost();
    }

    Handler handler_;
    QTcpServer server_;
    QSet<QTcpSocket *> sockets_;
    QHash<QTcpSocket *, QByteArray> buffers_;
    std::atomic<int> requestCount_{0};
    mutable std::mutex targetsMutex_;
    QList<QByteArray> targets_;
};

inline void
configureClient(quint16 port)
{
    auto *client = http::client();
    client->set_server("http://127.0.0.1");
    client->set_port(port);
    client->set_access_token("test-token");
}

inline bool
hasOnlyOwnerPermissions(const QString &path, bool directory)
{
    const auto permissions = QFile::permissions(path);
    const auto forbidden   = QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                             QFileDevice::ExeGroup | QFileDevice::ReadOther |
                             QFileDevice::WriteOther | QFileDevice::ExeOther;
    if ((permissions & forbidden) != QFileDevice::Permissions{})
        return false;
    if (!permissions.testFlag(QFileDevice::ReadOwner) ||
        !permissions.testFlag(QFileDevice::WriteOwner))
        return false;
    return directory ? permissions.testFlag(QFileDevice::ExeOwner) : true;
}

inline QByteArray
readAll(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

inline QByteArray
makePng(const QColor &color = QColor(Qt::red), const QSize &size = QSize(4, 4))
{
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return png;
}

inline mtx::events::collections::TimelineEvents
makeImageEvent(const QString &eventId,
               const QString &mxcUrl,
               const QString &mimeType = QStringLiteral("image/png"),
               const QString &filename = QStringLiteral("photo.png"),
               const std::optional<mtx::crypto::EncryptedFile> &encryption = std::nullopt)
{
    mtx::events::RoomEvent<mtx::events::msg::Image> event;
    event.type                  = mtx::events::EventType::RoomMessage;
    event.event_id              = eventId.toStdString();
    event.room_id               = "!room:example.org";
    event.sender                = "@alice:example.org";
    event.origin_server_ts      = 1;
    event.content.body          = filename.toStdString();
    event.content.msgtype       = "m.image";
    event.content.info.mimetype = mimeType.toStdString();
    if (encryption) {
        event.content.file = encryption;
        event.content.url.clear();
    } else {
        event.content.url = mxcUrl.toStdString();
    }
    return mtx::events::collections::TimelineEvents{event};
}

inline mtx::events::collections::TimelineEvents
makeFileEvent(const QString &eventId,
              const QString &mxcUrl,
              const QString &mimeType = QStringLiteral("text/plain"),
              const QString &filename = QStringLiteral("document.txt"),
              const std::optional<mtx::crypto::EncryptedFile> &encryption = std::nullopt)
{
    mtx::events::RoomEvent<mtx::events::msg::File> event;
    event.type                  = mtx::events::EventType::RoomMessage;
    event.event_id              = eventId.toStdString();
    event.room_id               = "!room:example.org";
    event.sender                = "@alice:example.org";
    event.origin_server_ts      = 1;
    event.content.body          = filename.toStdString();
    event.content.filename      = filename.toStdString();
    event.content.msgtype       = "m.file";
    event.content.info.mimetype = mimeType.toStdString();
    if (encryption) {
        event.content.file = encryption;
        event.content.url.clear();
    } else {
        event.content.url = mxcUrl.toStdString();
    }
    return mtx::events::collections::TimelineEvents{event};
}

inline mtx::events::collections::TimelineEvents
makeAudioEvent(const QString &eventId,
               const QString &mxcUrl,
               const QString &mimeType = QStringLiteral("audio/ogg"),
               const QString &filename = QStringLiteral("voice.ogg"),
               const std::optional<mtx::crypto::EncryptedFile> &encryption = std::nullopt)
{
    mtx::events::RoomEvent<mtx::events::msg::Audio> event;
    event.type                  = mtx::events::EventType::RoomMessage;
    event.event_id              = eventId.toStdString();
    event.room_id               = "!room:example.org";
    event.sender                = "@alice:example.org";
    event.origin_server_ts      = 1;
    event.content.body          = filename.toStdString();
    event.content.msgtype       = "m.audio";
    event.content.info.mimetype = mimeType.toStdString();
    if (encryption) {
        event.content.file = encryption;
        event.content.url.clear();
    } else {
        event.content.url = mxcUrl.toStdString();
    }
    return mtx::events::collections::TimelineEvents{event};
}

inline mtx::events::collections::TimelineEvents
makeTextEvent(const QString &eventId)
{
    mtx::events::RoomEvent<mtx::events::msg::Text> event;
    event.type             = mtx::events::EventType::RoomMessage;
    event.event_id         = eventId.toStdString();
    event.room_id          = "!room:example.org";
    event.sender           = "@alice:example.org";
    event.origin_server_ts = 1;
    event.content.body     = "hello";
    event.content.msgtype  = "m.text";
    return mtx::events::collections::TimelineEvents{event};
}

inline void
resetMediaDirectories()
{
    const QString cacheRoot = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (!cacheRoot.isEmpty())
        QDir(cacheRoot + QStringLiteral("/media_cache")).removeRecursively();

    const QString tempRoot = media_files::privateTempDirectory();
    if (!tempRoot.isEmpty()) {
        QDir dir(tempRoot);
        const auto entries =
          dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        for (const auto &entry : entries) {
            if (entry.isDir() && !entry.isSymLink())
                QDir(entry.absoluteFilePath()).removeRecursively();
            else
                QFile::remove(entry.absoluteFilePath());
        }
    }
}

struct CallbackState
{
    std::atomic<bool> called{false};
    mutable std::mutex mutex;
    QString path;
    QString error;
    QThread *thread = nullptr;
    QImage image;
    QSize size;
    int count = 0;

    void setPath(const QString &p)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            path   = p;
            thread = QThread::currentThread();
            ++count;
        }
        called.store(true, std::memory_order_release);
    }

    QString getPath() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return path;
    }

    QThread *getThread() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return thread;
    }
};
}
