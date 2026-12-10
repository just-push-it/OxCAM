// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Focus.hpp"

#include <QApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QTimer>
#include <QWidget>
#include <QWindow>

namespace ocam::gui::test {
namespace {

/// Runs the event loop until `done` or the deadline, looking again whenever an event has been
/// handled and at least every 10 ms (as QTest::qWaitFor).
template <typename Done> bool waitFor(Done done, const QDeadlineTimer& deadline) {
    while (!done()) {
        if (deadline.hasExpired()) {
            return false;
        }
        QEventLoop loop;
        QTimer::singleShot(10, &loop, &QEventLoop::quit);
        loop.exec();
    }
    return true;
}

bool focused(const QWidget* widget) {
    const QWidget* focus = QApplication::focusWidget();
    return focus && (focus == widget || widget->isAncestorOf(focus));
}

} // namespace

bool takeFocus(QWidget* widget, Qt::FocusReason reason, int timeoutMs) {
    if (!widget) {
        return false;
    }
    QWidget* window = widget->window();
    if (!window->isVisible()) {
        window->show();
    }
    const QDeadlineTimer deadline(timeoutMs);
    if (!waitFor([&] { return window->windowHandle() && window->windowHandle()->isExposed(); },
                 deadline)) {
        return false;
    }
    return waitFor(
        [&] {
            if (!window->isActiveWindow()) {
                window->activateWindow();
                return false;
            }
            if (!focused(widget)) {
                widget->setFocus(reason);
            }
            return focused(widget);
        },
        deadline);
}

} // namespace ocam::gui::test
