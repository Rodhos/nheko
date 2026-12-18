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
    void parseMxcUri();
    void toImageUrl_data();
    void toImageUrl();
    void parseImageProviderId_data();
    void parseImageProviderId();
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
    QTest::newRow("valid-port") << QStringLiteral("mxc://example.org:8448/abc123") << true;
    QTest::newRow("valid-ipv6") << QStringLiteral("mxc://[2001:db8::1]:8448/abc123") << true;
    QTest::newRow("valid-chars") << QStringLiteral("mxc://example.org/a-b_c.d~e") << true;
    QTest::newRow("dot-media-id") << QStringLiteral("mxc://example.org/.") << false;
    QTest::newRow("dotdot-media-id") << QStringLiteral("mxc://example.org/..") << false;
    QTest::newRow("long-server") << QStringLiteral("mxc://") + QString(256, QLatin1Char('a')) +
                                         QStringLiteral("/abc123")
                                << false;
    QTest::newRow("long-media-id") << QStringLiteral("mxc://example.org/") +
                                          QString(256, QLatin1Char('a'))
                                   << false;
    QTest::newRow("with-query") << QStringLiteral("mxc://example.org/abc123?foo=bar") << false;
    QTest::newRow("with-fragment") << QStringLiteral("mxc://example.org/abc123#frag") << false;
    QTest::newRow("extra-slash") << QStringLiteral("mxc://example.org/abc123/extra") << false;
    QTest::newRow("double-slash") << QStringLiteral("mxc://example.org//abc123") << false;
    QTest::newRow("empty-server") << QStringLiteral("mxc:///abc123") << false;
    QTest::newRow("empty-media") << QStringLiteral("mxc://example.org/") << false;
    QTest::newRow("missing-media") << QStringLiteral("mxc://example.org") << false;
    QTest::newRow("userinfo") << QStringLiteral("mxc://user@example.org/abc123") << false;
    QTest::newRow("invalid-port") << QStringLiteral("mxc://example.org:99999/abc123") << false;
    QTest::newRow("empty-port") << QStringLiteral("mxc://example.org:/abc123") << false;
    QTest::newRow("backslash") << QStringLiteral("mxc://example.org\\abc123") << false;
    QTest::newRow("encoded-separator") << QStringLiteral("mxc://example.org/abc%3F123") << false;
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
MediaUrlUtilsTest::parseMxcUri()
{
    const auto parsed =
      media_url::parseMxcUri(QStringLiteral("mxc://example.org:8448/a-b_c.d~e"));
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->server, QStringLiteral("example.org:8448"));
    QCOMPARE(parsed->mediaId, QStringLiteral("a-b_c.d~e"));

    QVERIFY(!media_url::parseMxcUri(QStringLiteral("mxc://example.org/abc?height=1")).has_value());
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
    QTest::newRow("height") << QStringLiteral("mxc://example.org/abc123")
                            << QStringLiteral("?height=100")
                            << QStringLiteral("image://MxcImage/example.org/abc123?height=100");
    QTest::newRow("height-max") << QStringLiteral("mxc://example.org/abc123")
                                << QStringLiteral("?height=2048")
                                << QStringLiteral("image://MxcImage/example.org/abc123?height=2048");
    QTest::newRow("height-too-large") << QStringLiteral("mxc://example.org/abc123")
                                      << QStringLiteral("?height=2049") << QString();
    QTest::newRow("height-huge") << QStringLiteral("mxc://example.org/abc123")
                                 << QStringLiteral("?height=999999") << QString();
    QTest::newRow("combined") << QStringLiteral("mxc://example.org/abc123")
                              << QStringLiteral("?scale&retry=1&enc=AAAA")
                              << QStringLiteral(
                                   "image://MxcImage/example.org/abc123?scale&retry=1&enc=AAAA");
    QTest::newRow("uri-with-query")
      << QStringLiteral("mxc://example.org/abc123?height=100000") << QString()
      << QStringLiteral("");
    QTest::newRow("uri-with-fragment") << QStringLiteral("mxc://example.org/abc123#frag")
                                       << QString() << QString();
    QTest::newRow("uri-extra-slash") << QStringLiteral("mxc://example.org/abc123/extra")
                                     << QString() << QString();
    QTest::newRow("unknown-query") << QStringLiteral("mxc://example.org/abc123")
                                   << QStringLiteral("?foo=bar") << QString();
    QTest::newRow("invalid-height") << QStringLiteral("mxc://example.org/abc123")
                                    << QStringLiteral("?height=abc") << QString();
    QTest::newRow("invalid-retry") << QStringLiteral("mxc://example.org/abc123")
                                   << QStringLiteral("?retry=-1") << QString();
    QTest::newRow("invalid-enc") << QStringLiteral("mxc://example.org/abc123")
                                 << QStringLiteral("?enc=!!!!") << QString();
    QTest::newRow("missing-question-mark") << QStringLiteral("mxc://example.org/abc123")
                                           << QStringLiteral("scale") << QString();
    QTest::newRow("query-fragment") << QStringLiteral("mxc://example.org/abc123")
                                    << QStringLiteral("?scale#frag") << QString();
    QTest::newRow("empty-query") << QStringLiteral("mxc://example.org/abc123") << QStringLiteral("?")
                                 << QString();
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
MediaUrlUtilsTest::parseImageProviderId_data()
{
    QTest::addColumn<QString>("id");
    QTest::addColumn<QString>("expectedMxc");
    QTest::addColumn<QString>("expectedQuery");

    QTest::newRow("plain") << QStringLiteral("example.org/abc123")
                           << QStringLiteral("mxc://example.org/abc123") << QString();
    QTest::newRow("query") << QStringLiteral("example.org/abc123?scale&height=100")
                           << QStringLiteral("mxc://example.org/abc123")
                           << QStringLiteral("scale&height=100");
    QTest::newRow("port") << QStringLiteral("example.org:8448/abc123?radius=25")
                          << QStringLiteral("mxc://example.org:8448/abc123")
                          << QStringLiteral("radius=25");
    QTest::newRow("ipv6") << QStringLiteral("[2001:db8::1]:8448/a-b_c.d~e?scale")
                          << QStringLiteral("mxc://[2001:db8::1]:8448/a-b_c.d~e")
                          << QStringLiteral("scale");
    QTest::newRow("retry") << QStringLiteral("example.org/abc123?retry=1")
                           << QStringLiteral("mxc://example.org/abc123")
                           << QStringLiteral("retry=1");
    QTest::newRow("enc") << QStringLiteral("example.org/abc123?enc=AAAA")
                         << QStringLiteral("mxc://example.org/abc123")
                         << QStringLiteral("enc=AAAA");
    QTest::newRow("all-options")
      << QStringLiteral("example.org/abc123?scale&height=100&radius=25&retry=1&enc=AAAA")
      << QStringLiteral("mxc://example.org/abc123")
      << QStringLiteral("scale&height=100&radius=25&retry=1&enc=AAAA");
}

void
MediaUrlUtilsTest::parseImageProviderId()
{
    QFETCH(QString, id);
    QFETCH(QString, expectedMxc);
    QFETCH(QString, expectedQuery);

    const auto parsed = media_url::parseImageProviderId(id);
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->mxcUrl, expectedMxc);
    QCOMPARE(parsed->query, expectedQuery);

    QVERIFY(!media_url::parseImageProviderId(QString()).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?height=1?x")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?scale#frag")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc/extra")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("mxc://example.org/abc?height=1")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?foo=bar")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?height=999999")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?scale=x")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?retry=-1")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?retry=x")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?enc=")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?enc=!!!!")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/abc?")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/.")).has_value());
    QVERIFY(!media_url::parseImageProviderId(QStringLiteral("example.org/..")).has_value());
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
