// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "MenuScreenshot.hpp"

#include "MainWindow.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QMenuBar>
#include <QPixmap>
#include <cstdio>

namespace ocam::gui {

int saveMenuScreenshot(MainWindow& window, const QString& title, const QString& png) {
    for (QAction* a : window.menuBar()->actions()) {
        if (a->text() != title || !a->menu()) {
            continue;
        }
        QMenu* menu = a->menu();
        menu->popup(window.mapToGlobal(QPoint(0, 0)));
        for (int i = 0; i < 10; ++i) {
            QCoreApplication::processEvents();
        }
        const bool saved = menu->grab().save(png);
        menu->hide();
        std::printf("menu %s saved to %s: %s\n", title.toUtf8().constData(),
                    png.toUtf8().constData(), saved ? "ok" : "FAILED");
        return saved ? 0 : 1;
    }
    std::printf("no menu %s\n", title.toUtf8().constData());
    return 1;
}

} // namespace ocam::gui
