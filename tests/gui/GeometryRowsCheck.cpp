// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GeometryRowsCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/view/Colors.hpp>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QThread>
#include <QToolButton>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::OcctViewProbe;
using test::PropertyPanelProbe;

void wait(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
}

/// A press and release of the left button at `at` in `widget`, sent to the child there as the
/// mouse's are: through the application's event filters, and on to the parents when ignored.
void click(QWidget* widget, QPoint at, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    if (QWidget* child = widget->childAt(at)) {
        at = child->mapFrom(widget, at);
        widget = child;
    }
    const QPointF global = widget->mapToGlobal(QPointF(at));
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(at), global, Qt::LeftButton, Qt::LeftButton,
                      modifiers);
    QCoreApplication::sendEvent(widget, &press);
    wait(50);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at), global, Qt::LeftButton,
                        Qt::NoButton, modifiers);
    QCoreApplication::sendEvent(widget, &release);
    wait(500);
}

class GeometryRows {
public:
    GeometryRows(MainWindow& window, QString screenshots)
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
        if (!add("contour2d", {front_, inner_}) || !list() || list()->count() != 2) {
            std::printf("FAIL: no 2D contour with two rows\n");
            return 2;
        }
        if (!screenshots_.isEmpty()) {
            clickRow(0);
            OcctViewProbe(*view_).hoverAt(QPoint(5, 5)); // nothing under the cursor
            const bool saved = test::grabWithView(w_, *view_).save(screenshots_);
            std::printf("geometry rows screenshot: %s\n", saved ? "saved" : "NOT SAVED");
            return saved ? 0 : 4;
        }
        rows();
        settings();
        elsewhere();
        pocket();
        std::printf(failed_ == 0 ? "geometry rows: ok\n" : "geometry rows: %d FAILED\n", failed_);
        std::fflush(stdout);
        return failed_ == 0 ? 0 : 8;
    }

private:
    // On the block's top: an edge of its outline, one of the pocket's, and the face near a corner.
    const Vec3 front_ = Vec3(50.0, 0.0, 30.0);
    const Vec3 inner_ = Vec3(50.0, 20.0, 30.0);
    const Vec3 top_ = Vec3(5.0, 5.0, 30.0);

    void expect(bool ok, const char* what) {
        std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed_ += ok ? 0 : 1;
    }

    /// A widget of the page shown now, up to 5 s: a change rebuilds the page a little later.
    template <typename T> T* shown(const QString& name) {
        QElapsedTimer clock;
        clock.start();
        do {
            for (T* w : w_.findChildren<T*>(name)) {
                if (w->isVisible()) {
                    return w;
                }
            }
            wait(10);
        } while (clock.elapsed() < 5000);
        return nullptr;
    }

    QListWidget* list() { return shown<QListWidget>(QStringLiteral("operationGeometryList")); }

    bool showTab(const QString& key) {
        auto* tabs = shown<QTabWidget>(QStringLiteral("operationTabs"));
        QWidget* tab = tabs ? tabs->findChild<QWidget*>(QStringLiteral("tab_") + key) : nullptr;
        if (!tab) {
            return false;
        }
        tabs->setCurrentWidget(tab);
        wait(500);
        return true;
    }

    void clickView(const Vec3& p) {
        const QString picked = OcctViewProbe(*view_).pickAt(OcctViewProbe(*view_).widgetPoint(p));
        std::printf("clicked in the view: %s\n", qPrintable(picked));
        emit view_->selectionChanged(picked);
        wait(500);
    }

    /// A new operation of `type` with the geometry at `picks`, its Geometry tab shown.
    bool add(const char* type, const std::vector<Vec3>& picks) {
        const auto* command = w_.commands().find(QStringLiteral("operation.") + type);
        if (!command) {
            return false;
        }
        command->action->trigger();
        wait(1000);
        const auto& ops = probe_.document()->project().setups.front().operations;
        if (ops.empty() || ops.back().type != type || !showTab(QStringLiteral("geometry"))) {
            return false;
        }
        PropertyPanelProbe(*panel_).startGeometryPick(ops.back().id);
        wait(500);
        for (const Vec3& p : picks) {
            clickView(p);
        }
        panel_->stopGeometryPick();
        wait(500);
        return true;
    }

    /// How many faces and edges the view highlights, selected or not.
    std::size_t lit() const {
        return OcctViewProbe(*view_).highlightedShapes() + view_->selectedShapes().size();
    }

    /// How many pixels the view draws in the selection colour.
    int orange() {
        const QImage image = test::grabWithView(w_, *view_);
        const QRgb wanted = view::Colors().selected;
        int n = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const QRgb at = image.pixel(x, y);
                n += std::abs(qRed(at) - qRed(wanted)) < 12 &&
                             std::abs(qGreen(at) - qGreen(wanted)) < 12 &&
                             std::abs(qBlue(at) - qBlue(wanted)) < 12
                         ? 1
                         : 0;
            }
        }
        std::printf("%d pixels in the selection colour\n", n);
        return n;
    }

    /// How many a row holds; `selected`: all the rows selected.
    std::size_t held(int row) {
        return static_cast<std::size_t>(list()->item(row)->data(Qt::UserRole).toList().size());
    }
    int selected() { return static_cast<int>(list()->selectedItems().size()); }

    void clickRow(int row, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QListWidget* l = list();
        const QRect at = l->visualItemRect(l->item(row));
        click(l->viewport(), QPoint(at.left() + 20, at.center().y()), modifiers);
    }

    void key(int k) {
        QListWidget* l = list();
        QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
        QCoreApplication::sendEvent(l, &press);
        QKeyEvent release(QEvent::KeyRelease, k, Qt::NoModifier);
        QCoreApplication::sendEvent(l, &release);
        wait(500);
    }

    void rows() {
        const std::size_t first = held(0);
        const std::size_t second = held(1);
        std::printf("rows of %zu and %zu\n", first, second);
        const int before = orange();
        clickRow(0);
        expect(selected() == 1 && lit() == first, "a row clicked stays highlighted");
        expect(orange() > before + 500, "its edges show in the selection colour");
        clickRow(1, Qt::ControlModifier);
        expect(selected() == 2 && lit() == first + second, "Ctrl: both rows are highlighted");
        clickRow(1, Qt::ControlModifier);
        expect(selected() == 1 && lit() == first, "Ctrl again: the second row's highlight goes");
        clickRow(1, Qt::ShiftModifier);
        expect(selected() == 2 && lit() == first + second, "Shift: both rows are highlighted");
        clickRow(0);
        key(Qt::Key_Down);
        expect(list()->item(1)->isSelected() && lit() == second,
               "Down: the second row is highlighted");
        key(Qt::Key_Up);
        expect(list()->item(0)->isSelected() && lit() == first, "Up: the first row is highlighted");
    }

    QDialog* openSettings() {
        QWidget* row = list()->itemWidget(list()->item(0));
        auto* gear =
            row ? row->findChild<QToolButton*>(QStringLiteral("geometryContourSettings")) : nullptr;
        if (!gear) {
            return nullptr;
        }
        click(gear, gear->rect().center());
        return PropertyPanelProbe(*panel_).contourSettings();
    }

    void settings() {
        const std::size_t first = held(0);
        clickRow(0);
        QDialog* dialog = openSettings();
        expect(dialog && lit() == first, "the settings open: the row stays highlighted");
        if (!dialog) {
            return;
        }
        auto* buttons = dialog->findChild<QDialogButtonBox*>();
        QPushButton* cancel = buttons->button(QDialogButtonBox::Cancel);
        click(cancel, cancel->rect().center());
        expect(selected() == 1 && lit() == first, "Cancel: the row stays highlighted");
        dialog = openSettings();
        auto* side =
            dialog ? dialog->findChild<QCheckBox*>(QStringLiteral("geometryReverseSide")) : nullptr;
        if (!side) {
            expect(false, "the settings open again");
            return;
        }
        click(side, QPoint(10, side->height() / 2));
        expect(side->isChecked() && lit() == first, "a click in them: the row stays highlighted");
        QPushButton* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        click(ok, ok->rect().center());
        wait(1000); // the page is built again with the change, and with the new toolpath
        expect(selected() == 1 && list()->item(0)->isSelected() && lit() == first,
               "OK: the row stays highlighted");
    }

    void elsewhere() {
        const auto gone = [this] {
            return selected() == 0 && lit() == 0;
        };
        clickRow(0);
        auto* title = shown<QLabel>(QStringLiteral("pageTitle"));
        if (title) {
            click(title, QPoint(5, 5));
        }
        expect(title && gone(), "a click elsewhere in the panel: the highlight goes");
        clickRow(0);
        expect(lit() == held(0), "the same row again: highlighted");
        showTab(QStringLiteral("heights"));
        expect(lit() == 0, "another tab: the highlight goes");
        showTab(QStringLiteral("geometry"));
        expect(gone(), "back on the tab: nothing highlighted");
        clickRow(0);
        clickView(top_);
        expect(selected() == 0 && OcctViewProbe(*view_).highlightedShapes() == 0 &&
                   view_->selectedShapes().size() == 1,
               "a face clicked in the view: only it is highlighted");
        clickRow(1);
        expect(view_->selectedShapes().empty() && lit() == held(1),
               "a row clicked after it: only the row is highlighted");
        const QString text = QCoreApplication::translate("ocam::gui::PropertyPanel", "Remove");
        for (QPushButton* b : panel_->findChildren<QPushButton*>()) {
            if (b->text() == text && b->isVisible()) {
                click(b, b->rect().center());
                break;
            }
        }
        expect(list()->count() == 1 && gone(), "Remove: the row and its highlight go");
        clickRow(0);
        ProjectTree* tree = probe_.tree();
        click(tree->viewport(), tree->visualItemRect(tree->topLevelItem(0)).center());
        expect(lit() == 0, "a click on the project tree: the highlight goes");
    }

    void pocket() {
        if (!add("pocket2d", {top_}) || !list() || list()->count() != 1) {
            expect(false, "a pocket with one row");
            return;
        }
        clickRow(0);
        expect(selected() == 1 && lit() == 1, "a pocket's face clicked stays highlighted");
        probe_.selectProject();
        wait(500);
        expect(lit() == 0, "another item's page: the highlight goes");
    }

    MainWindow& w_;
    MainWindowProbe probe_;
    QString screenshots_; ///< --screenshot-window: save the window instead of checking.
    OcctView* view_ = nullptr;
    PropertyPanel* panel_ = nullptr;
    int failed_ = 0;
};

} // namespace

int checkGeometryRows(MainWindow& window, const QString& screenshots) {
    return GeometryRows(window, screenshots).run();
}

} // namespace ocam::gui
