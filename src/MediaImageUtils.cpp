// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Utils.h"

#include <QBuffer>
#include <QFile>
#include <QImageReader>

#include "Logging.h"

static void
limitDecodedSize(QImageReader &reader, const QSize &maxSize)
{
    if (maxSize.width() <= 0 && maxSize.height() <= 0)
        return;

    const auto originalSize = reader.size();
    if (originalSize.isEmpty())
        return;

    const QSize effectiveMaxSize(maxSize.width() > 0 ? maxSize.width() : originalSize.width(),
                                 maxSize.height() > 0 ? maxSize.height() : originalSize.height());

    const auto scaled = originalSize.scaled(effectiveMaxSize, Qt::KeepAspectRatio);
    const QSize scaledSize(qMax(1, scaled.width()), qMax(1, scaled.height()));
    if (scaledSize.width() < originalSize.width() || scaledSize.height() < originalSize.height())
        reader.setScaledSize(scaledSize);
}

QImage
utils::readImageFromFile(const QString &filename, const QSize &maxSize)
{
    QImageReader reader(filename);
    reader.setAutoTransform(true);
    limitDecodedSize(reader, maxSize);
    return reader.read();
}

QImage
utils::readImage(const QByteArray &data, const QSize &maxSize)
{
    QBuffer buf;
    buf.setData(data);
    QImageReader reader(&buf);
    reader.setAutoTransform(true);
    limitDecodedSize(reader, maxSize);
    return reader.read();
}

void
utils::markFileAsFromWeb(const QString &path [[maybe_unused]])
{
#ifdef Q_OS_WINDOWS
    QFile file(path + ":Zone.Identifier");
    if (!file.open(QIODevice::Truncate | QIODevice::WriteOnly)) {
        nhlog::net()->error("Failed to open alternate stream for {}", path.toStdString());
        return;
    }

    file.write("[ZoneTransfer]\nZoneId=3");
    file.close();
#endif
}
