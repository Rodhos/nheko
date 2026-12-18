// SPDX-FileCopyrightText: Nheko Contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Utils.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QThread>

void
utils::detail::runOnGuiThreadImpl(std::function<void()> f)
{
    auto *app = QCoreApplication::instance();
    if (!app || QThread::currentThread() == app->thread()) {
        f();
        return;
    }

    // The application object outlives all other QObjects, so posting to it
    // stays safe even if the original receiver is destroyed in the meantime.
    QMetaObject::invokeMethod(app, std::move(f), Qt::QueuedConnection);
}

void
utils::runOnGuiThread(std::function<void()> f)
{
    detail::runOnGuiThreadImpl(std::move(f));
}
