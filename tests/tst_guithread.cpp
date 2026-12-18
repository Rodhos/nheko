// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QObject>
#include <QThread>
#include <QThreadPool>
#include <QtTest>

#include "Utils.h"

struct MoveTracker
{
    int *copies;
    int *moves;

    MoveTracker(int *copies_, int *moves_)
      : copies(copies_)
      , moves(moves_)
    {
    }

    MoveTracker(const MoveTracker &other)
      : copies(other.copies)
      , moves(other.moves)
    {
        ++*copies;
    }

    MoveTracker(MoveTracker &&other) noexcept
      : copies(other.copies)
      , moves(other.moves)
    {
        ++*moves;
    }
};

class GuiThreadTest : public QObject
{
    Q_OBJECT

private slots:
    void runOnGuiThreadFromWorker();
    void onGuiThreadSkipsDestroyedContext();
    void onGuiThreadInvokesWithContextAndMovesArguments();
};

void
GuiThreadTest::runOnGuiThreadFromWorker()
{
    const auto mainThread   = QThread::currentThread();
    QThread *workerThread   = nullptr;
    QThread *callbackThread = nullptr;

    QThreadPool::globalInstance()->start([&] {
        workerThread = QThread::currentThread();
        utils::runOnGuiThread([&] { callbackThread = QThread::currentThread(); });
    });

    QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
    QVERIFY(workerThread != nullptr);
    QVERIFY(workerThread != mainThread);
    QVERIFY(callbackThread == nullptr);

    QTRY_VERIFY(callbackThread != nullptr);
    QCOMPARE(callbackThread, mainThread);
}

void
GuiThreadTest::onGuiThreadSkipsDestroyedContext()
{
    bool called   = false;
    auto *context = new QObject;
    auto callback = utils::onGuiThread(context, [&called](QObject *) { called = true; });

    delete context;
    callback();

    QVERIFY(!called);
}

void
GuiThreadTest::onGuiThreadInvokesWithContextAndMovesArguments()
{
    QObject context;
    QObject *receivedContext = nullptr;
    int copies               = 0;
    int moves                = 0;

    auto callback =
      utils::onGuiThread(&context, [&](QObject *self, MoveTracker) { receivedContext = self; });

    callback(MoveTracker(&copies, &moves));

    QCOMPARE(receivedContext, &context);
    QCOMPARE(copies, 0);
    QVERIFY(moves > 0);
}

QTEST_GUILESS_MAIN(GuiThreadTest)

#include "tst_guithread.moc"
