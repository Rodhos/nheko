// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SerialWorker.h"

#include <exception>

#include "Logging.h"

SerialWorker::SerialWorker()
  : thread_([this] { run(); })
{
}

SerialWorker::~SerialWorker()
{
    stop();
}

bool
SerialWorker::post(Task task)
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!accepting_)
            return false;
        tasks_.push_back(std::move(task));
    }
    cv_.notify_one();
    return true;
}

void
SerialWorker::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        accepting_ = false;
    }
    cv_.notify_all();
    idleCv_.notify_all();

    if (thread_.joinable()) {
        if (thread_.get_id() == std::this_thread::get_id())
            thread_.detach();
        else
            thread_.join();
    }
}

void
SerialWorker::waitForIdle()
{
    std::unique_lock<std::mutex> lock(mutex_);
    idleCv_.wait(lock, [this] { return tasks_.empty() && !active_; });
}

bool
SerialWorker::isAccepting() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return accepting_;
}

bool
SerialWorker::isCurrentThread() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return threadId_ == std::this_thread::get_id();
}

void
SerialWorker::run()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        threadId_ = std::this_thread::get_id();
    }

    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        cv_.wait(lock, [this] { return !tasks_.empty() || !accepting_; });

        if (tasks_.empty())
            break;

        auto task = std::move(tasks_.front());
        tasks_.pop_front();
        active_ = true;
        lock.unlock();

        try {
            task();
        } catch (const std::exception &e) {
            nhlog::db()->error("Unhandled exception in cache worker: {}", e.what());
        } catch (...) {
            nhlog::db()->error("Unhandled unknown exception in cache worker");
        }

        lock.lock();
        active_ = false;
        if (tasks_.empty())
            idleCv_.notify_all();
    }
    active_ = false;
    idleCv_.notify_all();
}
