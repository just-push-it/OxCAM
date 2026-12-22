// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InspectionDefaultsCheck.hpp"

#include "InspectionDefaults.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "PreferencesDialog.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "Units.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Inspection.hpp>

#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QEventLoop>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace ocam::gui {

using test::MainWindowProbe;
using F = document::ToleranceForm;
using T = document::MeasurementType;
using Tolerance = document::CharacteristicTolerance;

int checkInspectionDefaults(MainWindow& window, const QString& screenshots) {
    MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", what.c_str(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto settle = [] {
        for (int i = 0; i < 10; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        }
    };
    const auto named = [&](const QString& suffix) {
        QString file = screenshots;
        return file.insert(file.lastIndexOf(QLatin1Char('.')), suffix);
    };
    const auto same = [](const Tolerance& a, const Tolerance& b) {
        return a.form == b.form && std::abs(a.plus - b.plus) < 1e-9 &&
               std::abs(a.upper - b.upper) < 1e-9 && std::abs(a.lower - b.lower) < 1e-9;
    };
    const auto choose = [&](QWidget& parent, const QString& name, int data) {
        auto* combo = parent.findChild<QComboBox*>(name);
        const int index = combo ? combo->findData(data) : -1;
        expect(index >= 0, "there is " + name.toStdString());
        if (index >= 0) {
            combo->setCurrentIndex(index);
            emit combo->activated(index);
            settle();
        }
    };
    const auto type = [&](QWidget& parent, const QString& name, double value) {
        auto* box = parent.findChild<UnitSpinBox*>(name);
        expect(box != nullptr, "there is " + name.toStdString());
        if (box) {
            box->setValue(value);
            settle();
        }
    };

    // -- Preferences
    QSettings().remove(QStringLiteral("inspectionTolerances"));
    setPreferredUnit(LengthUnit::Inch);
    const auto pref = [](const char* name) {
        return QStringLiteral("inspectionDefault_") + QLatin1String(name);
    };
    {
        PreferencesDialog dialog(window.commands());
        const auto* plus = dialog.findChild<UnitSpinBox*>(pref("diameter_plus"));
        expect(plus && plus->value() == 0.0, "a default is 0 until the user sets one");
        type(dialog, pref("diameter_plus"), 0.002);
        dialog.reject();
    }
    expect(inspectionDefaults().empty(), "Cancel keeps nothing");
    {
        PreferencesDialog dialog(window.commands());
        dialog.accept();
    }
    expect(inspectionDefaults().empty(), "OK without a change keeps ±0");
    {
        PreferencesDialog dialog(window.commands());
        dialog.showPage(PreferencesDialog::InspectionTolerances);
        type(dialog, pref("diameter_plus"), 0.0001);
        choose(dialog, pref("distance_form"), static_cast<int>(F::Deviations));
        type(dialog, pref("distance_upper"), 0.005);
        type(dialog, pref("distance_lower"), -0.002);
        type(dialog, pref("angle_plus"), 0.5);
        if (!screenshots.isEmpty()) {
            dialog.show();
            settle();
            expect(dialog.grab().save(named(QStringLiteral("_preferences"))), "saved preferences");
        }
        dialog.accept();
    }
    const auto kept = [&] {
        auto now = inspectionDefaults();
        return now.size() == 3 && same(now[T::Diameter], {.plus = 0.00254}) &&
               same(now[T::Distance], {.form = F::Deviations, .upper = 0.127, .lower = -0.0508}) &&
               same(now[T::Angle], {.plus = 0.5});
    };
    expect(kept(), "inches are kept in mm, angles in degrees");
    setPreferredUnit(LengthUnit::Millimeter);
    {
        PreferencesDialog dialog(window.commands());
        dialog.accept();
    }
    expect(kept(), "OK in millimetres leaves the values set in inches as they were");
    // A tolerance too small to show in inches: back in millimetres it shows as it is kept.
    setInspectionDefaults(
        {{T::Diameter, {.plus = 0.0001}},
         {T::Distance, {.form = F::Deviations, .upper = 0.0002, .lower = -0.0001}}});
    {
        PreferencesDialog dialog(window.commands());
        auto* unit = dialog.findChild<QComboBox*>(QStringLiteral("preferencesUnit"));
        const auto shows = [&](const char* name, double value) {
            const auto* box = dialog.findChild<UnitSpinBox*>(pref(name));
            return box && std::abs(box->value() - value) < 1e-9;
        };
        const auto inMillimetres = [&] {
            return shows("diameter_plus", 0.0001) && shows("distance_upper", 0.0002) &&
                   shows("distance_lower", -0.0001);
        };
        expect(unit && inMillimetres(), "small tolerances show in millimetres");
        if (unit) {
            unit->setCurrentIndex(1);
            unit->setCurrentIndex(0);
        }
        expect(inMillimetres(), "and still do after a look at them in inches");
    }
    ToleranceDefaults defaults;
    defaults[T::Diameter] = {.plus = 0.05};
    defaults[T::Distance] = {.form = F::Deviations, .upper = 0.1, .lower = -0.2};
    defaults[T::Angle] = {.plus = 0.5};
    setInspectionDefaults(defaults);

    // -- The inspection page
    const std::vector<document::Characteristic>& plan =
        probe.document()->project().inspection.characteristics;
    PropertyPanel* panel = probe.propertyPanel();
    probe.tree()->select(Selection(Selection::Kind::Inspection, Uuid()));
    settle();
    const auto add = [&] {
        if (auto* button = panel->findChild<QPushButton*>(QStringLiteral("inspectionAdd"))) {
            button->click();
            settle();
        }
    };
    const auto setType = [&](T t) {
        choose(*panel, QStringLiteral("inspectionType"), static_cast<int>(t));
    };
    const auto setForm = [&](F f) {
        choose(*panel, QStringLiteral("inspectionToleranceForm"), static_cast<int>(f));
    };
    const auto showRow = [&](int row) {
        if (auto* table = panel->findChild<QTableWidget*>(QStringLiteral("inspectionPlanTable"))) {
            table->setCurrentCell(row, 0);
            settle();
        }
    };
    const auto last = [&](std::size_t count, T t, const Tolerance& tolerance) {
        return plan.size() == count && plan.back().type == t &&
               same(plan.back().tolerance, tolerance);
    };
    add();
    expect(last(1, T::Diameter, defaults[T::Diameter]), "the first takes the type's default");
    setType(T::Distance);
    expect(last(1, T::Distance, defaults[T::Distance]), "its type changed, that type's default");
    probe.undo();
    settle();
    expect(last(1, T::Diameter, defaults[T::Diameter]), "one undo takes both back");
    setType(T::Angle);
    expect(last(1, T::Angle, defaults[T::Angle]), "and a type chosen then brings its default");
    setType(T::Note);
    setType(T::Diameter);
    expect(last(1, T::Diameter, defaults[T::Diameter]), "also by way of a note");

    // The next one: its type's default again, whatever the first was changed to.
    type(*panel, QStringLiteral("inspectionPlus"), 0.03);
    setType(T::Angle);
    expect(last(1, T::Angle, {.plus = 0.03}), "a tolerance edited stays when the type changes");
    add();
    expect(last(2, T::Diameter, defaults[T::Diameter]), "the second takes the default too");
    setForm(F::Limits);
    setForm(F::Deviations);
    setType(T::Distance);
    expect(last(2, T::Distance, {.form = F::Deviations, .upper = 0.05, .lower = -0.05}),
           "a form chosen counts as an edit");

    // Another one shown in between: no longer new.
    add();
    showRow(0);
    showRow(2);
    setType(T::Angle);
    expect(last(3, T::Angle, defaults[T::Diameter]),
           "once another was shown, a type change leaves the tolerance alone");

    // Undo of Add; Preferences changed: no measurement changes.
    const std::vector<document::Characteristic> three = plan;
    add();
    probe.undo();
    settle();
    expect(plan == three, "undo takes the new one away and nothing else");
    setInspectionDefaults({{T::Diameter, {.plus = 1.0}}, {T::Radius, {.plus = 2.0}}});
    probe.tree()->select(Selection(Selection::Kind::Inspection, Uuid()));
    settle();
    expect(plan == three, "Preferences changed change no measurement");
    add();
    setType(T::Radius);
    expect(last(4, T::Radius, {.plus = 2.0}), "a new one takes the changed default");
    if (!screenshots.isEmpty()) {
        expect(test::grabWithView(window, *probe.view()).save(named(QStringLiteral("_plan"))),
               "saved the plan");
    }

    // Saved right after it was added and opened again in the same window: no longer new. Last:
    // the document the lines above look at is gone.
    add();
    const document::Characteristic added = plan.back();
    QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("inspection_defaults.ocam"));
    probe.saveAs(std::filesystem::path(file.toStdU16String()));
    bool opened = false;
    {
        QEventLoop loop;
        QObject::connect(&window, &MainWindow::loadFinished, &loop, [&](bool ok) {
            opened = ok;
            loop.quit();
        });
        QTimer::singleShot(60000, &loop, &QEventLoop::quit);
        window.openFile(file);
        loop.exec();
    }
    settle();
    expect(opened, "the project saved opens again");
    probe.tree()->select(Selection(Selection::Kind::Inspection, Uuid()));
    settle();
    const auto reopened = [&] {
        return probe.document()->project().inspection.characteristics.back();
    };
    expect(reopened() == added, "with the measurement as it was added");
    if (auto* table = panel->findChild<QTableWidget*>(QStringLiteral("inspectionPlanTable"));
        table && !panel->findChild<QComboBox*>(QStringLiteral("inspectionType"))) {
        table->setCurrentCell(table->rowCount() - 1, 0);
        settle();
    }
    setType(T::Radius);
    expect(reopened().type == T::Radius && same(reopened().tolerance, added.tolerance),
           "a type change there leaves its tolerance alone");
    probe.newDocument(); // gives the file's lock back before its folder goes
    return failed;
}

} // namespace ocam::gui
