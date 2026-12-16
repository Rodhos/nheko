// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MediaFileUtils.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtGlobal>

#include <mtx/common.hpp>
#include <mtxclient/crypto/utils.hpp>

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
        const bool ok = QFile::setPermissions(
          dir.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        if (!ok)
            qWarning() << "Failed to set permissions on media temp directory" << dir.path();
        return ok;
    }();
    Q_UNUSED(permissionsSet);
    return dir.path();
}

QString
mediaCacheDirectory(const QString &cacheLocation, const QString &subdirectory)
{
    auto path = QDir(cacheLocation).filePath(QStringLiteral("media_cache"));
    if (!subdirectory.isEmpty())
        path = QDir(path).filePath(subdirectory);
    return path;
}

QString
mxcCacheKey(const QString &server, const QString &mediaId)
{
    const auto name = server + u'/' + mediaId;
    return QString::fromUtf8(
      name.toUtf8().toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

bool
ensurePrivateDirectory(const QString &path)
{
    if (!QDir().mkpath(path)) {
        qWarning() << "Failed to create directory" << path;
        return false;
    }
    if (!QFile::setPermissions(
          path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner)) {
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
    constexpr auto privatePermissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qWarning() << "Failed to open" << path << "for writing:" << file.errorString();
        return false;
    }

    // Restrict the temporary file before writing any content to it.
    if (!file.setPermissions(privatePermissions)) {
        qWarning() << "Failed to set permissions on temporary file for" << path;
        file.cancelWriting();
        return false;
    }

    if (file.write(data) != data.size()) {
        qWarning() << "Error while saving file to:" << path;
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        qWarning() << "Failed to save file" << path << ":" << file.errorString();
        file.cancelWriting();
        return false;
    }
    if (!QFile::setPermissions(path, privatePermissions)) {
        qWarning() << "Failed to set permissions on" << path;
        QFile::remove(path);
        return false;
    }
    return true;
}

std::optional<QByteArray>
readPrivateFile(const QString &path)
{
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile() || info.isSymLink())
        return std::nullopt;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;

    return file.readAll();
}

namespace {
std::optional<QByteArray>
decryptMediaImpl(const std::string &data, const mtx::crypto::EncryptedFile *encryptionInfo)
{
    if (!encryptionInfo)
        return QByteArray(data.data(), static_cast<qsizetype>(data.size()));

    try {
        const auto plain = mtx::crypto::to_string(mtx::crypto::decrypt_file(data, *encryptionInfo));
        return QByteArray(plain.data(), static_cast<qsizetype>(plain.size()));
    } catch (const std::exception &e) {
        qWarning() << "Failed to decrypt media:" << e.what();
        return std::nullopt;
    }
}
}

std::optional<QByteArray>
decryptMedia(const QByteArray &data, const mtx::crypto::EncryptedFile *encryptionInfo)
{
    if (!encryptionInfo)
        return data;
    return decryptMediaImpl(std::string(data.constData(), static_cast<size_t>(data.size())),
                            encryptionInfo);
}

std::optional<QByteArray>
decryptMedia(const std::string &data, const mtx::crypto::EncryptedFile *encryptionInfo)
{
    return decryptMediaImpl(data, encryptionInfo);
}

std::optional<QByteArray>
readMediaCacheFile(const QString &path, const mtx::crypto::EncryptedFile *encryptionInfo)
{
    auto data = readPrivateFile(path);
    if (!data || !encryptionInfo)
        return data;
    return decryptMedia(*data, encryptionInfo);
}

void
cleanupLegacyMediaCache(const QString &cacheLocation)
{
    const QDir dir(mediaCacheDirectory(cacheLocation));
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

QString
encryptionCacheSuffix(const mtx::crypto::EncryptedFile *encryptionInfo)
{
    if (!encryptionInfo)
        return {};

    QByteArray canonical;
    canonical.append("encrypted\n");
    auto append = [&canonical](QByteArrayView name, const std::string &value) {
        canonical.append(name);
        canonical.append('=');
        canonical.append(QByteArray::number(static_cast<qulonglong>(value.size())));
        canonical.append(':');
        canonical.append(value.data(), static_cast<qsizetype>(value.size()));
        canonical.append('\n');
    };

    append("url", encryptionInfo->url);
    append("v", encryptionInfo->v);
    append("kty", encryptionInfo->key.kty);
    append("alg", encryptionInfo->key.alg);
    append("k", encryptionInfo->key.k);
    append("iv", encryptionInfo->iv);
    for (const auto &keyOp : encryptionInfo->key.key_ops)
        append("key_op", keyOp);
    append("ext", encryptionInfo->key.ext ? "1" : "0");
    for (const auto &[algorithm, digest] : encryptionInfo->hashes) {
        append("hash_alg", algorithm);
        append("hash", digest);
    }

    const auto digest = QCryptographicHash::hash(canonical, QCryptographicHash::Sha256);
    return QStringLiteral("_enc_") + QString::fromLatin1(digest.toHex());
}
}
