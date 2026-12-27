// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OperationDefaultsCheck.hpp"

#include "MainWindow.hpp"
#include "OperationDefaults.hpp"
#include "PreferencesDialog.hpp"

#include <ocam/strategies/Common.hpp>

#include <QComboBox>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QScrollArea>
#include <QSettings>
#include <QStringList>
#include <cstdio>
#include <string>
#include <vector>

namespace ocam::gui {
namespace {

int failed = 0;

void expect(bool ok, const char* what) {
    std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
    failed += ok ? 0 : 1;
}

// What an earlier version saved for `type` (Preferences > Operation Defaults).
void save(const char* type, const char* json) {
    QSettings().setValue(QStringLiteral("operationDefaults/") + QLatin1String(type),
                         QString::fromUtf8(json));
}

/// The editor of a row of the Operation Defaults page.
template <class Editor> Editor* editorOf(QWidget& page, const QString& label) {
    for (QFormLayout* form : page.findChildren<QFormLayout*>()) {
        for (int row = 0; row < form->rowCount(); ++row) {
            const QLayoutItem* name = form->itemAt(row, QFormLayout::LabelRole);
            const QLayoutItem* field = form->itemAt(row, QFormLayout::FieldRole);
            const auto* text = name ? qobject_cast<QLabel*>(name->widget()) : nullptr;
            if (text && field && field->widget() && text->text() == label) {
                return field->widget()->findChild<Editor*>();
            }
        }
    }
    return nullptr;
}

/// The Stock shown for new Rough operations follows their Z back, typed in (#449).
void checkFollowing(const CommandRegistry& commands) {
    PreferencesDialog dialog(commands);
    dialog.showPage(PreferencesDialog::OperationDefaults);
    dialog.showOperationType("turn_rough");
    QScrollArea* area = nullptr;
    for (QScrollArea* a : dialog.findChildren<QScrollArea*>()) {
        if (a->widget() && editorOf<QComboBox>(*a->widget(), QStringLiteral("Stock"))) {
            area = a;
        }
    }
    expect(area, "Rough has a Stock default");
    if (!area) {
        return;
    }
    const auto stock = [&] {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const auto* combo = editorOf<QComboBox>(*area->widget(), QStringLiteral("Stock"));
        return combo ? combo->currentData().toString() : QString();
    };
    expect(stock() == QLatin1String("whole"), "whole while its Z rows limit nothing");
    auto* back = editorOf<QDoubleSpinBox>(*area->widget(), QStringLiteral("Z back offset"));
    expect(back, "Rough has a Z back offset default");
    if (!back) {
        return;
    }
    back->setValue(5.0);
    expect(stock() == QLatin1String("remaining"), "remaining once the Z back is limited");
    expect(editorOf<QDoubleSpinBox>(*area->widget(), QStringLiteral("Z back offset")) == back,
           "the field typed in stays");
    back->setValue(0.0);
    expect(stock() == QLatin1String("whole"), "whole again without the limit");
}

bool has(const Json& values, std::string_view key) {
    return values.contains(std::string(key));
}

} // namespace

int checkOperationDefaults(const QString& screenshot) {
    QSettings().remove(QStringLiteral("operationDefaults"));
    // 3D roughing within the part's box, outside it (the issue's settings).
    save("zlevel_rough", R"({"boundary": "box", "boundary_side": "outside"})");
    // Parallel finishing outside the silhouette, with a value of its own.
    save("parallel3d",
         R"({"boundary": "silhouette", "boundary_side": "outside", "scallop_height": 0.7})");
    // 3D contour inside the box: it cuts the same.
    save("contour3d", R"({"boundary": "box", "boundary_side": "inside"})");
    // Pencil outside no boundary: nothing to drop.
    save("pencil3d", R"({"boundary_side": "outside", "corner_angle": 30})");
    // Turning's Clearance, on the Heights tab since #449, and its one Stock to leave (#605).
    save("turn_rough", R"({"clearance": 1.5, "retract": 0.7, "stock_to_leave": 0.4})");
    const std::vector<std::string> dropped = migrateOperationDefaults();
    expect(dropped == std::vector<std::string>{"zlevel_rough", "parallel3d"},
           "the two that machined outside a boundary are named");

    const Json rough = operationDefaults("zlevel_rough");
    expect(!has(rough, strategies::kBoundaryKey), "3D roughing outside the box: no boundary");
    const Json parallel = operationDefaults("parallel3d");
    expect(!has(parallel, strategies::kBoundaryKey),
           "parallel outside the silhouette: no boundary");
    expect(parallel.value("scallop_height", 0.0) == 0.7, "parallel keeps its scallop height");
    const Json contour = operationDefaults("contour3d");
    expect(contour.value(std::string(strategies::kBoundaryKey), std::string()) == "box",
           "3D contour inside the box keeps it");
    const Json pencil = operationDefaults("pencil3d");
    expect(!has(pencil, strategies::kBoundaryKey) && pencil.value("corner_angle", 0.0) == 30.0,
           "pencil keeps its corner angle");
    const Json turning = operationDefaults("turn_rough");
    expect(turning == Json{{"clearance_offset", 3.0},
                           {"feed_offset", 3.0},
                           {"retract", 0.7},
                           {"stock_to_leave_x", 0.8},
                           {"stock_to_leave_z", 0.4}},
           "rough turning keeps its clearance and its stock to leave, on the diameter");
    // The side is gone from the settings too, not only filtered out on reading.
    const QString stored =
        QSettings().value(QStringLiteral("operationDefaults/parallel3d")).toString();
    expect(!stored.contains(QLatin1String("boundary_side")), "the side is gone from the settings");

    // Once: the next start has nothing to say.
    expect(migrateOperationDefaults().empty(), "the next start says nothing");
    expect(operationDefaults("turn_rough") == turning, "and changes nothing again");

    // The window says it once, naming the types.
    MainWindow window;
    window.showDroppedBoundaryDefaults(dropped);
    checkFollowing(window.commands());
    QCoreApplication::processEvents();
    auto* box = window.findChild<QMessageBox*>(QStringLiteral("droppedBoundaryDefaults"));
    expect(box && box->isVisible(), "the window says so");
    const QStringList names = box ? box->informativeText().split(QLatin1Char('\n')) : QStringList();
    expect(names ==
               QStringList{QStringLiteral("3D roughing"), QStringLiteral("3D parallel finishing")},
           "it names 3D roughing and 3D parallel finishing");
    if (!screenshot.isEmpty()) {
        expect(box && box->grab().save(screenshot), "the message is saved");
    }
    if (box) {
        box->close();
    }

    std::printf("operation defaults check: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
