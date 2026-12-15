// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaUrlUtils.h"

#include <QStringLiteral>
#include <QStringView>

namespace {
constexpr QLatin1String mxcPrefix("mxc://");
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
