// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaUrlUtils.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLatin1StringView>
#include <QStringLiteral>
#include <QStringView>
#include <QUrlQuery>

#include <cmath>

namespace {
constexpr QLatin1String mxcPrefix("mxc://");
constexpr qsizetype maxEncodedEncryptionSize = 4096;
constexpr qsizetype maxServerNameLength      = 255;
constexpr qsizetype maxMediaIdLength         = 255;
constexpr int maxImageHeight                 = 2048;

bool
isAsciiAlphaNumeric(QChar c)
{
    const auto u = c.unicode();
    return (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9');
}

bool
isValidPort(QStringView port)
{
    if (port.isEmpty() || port.size() > 5)
        return false;

    uint value = 0;
    for (const auto c : port) {
        if (c < '0' || c > '9')
            return false;
        value = value * 10 + static_cast<uint>(c.unicode() - '0');
    }
    return value > 0 && value <= 65535;
}

bool
isValidServerName(QStringView server)
{
    if (server.isEmpty() || server.size() > maxServerNameLength)
        return false;

    if (server.startsWith('[')) {
        const auto close = server.indexOf(']');
        if (close <= 1)
            return false;

        const auto address = server.mid(1, close - 1);
        bool hasColon      = false;
        for (const auto c : address) {
            if (c == ':') {
                hasColon = true;
                continue;
            }
            if (!isAsciiAlphaNumeric(c) && c != '.')
                return false;
        }
        if (!hasColon)
            return false;

        if (close + 1 == server.size())
            return true;
        if (server.at(close + 1) != ':')
            return false;
        return isValidPort(server.mid(close + 2));
    }

    const auto portSeparator = server.lastIndexOf(':');
    if (portSeparator != -1) {
        if (server.indexOf(':') != portSeparator)
            return false;
        if (!isValidPort(server.mid(portSeparator + 1)))
            return false;
        server = server.left(portSeparator);
    }

    if (server.isEmpty() || server.startsWith('.') || server.endsWith('.'))
        return false;

    const auto labels = server.split('.');
    for (const auto label : labels) {
        if (label.isEmpty() || label.startsWith('-') || label.endsWith('-'))
            return false;
        for (const auto c : label)
            if (!isAsciiAlphaNumeric(c) && c != '-')
                return false;
    }
    return true;
}

bool
isValidMediaId(QStringView mediaId)
{
    if (mediaId.isEmpty() || mediaId.size() > maxMediaIdLength ||
        mediaId == QLatin1StringView(".") || mediaId == QLatin1StringView(".."))
        return false;

    for (const auto c : mediaId) {
        if (!isAsciiAlphaNumeric(c) && c != '-' && c != '_' && c != '.' && c != '~')
            return false;
    }
    return true;
}

bool
parseFiniteDouble(QStringView value, double &result)
{
    bool ok = false;
    const auto parsed = value.toDouble(&ok);
    if (!ok || !std::isfinite(parsed) || parsed < 0)
        return false;
    result = parsed;
    return true;
}

bool
parseNonNegativeInt(QStringView value, int &result)
{
    bool ok = false;
    const auto parsed = value.toInt(&ok);
    if (!ok || parsed < 0)
        return false;
    result = parsed;
    return true;
}

bool
hasValidAlphabet(const QString &value, bool urlSafe)
{
    for (const QChar c : value) {
        const auto u = c.unicode();
        if ((u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9'))
            continue;
        if (urlSafe ? (u == '-' || u == '_') : (u == '+' || u == '/'))
            continue;
        return false;
    }
    return true;
}

bool
isValidImageQuery(const QString &query)
{
    if (query.isEmpty())
        return true;
    if (!query.startsWith('?') || query.size() == 1 || query.size() > 8192)
        return false;

    for (const auto c : query) {
        if (c == '#' || c.isSpace() || c.unicode() < 0x20 || c.unicode() == 0x7f)
            return false;
    }

    const auto queryItems = QUrlQuery(query.mid(1)).queryItems(QUrl::FullyEncoded);
    if (queryItems.isEmpty())
        return false;

    for (const auto &item : queryItems) {
        const auto &key   = item.first;
        const auto &value = item.second;
        if (key == QLatin1String("scale")) {
            if (!value.isEmpty())
                return false;
        } else if (key == QLatin1String("radius")) {
            double radius = 0;
            if (!parseFiniteDouble(value, radius))
                return false;
        } else if (key == QLatin1String("height")) {
            int height = 0;
            if (!parseNonNegativeInt(value, height) || height == 0 || height > maxImageHeight)
                return false;
        } else if (key == QLatin1String("enc")) {
            if (value.isEmpty() || value.size() > maxEncodedEncryptionSize ||
                !hasValidAlphabet(value, true))
                return false;
        } else if (key == QLatin1String("retry")) {
            int retry = 0;
            if (!parseNonNegativeInt(value, retry))
                return false;
        } else {
            return false;
        }
    }
    return true;
}

bool
decodeBase64Field(const QString &value, bool urlSafe, qsizetype expectedSize)
{
    if (value.isEmpty() || !hasValidAlphabet(value, urlSafe))
        return false;

    QByteArray padded = value.toLatin1();
    while (padded.size() % 4 != 0)
        padded.append('=');

    const auto options = (urlSafe ? QByteArray::Base64UrlEncoding : QByteArray::Base64Encoding) |
                         QByteArray::AbortOnBase64DecodingErrors;
    const auto decoded = QByteArray::fromBase64Encoding(padded, options);
    return decoded && decoded.decoded.size() == expectedSize;
}

bool
isValidEncryption(const media_url::ImageEncryption &info)
{
    return media_url::isValidMxcUri(info.url) && decodeBase64Field(info.key, true, 32) &&
           decodeBase64Field(info.iv, false, 16) && decodeBase64Field(info.hash, false, 32);
}
}

std::optional<media_url::MxcUri>
media_url::parseMxcUri(QStringView url)
{
    if (!url.startsWith(mxcPrefix) || url.size() <= mxcPrefix.size())
        return std::nullopt;

    const auto rest  = url.mid(mxcPrefix.size());
    const auto slash = rest.indexOf('/');
    if (slash <= 0 || slash >= rest.size() - 1)
        return std::nullopt;

    const auto server  = rest.left(slash);
    const auto mediaId = rest.mid(slash + 1);
    if (mediaId.contains('/') || !isValidServerName(server) || !isValidMediaId(mediaId))
        return std::nullopt;

    return MxcUri{server.toString(), mediaId.toString()};
}

bool
media_url::isValidMxcUri(const QString &url)
{
    return parseMxcUri(url).has_value();
}

QString
media_url::sanitizeMxcUri(const QString &url)
{
    return isValidMxcUri(url) ? url : QString();
}

QString
media_url::toImageUrl(const QString &url, const QString &query)
{
    const auto parsed = parseMxcUri(url);
    if (!parsed || !isValidImageQuery(query))
        return {};

    QString result =
      QStringLiteral("image://MxcImage/") + parsed->server + u'/' + parsed->mediaId;
    result += query;
    return result;
}

std::optional<media_url::ImageProviderRequest>
media_url::parseImageProviderId(QStringView id)
{
    if (id.isEmpty())
        return std::nullopt;

    const auto separator = id.indexOf('?');
    const auto base      = separator == -1 ? id : id.left(separator);
    const auto query     = separator == -1 ? QString() : id.mid(separator + 1).toString();

    if (separator != -1 && !isValidImageQuery(QStringLiteral("?") + query))
        return std::nullopt;

    const auto parsed = parseMxcUri(QStringLiteral("mxc://") + base.toString());
    if (!parsed)
        return std::nullopt;

    return ImageProviderRequest{
      QStringLiteral("mxc://") + parsed->server + u'/' + parsed->mediaId,
      query,
    };
}

QString
media_url::encodeImageEncryption(const ImageEncryption &info)
{
    if (!isValidEncryption(info))
        return {};

    const QJsonObject object{
      {QStringLiteral("url"), info.url},
      {QStringLiteral("key"), info.key},
      {QStringLiteral("iv"), info.iv},
      {QStringLiteral("hash"), info.hash},
    };
    const auto json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(
      json.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

std::optional<media_url::ImageEncryption>
media_url::decodeImageEncryption(const QString &encoded, const QString &expectedUrl)
{
    if (encoded.isEmpty() || encoded.size() > maxEncodedEncryptionSize ||
        !hasValidAlphabet(encoded, true))
        return std::nullopt;

    QByteArray padded = encoded.toLatin1();
    while (padded.size() % 4 != 0)
        padded.append('=');

    const auto decoded = QByteArray::fromBase64Encoding(
      padded, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded)
        return std::nullopt;

    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(decoded.decoded, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return std::nullopt;

    const auto object = document.object();
    const auto url    = object.value(QStringLiteral("url"));
    const auto key    = object.value(QStringLiteral("key"));
    const auto iv     = object.value(QStringLiteral("iv"));
    const auto hash   = object.value(QStringLiteral("hash"));
    if (!url.isString() || !key.isString() || !iv.isString() || !hash.isString())
        return std::nullopt;

    ImageEncryption info{
      url.toString(),
      key.toString(),
      iv.toString(),
      hash.toString(),
    };
    if (!isValidEncryption(info) || info.url != expectedUrl)
        return std::nullopt;

    return info;
}
