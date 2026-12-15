// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaFileUtils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtGlobal>

namespace media_files {
QString
privateTempDirectory()
{
    static QTemporaryDir dir([] {
        auto base = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (base.isEmpty() || !QDir(base).exists())
            base = QDir::tempPath();
        return QDir(base).filePath(QStringLiteral("nheko-media-XXXXXX"));
    }());
    if (!dir.isValid()) {
        qWarning() << "Failed to create private media temp directory";
        return {};
    }

    static const bool permissionsSet = [] {
        const bool ok = QFile::setPermissions(dir.path(),
                                              QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                QFileDevice::ExeOwner);
        if (!ok)
            qWarning() << "Failed to set permissions on media temp directory" << dir.path();
        return ok;
    }();
    Q_UNUSED(permissionsSet);
    return dir.path();
}

bool
ensurePrivateDirectory(const QString &path)
{
    if (!QDir().mkpath(path)) {
        qWarning() << "Failed to create directory" << path;
        return false;
    }
    if (!QFile::setPermissions(path,
                               QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                 QFileDevice::ExeOwner)) {
        qWarning() << "Failed to set permissions on directory" << path;
        return false;
    }
    return true;
}

bool
restrictFilePermissions(const QString &path)
{
    if (!QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        qWarning() << "Failed to set permissions on" << path;
        return false;
    }
    return true;
}

bool
writePrivateFile(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "Failed to open" << path << "for writing:" << file.errorString();
        return false;
    }
    if (file.write(data) != data.size()) {
        qWarning() << "Error while saving file to:" << path;
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        qWarning() << "Failed to save file" << path << ":" << file.errorString();
        return false;
    }
    if (!QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        qWarning() << "Failed to set permissions on" << path;
        QFile::remove(path);
        return false;
    }
    return true;
}

void
cleanupLegacyMediaCache(const QString &cacheLocation)
{
    const QString mediaDir = QDir(cacheLocation).filePath(QStringLiteral("media_cache"));
    const QDir dir(mediaDir);
    if (!dir.exists())
        return;

    const auto files = dir.entryInfoList(QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const auto &file : files) {
        // Old openMedia cache files stored decrypted contents directly in
        // media_cache as <base64url>.<suffix>.
        if (file.fileName().contains(QLatin1Char('.')))
            QFile::remove(file.absoluteFilePath());
    }
}
}
