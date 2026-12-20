// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUrl>

#include <atomic>

#include "EventAccessors.h"
#include "Logging.h"
#include "MediaActions.h"
#include "MediaFileUtils.h"
#include "MediaTestSupport.h"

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
encryptedCacheDirectory()
{
    return media_files::mediaCacheDirectory(
      QStandardPaths::writableLocation(QStandardPaths::CacheLocation), QStringLiteral("encrypted"));
}

QString
cachePathFor(const QString &server,
             const QString &mediaId,
             const QString &suffix,
             const mtx::crypto::EncryptedFile *encryption)
{
    return QDir(encryptedCacheDirectory())
      .filePath(QStringLiteral("%1%2.%3").arg(media_files::mxcCacheKey(server, mediaId),
                                              media_files::encryptionCacheSuffix(encryption),
                                              suffix));
}

QString
tempPathFor(const QString &server,
            const QString &mediaId,
            const QString &suffix,
            const mtx::crypto::EncryptedFile *encryption)
{
    return QDir(media_files::privateTempDirectory())
      .filePath(QStringLiteral("%1%2.%3").arg(media_files::mxcCacheKey(server, mediaId),
                                              media_files::encryptionCacheSuffix(encryption),
                                              suffix));
}

QString
downloadTargetFor(const QString &server, const QString &mediaId)
{
    return QStringLiteral("/_matrix/client/v1/media/download/%1/%2")
      .arg(QString::fromLatin1(QUrl::toPercentEncoding(server)),
           QString::fromLatin1(QUrl::toPercentEncoding(mediaId)));
}
}

class MediaActionsTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanup();

    void cacheMediaEncryptedEndToEnd();
    void cacheMediaCorruptCacheRemoved();
    void cacheMediaWrongKeyRemovesCache();
    void cacheMediaRejectsInvalidInputs();
    void cacheMediaIsolatesEncryptionMetadata();

    void openMediaDecisionAndConfirmedOpen();
    void openLocalMediaFileRejectsUnsafePaths();

    void saveMediaPreparationAndWrite();
    void saveMediaFailureLeavesNoPartialFile();

public slots:
    void handleOpenUrl(const QUrl &url) { openedUrls.append(url); }

private:
    QList<QUrl> openedUrls;
};

void
MediaActionsTest::initTestCase()
{
    nhlog::init(QString(), QString(), false);
}

void
MediaActionsTest::cleanup()
{
    QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
    openedUrls.clear();
    QThreadPool::globalInstance()->waitForDone(5000);
    QCoreApplication::processEvents();
    resetMediaDirectories();
}

void
MediaActionsTest::cacheMediaEncryptedEndToEnd()
{
    resetMediaDirectories();

    const QString mxcUrl = QStringLiteral("mxc://example.org/secret1");
    const QByteArray plain("decrypted attachment secret");
    const auto payload = encryptPayload(plain, mxcUrl);
    const auto event   = makeFileEvent(QStringLiteral("$ev1"),
                                       mxcUrl,
                                       QStringLiteral("application/pdf"),
                                       QStringLiteral("doc.pdf"),
                                       payload.info);

    FakeMatrixServer realServer(
      [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "application/pdf", payload.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{\"errcode\":\"M_NOT_FOUND\"}")};
      });
    QVERIFY(realServer.listen());
    configureClient(realServer.port());

    CallbackState delivered;
    std::atomic<bool> failed{false};
    const auto result = media_actions::cacheMedia(
      event,
      media_filename::Kind::File,
      [&delivered](const QString &path) { delivered.setPath(path); },
      [&failed] { failed.store(true, std::memory_order_release); });

    QCOMPARE(result, media_actions::CacheResult::Started);
    QTRY_VERIFY_WITH_TIMEOUT(delivered.called.load(std::memory_order_acquire), 5000);
    QVERIFY(!failed.load(std::memory_order_acquire));
    QCOMPARE(realServer.requestCount(), 1);

    const QString tempPath = delivered.getPath();
    QVERIFY(!tempPath.isEmpty());
    QVERIFY(tempPath.startsWith(media_files::privateTempDirectory() + QLatin1Char('/')));
    QCOMPARE(readAll(tempPath), plain);
    QVERIFY(QFileInfo(tempPath).isFile());
    QVERIFY(!QFileInfo(tempPath).isSymLink());
    QCOMPARE(delivered.getThread(), QGuiApplication::instance()->thread());
    QVERIFY(hasOnlyOwnerPermissions(tempPath, false));
    QVERIFY(hasOnlyOwnerPermissions(media_files::privateTempDirectory(), true));
    QVERIFY(hasOnlyOwnerPermissions(encryptedCacheDirectory(), true));

    const QString cachePath = cachePathFor(QStringLiteral("example.org"),
                                           QStringLiteral("secret1"),
                                           QStringLiteral("pdf"),
                                           &payload.info);
    QCOMPARE(tempPath,
             tempPathFor(QStringLiteral("example.org"),
                         QStringLiteral("secret1"),
                         QStringLiteral("pdf"),
                         &payload.info));
    QVERIFY(QFileInfo(cachePath).isFile());
    QCOMPARE(readAll(cachePath), payload.ciphertext);
    QVERIFY(readAll(cachePath) != plain);
    QVERIFY(hasOnlyOwnerPermissions(cachePath, false));

    const auto targets = realServer.targets();
    QCOMPARE(targets.size(), 1);
    QCOMPARE(QString::fromLatin1(targets.first()),
             downloadTargetFor(QStringLiteral("example.org"), QStringLiteral("secret1")));

    // Temp file already exists: deliver without HTTP or touching the cache.
    CallbackState tempReuse;
    const auto tempResult =
      media_actions::cacheMedia(event,
                                media_filename::Kind::File,
                                [&tempReuse](const QString &path) { tempReuse.setPath(path); });
    QCOMPARE(tempResult, media_actions::CacheResult::Delivered);
    QVERIFY(tempReuse.called.load(std::memory_order_acquire));
    QCOMPARE(tempReuse.getPath(), tempPath);
    QCOMPARE(realServer.requestCount(), 1);

    // Remove the temp file: the encrypted cache is read and decrypted off the GUI thread.
    QVERIFY(QFile::remove(tempPath));
    CallbackState cacheReuse;
    const auto cacheResult =
      media_actions::cacheMedia(event,
                                media_filename::Kind::File,
                                [&cacheReuse](const QString &path) { cacheReuse.setPath(path); });
    QCOMPARE(cacheResult, media_actions::CacheResult::Started);
    QTRY_VERIFY_WITH_TIMEOUT(cacheReuse.called.load(std::memory_order_acquire), 5000);
    QCOMPARE(cacheReuse.getPath(), tempPath);
    QCOMPARE(cacheReuse.getThread(), QGuiApplication::instance()->thread());
    QCOMPARE(readAll(tempPath), plain);
    QCOMPARE(readAll(cachePath), payload.ciphertext);
    QCOMPARE(realServer.requestCount(), 1);
}

void
MediaActionsTest::cacheMediaCorruptCacheRemoved()
{
    resetMediaDirectories();

    const QString mxcUrl = QStringLiteral("mxc://example.org/corrupt1");
    const QByteArray plain("corrupt cache test");
    const auto payload = encryptPayload(plain, mxcUrl);
    const auto event   = makeFileEvent(QStringLiteral("$corrupt"),
                                       mxcUrl,
                                       QStringLiteral("text/plain"),
                                       QStringLiteral("note.txt"),
                                       payload.info);

    QVERIFY(media_files::ensurePrivateDirectory(encryptedCacheDirectory()));
    const QString cachePath = cachePathFor(QStringLiteral("example.org"),
                                           QStringLiteral("corrupt1"),
                                           QStringLiteral("txt"),
                                           &payload.info);
    QVERIFY(media_files::writePrivateFile(cachePath, QByteArray("not a valid ciphertext")));

    FakeMatrixServer server([](const QByteArray &, const QMap<QByteArray, QByteArray> &) {
        return HttpResponse{500, "application/json", QByteArray("{}")};
    });
    QVERIFY(server.listen());
    configureClient(server.port());

    CallbackState delivered;
    std::atomic<bool> failed{false};
    const auto result = media_actions::cacheMedia(
      event,
      media_filename::Kind::File,
      [&delivered](const QString &path) { delivered.setPath(path); },
      [&failed] { failed.store(true, std::memory_order_release); });

    QCOMPARE(result, media_actions::CacheResult::Started);
    QTRY_VERIFY_WITH_TIMEOUT(failed.load(std::memory_order_acquire), 5000);
    QVERIFY(!delivered.called.load(std::memory_order_acquire));
    QVERIFY(!QFile::exists(cachePath));
    QVERIFY(!QFile::exists(tempPathFor(QStringLiteral("example.org"),
                                       QStringLiteral("corrupt1"),
                                       QStringLiteral("txt"),
                                       &payload.info)));
    QCOMPARE(server.requestCount(), 0);

    // A second attempt downloads again now that the corrupt cache entry is gone.
    FakeMatrixServer goodServer(
      [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "text/plain", payload.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(goodServer.listen());
    configureClient(goodServer.port());

    CallbackState retried;
    const auto retryResult =
      media_actions::cacheMedia(event, media_filename::Kind::File, [&retried](const QString &path) {
          retried.setPath(path);
      });
    QCOMPARE(retryResult, media_actions::CacheResult::Started);
    QTRY_VERIFY_WITH_TIMEOUT(retried.called.load(std::memory_order_acquire), 5000);
    QCOMPARE(readAll(retried.getPath()), plain);
    QCOMPARE(goodServer.requestCount(), 1);
}

void
MediaActionsTest::cacheMediaWrongKeyRemovesCache()
{
    resetMediaDirectories();

    const QString mxcUrl = QStringLiteral("mxc://example.org/wrongkey");
    const QByteArray plain("wrong key test");
    const auto payloadA = encryptPayload(plain, mxcUrl);
    auto payloadB       = encryptPayload(QByteArray("other key"), mxcUrl);
    payloadB.info.url   = mxcUrl.toStdString();
    QVERIFY(media_files::encryptionCacheSuffix(&payloadA.info) !=
            media_files::encryptionCacheSuffix(&payloadB.info));

    const auto event = makeFileEvent(QStringLiteral("$wrongkey"),
                                     mxcUrl,
                                     QStringLiteral("text/plain"),
                                     QStringLiteral("secret.txt"),
                                     payloadB.info);

    FakeMatrixServer server(
      [&payloadA](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "text/plain", payloadA.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    CallbackState delivered;
    std::atomic<bool> failed{false};
    const auto result = media_actions::cacheMedia(
      event,
      media_filename::Kind::File,
      [&delivered](const QString &path) { delivered.setPath(path); },
      [&failed] { failed.store(true, std::memory_order_release); });

    QCOMPARE(result, media_actions::CacheResult::Started);
    QTRY_VERIFY_WITH_TIMEOUT(failed.load(std::memory_order_acquire), 5000);
    QVERIFY(!delivered.called.load(std::memory_order_acquire));
    QCOMPARE(server.requestCount(), 1);

    const QString cachePathB = cachePathFor(QStringLiteral("example.org"),
                                            QStringLiteral("wrongkey"),
                                            QStringLiteral("txt"),
                                            &payloadB.info);
    QVERIFY(!QFile::exists(cachePathB));
    QVERIFY(!QFile::exists(tempPathFor(QStringLiteral("example.org"),
                                       QStringLiteral("wrongkey"),
                                       QStringLiteral("txt"),
                                       &payloadB.info)));
    const QDir cacheDir(encryptedCacheDirectory());
    QVERIFY(cacheDir.entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
}

void
MediaActionsTest::cacheMediaRejectsInvalidInputs()
{
    resetMediaDirectories();

    FakeMatrixServer server([](const QByteArray &, const QMap<QByteArray, QByteArray> &) {
        return HttpResponse{200, "application/octet-stream", QByteArray("unexpected")};
    });
    QVERIFY(server.listen());
    configureClient(server.port());

    std::atomic<int> failures{0};
    auto failed   = [&failures] { failures.fetch_add(1, std::memory_order_release); };
    auto callback = [](const QString &) { QFAIL("callback should not be called"); };

    const auto invalidMxc = makeImageEvent(QStringLiteral("$badmxc"),
                                           QStringLiteral("mxc://example.org/.."),
                                           QStringLiteral("image/png"));
    QCOMPARE(media_actions::cacheMedia(invalidMxc, media_filename::Kind::Image, callback, failed),
             media_actions::CacheResult::InvalidMxcUrl);

    const auto unsafeMime = makeImageEvent(QStringLiteral("$badsuffix"),
                                           QStringLiteral("mxc://example.org/badsuffix"),
                                           QStringLiteral("application/x-desktop"));
    QCOMPARE(media_actions::cacheMedia(unsafeMime, media_filename::Kind::Image, callback, failed),
             media_actions::CacheResult::UnsafeMimeType);

    const auto unsupported = makeImageEvent(QStringLiteral("$unsupported"),
                                            QStringLiteral("mxc://example.org/unsupported"),
                                            QStringLiteral("image/png"));
    QCOMPARE(media_actions::cacheMedia(unsupported, std::nullopt, callback, failed),
             media_actions::CacheResult::UnsupportedType);

    const auto nonMxc = makeImageEvent(QStringLiteral("$nonmxc"),
                                       QStringLiteral("https://example.org/image.png"),
                                       QStringLiteral("image/png"));
    QCOMPARE(media_actions::cacheMedia(nonMxc, media_filename::Kind::Image, callback, failed),
             media_actions::CacheResult::NotMxcUrl);

    QTRY_COMPARE_WITH_TIMEOUT(failures.load(std::memory_order_acquire), 4, 1000);
    QCOMPARE(server.requestCount(), 0);
    QVERIFY(!QDir(encryptedCacheDirectory()).exists() ||
            QDir(encryptedCacheDirectory())
              .entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot)
              .isEmpty());
}

void
MediaActionsTest::cacheMediaIsolatesEncryptionMetadata()
{
    resetMediaDirectories();

    const QString mxcUrl = QStringLiteral("mxc://example.org/isolated");
    const QByteArray plainA("plaintext A");
    const QByteArray plainB("plaintext B");
    const auto payloadA = encryptPayload(plainA, mxcUrl);
    const auto payloadB = encryptPayload(plainB, mxcUrl);
    QVERIFY(media_files::encryptionCacheSuffix(&payloadA.info) !=
            media_files::encryptionCacheSuffix(&payloadB.info));

    const auto eventA = makeFileEvent(QStringLiteral("$isoA"),
                                      mxcUrl,
                                      QStringLiteral("text/plain"),
                                      QStringLiteral("a.txt"),
                                      payloadA.info);
    const auto eventB = makeFileEvent(QStringLiteral("$isoB"),
                                      mxcUrl,
                                      QStringLiteral("text/plain"),
                                      QStringLiteral("b.txt"),
                                      payloadB.info);

    int callIndex = 0;
    FakeMatrixServer server([&callIndex, &payloadA, &payloadB](
                              const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
        if (!target.startsWith("/_matrix/client/v1/media/download/"))
            return HttpResponse{404, "application/json", QByteArray("{}")};
        return HttpResponse{
          200, "text/plain", callIndex++ == 0 ? payloadA.ciphertext : payloadB.ciphertext};
    });
    QVERIFY(server.listen());
    configureClient(server.port());

    CallbackState deliveredA;
    const auto resultA =
      media_actions::cacheMedia(eventA,
                                media_filename::Kind::File,
                                [&deliveredA](const QString &path) { deliveredA.setPath(path); });
    QCOMPARE(resultA, media_actions::CacheResult::Started);
    QTRY_VERIFY_WITH_TIMEOUT(deliveredA.called.load(std::memory_order_acquire), 5000);
    QCOMPARE(readAll(deliveredA.getPath()), plainA);

    CallbackState deliveredB;
    const auto resultB =
      media_actions::cacheMedia(eventB,
                                media_filename::Kind::File,
                                [&deliveredB](const QString &path) { deliveredB.setPath(path); });
    QCOMPARE(resultB, media_actions::CacheResult::Started);
    QTRY_VERIFY_WITH_TIMEOUT(deliveredB.called.load(std::memory_order_acquire), 5000);
    QCOMPARE(readAll(deliveredB.getPath()), plainB);

    QCOMPARE(server.requestCount(), 2);
    QVERIFY(deliveredA.getPath() != deliveredB.getPath());

    const QString cacheA = cachePathFor(QStringLiteral("example.org"),
                                        QStringLiteral("isolated"),
                                        QStringLiteral("txt"),
                                        &payloadA.info);
    const QString cacheB = cachePathFor(QStringLiteral("example.org"),
                                        QStringLiteral("isolated"),
                                        QStringLiteral("txt"),
                                        &payloadB.info);
    QVERIFY(cacheA != cacheB);
    QCOMPARE(readAll(cacheA), payloadA.ciphertext);
    QCOMPARE(readAll(cacheB), payloadB.ciphertext);
    QVERIFY(hasOnlyOwnerPermissions(cacheA, false));
    QVERIFY(hasOnlyOwnerPermissions(cacheB, false));
}

void
MediaActionsTest::openMediaDecisionAndConfirmedOpen()
{
    resetMediaDirectories();
    QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "handleOpenUrl");

    QCOMPARE(
      media_actions::classifyMediaForOpen(QStringLiteral("image/png"), media_filename::Kind::Image),
      media_actions::OpenDecision::Allowed);
    QCOMPARE(media_actions::classifyMediaForOpen(QStringLiteral("application/pdf"),
                                                 media_filename::Kind::File),
             media_actions::OpenDecision::ConfirmationRequired);
    QCOMPARE(
      media_actions::classifyMediaForOpen(QStringLiteral("text/plain"), media_filename::Kind::File),
      media_actions::OpenDecision::ConfirmationRequired);
    QCOMPARE(
      media_actions::classifyMediaForOpen(QStringLiteral("text/html"), media_filename::Kind::Image),
      media_actions::OpenDecision::UnsafeMimeType);
    QCOMPARE(media_actions::classifyMediaForOpen(QStringLiteral("image/png"), std::nullopt),
             media_actions::OpenDecision::UnsupportedType);

    const QString mxcUrl = QStringLiteral("mxc://example.org/openimage");
    const QByteArray png = makePng(QColor(Qt::blue), QSize(3, 3));
    const auto payload   = encryptPayload(png, mxcUrl);
    const auto event     = makeImageEvent(QStringLiteral("$open"),
                                          mxcUrl,
                                          QStringLiteral("image/png"),
                                          QStringLiteral("image.png"),
                                          payload.info);

    FakeMatrixServer server(
      [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "image/png", payload.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    std::atomic<int> doneCount{0};
    std::atomic<bool> doneValue{false};
    media_actions::openMediaConfirmed(event, media_filename::Kind::Image, [&](bool ok) {
        doneValue.store(ok, std::memory_order_release);
        doneCount.fetch_add(1, std::memory_order_release);
    });

    QTRY_COMPARE_WITH_TIMEOUT(doneCount.load(std::memory_order_acquire), 1, 5000);
    QVERIFY(doneValue.load(std::memory_order_acquire));
    QTRY_COMPARE_WITH_TIMEOUT(openedUrls.size(), 1, 1000);

    const QString tempPath  = tempPathFor(QStringLiteral("example.org"),
                                          QStringLiteral("openimage"),
                                          QStringLiteral("png"),
                                          &payload.info);
    const QString cachePath = cachePathFor(QStringLiteral("example.org"),
                                           QStringLiteral("openimage"),
                                           QStringLiteral("png"),
                                           &payload.info);
    QCOMPARE(openedUrls.first(), QUrl::fromLocalFile(QFileInfo(tempPath).canonicalFilePath()));
    QVERIFY(openedUrls.first().toLocalFile() != cachePath);
    QCOMPARE(readAll(openedUrls.first().toLocalFile()), png);
    QCOMPARE(readAll(cachePath), payload.ciphertext);
    QCOMPARE(server.requestCount(), 1);

    // A confirmation-required event must not open anything until confirmed.
    openedUrls.clear();
    const auto fileEvent = makeFileEvent(QStringLiteral("$file"),
                                         QStringLiteral("mxc://example.org/file"),
                                         QStringLiteral("text/plain"),
                                         QStringLiteral("note.txt"));
    QCOMPARE(
      media_actions::classifyMediaForOpen(
        QString::fromStdString(mtx::accessors::mimetype(fileEvent)), media_filename::Kind::File),
      media_actions::OpenDecision::ConfirmationRequired);
    QVERIFY(openedUrls.isEmpty());
}

void
MediaActionsTest::openLocalMediaFileRejectsUnsafePaths()
{
    resetMediaDirectories();
    QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "handleOpenUrl");

    QTemporaryDir outside;
    QVERIFY(outside.isValid());
    const QString outsideFile = outside.filePath(QStringLiteral("outside.png"));
    {
        QFile file(outsideFile);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("outside"), 7);
    }

    const QString tempRoot  = media_files::privateTempDirectory();
    const QString validFile = QDir(tempRoot).filePath(QStringLiteral("valid.png"));
    QVERIFY(media_files::writePrivateFile(validFile, QByteArray("inside")));

    QVERIFY(!media_actions::openLocalMediaFile(outsideFile, QStringLiteral("$outside")));
    QVERIFY(!media_actions::openLocalMediaFile(QDir(tempRoot).filePath(QStringLiteral("missing")),
                                               QStringLiteral("$missing")));
    QVERIFY(!media_actions::openLocalMediaFile(tempRoot, QStringLiteral("$dir")));

    const QString outsideLink = QDir(tempRoot).filePath(QStringLiteral("outside-link.png"));
    QVERIFY(QFile::link(outsideFile, outsideLink));
    QVERIFY(!media_actions::openLocalMediaFile(outsideLink, QStringLiteral("$outsideLink")));

    const QString insideLink = QDir(tempRoot).filePath(QStringLiteral("inside-link.png"));
    QVERIFY(QFile::link(validFile, insideLink));
    QVERIFY(!media_actions::openLocalMediaFile(insideLink, QStringLiteral("$insideLink")));
    QVERIFY(openedUrls.isEmpty());

    QVERIFY(media_actions::openLocalMediaFile(validFile, QStringLiteral("$valid")));
    QCOMPARE(openedUrls.size(), 1);
    QCOMPARE(openedUrls.first(), QUrl::fromLocalFile(QFileInfo(validFile).canonicalFilePath()));
}

void
MediaActionsTest::saveMediaPreparationAndWrite()
{
    resetMediaDirectories();

    media_actions::SavePlan plan;
    const auto invalidMxc = makeImageEvent(QStringLiteral("$savemxc"),
                                           QStringLiteral("mxc://example.org/.."),
                                           QStringLiteral("image/png"));
    QCOMPARE(media_actions::prepareSaveMedia(invalidMxc, media_filename::Kind::Image, plan),
             media_actions::SaveStatus::InvalidMxcUrl);

    const auto unsafeMime = makeImageEvent(QStringLiteral("$savemime"),
                                           QStringLiteral("mxc://example.org/savemime"),
                                           QStringLiteral("text/html"));
    QCOMPARE(media_actions::prepareSaveMedia(unsafeMime, media_filename::Kind::Image, plan),
             media_actions::SaveStatus::UnsafeMimeType);

    const auto unsupported = makeImageEvent(QStringLiteral("$savetype"),
                                            QStringLiteral("mxc://example.org/savetype"),
                                            QStringLiteral("image/png"));
    QCOMPARE(media_actions::prepareSaveMedia(unsupported, std::nullopt, plan),
             media_actions::SaveStatus::UnsupportedType);

    const auto dangerousImage = makeImageEvent(QStringLiteral("$safename"),
                                               QStringLiteral("mxc://example.org/safename"),
                                               QStringLiteral("image/png"),
                                               QStringLiteral("../../payload.desktop"));
    QCOMPARE(media_actions::prepareSaveMedia(dangerousImage, media_filename::Kind::Image, plan),
             media_actions::SaveStatus::Ok);
    QCOMPARE(plan.suffix, QStringLiteral("png"));
    QCOMPARE(plan.safeFilename, QStringLiteral("payload.png"));

    const auto dangerousFile = makeFileEvent(QStringLiteral("$safefile"),
                                             QStringLiteral("mxc://example.org/safefile"),
                                             QStringLiteral("text/plain"),
                                             QStringLiteral("../../evil.desktop"));
    QCOMPARE(media_actions::prepareSaveMedia(dangerousFile, media_filename::Kind::File, plan),
             media_actions::SaveStatus::Ok);
    QCOMPARE(plan.suffix, QStringLiteral("txt"));
    QCOMPARE(plan.safeFilename, QStringLiteral("evil.txt"));

    const QString mxcUrl = QStringLiteral("mxc://example.org/save1");
    const QByteArray plain("saved decrypted content");
    const auto payload = encryptPayload(plain, mxcUrl);
    const auto event   = makeFileEvent(QStringLiteral("$save1"),
                                       mxcUrl,
                                       QStringLiteral("text/plain"),
                                       QStringLiteral("saved.txt"),
                                       payload.info);

    FakeMatrixServer server(
      [&payload](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "text/plain", payload.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    QTemporaryDir destinationDir;
    QVERIFY(destinationDir.isValid());
    const QString destination = destinationDir.filePath(QStringLiteral("saved.txt"));

    std::atomic<int> doneCount{0};
    std::atomic<bool> doneValue{false};
    const bool started =
      media_actions::saveMediaToFile(mxcUrl, payload.info, destination, [&](bool ok) {
          doneValue.store(ok, std::memory_order_release);
          doneCount.fetch_add(1, std::memory_order_release);
      });
    QVERIFY(started);
    QTRY_COMPARE_WITH_TIMEOUT(doneCount.load(std::memory_order_acquire), 1, 5000);
    QVERIFY(doneValue.load(std::memory_order_acquire));
    QCOMPARE(readAll(destination), plain);
    QCOMPARE(server.requestCount(), 1);
    QVERIFY(hasOnlyOwnerPermissions(destination, false));

    std::atomic<int> invalidDone{0};
    std::atomic<bool> invalidValue{true};
    QVERIFY(!media_actions::saveMediaToFile(
      QStringLiteral("mxc://example.org/.."), std::nullopt, destination, [&](bool ok) {
          invalidValue.store(ok, std::memory_order_release);
          invalidDone.fetch_add(1, std::memory_order_release);
      }));
    QCOMPARE(invalidDone.load(std::memory_order_acquire), 1);
    QVERIFY(!invalidValue.load(std::memory_order_acquire));
    QCOMPARE(server.requestCount(), 1);
}

void
MediaActionsTest::saveMediaFailureLeavesNoPartialFile()
{
    resetMediaDirectories();

    const QString mxcUrl = QStringLiteral("mxc://example.org/savefail");
    const QByteArray plain("plaintext");
    const auto payloadA = encryptPayload(plain, mxcUrl);
    auto payloadB       = encryptPayload(QByteArray("other key"), mxcUrl);
    payloadB.info.url   = mxcUrl.toStdString();

    FakeMatrixServer server(
      [&payloadA](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "application/octet-stream", payloadA.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(server.listen());
    configureClient(server.port());

    QTemporaryDir destinationDir;
    QVERIFY(destinationDir.isValid());
    const QString destination = destinationDir.filePath(QStringLiteral("failed.bin"));

    // Decryption failure must not create or truncate the destination file.
    QVERIFY(media_files::writePrivateFile(destination, QByteArray("existing")));
    std::atomic<int> decryptDone{0};
    std::atomic<bool> decryptValue{true};
    QVERIFY(media_actions::saveMediaToFile(mxcUrl, payloadB.info, destination, [&](bool ok) {
        decryptValue.store(ok, std::memory_order_release);
        decryptDone.fetch_add(1, std::memory_order_release);
    }));
    QTRY_COMPARE_WITH_TIMEOUT(decryptDone.load(std::memory_order_acquire), 1, 5000);
    QVERIFY(!decryptValue.load(std::memory_order_acquire));
    QCOMPARE(readAll(destination), QByteArray("existing"));

    // Download failure must not leave a partial file behind.
    FakeMatrixServer failingServer([](const QByteArray &, const QMap<QByteArray, QByteArray> &) {
        return HttpResponse{404, "application/json", QByteArray("{\"errcode\":\"M_NOT_FOUND\"}")};
    });
    QVERIFY(failingServer.listen());
    configureClient(failingServer.port());

    const QString missingDestination = destinationDir.filePath(QStringLiteral("missing.bin"));
    std::atomic<int> downloadDone{0};
    std::atomic<bool> downloadValue{true};
    QVERIFY(media_actions::saveMediaToFile(mxcUrl, payloadA.info, missingDestination, [&](bool ok) {
        downloadValue.store(ok, std::memory_order_release);
        downloadDone.fetch_add(1, std::memory_order_release);
    }));
    QTRY_COMPARE_WITH_TIMEOUT(downloadDone.load(std::memory_order_acquire), 1, 5000);
    QVERIFY(!downloadValue.load(std::memory_order_acquire));
    QVERIFY(!QFile::exists(missingDestination));

    // A write failure (missing parent directory) must also fail cleanly.
    FakeMatrixServer goodServer(
      [&payloadA](const QByteArray &target, const QMap<QByteArray, QByteArray> &) {
          if (target.startsWith("/_matrix/client/v1/media/download/"))
              return HttpResponse{200, "application/octet-stream", payloadA.ciphertext};
          return HttpResponse{404, "application/json", QByteArray("{}")};
      });
    QVERIFY(goodServer.listen());
    configureClient(goodServer.port());

    const QString badPath = destinationDir.filePath(QStringLiteral("no-such-dir/file.bin"));
    std::atomic<int> writeDone{0};
    std::atomic<bool> writeValue{true};
    QVERIFY(media_actions::saveMediaToFile(mxcUrl, payloadA.info, badPath, [&](bool ok) {
        writeValue.store(ok, std::memory_order_release);
        writeDone.fetch_add(1, std::memory_order_release);
    }));
    QTRY_COMPARE_WITH_TIMEOUT(writeDone.load(std::memory_order_acquire), 1, 5000);
    QVERIFY(!writeValue.load(std::memory_order_acquire));
    QVERIFY(!QFile::exists(badPath));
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
    MediaActionsTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_mediaactions.moc"
