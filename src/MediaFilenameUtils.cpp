// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaFilenameUtils.h"

#include <QHash>
#include <QStringLiteral>

namespace {
const QHash<QString, QString> &
suffixMap(media_filename::Kind kind)
{
    static const QHash<QString, QString> image{
      {QStringLiteral("image/png"), QStringLiteral("png")},
      {QStringLiteral("image/jpeg"), QStringLiteral("jpg")},
      {QStringLiteral("image/gif"), QStringLiteral("gif")},
      {QStringLiteral("image/webp"), QStringLiteral("webp")},
      {QStringLiteral("image/avif"), QStringLiteral("avif")},
      {QStringLiteral("image/jxl"), QStringLiteral("jxl")},
      {QStringLiteral("image/bmp"), QStringLiteral("bmp")},
      {QStringLiteral("image/tiff"), QStringLiteral("tiff")},
      {QStringLiteral("image/x-icon"), QStringLiteral("ico")},
    };
    static const QHash<QString, QString> video{
      {QStringLiteral("video/mp4"), QStringLiteral("mp4")},
      {QStringLiteral("video/webm"), QStringLiteral("webm")},
      {QStringLiteral("video/ogg"), QStringLiteral("ogv")},
      {QStringLiteral("video/quicktime"), QStringLiteral("mov")},
      {QStringLiteral("video/x-matroska"), QStringLiteral("mkv")},
      {QStringLiteral("video/mpeg"), QStringLiteral("mpeg")},
    };
    static const QHash<QString, QString> audio{
      {QStringLiteral("audio/aac"), QStringLiteral("aac")},
      {QStringLiteral("audio/flac"), QStringLiteral("flac")},
      {QStringLiteral("audio/mp4"), QStringLiteral("m4a")},
      {QStringLiteral("audio/mpeg"), QStringLiteral("mp3")},
      {QStringLiteral("audio/ogg"), QStringLiteral("ogg")},
      {QStringLiteral("audio/opus"), QStringLiteral("opus")},
      {QStringLiteral("audio/wav"), QStringLiteral("wav")},
      {QStringLiteral("audio/x-wav"), QStringLiteral("wav")},
      {QStringLiteral("audio/webm"), QStringLiteral("weba")},
    };
    static const QHash<QString, QString> file{
      {QStringLiteral("application/pdf"), QStringLiteral("pdf")},
      {QStringLiteral("text/plain"), QStringLiteral("txt")},
      {QStringLiteral("text/csv"), QStringLiteral("csv")},
      {QStringLiteral("application/zip"), QStringLiteral("zip")},
      {QStringLiteral("application/x-7z-compressed"), QStringLiteral("7z")},
      {QStringLiteral("application/x-rar-compressed"), QStringLiteral("rar")},
      {QStringLiteral("application/vnd.rar"), QStringLiteral("rar")},
      {QStringLiteral("application/x-tar"), QStringLiteral("tar")},
      {QStringLiteral("application/gzip"), QStringLiteral("gz")},
      {QStringLiteral("application/msword"), QStringLiteral("doc")},
      {QStringLiteral("application/vnd.ms-excel"), QStringLiteral("xls")},
      {QStringLiteral("application/vnd.ms-powerpoint"), QStringLiteral("ppt")},
      {QStringLiteral("application/vnd.openxmlformats-officedocument.wordprocessingml.document"),
       QStringLiteral("docx")},
      {QStringLiteral("application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"),
       QStringLiteral("xlsx")},
      {QStringLiteral(
         "application/vnd.openxmlformats-officedocument.presentationml.presentation"),
       QStringLiteral("pptx")},
      {QStringLiteral("application/vnd.oasis.opendocument.text"), QStringLiteral("odt")},
      {QStringLiteral("application/vnd.oasis.opendocument.spreadsheet"), QStringLiteral("ods")},
      {QStringLiteral("application/vnd.oasis.opendocument.presentation"), QStringLiteral("odp")},
    };

    switch (kind) {
    case media_filename::Kind::Image:
        return image;
    case media_filename::Kind::Video:
        return video;
    case media_filename::Kind::Audio:
        return audio;
    case media_filename::Kind::File:
        return file;
    }

    return image;
}

bool
isSafeSuffix(const QString &suffix)
{
    if (suffix.isEmpty() || suffix.size() > 10)
        return false;

    for (const QChar c : suffix) {
        if (c.unicode() > 127 || !c.isLetterOrNumber())
            return false;
    }
    return true;
}
}

QString
media_filename::normalizeMimeType(const QString &mimeType)
{
    return mimeType.section(QLatin1Char(';'), 0, 0).trimmed().toLower();
}

std::optional<QString>
media_filename::safeSuffixFor(const QString &mimeType, Kind kind)
{
    const auto normalized = normalizeMimeType(mimeType);
    const auto &map       = suffixMap(kind);

    if (auto it = map.find(normalized); it != map.end() && isSafeSuffix(it.value()))
        return it.value();

    if (kind == Kind::File)
        return QStringLiteral("bin");

    return std::nullopt;
}

QString
media_filename::safeCacheSuffix(const QString &mimeType)
{
    const auto normalized = normalizeMimeType(mimeType);
    for (const auto kind : {Kind::Image, Kind::Video, Kind::Audio, Kind::File}) {
        const auto &map = suffixMap(kind);
        if (auto it = map.find(normalized); it != map.end() && isSafeSuffix(it.value()))
            return it.value();
    }

    return QStringLiteral("bin");
}

bool
media_filename::requiresExternalOpenConfirmation(const QString &mimeType, Kind kind)
{
    if (kind == Kind::File)
        return true;

    const auto normalized = normalizeMimeType(mimeType);
    return !(normalized.startsWith(QLatin1String("image/")) ||
             normalized.startsWith(QLatin1String("video/")) ||
             normalized.startsWith(QLatin1String("audio/")));
}
