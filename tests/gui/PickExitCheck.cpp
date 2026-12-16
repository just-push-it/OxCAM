// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PickExitCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>

#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QLabel>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QThread>
#include <QToolButton>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::OcctViewProbe;
using test::PropertyPanelProbe;

class Check {
public:
    void expect(bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed_ += ok ? 0 : 1;
    }
    int failed() const { return failed_; }

private:
    int failed_ = 0;
};

void wait(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
}

/// A widget of the page shown now (not one of a page being replaced), up to 5 s: a change
/// rebuilds the page on a later turn of the event loop.
template <typename T> T* shown(MainWindow& window, const QString& name) {
    QElapsedTimer clock;
    clock.start();
    do {
        for (T* w : window.findChildren<T*>(name)) {
            if (w->isVisible()) {
                return w;
            }
        }
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    } while (clock.elapsed() < 5000);
    return nullptr;
}

/// A click of the left button at `at` in `widget`, as the mouse makes it: through the
/// application's event filters.
void click(QWidget* widget, const QPoint& at) {
    const QPointF global = widget->mapToGlobal(QPointF(at));
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), global, Qt::LeftButton,
                        Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &release);
    wait(500);
}

class PickExit {
public:
    PickExit(MainWindow& window, QString screenshots)
        : w_(window), probe_(window), screenshots_(std::move(screenshots)) {}

    int run() {
        view_ = probe_.view();
        panel_ = probe_.propertyPanel();
        if (!view_ || !panel_ || !probe_.document() ||
            probe_.document()->project().setups.empty()) {
            std::printf("FAIL: the sample project is not open\n");
            return 2;
        }
        view_->snapView(V3d_Zpos, false);
        wait(200);
        if (!screenshots_.isEmpty()) {
            return shots();
        }
        openContourThenTab();
        outlineThenHeights();
        panelClickKeepsPicking();
        tree();
        pocket();
        if (c_.failed() == 0) {
            std::printf("pick exit: ok\n");
        } else {
            std::printf("pick exit: %d FAILED\n", c_.failed());
        }
        std::fflush(stdout);
        return c_.failed() == 0 ? 0 : 8;
    }

private:
    // The block's front and right top edges (they meet at a corner), an edge of the pocket
    // (joined to neither), and the block's top face near a corner.
    const Vec3 front_ = Vec3(50.0, 0.0, 30.0);
    const Vec3 right_ = Vec3(100.0, 30.0, 30.0);
    const Vec3 inner_ = Vec3(50.0, 20.0, 30.0);
    const Vec3 top_ = Vec3(5.0, 5.0, 30.0);

    /// A new operation of `type` (shown in the panel), or none.
    std::optional<Uuid> add(const char* type) {
        const auto* command = w_.commands().find(QStringLiteral("operation.") + type);
        if (!command) {
            return std::nullopt;
        }
        command->action->trigger();
        wait(1000);
        const auto& ops = probe_.document()->project().setups.front().operations;
        if (ops.empty() || ops.back().type != type) {
            return std::nullopt;
        }
        return ops.back().id;
    }

    std::vector<document::ShapeRef> geometry(const Uuid& id) const {
        const auto* op = probe_.document()->project().findOperation(id);
        return op ? op->geometry : std::vector<document::ShapeRef>{};
    }

    bool picking() const { return PropertyPanelProbe(*panel_).geometryPicking().has_value(); }

    bool showTab(const QString& key) {
        auto* tabs = shown<QTabWidget>(w_, QStringLiteral("operationTabs"));
        QWidget* tab = tabs ? tabs->findChild<QWidget*>(QStringLiteral("tab_") + key) : nullptr;
        if (!tab) {
            return false;
        }
        tabs->setCurrentWidget(tab); // as a click on the tab does
        wait(500);
        return true;
    }

    /// Presses the Geometry tab's Select (not Done); false when there is none.
    bool pressSelect() {
        const QString text = QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
        QElapsedTimer clock;
        clock.start();
        do {
            for (QPushButton* b : w_.findChildren<QPushButton*>()) {
                if (b->text() == text && b->isVisible()) {
                    b->click();
                    wait(500);
                    return picking();
                }
            }
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        } while (clock.elapsed() < 5000);
        return false;
    }

    bool openMode() {
        auto* open = shown<QToolButton>(w_, QStringLiteral("geometryPickOpen"));
        if (!open) {
            return false;
        }
        open->click();
        wait(300);
        return true;
    }

    /// A click in the view at `p`, as the mouse makes it.
    QString clickView(const Vec3& p) {
        const QString picked = OcctViewProbe(*view_).pickAt(OcctViewProbe(*view_).widgetPoint(p));
        std::printf("clicked (%g, %g, %g): %s\n", p.x(), p.y(), p.z(), qPrintable(picked));
        emit view_->selectionChanged(picked);
        wait(500);
        return picked;
    }

    /// A click on the project tree's first row (another item than the operation).
    void clickTree() {
        ProjectTree* t = probe_.tree();
        QTreeWidgetItem* item = t->topLevelItem(0);
        const QRect row = item ? t->visualItemRect(item) : QRect();
        click(t->viewport(), row.isValid() ? row.center() : QPoint(10, 10));
    }

    // An open contour of two edges, then another tab: finished, picking off.
    void openContourThenTab() {
        const std::optional<Uuid> id = add("contour2d");
        c_.expect(id.has_value(), QStringLiteral("a 2D contour is added"));
        if (!id || !showTab(QStringLiteral("geometry")) || !pressSelect() || !openMode()) {
            c_.expect(false, QStringLiteral("open contour: Select and Open"));
            return;
        }
        clickView(front_);
        clickView(right_);
        c_.expect(geometry(*id).empty(), QStringLiteral("open contour: nothing added before"));
        showTab(QStringLiteral("settings"));
        const auto list = geometry(*id);
        std::printf("open contour after the tab change: %zu edge(s)\n", list.size());
        c_.expect(!picking(), QStringLiteral("open contour: another tab ends picking"));
        c_.expect(list.size() == 2 && list[0].contour != 0 && list[0].contour == list[1].contour,
                  QStringLiteral("open contour: finished as one contour of both edges"));
    }

    // An outline picked, then Heights: picking off, outline kept, no prompt; back: still off.
    void outlineThenHeights() {
        const std::optional<Uuid> id = add("contour2d");
        if (!id || !showTab(QStringLiteral("geometry")) || !pressSelect()) {
            c_.expect(false, QStringLiteral("outline: Select"));
            return;
        }
        if (auto* closed = shown<QToolButton>(w_, QStringLiteral("geometryPickContour"))) {
            closed->click();
            wait(300);
        }
        clickView(front_);
        const std::size_t picked = geometry(*id).size();
        c_.expect(picked > 0, QStringLiteral("outline: the edge clicked is added"));
        showTab(QStringLiteral("heights"));
        c_.expect(!picking(), QStringLiteral("outline: the Heights tab ends picking"));
        c_.expect(geometry(*id).size() == picked, QStringLiteral("outline: the outline is kept"));
        c_.expect(w_.statusBar()->currentMessage().isEmpty(),
                  QStringLiteral("outline: the prompt is gone (%1)")
                      .arg(w_.statusBar()->currentMessage()));
        showTab(QStringLiteral("geometry"));
        c_.expect(!picking(), QStringLiteral("outline: back on Geometry, picking stays off"));
        outline_ = id;
    }

    // A click on the panel's page (its title) or its frame while picking leaves picking on.
    void panelClickKeepsPicking() {
        if (!outline_ || !pressSelect()) {
            c_.expect(false, QStringLiteral("panel click: Select"));
            return;
        }
        auto* title = shown<QLabel>(w_, QStringLiteral("pageTitle"));
        if (title) {
            click(title, QPoint(5, 5));
        }
        c_.expect(title && picking(), QStringLiteral("panel click: picking stays on"));
        // The panel ignores a click on its frame, which goes on to its dock.
        click(panel_, QPoint(0, 0));
        c_.expect(picking(), QStringLiteral("panel frame click: picking stays on"));
    }

    // The tree clicked while picking an open contour, and with a face selected in the view.
    void tree() {
        if (!outline_) {
            return;
        }
        const Uuid id = *outline_;
        const std::size_t before = geometry(id).size();
        if (!picking() || !openMode()) {
            c_.expect(false, QStringLiteral("tree: picking in Open"));
            return;
        }
        clickView(inner_);
        clickTree();
        std::printf("tree click: %zu then %zu edge(s), %zu selected in the view\n", before,
                    geometry(id).size(), view_->selectedShapes().size());
        c_.expect(!picking(), QStringLiteral("tree: a click on the tree ends picking"));
        c_.expect(geometry(id).size() == before + 1,
                  QStringLiteral("tree: the open contour is finished"));
        c_.expect(view_->selectedShapes().empty(),
                  QStringLiteral("tree: the view's selection is empty"));
        // Not picking: a face selected in the view, then the tree.
        const QString face = OcctViewProbe(*view_).pickAt(OcctViewProbe(*view_).widgetPoint(top_));
        std::printf("selected in the view: %s\n", qPrintable(face));
        c_.expect(!view_->selectedShapes().empty(), QStringLiteral("tree: a face is selected"));
        clickTree();
        c_.expect(view_->selectedShapes().empty(),
                  QStringLiteral("tree: the click clears the view's selection"));
        // A face selected (its description in the status bar), then the panel's title.
        clickView(top_);
        c_.expect(!view_->selectedShapes().empty() && !w_.statusBar()->currentMessage().isEmpty(),
                  QStringLiteral("panel click: a face is selected and described"));
        if (auto* title = shown<QLabel>(w_, QStringLiteral("pageTitle"))) {
            click(title, QPoint(5, 5));
        }
        c_.expect(view_->selectedShapes().empty(),
                  QStringLiteral("panel click: the view's selection is cleared"));
        c_.expect(w_.statusBar()->currentMessage().isEmpty(),
                  QStringLiteral("panel click: its description is gone (%1)")
                      .arg(w_.statusBar()->currentMessage()));
        menuKeepsSelection();
    }

    // A face selected, then a menu of the menu bar opened: its actions may use the face. The
    // release of the opening click goes to the menu, as the mouse's does.
    void menuKeepsSelection() {
        clickView(top_);
        QMenuBar* bar = w_.menuBar();
        QAction* first = bar && !bar->actions().isEmpty() ? bar->actions().front() : nullptr;
        if (!first || view_->selectedShapes().empty()) {
            c_.expect(false, QStringLiteral("menu: a face selected and a menu"));
            return;
        }
        const QPoint at = bar->actionGeometry(first).center();
        const QPointF global = bar->mapToGlobal(QPointF(at));
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), global, Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(bar, &press);
        wait(300);
        QWidget* menu = QApplication::activePopupWidget();
        QWidget* to = menu ? menu : bar;
        QMouseEvent release(QEvent::MouseButtonRelease, to->mapFromGlobal(global), global,
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(to, &release);
        wait(500);
        std::printf("menu opened: %s, %zu selected in the view\n", menu ? "yes" : "no",
                    view_->selectedShapes().size());
        c_.expect(menu != nullptr, QStringLiteral("menu: the click opens the menu"));
        c_.expect(!view_->selectedShapes().empty(),
                  QStringLiteral("menu: opening a menu keeps the view's selection"));
        if (QWidget* open = QApplication::activePopupWidget()) {
            open->close();
            wait(300);
        }
        view_->selectShapes({});
    }

    // A pocket: a face picked, then Heights; a face picked, then the tree.
    void pocket() {
        const std::optional<Uuid> id = add("pocket2d");
        c_.expect(id.has_value(), QStringLiteral("a pocket is added"));
        if (!id || !showTab(QStringLiteral("geometry")) || !pressSelect()) {
            c_.expect(false, QStringLiteral("pocket: Select"));
            return;
        }
        clickView(top_);
        const std::size_t picked = geometry(*id).size();
        c_.expect(picked > 0, QStringLiteral("pocket: the face clicked is added"));
        showTab(QStringLiteral("heights"));
        c_.expect(!picking(), QStringLiteral("pocket: the Heights tab ends picking"));
        c_.expect(geometry(*id).size() == picked, QStringLiteral("pocket: the face is kept"));
        showTab(QStringLiteral("geometry"));
        if (!pressSelect()) {
            c_.expect(false, QStringLiteral("pocket: Select again"));
            return;
        }
        clickView(top_); // takes the face out
        clickView(top_); // and in again
        clickTree();
        c_.expect(!picking(), QStringLiteral("pocket: a click on the tree ends picking"));
        c_.expect(geometry(*id).size() == picked,
                  QStringLiteral("pocket: the face picked is kept"));
        c_.expect(view_->selectedShapes().empty(),
                  QStringLiteral("pocket: the view's selection is empty"));
    }

    /// Saves the window (the view drawn in) next to the --screenshot-window file, as
    /// <name>_<state>.png.
    void save(const QString& state) {
        wait(500);
        const QFileInfo base(screenshots_);
        const QString file =
            base.dir().filePath(base.completeBaseName() + QLatin1Char('_') + state + ".png");
        c_.expect(test::grabWithView(w_, *view_).save(file), QStringLiteral("saved ") + file);
    }

    /// The states for the pull request's before and after pictures, the same steps on any
    /// build: no check of what picking does.
    int shots() {
        // An open contour of two edges being picked, then the Heights tab and back.
        if (!add("contour2d") || !showTab(QStringLiteral("geometry")) || !pressSelect() ||
            !openMode()) {
            std::printf("FAIL: Select and Open on a new 2D contour\n");
            return 2;
        }
        clickView(front_);
        clickView(right_);
        save(QStringLiteral("1_picking"));
        showTab(QStringLiteral("heights"));
        save(QStringLiteral("2_heights"));
        showTab(QStringLiteral("geometry"));
        save(QStringLiteral("3_geometry_again"));
        // Not picking: a face selected in the view, then a click on the project tree.
        panel_->stopGeometryPick();
        wait(300);
        clickView(top_);
        save(QStringLiteral("4_face_selected"));
        clickTree();
        save(QStringLiteral("5_tree_clicked"));
        std::printf("pick exit screenshots: %d failed\n", c_.failed());
        std::fflush(stdout);
        return c_.failed() == 0 ? 0 : 8;
    }

    MainWindow& w_;
    MainWindowProbe probe_;
    QString screenshots_; ///< --screenshot-window: save the states instead of checking.
    OcctView* view_ = nullptr;
    PropertyPanel* panel_ = nullptr;
    std::optional<Uuid> outline_; ///< The contour of outlineThenHeights.
    Check c_;
};

} // namespace

int checkPickExit(MainWindow& window, const QString& screenshots) {
    return PickExit(window, screenshots).run();
}

} // namespace ocam::gui
