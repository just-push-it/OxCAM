// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ParamEditors.hpp"

#include "Translations.hpp"
#include "Units.hpp"

#include <ocam/foundation/Error.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <algorithm>
#include <cmath>

namespace ocam::gui {
namespace {

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

} // namespace

QWidget* createParamEditor(const strategies::ParamDef& def, const Json* current, LengthUnit unit,
                           std::function<void(const Json&)> changed, const tooling::Tool* tool,
                           const FieldFormula* formula) {
    QWidget* editor = nullptr;
    switch (def.kind) {
    case strategies::ParamKind::Choice: {
        auto* combo = new QComboBox;
        for (const auto& [value, text] : def.choices) {
            combo->addItem(trStrategy(text), qs(value));
        }
        const std::string value =
            current && current->is_string() ? current->get<std::string>() : def.defaultChoice;
        // A value that is none of the choices (a containment still to choose, #373): none shown.
        combo->setCurrentIndex(combo->findData(qs(value)));
        QObject::connect(combo, &QComboBox::currentIndexChanged, combo, [combo, changed] {
            changed(Json(combo->currentData().toString().toStdString()));
        });
        editor = combo;
        break;
    }
    case strategies::ParamKind::Boolean: {
        auto* check = new QCheckBox;
        check->setChecked(current && current->is_boolean() ? current->get<bool>()
                                                           : def.defaultValue != 0.0);
        QObject::connect(check, &QCheckBox::toggled, check,
                         [changed](bool on) { changed(Json(on)); });
        editor = check;
        break;
    }
    case strategies::ParamKind::Integer: {
        // A spindle speed shows its unit after the number, as the Cutting tab's own (#372).
        const bool rpm = def.key == "spindle_rpm" || def.key == "max_rpm" || def.key == "rpm";
        if (formula) {
            // A whole number that may be a formula's (no unit converted; the quantity is not
            // used).
            auto* box = new UnitSpinBox(Quantity::Length, rpm ? QStringLiteral("rpm") : QString());
            box->setDecimals(0);
            box->setRange(def.min, def.max);
            box->setKeyboardTracking(false);
            box->setValue(current && current->is_number() ? current->get<double>()
                                                          : def.defaultValue);
            QObject::connect(box, &QDoubleSpinBox::valueChanged, box, [changed](double v) {
                changed(Json(static_cast<int>(std::lround(v))));
            });
            box->enableFormulas(*formula);
            editor = box;
            break;
        }
        auto* spin = new QSpinBox;
        if (rpm) {
            spin->setSuffix(QStringLiteral(" rpm"));
        }
        spin->setRange(static_cast<int>(def.min), static_cast<int>(def.max));
        spin->setValue(current && current->is_number() ? current->get<int>()
                                                       : static_cast<int>(def.defaultValue));
        QObject::connect(spin, &QSpinBox::valueChanged, spin,
                         [changed](int v) { changed(Json(v)); });
        editor = spin;
        break;
    }
    default: {
        const bool inch = unit == LengthUnit::Inch;
        // A value with a unit may be typed in any unit of its quantity.
        QDoubleSpinBox* spin = nullptr;
        switch (def.kind) {
        case strategies::ParamKind::Length:
            spin = new UnitSpinBox(Quantity::Length, lengthUnitText(unit));
            break;
        case strategies::ParamKind::Angle:
            spin = new UnitSpinBox(Quantity::Angle, degreeText());
            break;
        case strategies::ParamKind::Time:
            spin = new UnitSpinBox(Quantity::Time, QStringLiteral("s"));
            break;
        case strategies::ParamKind::Feed:
            spin = new UnitSpinBox(Quantity::Feed, feedUnitText(unit));
            break;
        case strategies::ParamKind::SurfaceSpeed:
            spin = new UnitSpinBox(Quantity::SurfaceSpeed, surfaceSpeedUnitText(unit));
            break;
        case strategies::ParamKind::Area:
            spin = new UnitSpinBox(Quantity::Area, areaUnitText(unit));
            break;
        default:
            spin = formula ? new UnitSpinBox(Quantity::Length, QString()) : new QDoubleSpinBox;
            break;
        }
        // Stored value = shown value * scale (mm and m/min in the parameter object).
        double scale = 1.0;
        if ((def.kind == strategies::ParamKind::Length ||
             def.kind == strategies::ParamKind::Feed) &&
            inch) {
            scale = 25.4; // mm per inch, and mm/min per in/min
        } else if (def.kind == strategies::ParamKind::SurfaceSpeed && inch) {
            scale = 0.3048; // m/min per ft/min
        } else if (def.kind == strategies::ParamKind::Area && inch) {
            scale = 25.4 * 25.4; // mm² per in²
        }
        spin->setRange(def.min / scale, def.max / scale);
        spin->setKeyboardTracking(false);
        switch (def.kind) {
        case strategies::ParamKind::Length:
            spin->setDecimals(lengthDecimals(unit));
            break;
        case strategies::ParamKind::Angle:
            spin->setDecimals(2);
            break;
        case strategies::ParamKind::Time:
            spin->setDecimals(2);
            break;
        case strategies::ParamKind::Feed:
            spin->setDecimals(inch ? 2 : 0);
            spin->setSingleStep(inch ? 1.0 : 10.0);
            break;
        case strategies::ParamKind::SurfaceSpeed:
            spin->setDecimals(0);
            spin->setSingleStep(10.0);
            break;
        case strategies::ParamKind::Area:
            spin->setDecimals(inch ? 6 : 3);
            spin->setSingleStep(inch ? 0.0001 : 0.1);
            break;
        default:
            spin->setDecimals(3);
            spin->setSingleStep(0.05);
            break;
        }
        // Not set: the descriptor's default, or the value it takes from the tool ("From the
        // tool" below the range when there is no tool to take it from).
        double shown = def.defaultValue;
        bool fromTool = false;
        if (current && current->is_number()) {
            shown = current->get<double>();
        } else if (def.toolDefault && tool) {
            try {
                shown = def.toolDefault(*tool);
            } catch (const Error&) {
                // a tool without that size: the plain default
            }
        } else if (def.toolDefault) {
            fromTool = true;
            spin->setMinimum(spin->minimum() - spin->singleStep());
            spin->setSpecialValueText(QObject::tr("From the tool"));
        }
        spin->setValue(fromTool ? spin->minimum() : shown / scale);
        const double lowest = def.min / scale;
        QObject::connect(spin, &QDoubleSpinBox::valueChanged, spin,
                         [changed, scale, lowest](double v) {
                             if (v >= lowest - 1e-12) {
                                 changed(Json(v * scale));
                             }
                         });
        if (auto* box = qobject_cast<UnitSpinBox*>(spin); box && formula) {
            box->enableFormulas(*formula);
        }
        editor = spin;
        break;
    }
    }
    editor->setToolTip(trStrategy(def.help));
    return editor;
}

} // namespace ocam::gui
