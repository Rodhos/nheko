// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaUrlUtils.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QStringLiteral>
#include <QStringView>

namespace {
constexpr QLatin1String mxcPrefix("mxc://");
constexpr qsizetype maxEncodedEncryptionSize = 4096;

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

bool
media_url::isValidMxcUri(const QString &url)
{
    if (!url.startsWith(mxcPrefix) || url.size() <= mxcPrefix.size())
        return false;

    const QStringView rest = QStringView(url).mid(mxcPrefix.size());
    if (rest.trimmed().isEmpty())
        return false;

    for (const QChar c : rest) {
        if (c.isSpace() || c.unicode() < 0x20 || c.unicode() == 0x7f)
            return false;
    }

    return true;
}

QString
media_url::sanitizeMxcUri(const QString &url)
{
    return isValidMxcUri(url) ? url : QString();
}

QString
media_url::toImageUrl(const QString &url, const QString &query)
{
    if (!isValidMxcUri(url))
        return {};

    return QStringLiteral("image://MxcImage/") + url.mid(mxcPrefix.size()) + query;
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
