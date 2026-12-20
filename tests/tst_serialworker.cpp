// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <QtTest>

#include "Logging.h"
#include "SerialWorker.h"
#include "Utils.h"

class SerialWorkerTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void executesTasksInOrderOnSingleWorkerThread();
    void stopDrainsQueuedTasks();
    void guiCallbackSkipsDestroyedContext();
    void guiCallbackRunsOnGuiThread();
};

void
SerialWorkerTest::initTestCase()
{
    nhlog::init(QString(), QString(), false);
}

void
SerialWorkerTest::executesTasksInOrderOnSingleWorkerThread()
{
    SerialWorker worker;
    std::atomic<int> maximumActive{0};
    std::atomic<int> active{0};
    std::atomic<int> completed{0};
    QThread *workerThread = nullptr;
    std::vector<int> order;
    std::mutex orderMutex;

    constexpr int taskCount = 32;
    for (int i = 0; i < taskCount; ++i) {
        QVERIFY(worker.post([&, i] {
            if (!workerThread)
                workerThread = QThread::currentThread();
            const int nowActive = ++active;
            int previous        = maximumActive.load();
            while (nowActive > previous &&
                   !maximumActive.compare_exchange_weak(previous, nowActive)) {
            }

            {
                std::lock_guard<std::mutex> lock(orderMutex);
                order.push_back(i);
            }
            std::this_thread::yield();
            --active;
            ++completed;
        }));
    }

    QTRY_COMPARE(completed.load(), taskCount);
    QVERIFY(workerThread != nullptr);
    QVERIFY(workerThread != QThread::currentThread());
    QCOMPARE(maximumActive.load(), 1);
    QCOMPARE(order.size(), std::size_t(taskCount));
    for (int i = 0; i < taskCount; ++i)
        QCOMPARE(order[std::size_t(i)], i);
}

void
SerialWorkerTest::stopDrainsQueuedTasks()
{
    auto worker = std::make_unique<SerialWorker>();
    std::atomic<int> completed{0};
    for (int i = 0; i < 16; ++i) {
        QVERIFY(worker->post([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            ++completed;
        }));
    }

    worker->stop();
    QCOMPARE(completed.load(), 16);
    QVERIFY(!worker->isAccepting());
    QVERIFY(!worker->post([] {}));
}

void
SerialWorkerTest::guiCallbackSkipsDestroyedContext()
{
    QObject *context = new QObject;
    QPointer<QObject> guard(context);
    bool called = false;

    SerialWorker worker;
    QVERIFY(worker.post(
      [&, guard] { utils::onGuiThread(guard, [&called](QObject *) { called = true; })(); }));
    worker.waitForIdle();

    delete context;
    QCoreApplication::processEvents();
    QVERIFY(!called);
}

void
SerialWorkerTest::guiCallbackRunsOnGuiThread()
{
    QObject context;
    QPointer<QObject> guard(&context);
    bool called             = false;
    QThread *callbackThread = nullptr;

    SerialWorker worker;
    QVERIFY(worker.post([&, guard] {
        utils::onGuiThread(guard, [&called, &callbackThread](QObject *) {
            called         = true;
            callbackThread = QThread::currentThread();
        })();
    }));

    QTRY_VERIFY(called);
    QCOMPARE(callbackThread, QThread::currentThread());
}

QTEST_GUILESS_MAIN(SerialWorkerTest)

#include "tst_serialworker.moc"
