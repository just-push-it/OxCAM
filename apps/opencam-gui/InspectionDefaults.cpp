// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InspectionDefaults.hpp"

#include <ocam/foundation/Json.hpp>

#include <QByteArray>
#include <QSettings>
#include <QString>
#include <exception>
#include <string>

namespace ocam::gui {
namespace {

QString settingsKey(document::MeasurementType type) {
    return QStringLiteral("inspectionTolerances/") +
           QString::fromStdString(std::string(document::toString(type)));
}

} // namespace

ToleranceDefaults inspectionDefaults() {
    ToleranceDefaults defaults;
    const QSettings settings;
    for (const document::MeasurementType type : document::measurementTypes()) {
        const QByteArray text = settings.value(settingsKey(type)).toString().toUtf8();
        if (text.isEmpty() || document::isNote(type)) {
            continue;
        }
        try {
            const auto t = document::toleranceFromJson(Json::parse(text.toStdString()));
            if (t.form != document::ToleranceForm::Limits) { // sizes: no default for any nominal
                defaults[type] = t;
            }
        } catch (const std::exception&) {
            // Not a tolerance: the type has no default of its own.
        }
    }
    return defaults;
}

void setInspectionDefaults(const ToleranceDefaults& defaults) {
    QSettings settings;
    for (const document::MeasurementType type : document::measurementTypes()) {
        const auto it = defaults.find(type);
        if (it == defaults.end() || it->second == document::CharacteristicTolerance{}) {
            settings.remove(settingsKey(type));
        } else {
            settings.setValue(settingsKey(type),
                              QString::fromStdString(document::toJson(it->second).dump()));
        }
    }
}

document::CharacteristicTolerance startingTolerance(document::MeasurementType type) {
    const ToleranceDefaults defaults = inspectionDefaults();
    const auto it = defaults.find(type);
    return it == defaults.end() ? document::CharacteristicTolerance{} : it->second;
}

} // namespace ocam::gui
