// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QTest>

#include "MediaUrlUtils.h"

class MediaUrlUtilsTest : public QObject
{
    Q_OBJECT

private slots:
    void validMxcUri_data();
    void validMxcUri();
    void toImageUrl_data();
    void toImageUrl();
};

void
MediaUrlUtilsTest::validMxcUri_data()
{
    QTest::addColumn<QString>("url");
    QTest::addColumn<bool>("valid");

    QTest::newRow("valid") << QStringLiteral("mxc://example.org/abc123") << true;
    QTest::newRow("with-query") << QStringLiteral("mxc://example.org/abc123?foo=bar") << true;
    QTest::newRow("empty") << QString() << false;
    QTest::newRow("prefix-only") << QStringLiteral("mxc://") << false;
    QTest::newRow("prefix-space") << QStringLiteral("mxc://   ") << false;
    QTest::newRow("http") << QStringLiteral("http://example.org/image.png") << false;
    QTest::newRow("https") << QStringLiteral("https://attacker.example/pixel.png") << false;
    QTest::newRow("file") << QStringLiteral("file:///etc/passwd") << false;
    QTest::newRow("data") << QStringLiteral("data:image/png;base64,AAAA") << false;
    QTest::newRow("qrc") << QStringLiteral("qrc:/icons/icons/ui/image.svg") << false;
    QTest::newRow("whitespace") << QStringLiteral("mxc://example.org/foo bar") << false;
    QTest::newRow("control") << QStringLiteral("mxc://example.org/foo\nbar") << false;
}

void
MediaUrlUtilsTest::validMxcUri()
{
    QFETCH(QString, url);
    QFETCH(bool, valid);

    QCOMPARE(media_url::isValidMxcUri(url), valid);
    QCOMPARE(media_url::sanitizeMxcUri(url), valid ? url : QString());
}

void
MediaUrlUtilsTest::toImageUrl_data()
{
    QTest::addColumn<QString>("url");
    QTest::addColumn<QString>("query");
    QTest::addColumn<QString>("expected");

    QTest::newRow("plain") << QStringLiteral("mxc://example.org/abc123") << QString()
                           << QStringLiteral("image://MxcImage/example.org/abc123");
    QTest::newRow("scale") << QStringLiteral("mxc://example.org/abc123") << QStringLiteral("?scale")
                           << QStringLiteral("image://MxcImage/example.org/abc123?scale");
    QTest::newRow("https-rejected")
      << QStringLiteral("https://attacker.example/pixel.png") << QString() << QString();
    QTest::newRow("https-query-rejected") << QStringLiteral("https://attacker.example/pixel.png")
                                          << QStringLiteral("?scale") << QString();
    QTest::newRow("file-rejected")
      << QStringLiteral("file:///etc/passwd") << QString() << QString();
    QTest::newRow("empty") << QString() << QString() << QString();
}

void
MediaUrlUtilsTest::toImageUrl()
{
    QFETCH(QString, url);
    QFETCH(QString, query);
    QFETCH(QString, expected);

    QCOMPARE(media_url::toImageUrl(url, query), expected);
}

QTEST_MAIN(MediaUrlUtilsTest)
#include "tst_mediaurlutils.moc"
