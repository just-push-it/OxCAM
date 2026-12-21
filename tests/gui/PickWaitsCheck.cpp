// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PickWaitsCheck.hpp"

#include "Commands.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPushButton>
#include <QTabWidget>
#include <QThread>
#include <QToolButton>
#include <cstdio>
#include <optional>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::OcctViewProbe;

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

/// A click of `button` in the middle of `widget`, as the mouse makes it: through the
/// application's event filters.
void click(QWidget* widget, Qt::MouseButton button = Qt::LeftButton) {
    const QPointF at = QRectF(widget->rect()).center();
    const QPointF global = widget->mapToGlobal(at);
    QMouseEvent press(QEvent::MouseButtonPress, at, global, button, button, Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, global, button, Qt::NoButton,
                        Qt::NoModifier);
    QCoreApplication::sendEvent(widget, &release);
    wait(500);
}

class PickWaits {
public:
    PickWaits(MainWindow& window, QString screenshots)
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
        inspection();
        pocket_ = add("pocket2d");
        c_.expect(pocket_.has_value(), QStringLiteral("a pocket is added"));
        if (pocket_) {
            height();
            geometrySelect();
        }
        treeRightClick();
        if (c_.failed() == 0) {
            std::printf("pick waits check: all ok\n");
        } else {
            std::printf("pick waits check: %d FAILED\n", c_.failed());
        }
        std::fflush(stdout);
        return c_.failed() == 0 ? 0 : 8;
    }

private:
    // The block's top face, near a corner (away from the pocket).
    const Vec3 top_ = Vec3(5.0, 5.0, 30.0);

    const document::Project& project() const { return probe_.document()->project(); }

    /// A new operation of `type` (shown in the panel), or none.
    std::optional<Uuid> add(const char* type) {
        const auto* command = w_.commands().find(QStringLiteral("operation.") + type);
        if (!command) {
            return std::nullopt;
        }
        command->action->trigger();
        wait(1000);
        const auto& ops = project().setups.front().operations;
        if (ops.empty() || ops.back().type != type) {
            return std::nullopt;
        }
        return ops.back().id;
    }

    const document::Operation* pocket() const {
        return pocket_ ? project().findOperation(*pocket_) : nullptr;
    }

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

    /// A click on the block's top face in the view, as the mouse makes it.
    QString clickView() {
        const QString picked =
            OcctViewProbe(*view_).pickAt(OcctViewProbe(*view_).widgetPoint(top_));
        std::printf("clicked the top face: %s\n", qPrintable(picked));
        emit view_->selectionChanged(picked); // as a click in the view does
        wait(500);
        return picked;
    }

    /// The top face selected in the view (nothing waiting for a pick).
    bool selectTop() {
        clickView();
        return view_->selectedShapes().size() == 1;
    }

    /// After a pick button was clicked with the face selected: nothing selected, a pick waits.
    void expectWaiting(const QString& what) {
        std::printf("%s: %zu selected in the view\n", qPrintable(what),
                    view_->selectedShapes().size());
        c_.expect(view_->selectedShapes().empty(),
                  what + QStringLiteral(": the view's selection is cleared"));
        c_.expect(panel_->picking(), what + QStringLiteral(": a pick waits"));
    }

    // An inspection characteristic's feature Pick.
    void inspection() {
        probe_.tree()->select(Selection(Selection::Kind::Inspection, Uuid()));
        wait(500);
        auto* addButton = shown<QPushButton>(w_, QStringLiteral("inspectionAdd"));
        if (addButton) {
            addButton->click();
            wait(500);
        }
        const auto features = [this]() -> std::size_t {
            const auto& list = project().inspection.characteristics;
            return list.empty() ? 0 : list.front().features.size();
        };
        auto* pick = shown<QPushButton>(w_, QStringLiteral("inspectionFeature1"));
        if (!pick || project().inspection.characteristics.empty() || !selectTop()) {
            c_.expect(false, QStringLiteral("inspection: a characteristic and the face selected"));
            return;
        }
        click(pick);
        expectWaiting(QStringLiteral("inspection Pick"));
        c_.expect(features() == 0, QStringLiteral("inspection Pick: no feature filled in"));
        clickView();
        c_.expect(features() == 1, QStringLiteral("inspection Pick: the face clicked is taken"));
        c_.expect(!panel_->picking(), QStringLiteral("inspection Pick: no pick waits after"));
    }

    // A pocket's Top height Pick.
    void height() {
        if (!showTab(QStringLiteral("heights"))) {
            c_.expect(false, QStringLiteral("height: the Heights tab"));
            return;
        }
        auto* pick = shown<QToolButton>(w_, QStringLiteral("heightPick_top"));
        if (!pick || !selectTop()) {
            c_.expect(false, QStringLiteral("height: its Pick and the face selected"));
            return;
        }
        const auto picked = [this] {
            const document::Operation* op = pocket();
            return op && op->heights.top.from == document::HeightRef::Picked;
        };
        click(pick);
        expectWaiting(QStringLiteral("height Pick"));
        c_.expect(!picked(), QStringLiteral("height Pick: the height is not filled in"));
        clickView();
        c_.expect(picked(), QStringLiteral("height Pick: the face clicked is taken"));
        c_.expect(!panel_->picking(), QStringLiteral("height Pick: no pick waits after"));
    }

    /// The Geometry tab's Select (not Done), or none.
    QPushButton* selectButton() {
        const QString text = QCoreApplication::translate("ocam::gui::PropertyPanel", "Select");
        QElapsedTimer clock;
        clock.start();
        do {
            for (QPushButton* b : w_.findChildren<QPushButton*>()) {
                if (b->text() == text && b->isVisible()) {
                    return b;
                }
            }
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        } while (clock.elapsed() < 5000);
        return nullptr;
    }

    // The pocket's Geometry Select.
    void geometrySelect() {
        if (!showTab(QStringLiteral("geometry"))) {
            c_.expect(false, QStringLiteral("Select: the Geometry tab"));
            return;
        }
        QPushButton* select = selectButton();
        if (!select || !selectTop()) {
            c_.expect(false, QStringLiteral("Select: the button and the face selected"));
            return;
        }
        const auto count = [this] {
            const document::Operation* op = pocket();
            return op ? op->geometry.size() : std::size_t{0};
        };
        click(select);
        expectWaiting(QStringLiteral("Select"));
        c_.expect(count() == 0, QStringLiteral("Select: nothing added to the list"));
        clickView();
        c_.expect(count() > 0, QStringLiteral("Select: the face clicked is added"));
        panel_->stopGeometryPick();
        wait(300);
    }

    // A right-click on the project tree (it opens the tree's menu, whose New Sketch uses the
    // selected face) keeps the view's selection.
    void treeRightClick() {
        view_->selectShapes({});
        if (!selectTop()) {
            c_.expect(false, QStringLiteral("tree right-click: the face selected"));
            return;
        }
        ProjectTree* tree = probe_.tree();
        click(tree->viewport(), Qt::RightButton);
        if (QWidget* menu = QApplication::activePopupWidget()) {
            menu->close();
            wait(300);
        }
        c_.expect(view_->selectedShapes().size() == 1,
                  QStringLiteral("tree right-click: the view's selection stays"));
        view_->selectShapes({});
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
        pocket_ = add("pocket2d");
        if (!pocket_ || !showTab(QStringLiteral("heights"))) {
            std::printf("FAIL: a new pocket's Heights tab\n");
            return 2;
        }
        auto* pick = shown<QToolButton>(w_, QStringLiteral("heightPick_top"));
        if (!pick) {
            std::printf("FAIL: no Pick on the Top height\n");
            return 2;
        }
        clickView();
        save(QStringLiteral("1_face_selected"));
        click(pick);
        save(QStringLiteral("2_pick_clicked"));
        std::printf("pick waits screenshots: %d failed\n", c_.failed());
        std::fflush(stdout);
        return c_.failed() == 0 ? 0 : 8;
    }

    MainWindow& w_;
    MainWindowProbe probe_;
    QString screenshots_; ///< --screenshot-window: save the states instead of checking.
    OcctView* view_ = nullptr;
    PropertyPanel* panel_ = nullptr;
    std::optional<Uuid> pocket_;
    Check c_;
};

} // namespace

int checkPickWaits(MainWindow& window, const QString& screenshots) {
    return PickWaits(window, screenshots).run();
}

} // namespace ocam::gui
