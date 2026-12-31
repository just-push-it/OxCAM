// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OperationDefaults.hpp"

#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Turning.hpp>

#include <QSettings>
#include <algorithm>
#include <string>
#include <vector>

namespace ocam::gui {
namespace {

QString settingsKey(std::string_view type) {
    return QStringLiteral("operationDefaults/") +
           QString::fromUtf8(type.data(), static_cast<int>(type.size()));
}

// What the settings hold for `type`, as saved (an object, or empty).
Json storedDefaults(std::string_view type) {
    const QByteArray text = QSettings().value(settingsKey(type)).toString().toUtf8();
    if (text.isEmpty()) {
        return Json::object();
    }
    Json stored = Json::parse(text.constData(), text.constData() + text.size(), nullptr,
                              /*allow_exceptions=*/false);
    return stored.is_object() ? stored : Json::object();
}

// A 3D operation's machining boundary had a side, "boundary_side" (DL-0103), gone in #373: the
// tool keeps inside the boundary. A default that machined outside a boundary would now cut
// inside it, so the boundary goes with the side and new operations start with none (#409), as
// a project's operation refuses to generate until its containment is chosen.
std::vector<std::string> dropBoundarySides() {
    std::vector<std::string> dropped;
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        Json values = storedDefaults(info.id);
        const auto it = values.find("boundary_side");
        if (it == values.end()) {
            continue;
        }
        const bool outside = it->is_string() && it->get<std::string>() == "outside";
        values.erase(it);
        const std::string key(strategies::kBoundaryKey);
        if (outside && values.contains(key) && values[key] != Json("none")) {
            values.erase(key);
            dropped.push_back(info.id);
        }
        setOperationDefaults(info.id, values);
    }
    return dropped;
}

} // namespace

bool validParameterValue(std::string_view type, const std::string& key, const Json& value) {
    const strategies::StrategyInfo* info = strategies::findStrategy(type);
    const strategies::ParamDef* def = info ? info->find(key) : nullptr;
    if (!def) {
        return false;
    }
    switch (def->kind) {
    case strategies::ParamKind::Boolean:
        return value.is_boolean();
    case strategies::ParamKind::Choice:
        return value.is_string() &&
               std::any_of(def->choices.begin(), def->choices.end(),
                           [&](const auto& c) { return c.first == value.get<std::string>(); });
    default:
        return value.is_number() && value.get<double>() >= def->min &&
               value.get<double>() <= def->max;
    }
}

Json operationDefaults(std::string_view type) {
    Json values = Json::object();
    const Json stored = storedDefaults(type);
    for (const auto& [key, value] : stored.items()) {
        if (validParameterValue(type, key, value)) {
            values[key] = value;
        }
    }
    return values;
}

void setOperationDefaults(std::string_view type, const Json& values) {
    QSettings settings;
    if (!values.is_object() || values.empty()) {
        settings.remove(settingsKey(type));
    } else {
        settings.setValue(settingsKey(type), QString::fromStdString(values.dump()));
    }
}

std::vector<std::string> migrateOperationDefaults() {
    QSettings settings;
    const QString legacy = QStringLiteral("smoothingDefault");
    // Off moves to each type's smoothing; on is the strategies' own default.
    if (settings.contains(legacy)) {
        const bool on = settings.value(legacy, true).toBool();
        settings.remove(legacy);
        for (const strategies::StrategyInfo& info : strategies::strategies()) {
            if (on || !info.find("smoothing")) {
                continue;
            }
            Json values = storedDefaults(info.id);
            if (!values.contains("smoothing")) {
                values["smoothing"] = false;
                setOperationDefaults(info.id, values);
            }
        }
    }
    // Turning's Clearance and Z range are rows of its Heights tab now (DL-0133), and its Stock to
    // leave has a value for the diameter and one for Z (DL-0149).
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        Json values = storedDefaults(info.id);
        const bool heights = strategies::adoptTurningHeights(info.id, values);
        if (strategies::adoptTurningStockToLeave(info.id, values) || heights) {
            setOperationDefaults(info.id, values);
        }
    }
    return dropBoundarySides();
}

} // namespace ocam::gui
