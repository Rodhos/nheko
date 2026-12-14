// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QGuiApplication>
#include <QImage>
#include <QQmlEngine>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickView>
#include <QUrl>
#include <QtTest>

#include "blurhash.hpp"

namespace {

class SpyProvider : public QQuickImageProvider
{
public:
    explicit SpyProvider(bool failInvalid = false)
      : QQuickImageProvider(QQuickImageProvider::Image)
      , failInvalid(failInvalid)
    {
    }

    QImage requestImage(const QString &id, QSize *size, const QSize &) override
    {
        lastId = id;
        ++count;

        if (failInvalid && id.startsWith(QStringLiteral("invalid")))
            return {};

        QImage image(2, 2, QImage::Format_RGB32);
        image.fill(Qt::red);
        if (size)
            *size = image.size();
        return image;
    }

    QString lastId;
    int count = 0;

private:
    bool failInvalid;
};

}

class BlurhashImageTest : public QObject
{
    Q_OBJECT

private slots:
    void roundtrip_data();
    void roundtrip();
    void fallsBackOnDecodeError();

private:
    void load(const QString &blurhash, const QString &fallbackSource, QQuickView &view);
};

void
BlurhashImageTest::load(const QString &blurhash, const QString &fallbackSource, QQuickView &view)
{
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.resize(16, 16);
    view.setInitialProperties(
      {{QStringLiteral("blurhash"), blurhash}, {QStringLiteral("fallbackSource"), fallbackSource}});
    view.setSource(
      QUrl::fromLocalFile(QStringLiteral(NHEKO_QML_DIR "/components/BlurhashImage.qml")));
    QVERIFY2(
      view.status() == QQuickView::Ready,
      qPrintable(view.errors().isEmpty() ? QString() : view.errors().constFirst().toString()));
    view.show();
}

void
BlurhashImageTest::roundtrip_data()
{
    QTest::addColumn<QString>("hash");
    QTest::addColumn<bool>("decodable");

    QTest::newRow("plain") << QStringLiteral("LEHV6nWB2yk8pyoJadR*.7kCMdnj") << true;
    QTest::newRow("hash") << QStringLiteral("LGF5]+Yk^6#M@-5c,1J5@[or[Q6.") << true;
    QTest::newRow("question-and-plus") << QStringLiteral("T4Q]f?07_j00D4~E000eO+0:7}?H") << true;
    QTest::newRow("percent-literal") << QStringLiteral("T9O3d_=G2z5%5[$,?^NhDjSw,UwI") << true;
    QTest::newRow("percent-escape") << QStringLiteral("LEHV6nWB2yk8pyoJadR%41kCMdnj") << true;
    QTest::newRow("percent-25") << QStringLiteral("LEHV6nWB2yk8pyoJadR%25kCMdnj") << true;
    QTest::newRow("alphabet") << QStringLiteral("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                                "abcdefghijklmnopqrstuvwxyz#$%*+,-.:;=?@[]^_{|}~")
                              << false;
}

void
BlurhashImageTest::roundtrip()
{
    QFETCH(QString, hash);
    QFETCH(bool, decodable);

    QQuickView view;
    auto *provider = new SpyProvider;
    view.engine()->addImageProvider(QStringLiteral("blurhash"), provider);
    auto *fallback = new SpyProvider;
    view.engine()->addImageProvider(QStringLiteral("fallback"), fallback);

    load(hash, QStringLiteral("image://fallback/icon"), view);

    QTRY_VERIFY_WITH_TIMEOUT(provider->count > 0, 2000);
    QCOMPARE(fallback->count, 0);

    const QString decoded = QUrl::fromPercentEncoding(provider->lastId.toUtf8());
    QCOMPARE(decoded, hash);

    if (decodable)
        QVERIFY2(!blurhash::decode(decoded.toStdString(), 8, 8).image.empty(),
                 "decode failed for a valid blurhash");
}

void
BlurhashImageTest::fallsBackOnDecodeError()
{
    QQuickView view;
    auto *provider = new SpyProvider(true);
    view.engine()->addImageProvider(QStringLiteral("blurhash"), provider);
    auto *fallback = new SpyProvider;
    view.engine()->addImageProvider(QStringLiteral("fallback"), fallback);

    load(QStringLiteral("invalid"), QStringLiteral("image://fallback/icon"), view);

    QTRY_VERIFY_WITH_TIMEOUT(provider->count > 0, 2000);
    QCOMPARE(provider->lastId, QStringLiteral("invalid"));
    QTRY_VERIFY_WITH_TIMEOUT(fallback->count > 0, 2000);
    QCOMPARE(fallback->lastId, QStringLiteral("icon"));

    // A different hash must reset the failure state.
    const QString other = QStringLiteral("LEHV6nWB2yk8pyoJadR*.7kCMdnj");
    QVERIFY(view.rootObject()->setProperty("blurhash", other));

    QTRY_VERIFY_WITH_TIMEOUT(provider->count > 1, 2000);
    QCOMPARE(QUrl::fromPercentEncoding(provider->lastId.toUtf8()), other);
    QCOMPARE(fallback->count, 1);
}

int
main(int argc, char *argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);

    BlurhashImageTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_blurhashurl.moc"
