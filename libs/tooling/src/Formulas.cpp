// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/tooling/Formulas.hpp"

#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace ocam::tooling {
namespace {

constexpr double kMmPerFoot = 304.8;

std::string number(double v) {
    std::string s = fmt::format("{:.6f}", v);
    while (!s.empty() && s.back() == '0') {
        s.pop_back();
    }
    if (!s.empty() && s.back() == '.') {
        s.pop_back();
    }
    return s == "-0" ? "0" : s;
}

FormulaVariable var(std::string name, std::string description, FieldQuantity quantity, double value,
                    bool has, std::string missing = {}) {
    FormulaVariable v{std::move(name), std::move(description), quantity, std::nullopt, {}};
    if (has) {
        v.value = value;
    } else {
        v.missing = std::move(missing);
    }
    return v;
}

bool takesPitch(ToolType type) {
    return type == ToolType::Tap || type == ToolType::ThreadMill ||
           type == ToolType::ThreadingInsert;
}

bool takesWidth(ToolType type) {
    return type == ToolType::GroovingInsert || type == ToolType::PartingInsert;
}

} // namespace

std::string quantityUnit(FieldQuantity quantity, LengthUnit unit) {
    const bool inch = unit == LengthUnit::Inch;
    switch (quantity) {
    case FieldQuantity::Length:
        return inch ? "in" : "mm";
    case FieldQuantity::Feed:
        return inch ? "in/min" : "mm/min";
    case FieldQuantity::SurfaceSpeed:
        return inch ? "ft/min" : "m/min";
    case FieldQuantity::SpindleSpeed:
        return "rpm";
    case FieldQuantity::Angle:
        return "\xC2\xB0";
    case FieldQuantity::Time:
        return "s";
    case FieldQuantity::Area:
        return inch ? "in\xC2\xB2" : "mm\xC2\xB2";
    case FieldQuantity::Integer:
    case FieldQuantity::Number:
        break;
    }
    return {};
}

double toShown(FieldQuantity quantity, double internal, LengthUnit unit) noexcept {
    switch (quantity) {
    case FieldQuantity::Length:
        return fromMm(internal, unit);
    case FieldQuantity::Feed:
        return mmPerSecToFeedPerMin(internal, unit);
    case FieldQuantity::SurfaceSpeed:
        return unit == LengthUnit::Inch ? internal * 60.0 / kMmPerFoot : internal * 0.06;
    case FieldQuantity::SpindleSpeed:
        return internal * 60.0;
    case FieldQuantity::Angle:
        return radToDeg(internal);
    case FieldQuantity::Area:
        return unit == LengthUnit::Inch ? internal / (kMmPerInch * kMmPerInch) : internal;
    case FieldQuantity::Time:
    case FieldQuantity::Integer:
    case FieldQuantity::Number:
        break;
    }
    return internal;
}

double fromShown(FieldQuantity quantity, double shown, LengthUnit unit) noexcept {
    switch (quantity) {
    case FieldQuantity::Length:
        return toMm(shown, unit);
    case FieldQuantity::Feed:
        return feedPerMinToMmPerSec(shown, unit);
    case FieldQuantity::SurfaceSpeed:
        return unit == LengthUnit::Inch ? shown * kMmPerFoot / 60.0 : shown / 0.06;
    case FieldQuantity::SpindleSpeed:
        return shown / 60.0;
    case FieldQuantity::Angle:
        return degToRad(shown);
    case FieldQuantity::Area:
        return unit == LengthUnit::Inch ? shown * kMmPerInch * kMmPerInch : shown;
    case FieldQuantity::Time:
    case FieldQuantity::Integer:
    case FieldQuantity::Number:
        break;
    }
    return shown;
}

UnitConstant lengthConstants(LengthUnit unit) {
    return [unit](double value, std::string_view text) -> std::optional<double> {
        const std::optional<double> scale = unitScale(Quantity::Length, text);
        if (!scale) {
            return std::nullopt;
        }
        return fromMm(value * *scale, unit);
    };
}

std::vector<FormulaVariable> toolVariables(const Tool& tool, LengthUnit unit) {
    const MillGeometry& g = tool.mill;
    const TurningInsert& insert = tool.insert;
    const auto len = [unit](double mm) {
        return fromMm(mm, unit);
    };
    // A turning tool's values are its insert's: the milling ones it does not have.
    const bool turning = isTurningTool(tool.type);
    const auto mill = [turning](bool has) {
        return !turning && has;
    };
    const auto missing = [turning](const char* what) {
        return std::string(turning ? "the tool is a turning tool" : what);
    };
    std::vector<FormulaVariable> out;
    out.push_back(var("tool_diameter", "the tool's diameter", FieldQuantity::Length,
                      len(g.diameter), mill(g.diameter > 0.0),
                      missing("the tool has no diameter")));
    out.push_back(
        var("tool_corner_radius", "the tool's corner radius, or a turning insert's nose radius",
            FieldQuantity::Length, len(turning ? insert.noseRadius : g.cornerRadius), true));
    out.push_back(var("tool_flutes", "the tool's number of flutes", FieldQuantity::Integer,
                      g.flutes, mill(g.flutes > 0), missing("the tool has no flutes")));
    out.push_back(var("tool_flute_length", "the tool's flute length", FieldQuantity::Length,
                      len(g.fluteLength), mill(g.fluteLength > 0.0),
                      missing("the tool has no flute length")));
    out.push_back(var("tool_length", "the tool's stick-out from its holder", FieldQuantity::Length,
                      len(tool.stickout), tool.stickout > 0.0, "the tool has no stick-out"));
    out.push_back(var("tool_tip_angle", "the tool's tip angle", FieldQuantity::Angle,
                      radToDeg(g.tipAngle), mill(g.tipAngle > 0.0),
                      missing("the tool has no tip angle")));
    const bool pitched = takesPitch(tool.type);
    const double pitch = tool.type == ToolType::ThreadingInsert ? insert.threadPitch
                                                                : (pitched ? g.threadPitch : 0.0);
    out.push_back(var("tool_pitch", "the thread pitch of a tap, thread mill or threading insert",
                      FieldQuantity::Length, len(pitch), pitch > 0.0,
                      pitched ? "the tool has no thread pitch"
                              : "the tool is not a tap, thread mill or threading insert"));
    const bool wide = takesWidth(tool.type);
    out.push_back(
        var("tool_width", "the width of a grooving or parting insert", FieldQuantity::Length,
            len(wide ? insert.width : 0.0), wide && insert.width > 0.0,
            wide ? "the insert has no width" : "the tool is not a grooving or parting insert"));
    return out;
}

double variableValue(const std::vector<FormulaVariable>& variables, std::string_view name) {
    for (const FormulaVariable& v : variables) {
        if (v.name == name) {
            if (!v.value) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("#{} has no value: {}", name, v.missing));
            }
            return *v.value;
        }
    }
    throw Error(ErrorCode::InvalidArgument, fmt::format("unknown variable #{}", name));
}

std::string FormulaProblem::text() const {
    return fmt::format("{}: {} (at character {} of '{}')", label.empty() ? field : label, message,
                       position + 1, formula);
}

const std::vector<PresetField>& presetFormulaFields() {
    static const std::vector<PresetField> fields{
        {"surface_speed", "Cutting speed", FieldQuantity::SurfaceSpeed, 100000.0},
        {"spindle_rpm", "Spindle speed", FieldQuantity::SpindleSpeed, 1000000.0},
        {"feed_per_tooth", "Feed per tooth", FieldQuantity::Length, 100.0},
        {"feed_rate", "Feed rate", FieldQuantity::Feed, 1000000.0},
        {"plunge_feed", "Plunge feed", FieldQuantity::Feed, 1000000.0},
        {"ramp_feed", "Ramp feed", FieldQuantity::Feed, 1000000.0},
        {"lead_feed", "Lead feed", FieldQuantity::Feed, 1000000.0},
        {"link_feed", "Link feed", FieldQuantity::Feed, 1000000.0},
        {"pull_feed", "Pull feed", FieldQuantity::Feed, 1000000.0},
        {"lead_feed_per_rev", "Lead feed per revolution", FieldQuantity::Length, 100.0},
        {"part_off_end_feed", "Part-off end feed", FieldQuantity::Length, 100.0},
        {"ramp_angle", "Ramp angle", FieldQuantity::Angle, 90.0},
        {"axial_depth", "Axial depth", FieldQuantity::Length, 10000.0},
        {"radial_depth", "Radial depth", FieldQuantity::Length, 10000.0},
    };
    return fields;
}

const PresetField* findPresetField(std::string_view key) {
    for (const PresetField& f : presetFormulaFields()) {
        if (f.key == key) {
            return &f;
        }
    }
    return nullptr;
}

int presetFieldDecimals(const PresetField& field, LengthUnit unit) {
    switch (field.quantity) {
    case FieldQuantity::Length:
        return unit == LengthUnit::Inch ? 5 : 4;
    case FieldQuantity::Feed:
    case FieldQuantity::SurfaceSpeed:
        return 1;
    case FieldQuantity::SpindleSpeed:
        return 0;
    default:
        return 2;
    }
}

double presetFieldValue(const PresetField& field, const CuttingPreset& p, const Tool& tool,
                        LengthUnit unit) {
    const std::string& k = field.key;
    double internal = 0.0;
    if (k == "surface_speed") {
        internal = p.surfaceSpeed;
    } else if (k == "spindle_rpm") {
        internal = p.spindleSpeed(tool.mill.diameter);
    } else if (k == "feed_per_tooth") {
        internal = p.feedPerTooth;
    } else if (k == "feed_rate") {
        internal = p.feedRate(tool.mill.diameter, tool.mill.flutes);
    } else if (k == "plunge_feed") {
        internal = p.plungeFeed;
    } else if (k == "ramp_feed") {
        internal = p.rampFeed;
    } else if (k == "lead_feed") {
        internal = p.leadFeed;
    } else if (k == "link_feed") {
        internal = p.linkFeed;
    } else if (k == "pull_feed") {
        internal = p.pullFeed;
    } else if (k == "lead_feed_per_rev") {
        internal = p.leadFeedPerRev;
    } else if (k == "part_off_end_feed") {
        internal = p.partOffEndFeed;
    } else if (k == "ramp_angle") {
        internal = p.rampAngle;
    } else if (k == "axial_depth") {
        internal = p.axialDepth;
    } else if (k == "radial_depth") {
        internal = p.radialDepth;
    }
    return toShown(field.quantity, internal, unit);
}

namespace {

/// Stores a preset field's value as shown in `unit`. Throws Error when it cannot be stored (a
/// spindle speed for a tool without a diameter).
void storePresetField(const PresetField& field, CuttingPreset& p, const Tool& tool, LengthUnit unit,
                      double shown) {
    const std::string& k = field.key;
    const double v = fromShown(field.quantity, shown, unit);
    const double d = tool.mill.diameter;
    if (k == "surface_speed") {
        p.surfaceSpeed = v;
    } else if (k == "spindle_rpm") {
        if (d <= 0.0) {
            throw Error(ErrorCode::InvalidArgument,
                        "the tool has no diameter to give a spindle speed a cutting speed");
        }
        p.surfaceSpeed = v * kPi * d;
    } else if (k == "feed_per_tooth") {
        p.feedPerTooth = v;
    } else if (k == "feed_rate") {
        const double n = p.spindleSpeed(d);
        const int z = std::max(tool.mill.flutes, 0);
        if (n <= 0.0 || z <= 0) {
            throw Error(ErrorCode::InvalidArgument,
                        "a feed rate needs a spindle speed and flutes to give a feed per tooth");
        }
        p.feedPerTooth = v / (z * n);
    } else if (k == "plunge_feed") {
        p.plungeFeed = v;
    } else if (k == "ramp_feed") {
        p.rampFeed = v;
    } else if (k == "lead_feed") {
        p.leadFeed = v;
    } else if (k == "link_feed") {
        p.linkFeed = v;
    } else if (k == "pull_feed") {
        p.pullFeed = v;
    } else if (k == "lead_feed_per_rev") {
        p.leadFeedPerRev = v;
    } else if (k == "part_off_end_feed") {
        p.partOffEndFeed = v;
    } else if (k == "ramp_angle") {
        p.rampAngle = v;
    } else if (k == "axial_depth") {
        p.axialDepth = v;
    } else if (k == "radial_depth") {
        p.radialDepth = v;
    }
}

std::vector<FormulaProblem> applyTo(CuttingPreset& p, const Tool& tool) {
    std::vector<FormulaProblem> problems;
    const LengthUnit unit = tool.unit;
    const std::vector<FormulaVariable> variables = toolVariables(tool, unit);
    const UnitConstant units = lengthConstants(unit);
    for (const auto& [key, text] : p.formulas) {
        if (!findPresetField(key)) {
            problems.push_back({key, key, text, "no such field of a cutting preset", 0});
        }
    }
    for (const PresetField& field : presetFormulaFields()) {
        const auto it = p.formulas.find(field.key);
        if (it == p.formulas.end()) {
            continue;
        }
        FormulaProblem problem{field.key, field.label, it->second, {}, 0};
        try {
            const double value = roundToDecimals(
                evaluateFormula(
                    it->second,
                    [&](std::string_view name) { return variableValue(variables, name); }, units),
                presetFieldDecimals(field, unit));
            if (value < 0.0 || value > field.max) {
                problem.message = fmt::format("{} is outside the field's range (0 to {})",
                                              number(value), number(field.max));
                problems.push_back(std::move(problem));
                continue;
            }
            storePresetField(field, p, tool, unit, value);
        } catch (const FormulaError& e) {
            problem.message = e.what();
            problem.position = e.position();
            problems.push_back(std::move(problem));
        } catch (const Error& e) {
            problem.message = e.what();
            problems.push_back(std::move(problem));
        }
    }
    return problems;
}

} // namespace

std::vector<FormulaProblem> applyPresetFormulas(Tool& tool) {
    std::vector<FormulaProblem> problems;
    for (CuttingPreset& p : tool.presets) {
        if (p.formulas.empty()) {
            continue;
        }
        std::vector<FormulaProblem> some = applyTo(p, tool);
        problems.insert(problems.end(), std::make_move_iterator(some.begin()),
                        std::make_move_iterator(some.end()));
    }
    return problems;
}

std::vector<FormulaProblem> presetFormulaProblems(const Tool& tool, const CuttingPreset& preset) {
    if (preset.formulas.empty()) {
        return {};
    }
    CuttingPreset copy = preset;
    return applyTo(copy, tool);
}

} // namespace ocam::tooling
