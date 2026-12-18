// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaFilenameUtils.h"

#include <algorithm>

#include <QHash>
#include <QSet>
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

    static const QHash<QString, QString> empty;
    return empty;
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

QString
media_filename::sanitizeFilename(const QString &filename)
{
    const qsizetype separator =
      std::max(filename.lastIndexOf(QLatin1Char('/')), filename.lastIndexOf(QLatin1Char('\\')));
    const QString component = filename.mid(separator + 1);

    QString cleaned;
    cleaned.reserve(component.size());
    for (const QChar c : component) {
        if (c.category() == QChar::Other_Control || c.category() == QChar::Other_Format)
            continue;
        if (c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char(':') ||
            c == QLatin1Char('"') || c == QLatin1Char('|') || c == QLatin1Char('?') ||
            c == QLatin1Char('*') || c == QLatin1Char('/') || c == QLatin1Char('\\'))
            cleaned.append(QLatin1Char('_'));
        else
            cleaned.append(c);
    }

    qsizetype start = 0;
    while (start < cleaned.size() &&
           (cleaned.at(start).isSpace() || cleaned.at(start) == QLatin1Char('.')))
        ++start;
    qsizetype end = cleaned.size();
    while (end > start &&
           (cleaned.at(end - 1).isSpace() || cleaned.at(end - 1) == QLatin1Char('.')))
        --end;
    cleaned = cleaned.mid(start, end - start);

    if (cleaned.isEmpty())
        return {};

    static const QSet<QString> reserved{
      QStringLiteral("CON"),  QStringLiteral("PRN"),  QStringLiteral("AUX"),
      QStringLiteral("NUL"),  QStringLiteral("COM1"), QStringLiteral("COM2"),
      QStringLiteral("COM3"), QStringLiteral("COM4"), QStringLiteral("COM5"),
      QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
      QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"),
      QStringLiteral("LPT3"), QStringLiteral("LPT4"), QStringLiteral("LPT5"),
      QStringLiteral("LPT6"), QStringLiteral("LPT7"), QStringLiteral("LPT8"),
      QStringLiteral("LPT9"),
    };
    const qsizetype dot = cleaned.indexOf(QLatin1Char('.'));
    const QString stem  = (dot < 0 ? cleaned : cleaned.left(dot)).toUpper();
    if (reserved.contains(stem))
        cleaned.prepend(QLatin1Char('_'));

    return cleaned;
}

QString
media_filename::safeSaveFilename(const QString &filename, const QString &suffix)
{
    const QString safeSuffix = isSafeSuffix(suffix) ? suffix : QStringLiteral("bin");
    QString base             = sanitizeFilename(filename);
    if (base.isEmpty())
        base = QStringLiteral("file");

    const qsizetype dot = base.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) {
        const QString currentSuffix = base.mid(dot + 1);
        if (currentSuffix.compare(safeSuffix, Qt::CaseInsensitive) == 0)
            return base.left(dot + 1) + safeSuffix;
        base.truncate(dot);
    }

    while (base.endsWith(QLatin1Char('.')) || base.endsWith(QLatin1Char(' ')))
        base.chop(1);
    if (base.isEmpty())
        base = QStringLiteral("file");

    return base + QLatin1Char('.') + safeSuffix;
}

QString
media_filename::safeImageFilename(const QString &filename)
{
    QString name = sanitizeFilename(filename);
    if (name.isEmpty())
        return QStringLiteral("image");

    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) {
        const QString suffix = name.mid(dot + 1).toLower();
        bool allowed         = false;
        const auto &map      = suffixMap(Kind::Image);
        for (auto it = map.cbegin(); it != map.cend(); ++it) {
            if (it.value() == suffix) {
                allowed = true;
                break;
            }
        }
        if (!allowed)
            name.truncate(dot);
    }

    while (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))
        name.chop(1);
    if (name.isEmpty())
        return QStringLiteral("image");

    return name;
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
