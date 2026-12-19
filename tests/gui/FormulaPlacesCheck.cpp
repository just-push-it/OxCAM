// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FormulaPlacesCheck.hpp"

#include "Focus.hpp"
#include "MainWindow.hpp"
#include "PropertyPanel.hpp"
#include "SetupPlacementPanel.hpp"
#include "Units.hpp"
#include "WorkholdingSetupDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Project.hpp>

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QTabWidget>
#include <QThread>
#include <QToolButton>
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>

namespace ocam::gui {
namespace {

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

void settle(int ms = 200) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
}

bool waitUntil(const std::function<bool()>& done, int ms = 5000) {
    QElapsedTimer clock;
    clock.start();
    while (!done()) {
        if (clock.elapsed() > ms) {
            return false;
        }
        QApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(5);
    }
    return true;
}

void press(QWidget* widget, int key, const QString& text = QString()) {
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(widget, &down);
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(widget, &up);
}

/// Shows the tab the widget is on.
void reveal(QWidget* widget) {
    for (QWidget* w = widget->parentWidget(); w; w = w->parentWidget()) {
        if (auto* tabs = qobject_cast<QTabWidget*>(w)) {
            for (int i = 0; i < tabs->count(); ++i) {
                if (tabs->widget(i)->isAncestorOf(widget)) {
                    tabs->setCurrentIndex(i);
                }
            }
        }
    }
    settle(100);
}

/// Types `text` over what the field has and presses Enter (or `key`), as the keyboard does.
void enter(UnitSpinBox* field, const QString& text, int key = Qt::Key_Return) {
    reveal(field);
    test::takeFocus(field, Qt::TabFocusReason);
    settle(50);
    field->findChild<QLineEdit*>()->selectAll();
    for (const QChar c : text) {
        press(field, c.toUpper().unicode(), QString(c));
    }
    press(field, key);
    settle();
}

template <typename T> T* findIn(QWidget* in, const QString& name) {
    for (T* w : in->findChildren<T*>(name)) {
        return w;
    }
    return nullptr;
}

std::string formulaOf(const std::map<std::string, std::string>& formulas, const std::string& key) {
    const auto it = formulas.find(key);
    return it == formulas.end() ? std::string() : it->second;
}

bool about(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

} // namespace

int checkFormulaPlaces(MainWindow& window, const QString& screenshots) {
    using test::MainWindowProbe;
    Check check;
    MainWindowProbe probe(window);
    PropertyPanel* panel = probe.propertyPanel();
    const document::Document* doc = probe.document();
    if (!panel || !doc || doc->project().models.empty() || doc->project().setups.empty() ||
        doc->project().setups.front().operations.size() < 2) {
        std::fprintf(stderr, "not the vise project\n");
        return 1;
    }
    const auto save = [&](const QImage& image, const char* name) {
        if (!screenshots.isEmpty()) {
            image.save(QDir(screenshots).filePath(QString::fromLatin1(name)));
        }
    };
    const Uuid modelId = doc->project().models.front().id;
    const Uuid setupId = doc->project().setups.front().id;
    const Uuid opId = doc->project().setups.front().operations.back().id; // Profile
    probe.modify("Add #w and an open contour", [&](document::Project& p) {
        p.variables.push_back({"w", "12", {}});
        const cad::Model* model = doc->model(modelId);
        // A straight edge across Z: an open contour of one edge.
        document::ShapeRef edge;
        for (int i = 1; i <= cad::subShapeCount(*model, cad::SubShapeType::Edge); ++i) {
            const cad::ShapeSignature sig = cad::signatureOf(*model, cad::SubShapeType::Edge, i);
            if (!sig.direction.isZero() && std::abs(sig.direction.z()) < 1e-6) {
                edge = {modelId, cad::SubShapeType::Edge, i, sig};
                break;
            }
        }
        edge.contour = 1;
        p.findOperation(opId)->geometry = {edge};
    });
    settle();

    // The model's X position.
    {
        probe.selectModel(modelId);
        settle();
        auto* x = findIn<UnitSpinBox>(panel, QStringLiteral("modelOriginX"));
        check.expect(x != nullptr, QStringLiteral("the model's page has its X position"));
        if (x) {
            enter(x, QStringLiteral("#w"));
            const document::ModelEntry& m = *doc->project().findModel(modelId);
            check.expect(formulaOf(m.formulas, "origin_x") == "#w" &&
                             about(m.placement.origin.x(), 12.0),
                         QStringLiteral("the model's X position takes #w (%1 mm)")
                             .arg(m.placement.origin.x()));
            settle(800); // the page built again
            save(panel->grab().toImage(), "model.png");
        }
    }

    // The operation's Spin.
    {
        probe.selectOperationById(opId);
        settle();
        auto* spin = findIn<UnitSpinBox>(panel, QStringLiteral("opSpin"));
        check.expect(spin != nullptr, QStringLiteral("the operation's page has its Spin"));
        if (spin) {
            enter(spin, QStringLiteral("#w"));
            const document::Operation& op = *doc->project().findOperation(opId);
            check.expect(formulaOf(op.formulas, "orientation.spin") == "#w" &&
                             op.orientation.has_value(),
                         QStringLiteral("the operation's Spin takes #w"));
            if (auto* shown = findIn<UnitSpinBox>(panel, QStringLiteral("opSpin"))) {
                reveal(shown);
                check.expect(about(shown->value(), 12.0),
                             QStringLiteral("and shows 12 degrees (%1)").arg(shown->value()));
            }
            settle(800);
            save(panel->grab().toImage(), "orientation.png");
        }
    }

    // The open contour's Extend start, in its settings.
    {
        probe.selectOperationById(opId);
        settle();
        QToolButton* settings = nullptr;
        waitUntil([&] {
            auto* rows = findIn<QListWidget>(panel, QStringLiteral("operationGeometryList"));
            if (rows && rows->count() == 1) {
                reveal(rows);
                if (QWidget* row = rows->itemWidget(rows->item(0))) {
                    settings =
                        row->findChild<QToolButton*>(QStringLiteral("geometryContourSettings"));
                }
            }
            return settings != nullptr;
        });
        check.expect(settings != nullptr, QStringLiteral("the open contour has its settings"));
        if (settings) {
            settings->click();
            QPointer<QDialog> dialog;
            waitUntil([&] {
                dialog = test::PropertyPanelProbe(*panel).contourSettings();
                return dialog && dialog->isVisible();
            });
            auto* start = dialog
                              ? findIn<UnitSpinBox>(dialog, QStringLiteral("geometryExtendStart"))
                              : nullptr;
            auto* end =
                dialog ? findIn<UnitSpinBox>(dialog, QStringLiteral("geometryExtendEnd")) : nullptr;
            check.expect(start != nullptr && end != nullptr,
                         QStringLiteral("its settings have Extend start and Extend end"));
            if (start && end) {
                // A value typed in the other field stays as the formula's value is shown.
                enter(end, QStringLiteral("5"), Qt::Key_Tab);
                enter(start, QStringLiteral("#w / 4"));
                check.expect(
                    about(start->value(), 3.0),
                    QStringLiteral("it shows the formula's value (%1 mm)").arg(start->value()));
                check.expect(about(end->value(), 5.0),
                             QStringLiteral("Extend end keeps the 5 typed (%1)").arg(end->value()));
                save(dialog->grab().toImage(), "contour.png");
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
                settle(500);
                const document::Operation& op = *doc->project().findOperation(opId);
                check.expect(
                    formulaOf(op.formulas, "contour.1.extend_start") == "#w / 4" &&
                        !op.geometry.empty() && about(op.geometry.front().extendStart, 3.0) &&
                        about(op.geometry.front().extendEnd, 5.0),
                    QStringLiteral("OK sets Extend start to #w / 4 (%1 mm) and Extend end to 5")
                        .arg(op.geometry.empty() ? -1.0 : op.geometry.front().extendStart));
            }
        }
    }

    // Place on machine's offset X, Done.
    if (SetupPlacementPanel* place = probe.placeOnMachine(setupId)) {
        settle(500);
        UnitSpinBox* x = test::SetupPlacementPanelProbe(*place).offsetField(0);
        enter(x, QStringLiteral("#w / 7"));
        save(test::SetupPlacementPanelProbe(*place).snapshot(), "placement.png");
        // A value typed in another field leaves X its formula and its value unrounded.
        // (Tab: Return on a number would press Done.)
        enter(test::SetupPlacementPanelProbe(*place).offsetField(1), QStringLiteral("1"),
              Qt::Key_Tab);
        findIn<QPushButton>(place, QStringLiteral("placementDone"))->click();
        settle(500);
        const document::Setup& s = *doc->project().findSetup(setupId);
        check.expect(formulaOf(s.formulas, "placement_offset_x") == "#w / 7" && s.placement &&
                         std::abs(s.placement->offset.x() - 12.0 / 7.0) < 1e-9 &&
                         about(s.placement->offset.y(), 1.0) &&
                         formulaOf(s.formulas, "placement_offset_y").empty(),
                     QStringLiteral("Place on machine's offset X takes #w / 7 and keeps it as Y "
                                    "is typed (%1 mm, '%2', Y %3)")
                         .arg(s.placement ? s.placement->offset.x() : -1.0, 0, 'f', 9)
                         .arg(QString::fromStdString(formulaOf(s.formulas, "placement_offset_x")))
                         .arg(s.placement ? s.placement->offset.y() : -1.0));
    } else {
        check.expect(false, QStringLiteral("the setup can be placed on its machine"));
    }

    // The workholding dialog's Shift along jaws, OK.
    if (QPointer<WorkholdingSetupDialog> dialog = probe.setUpWorkholding(setupId)) {
        settle(500);
        auto* shift = findIn<UnitSpinBox>(dialog, QStringLiteral("setupJawShift"));
        check.expect(shift != nullptr, QStringLiteral("the workholding dialog has Shift"));
        if (shift) {
            enter(shift, QStringLiteral("#w / 6"));
            settle(300); // the dialog is built again
            save(test::WorkholdingSetupDialogProbe(*dialog).snapshot(), "workholding.png");
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
            settle(500);
            const document::Setup& s = *doc->project().findSetup(setupId);
            check.expect(formulaOf(s.formulas, "workholding_shift") == "#w / 6" && s.workholding &&
                             about(s.workholding->shift, 2.0),
                         QStringLiteral("OK sets Shift along jaws to #w / 6 (%1 mm)")
                             .arg(s.workholding ? s.workholding->shift : -1.0));
        }
    } else {
        check.expect(false, QStringLiteral("the setup has a workholding dialog"));
    }

    std::printf("formula places: %s\n", check.failed() == 0 ? "ok" : "FAILED");
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
