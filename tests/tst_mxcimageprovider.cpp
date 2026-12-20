// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUrl>

#include <atomic>
#include <memory>
#include <mutex>

#include "Logging.h"
#include "MediaFileUtils.h"
#include "MediaTestSupport.h"
#include "MediaUrlUtils.h"
#include "MxcImageProvider.h"

using namespace test_media;

namespace {
struct EncryptedPayload
{
    QByteArray ciphertext;
    mtx::crypto::EncryptedFile info;
};

EncryptedPayload
encryptPayload(const QByteArray &plain, const QString &mxcUrl)
{
    auto [cipher, info] = mtx::crypto::encrypt_file(plain.toStdString());
    info.url            = mxcUrl.toStdString();
    const auto raw      = mtx::crypto::to_string(cipher);
    return {QByteArray(raw.data(), static_cast<qsizetype>(raw.size())), info};
}

QString
mxcCacheDirectory()
{
    return media_files::mediaCacheDirectory(
      QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
}

QString
fullImageCachePath(const QString &id, double radius, const mtx::crypto::EncryptedFile *encryption)
{
    const auto parsed = media_url::parseMxcUri(QStringLiteral("mxc://") + id);
    if (!parsed)
        return {};
    return QDir(mxcCacheDirectory())
      .filePath(QStringLiteral("%1_radius%2%3")
                  .arg(media_files::mxcCacheKey(parsed->server, parsed->mediaId))
                  .arg(radius)
                  .arg(media_files::encryptionCacheSuffix(encryption)));
}

struct ImageResult
{
    std::atomic<bool> done{false};
    mutable std::mutex mutex;
    QString id;
    QSize size;
    QImage image;
    QString cachePath;
    int count = 0;

    void set(const QString &newId,
             const QSize &newSize,
             const QImage &newImage,
             const QString &newCachePath)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            id        = newId;
            size      = newSize;
            image     = newImage;
            cachePath = newCachePath;
            ++count;
        }
        done.store(true, std::memory_order_release);
    }

    QImage getImage() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return image;
    }

    QString getCachePath() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return cachePath;
    }

    QString getId() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return id;
    }
};

void
downloadImage(const QString &id,
              const QSize &requestedSize,
              ImageResult &result,
              const std::optional<mtx::crypto::EncryptedFile> &encryption = std::nullopt,
              bool allowThumbnail                                         = true)
{
    MxcImageProvider::download(
      id,
      requestedSize,
      [&result](QString callbackId, QSize size, QImage image, QString cachePath) {
          result.set(callbackId, size, image, cachePath);
      },
      true,
      0.0,
      allowThumbnail,
      encryption);
}

QQuickImageResponse *
requestResponse(MxcImageProvider &provider, const QString &id, const QSize &requestedSize = QSize())
{
    return provider.requestImageResponse(id, requestedSize);
}
}

class MxcImageProviderTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanup();

    void downloadEncryptedUsesFullImageCacheAndReusesOffline();
    void downloadCorruptCacheRemovedAndRetried();
    void downloadWrongKeyOrHashLeavesNoCache();
    void downloadRejectsInvalidId();
    void downloadUnencryptedThumbnailStillWorks();
    void requestImageResponseEncryptedValidAndInvalid();
    void requestImageResponsePortAndIpv6();
};

void
MxcImageProviderTest::initTestCase()
{
    nhlog::init(QString(), QString(), false);
}

void
MxcImageProviderTest::cleanup()
{
    QThreadPool::globalInstance()->waitForDone(5000);
    QCoreApplication::processEvents();
    resetMediaDirectories();
}

void
MxcImageProviderTest::downloadEncryptedUsesFullImageCacheAndReusesOffline()
{
    resetMediaDirectories();

    const QString id     = QStringLiteral("example.org/media1");
    const QString mxcUrl = QStringLiteral("mxc://") + id;
    const QByteArray png = makePng(QColor(Qt::red), QSize(4, 4));
    const auto payload   = encryptPayload(png, mxcUrl);

    FakeMatrixServer server(
      [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "image/png", payload.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    ImageResult result;
    downloadImage(id, QSize(), result, payload.info);
    QTRY_VERIFY_WITH_TIMEOUT(result.done.load(std::memory_order_acquire), 5000);

    const QImage image = result.getImage();
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(4, 4));
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(result.getId(), id);
    QCOMPARE(server.requestCount(), 1);

    const QString cachePath = result.getCachePath();
    QCOMPARE(cachePath, fullImageCachePath(id, 0.0, &payload.info));
    QVERIFY(QFileInfo(cachePath).isFile());
    QCOMPARE(readAll(cachePath), payload.ciphertext);
    QVERIFY(readAll(cachePath) != png);
    QVERIFY(hasOnlyOwnerPermissions(cachePath, false));
    QVERIFY(hasOnlyOwnerPermissions(mxcCacheDirectory(), true));

    const auto targets = server.targets();
    QCOMPARE(targets.size(), 1);
    QVERIFY(targets.first().startsWith("/_matrix/client/v1/media/download/"));
    QVERIFY(!targets.first().contains("/thumbnail/"));

    // Stop the server: the second call must come from the encrypted cache.
    server.close();
    ImageResult cached;
    downloadImage(id, QSize(), cached, payload.info);
    QTRY_VERIFY_WITH_TIMEOUT(cached.done.load(std::memory_order_acquire), 5000);
    const QImage cachedImage = cached.getImage();
    QVERIFY(!cachedImage.isNull());
    QCOMPARE(cachedImage.size(), QSize(4, 4));
    QCOMPARE(cachedImage.pixelColor(0, 0), QColor(Qt::red));
    QCOMPARE(cached.getCachePath(), cachePath);
    QCOMPARE(readAll(cachePath), payload.ciphertext);
    QCOMPARE(server.requestCount(), 1);
}

void
MxcImageProviderTest::downloadCorruptCacheRemovedAndRetried()
{
    resetMediaDirectories();

    const QString id     = QStringLiteral("example.org/corrupt1");
    const QString mxcUrl = QStringLiteral("mxc://") + id;
    const QByteArray png = makePng(QColor(Qt::green), QSize(4, 4));
    const auto payload   = encryptPayload(png, mxcUrl);

    QVERIFY(media_files::ensurePrivateDirectory(mxcCacheDirectory()));
    const QString cachePath = fullImageCachePath(id, 0.0, &payload.info);
    QVERIFY(media_files::writePrivateFile(cachePath, QByteArray("corrupt cache data")));

    FakeMatrixServer server(
      [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "image/png", payload.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    ImageResult result;
    downloadImage(id, QSize(), result, payload.info);
    QTRY_VERIFY_WITH_TIMEOUT(result.done.load(std::memory_order_acquire), 5000);
    QVERIFY(!result.getImage().isNull());
    QCOMPARE(result.getImage().pixelColor(0, 0), QColor(Qt::green));
    QCOMPARE(server.requestCount(), 1);
    QCOMPARE(readAll(cachePath), payload.ciphertext);
    QVERIFY(hasOnlyOwnerPermissions(cachePath, false));
}

void
MxcImageProviderTest::downloadWrongKeyOrHashLeavesNoCache()
{
    resetMediaDirectories();

    const QByteArray png = makePng(QColor(Qt::blue), QSize(4, 4));

    const QString keyId      = QStringLiteral("example.org/wrongkey");
    const QString keyMxc     = QStringLiteral("mxc://") + keyId;
    const auto keyPayload    = encryptPayload(png, keyMxc);
    auto wrongKeyPayload     = encryptPayload(QByteArray("different plaintext"), keyMxc);
    wrongKeyPayload.info.url = keyMxc.toStdString();
    QVERIFY(media_files::encryptionCacheSuffix(&keyPayload.info) !=
            media_files::encryptionCacheSuffix(&wrongKeyPayload.info));

    const QString hashId   = QStringLiteral("example.org/wronghash");
    const QString hashMxc  = QStringLiteral("mxc://") + hashId;
    const auto hashPayload = encryptPayload(png, hashMxc);
    auto wrongHashInfo     = hashPayload.info;
    auto &hashValue        = wrongHashInfo.hashes.at("sha256");
    hashValue[0]           = hashValue[0] == 'A' ? 'B' : 'A';
    QVERIFY(media_files::encryptionCacheSuffix(&hashPayload.info) !=
            media_files::encryptionCacheSuffix(&wrongHashInfo));

    FakeMatrixServer server(
      [&keyPayload, &hashPayload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (!target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{404, "application/json", QByteArray("{}")};
          if (target.contains("wronghash"))
              return HttpResponse{200, "image/png", hashPayload.ciphertext};
          return HttpResponse{200, "image/png", keyPayload.ciphertext};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    ImageResult wrongKey;
    downloadImage(keyId, QSize(), wrongKey, wrongKeyPayload.info);
    QTRY_VERIFY_WITH_TIMEOUT(wrongKey.done.load(std::memory_order_acquire), 5000);
    QVERIFY(wrongKey.getImage().isNull());
    QVERIFY(wrongKey.getCachePath().isEmpty());
    QVERIFY(!QFile::exists(fullImageCachePath(keyId, 0.0, &wrongKeyPayload.info)));

    ImageResult wrongHash;
    downloadImage(hashId, QSize(), wrongHash, wrongHashInfo);
    QTRY_VERIFY_WITH_TIMEOUT(wrongHash.done.load(std::memory_order_acquire), 5000);
    QVERIFY(wrongHash.getImage().isNull());
    QVERIFY(wrongHash.getCachePath().isEmpty());
    QVERIFY(!QFile::exists(fullImageCachePath(hashId, 0.0, &wrongHashInfo)));
    QVERIFY(QDir(mxcCacheDirectory())
              .entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot)
              .isEmpty());
    QCOMPARE(server.requestCount(), 2);
}

void
MxcImageProviderTest::downloadRejectsInvalidId()
{
    resetMediaDirectories();

    FakeMatrixServer server([](const QByteArray &, const QMap<QByteArray, QByteArray> &) {
        return HttpResponse{200, "image/png", QByteArray("unexpected")};
    });
    QVERIFY(server.listen());
    configureClient(server.port());

    ImageResult result;
    downloadImage(QStringLiteral("example.org/.."), QSize(), result);
    QVERIFY(result.done.load(std::memory_order_acquire));
    QVERIFY(result.getImage().isNull());
    QVERIFY(result.getCachePath().isEmpty());
    QCOMPARE(server.requestCount(), 0);

    ImageResult empty;
    downloadImage(QString(), QSize(), empty);
    QVERIFY(empty.done.load(std::memory_order_acquire));
    QVERIFY(empty.getImage().isNull());
    QCOMPARE(server.requestCount(), 0);
}

void
MxcImageProviderTest::downloadUnencryptedThumbnailStillWorks()
{
    resetMediaDirectories();

    const QString id     = QStringLiteral("example.org/plain1");
    const QByteArray png = makePng(QColor(Qt::yellow), QSize(8, 8));

    FakeMatrixServer server([&png](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
        if (target.contains("/media/thumbnail/") || target.contains("/media/download/"))
            return HttpResponse{200, "image/png", png};
        return HttpResponse{404, "application/json", QByteArray("{}")};
    });
    QVERIFY(server.listen());
    configureClient(server.port());

    ImageResult result;
    downloadImage(id, QSize(4, 4), result, std::nullopt, true);
    QTRY_VERIFY_WITH_TIMEOUT(result.done.load(std::memory_order_acquire), 5000);
    const QImage image = result.getImage();
    QVERIFY(!image.isNull());
    QCOMPARE(image.size(), QSize(4, 4));
    QCOMPARE(image.pixelColor(0, 0), QColor(Qt::yellow));

    const QString cachePath = result.getCachePath();
    QVERIFY(!cachePath.isEmpty());
    QCOMPARE(
      QFileInfo(cachePath).fileName(),
      QStringLiteral("%1_4x4_crop_radius0")
        .arg(media_files::mxcCacheKey(QStringLiteral("example.org"), QStringLiteral("plain1"))));
    const QByteArray cached = readAll(cachePath);
    QVERIFY(cached.startsWith(QByteArray("\x89PNG", 4)));
    QVERIFY(!QImage::fromData(cached, "PNG").isNull());
    QVERIFY(hasOnlyOwnerPermissions(cachePath, false));

    const auto targets = server.targets();
    QCOMPARE(targets.size(), 1);
    QVERIFY(targets.first().contains("/media/thumbnail/"));

    server.close();
    ImageResult cachedResult;
    downloadImage(id, QSize(4, 4), cachedResult, std::nullopt, true);
    QTRY_VERIFY_WITH_TIMEOUT(cachedResult.done.load(std::memory_order_acquire), 5000);
    QVERIFY(!cachedResult.getImage().isNull());
    QCOMPARE(cachedResult.getCachePath(), cachePath);
    QCOMPARE(server.requestCount(), 1);
}

void
MxcImageProviderTest::requestImageResponseEncryptedValidAndInvalid()
{
    resetMediaDirectories();

    const QString id     = QStringLiteral("example.org/encimg");
    const QString mxcUrl = QStringLiteral("mxc://") + id;
    const QByteArray png = makePng(QColor(Qt::red), QSize(4, 4));
    const auto payload   = encryptPayload(png, mxcUrl);

    media_url::ImageEncryption enc{
      mxcUrl,
      QString::fromStdString(payload.info.key.k),
      QString::fromStdString(payload.info.iv),
      QString::fromStdString(payload.info.hashes.at("sha256")),
    };
    const QString encoded = media_url::encodeImageEncryption(enc);
    QVERIFY(!encoded.isEmpty());

    FakeMatrixServer server(
      [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "image/png", payload.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    MxcImageProvider provider;
    std::unique_ptr<QQuickImageResponse> response(
      requestResponse(provider, id + QStringLiteral("?enc=") + encoded, QSize(2, 2)));
    QVERIFY(response);
    auto *imageResponse = static_cast<MxcImageResponse *>(response.get());
    QSignalSpy finishedSpy(response.get(), SIGNAL(finished()));
    QTRY_COMPARE_WITH_TIMEOUT(finishedSpy.count(), 1, 5000);
    QVERIFY(imageResponse->m_error.isEmpty());
    QVERIFY(!imageResponse->m_image.isNull());
    QCOMPARE(imageResponse->m_image.size(), QSize(2, 2));
    QCOMPARE(imageResponse->m_image.pixelColor(0, 0), QColor(Qt::red));

    const QString cachePath = fullImageCachePath(id, 0.0, &payload.info);
    QCOMPARE(readAll(cachePath), payload.ciphertext);
    QVERIFY(hasOnlyOwnerPermissions(cachePath, false));
    QCOMPARE(server.requestCount(), 1);
    QVERIFY(server.targets().first().startsWith("/_matrix/client/v1/media/download/"));
    QVERIFY(!server.targets().first().contains("/thumbnail/"));
    response.reset();
    QCoreApplication::processEvents();

    // Syntactically valid but undecodable enc data falls back to the unencrypted path.
    std::unique_ptr<QQuickImageResponse> invalidEnc(
      requestResponse(provider, id + QStringLiteral("?enc=AAAA"), QSize()));
    QVERIFY(invalidEnc);
    auto *invalidEncResponse = static_cast<MxcImageResponse *>(invalidEnc.get());
    QSignalSpy invalidEncSpy(invalidEnc.get(), SIGNAL(finished()));
    QTRY_COMPARE_WITH_TIMEOUT(invalidEncSpy.count(), 1, 5000);
    QVERIFY(invalidEncResponse->m_image.isNull());
    QVERIFY(!invalidEncResponse->m_error.isEmpty());
    QVERIFY(!QFile::exists(fullImageCachePath(id, 0.0, nullptr)));
    invalidEnc.reset();
    QCoreApplication::processEvents();

    // Invalid enc alphabet is rejected before any request.
    const int requestsBefore = server.requestCount();
    std::unique_ptr<QQuickImageResponse> rejected(
      requestResponse(provider, id + QStringLiteral("?enc=!!!!"), QSize()));
    QVERIFY(rejected);
    QSignalSpy rejectedSpy(rejected.get(), SIGNAL(finished()));
    QTRY_COMPARE_WITH_TIMEOUT(rejectedSpy.count(), 1, 5000);
    QCOMPARE(rejected->errorString(), QStringLiteral("Invalid image URL"));
    QCOMPARE(server.requestCount(), requestsBefore);
}

void
MxcImageProviderTest::requestImageResponsePortAndIpv6()
{
    resetMediaDirectories();

    const QList<QPair<QString, QString>> cases{
      {QStringLiteral("example.org:8448"), QStringLiteral("portimg")},
      {QStringLiteral("[2001:db8::1]:8448"), QStringLiteral("ipv6img")},
    };

    for (const auto &[serverName, mediaId] : cases) {
        resetMediaDirectories();
        const QString mxcUrl = QStringLiteral("mxc://") + serverName + QLatin1Char('/') + mediaId;
        const QByteArray png = makePng(QColor(Qt::cyan), QSize(4, 4));
        const auto payload   = encryptPayload(png, mxcUrl);

        media_url::ImageEncryption enc{
          mxcUrl,
          QString::fromStdString(payload.info.key.k),
          QString::fromStdString(payload.info.iv),
          QString::fromStdString(payload.info.hashes.at("sha256")),
        };
        const QString encoded = media_url::encodeImageEncryption(enc);
        QVERIFY(!encoded.isEmpty());

        FakeMatrixServer server(
          [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
              if (target.startsWith("/_matrix/client/v1/media/download/"))
                  return HttpResponse{200, "image/png", payload.ciphertext};
              return HttpResponse{404, "application/json", QByteArray("{}")};
          });
        QVERIFY(server.listen());
        configureClient(server.port());

        MxcImageProvider provider;
        const QString requestId =
          serverName + QLatin1Char('/') + mediaId + QStringLiteral("?enc=") + encoded;
        std::unique_ptr<QQuickImageResponse> response(
          requestResponse(provider, requestId, QSize()));
        QVERIFY(response);
        auto *imageResponse = static_cast<MxcImageResponse *>(response.get());
        QSignalSpy spy(response.get(), SIGNAL(finished()));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        QVERIFY(imageResponse->m_error.isEmpty());
        QVERIFY(!imageResponse->m_image.isNull());
        QCOMPARE(imageResponse->m_image.size(), QSize(4, 4));
        QCOMPARE(imageResponse->m_image.pixelColor(0, 0), QColor(Qt::cyan));
        QCOMPARE(server.requestCount(), 1);

        const QString decodedTarget = QUrl::fromPercentEncoding(server.targets().first());
        QVERIFY(decodedTarget.contains(serverName));
        QVERIFY(decodedTarget.contains(mediaId));

        const QString cachePath =
          fullImageCachePath(serverName + QLatin1Char('/') + mediaId, 0.0, &payload.info);
        QCOMPARE(readAll(cachePath), payload.ciphertext);

        response.reset();
        QCoreApplication::processEvents();

        std::unique_ptr<QQuickImageResponse> invalid(
          requestResponse(provider,
                          serverName + QLatin1Char('/') + mediaId + QStringLiteral("?enc=AAAA"),
                          QSize()));
        QVERIFY(invalid);
        auto *invalidResponse = static_cast<MxcImageResponse *>(invalid.get());
        QSignalSpy invalidSpy(invalid.get(), SIGNAL(finished()));
        QTRY_COMPARE_WITH_TIMEOUT(invalidSpy.count(), 1, 5000);
        QVERIFY(invalidResponse->m_image.isNull());
        QVERIFY(!invalidResponse->m_error.isEmpty());
        invalid.reset();
        QCoreApplication::processEvents();
    }
}

int
main(int argc, char *argv[])
{
    QTemporaryDir base;
    if (!base.isValid())
        return 1;
    const QString runtime = base.filePath(QStringLiteral("runtime"));
    const QString cache   = base.filePath(QStringLiteral("cache"));
    const QString home    = base.filePath(QStringLiteral("home"));
    QDir().mkpath(runtime);
    QDir().mkpath(cache);
    QDir().mkpath(home);
    QFile::setPermissions(runtime,
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    qputenv("XDG_RUNTIME_DIR", runtime.toUtf8());
    qputenv("XDG_CACHE_HOME", cache.toUtf8());
    qputenv("XDG_DATA_HOME", base.filePath(QStringLiteral("data")).toUtf8());
    qputenv("XDG_CONFIG_HOME", base.filePath(QStringLiteral("config")).toUtf8());
    qputenv("HOME", home.toUtf8());
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    MxcImageProviderTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_mxcimageprovider.moc"
