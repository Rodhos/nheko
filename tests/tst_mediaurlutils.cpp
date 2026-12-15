// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QTest>

#include "MediaUrlUtils.h"

namespace {
QString
encodedBytes(QByteArray bytes, bool urlSafe)
{
    QByteArray::Base64Options options =
      urlSafe ? QByteArray::Base64UrlEncoding : QByteArray::Base64Encoding;
    options |= QByteArray::OmitTrailingEquals;
    return QString::fromLatin1(bytes.toBase64(options));
}
}

class MediaUrlUtilsTest : public QObject
{
    Q_OBJECT

private slots:
    void validMxcUri_data();
    void validMxcUri();
    void toImageUrl_data();
    void toImageUrl();
    void imageEncryptionRoundTrip();
    void imageEncryptionInvalid();
    void decodeImageEncryptionInvalid();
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

void
MediaUrlUtilsTest::imageEncryptionRoundTrip()
{
    const media_url::ImageEncryption info{
      QStringLiteral("mxc://example.org/abc123"),
      encodedBytes(QByteArray(32, '\x11'), true),
      encodedBytes(QByteArray(16, '\x22'), false),
      encodedBytes(QByteArray(32, '\x33'), false),
    };

    const auto encoded = media_url::encodeImageEncryption(info);
    QVERIFY(!encoded.isEmpty());

    const auto decoded =
      media_url::decodeImageEncryption(encoded, QStringLiteral("mxc://example.org/abc123"));
    QVERIFY(decoded.has_value());
    QCOMPARE(decoded->url, info.url);
    QCOMPARE(decoded->key, info.key);
    QCOMPARE(decoded->iv, info.iv);
    QCOMPARE(decoded->hash, info.hash);

    QVERIFY(!media_url::decodeImageEncryption(
               encoded, QStringLiteral("mxc://example.org/other"))
               .has_value());
}

void
MediaUrlUtilsTest::imageEncryptionInvalid()
{
    const QString url = QStringLiteral("mxc://example.org/abc123");
    const QString key = encodedBytes(QByteArray(32, '\x11'), true);
    const QString iv  = encodedBytes(QByteArray(16, '\x22'), false);
    const QString hash = encodedBytes(QByteArray(32, '\x33'), false);

    QVERIFY(media_url::encodeImageEncryption({QStringLiteral("https://example.org/abc"),
                                              key,
                                              iv,
                                              hash})
              .isEmpty());
    QVERIFY(media_url::encodeImageEncryption({url, QStringLiteral("AAAA"), iv, hash}).isEmpty());
    QVERIFY(media_url::encodeImageEncryption({url, key, QStringLiteral("AAAA"), hash}).isEmpty());
    QVERIFY(media_url::encodeImageEncryption({url, key, iv, QStringLiteral("AAAA")}).isEmpty());
    QVERIFY(media_url::encodeImageEncryption({url, key + QStringLiteral("!"), iv, hash}).isEmpty());
    QVERIFY(media_url::encodeImageEncryption({url, key + QStringLiteral("="), iv, hash}).isEmpty());
}

void
MediaUrlUtilsTest::decodeImageEncryptionInvalid()
{
    const QString url = QStringLiteral("mxc://example.org/abc123");

    QVERIFY(!media_url::decodeImageEncryption(QString(), url).has_value());
    QVERIFY(!media_url::decodeImageEncryption(QStringLiteral("!!!!"), url).has_value());
    QVERIFY(!media_url::decodeImageEncryption(QString(5000, QLatin1Char('A')), url).has_value());

    auto encodeJson = [](const QByteArray &json) {
        return QString::fromLatin1(
          json.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
    };

    QVERIFY(!media_url::decodeImageEncryption(encodeJson("{}"), url).has_value());
    QVERIFY(!media_url::decodeImageEncryption(
               encodeJson("{\"url\":\"mxc://example.org/abc123\",\"key\":123,\"iv\":\"x\","
                          "\"hash\":\"y\"}"),
               url)
               .has_value());
    QVERIFY(!media_url::decodeImageEncryption(
               encodeJson("{\"url\":\"mxc://example.org/abc123\",\"key\":\"AAAA\",\"iv\":"
                          "\"AAAA\",\"hash\":\"AAAA\"}"),
               url)
               .has_value());
}

QTEST_MAIN(MediaUrlUtilsTest)
#include "tst_mediaurlutils.moc"
