// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>

#include "MediaFileUtils.h"

namespace {
bool
writeFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write("x", 1) == 1;
}

bool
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
}

class MediaFileUtilsTest : public QObject
{
    Q_OBJECT

private slots:
    void privateTempDirectory();
    void writePrivateFile();
    void writePrivateFileRejectsInvalidPath();
    void cleanupLegacyMediaCache();
};

void
MediaFileUtilsTest::privateTempDirectory()
{
    const QString dir = media_files::privateTempDirectory();
    QVERIFY(!dir.isEmpty());
    QVERIFY(QDir(dir).exists());

#ifndef Q_OS_WIN
    const QString runtimeDir =
      QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!runtimeDir.isEmpty())
        QVERIFY(dir.startsWith(runtimeDir + QLatin1Char('/')));
    QVERIFY(hasOnlyOwnerPermissions(dir, true));
#endif
}

void
MediaFileUtilsTest::writePrivateFile()
{
    QTemporaryDir base;
    QVERIFY(base.isValid());

    const QString path = base.filePath(QStringLiteral("secret.bin"));
    const QByteArray data("decrypted secret");

    QVERIFY(media_files::writePrivateFile(path, data));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), data);

#ifndef Q_OS_WIN
    QVERIFY(hasOnlyOwnerPermissions(path, false));
#endif
}

void
MediaFileUtilsTest::writePrivateFileRejectsInvalidPath()
{
    QTemporaryDir base;
    QVERIFY(base.isValid());

    const QString path = base.filePath(QStringLiteral("missing/secret.bin"));
    QVERIFY(!media_files::writePrivateFile(path, QByteArray("secret")));
    QVERIFY(!QFile::exists(path));
}

void
MediaFileUtilsTest::cleanupLegacyMediaCache()
{
    QTemporaryDir cache;
    QVERIFY(cache.isValid());

    const QDir root(cache.path());
    QVERIFY(root.mkpath(QStringLiteral("media_cache/encrypted")));
    QVERIFY(root.mkpath(QStringLiteral("media_cache/media")));

    const QString legacyJpg = root.filePath(QStringLiteral("media_cache/abc.jpg"));
    const QString legacyDesktop = root.filePath(QStringLiteral("media_cache/abc.desktop"));
    const QString thumbnail =
      root.filePath(QStringLiteral("media_cache/abc_100x100_scale_radius0"));
    const QString encrypted =
      root.filePath(QStringLiteral("media_cache/encrypted/abc.png"));
    const QString media = root.filePath(QStringLiteral("media_cache/media/abc.mp4"));

    QVERIFY(writeFile(legacyJpg));
    QVERIFY(writeFile(legacyDesktop));
    QVERIFY(writeFile(thumbnail));
    QVERIFY(writeFile(encrypted));
    QVERIFY(writeFile(media));

    media_files::cleanupLegacyMediaCache(cache.path());

    QVERIFY(!QFile::exists(legacyJpg));
    QVERIFY(!QFile::exists(legacyDesktop));
    QVERIFY(QFile::exists(thumbnail));
    QVERIFY(QFile::exists(encrypted));
    QVERIFY(QFile::exists(media));
}

int
main(int argc, char *argv[])
{
    QTemporaryDir runtimeDir;
    if (!runtimeDir.isValid())
        return 1;
    qputenv("XDG_RUNTIME_DIR", runtimeDir.path().toUtf8());

    QCoreApplication app(argc, argv);
    MediaFileUtilsTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_mediafileutils.moc"
