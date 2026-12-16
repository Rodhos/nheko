// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QPixmapCache>
#include <QPointer>

#include "AvatarProvider.h"
#include "Cache.h"
#include "MediaUrlUtils.h"
#include "MxcImageProvider.h"
#include "Utils.h"

static QPixmapCache avatar_cache;

namespace AvatarProvider {
void
resolve(QString avatarUrl, int size, QObject *receiver, AvatarCallback callback)
{
    avatarUrl           = media_url::sanitizeMxcUri(avatarUrl);
    const auto cacheKey = QStringLiteral("%1_size_%2").arg(avatarUrl).arg(size);

    QPixmap pixmap;
    if (avatarUrl.isEmpty()) {
        callback(pixmap);
        return;
    }

    if (avatar_cache.find(cacheKey, &pixmap)) {
        callback(pixmap);
        return;
    }

    MxcImageProvider::download(avatarUrl.remove(QStringLiteral("mxc://")),
                               QSize(size, size),
                               [callback, cacheKey, recv = QPointer<QObject>(receiver)](
                                 QString, QSize, QImage img, QString) {
                                   utils::onGuiThread(
                                     recv, [callback, cacheKey, img = std::move(img)](QObject *) {
                                         QPixmap pm;
                                         if (!img.isNull())
                                             pm = QPixmap::fromImage(std::move(img));

                                         if (!pm.isNull())
                                             avatar_cache.insert(cacheKey, pm);
                                         callback(pm);
                                     })();
                               });
}

void
resolve(const QString &room_id,
        const QString &user_id,
        int size,
        QObject *receiver,
        AvatarCallback callback)
{
    auto avatarUrl = cache::avatarUrl(room_id, user_id);

    resolve(std::move(avatarUrl), size, receiver, callback);
}
}
