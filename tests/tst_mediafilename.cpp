// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QtTest>

#include "MediaFilenameUtils.h"

class MediaFilenameTest : public QObject
{
    Q_OBJECT

private slots:
    void normalizeMimeType();
    void safeSuffixFor_data();
    void safeSuffixFor();
    void safeCacheSuffix_data();
    void safeCacheSuffix();
    void requiresExternalOpenConfirmation_data();
    void requiresExternalOpenConfirmation();
};

void
MediaFilenameTest::normalizeMimeType()
{
    QCOMPARE(media_filename::normalizeMimeType(QStringLiteral(" Image/PNG ; charset=utf-8 ")),
             QStringLiteral("image/png"));
    QCOMPARE(media_filename::normalizeMimeType(QStringLiteral("")), QStringLiteral(""));
    QCOMPARE(media_filename::normalizeMimeType(QStringLiteral("application/pdf")),
             QStringLiteral("application/pdf"));
}

void
MediaFilenameTest::safeSuffixFor_data()
{
    QTest::addColumn<QString>("mimeType");
    QTest::addColumn<int>("kind");
    QTest::addColumn<QString>("expected");

    const int image = static_cast<int>(media_filename::Kind::Image);
    const int video = static_cast<int>(media_filename::Kind::Video);
    const int audio = static_cast<int>(media_filename::Kind::Audio);
    const int file  = static_cast<int>(media_filename::Kind::File);

    QTest::newRow("png") << QStringLiteral("image/png") << image << QStringLiteral("png");
    QTest::newRow("jxl") << QStringLiteral("image/jxl") << image << QStringLiteral("jxl");
    QTest::newRow("jpeg-params")
      << QStringLiteral("IMAGE/JPEG; charset=binary") << image << QStringLiteral("jpg");
    QTest::newRow("mp4") << QStringLiteral("video/mp4") << video << QStringLiteral("mp4");
    QTest::newRow("ogg") << QStringLiteral("audio/ogg") << audio << QStringLiteral("ogg");
    QTest::newRow("desktop-as-image")
      << QStringLiteral("application/x-desktop") << image << QString();
    QTest::newRow("shellscript-as-image")
      << QStringLiteral("application/x-shellscript") << image << QString();
    QTest::newRow("exe-as-image")
      << QStringLiteral("application/x-msdownload") << image << QString();
    QTest::newRow("html-as-image") << QStringLiteral("text/html") << image << QString();
    QTest::newRow("svg-as-image") << QStringLiteral("image/svg+xml") << image << QString();
    QTest::newRow("wrong-kind-image-video")
      << QStringLiteral("image/png") << video << QString();
    QTest::newRow("wrong-kind-video-image")
      << QStringLiteral("video/mp4") << image << QString();
    QTest::newRow("pdf-file") << QStringLiteral("application/pdf") << file
                              << QStringLiteral("pdf");
    QTest::newRow("txt-file") << QStringLiteral("text/plain") << file
                              << QStringLiteral("txt");
    QTest::newRow("desktop-file") << QStringLiteral("application/x-desktop") << file
                                  << QStringLiteral("bin");
    QTest::newRow("html-file") << QStringLiteral("text/html") << file
                               << QStringLiteral("bin");
    QTest::newRow("unknown-file") << QStringLiteral("application/x-unknown") << file
                                  << QStringLiteral("bin");
    QTest::newRow("empty-file") << QString() << file << QStringLiteral("bin");
}

void
MediaFilenameTest::safeSuffixFor()
{
    QFETCH(QString, mimeType);
    QFETCH(int, kind);
    QFETCH(QString, expected);

    const auto result =
      media_filename::safeSuffixFor(mimeType, static_cast<media_filename::Kind>(kind));
    if (expected.isEmpty()) {
        QVERIFY(!result.has_value());
    } else {
        QVERIFY(result.has_value());
        QCOMPARE(*result, expected);
    }
}

void
MediaFilenameTest::safeCacheSuffix_data()
{
    QTest::addColumn<QString>("mimeType");
    QTest::addColumn<QString>("expected");

    QTest::newRow("jxl") << QStringLiteral("image/jxl") << QStringLiteral("jxl");
    QTest::newRow("png-params") << QStringLiteral("image/png; foo=bar")
                                << QStringLiteral("png");
    QTest::newRow("pdf") << QStringLiteral("application/pdf") << QStringLiteral("pdf");
    QTest::newRow("desktop") << QStringLiteral("application/x-desktop")
                             << QStringLiteral("bin");
    QTest::newRow("html") << QStringLiteral("text/html") << QStringLiteral("bin");
    QTest::newRow("unknown") << QStringLiteral("application/x-unknown")
                             << QStringLiteral("bin");
    QTest::newRow("empty") << QString() << QStringLiteral("bin");
}

void
MediaFilenameTest::safeCacheSuffix()
{
    QFETCH(QString, mimeType);
    QFETCH(QString, expected);

    QCOMPARE(media_filename::safeCacheSuffix(mimeType), expected);
}

void
MediaFilenameTest::requiresExternalOpenConfirmation_data()
{
    QTest::addColumn<QString>("mimeType");
    QTest::addColumn<int>("kind");
    QTest::addColumn<bool>("expected");

    const int image = static_cast<int>(media_filename::Kind::Image);
    const int video = static_cast<int>(media_filename::Kind::Video);
    const int audio = static_cast<int>(media_filename::Kind::Audio);
    const int file  = static_cast<int>(media_filename::Kind::File);

    QTest::newRow("image") << QStringLiteral("image/png") << image << false;
    QTest::newRow("video") << QStringLiteral("video/mp4") << video << false;
    QTest::newRow("audio") << QStringLiteral("audio/ogg") << audio << false;
    QTest::newRow("file") << QStringLiteral("application/pdf") << file << true;
    QTest::newRow("file-unknown") << QStringLiteral("application/x-unknown") << file << true;
    QTest::newRow("non-media-image-mime") << QStringLiteral("text/html") << image << true;
}

void
MediaFilenameTest::requiresExternalOpenConfirmation()
{
    QFETCH(QString, mimeType);
    QFETCH(int, kind);
    QFETCH(bool, expected);

    QCOMPARE(media_filename::requiresExternalOpenConfirmation(
               mimeType, static_cast<media_filename::Kind>(kind)),
             expected);
}

QTEST_GUILESS_MAIN(MediaFilenameTest)

#include "tst_mediafilename.moc"
