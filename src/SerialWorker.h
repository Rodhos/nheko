// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

//! A single background thread executing posted tasks in FIFO order.
class SerialWorker final
{
public:
    using Task = std::function<void()>;

    SerialWorker();
    ~SerialWorker();

    SerialWorker(const SerialWorker &)            = delete;
    SerialWorker &operator=(const SerialWorker &) = delete;

    //! Queues a task. Returns false if the worker is stopping.
    bool post(Task task);

    //! Runs all queued tasks and joins the thread.
    void stop();

    //! Blocks until no queued or running task remains.
    void waitForIdle();

    bool isAccepting() const;
    bool isCurrentThread() const;

private:
    void run();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable idleCv_;
    std::deque<Task> tasks_;
    std::thread thread_;
    std::thread::id threadId_{};
    bool accepting_ = true;
    bool active_    = false;
};
