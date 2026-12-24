// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Formulas.hpp"

#include "ocam/document/Document.hpp"
#include "ocam/document/ModelPlacement.hpp"
#include "ocam/document/Patterns.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Simulate.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Formula.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Strategies.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <utility>

namespace ocam::document {
namespace {

using tooling::FieldQuantity;
using tooling::FormulaProblem;
using tooling::FormulaVariable;

constexpr std::string_view kOverrides = "preset_overrides.";
constexpr std::string_view kHeights = "heights.";
constexpr std::string_view kLimits = "limits.";
constexpr std::string_view kOrientation = "orientation.";
constexpr std::string_view kContour = "contour.";
constexpr double kMaxLengthMm = 100000.0; // as the length fields take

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

std::optional<FieldQuantity> quantityOf(strategies::ParamKind kind) {
    switch (kind) {
    case strategies::ParamKind::Length:
        return FieldQuantity::Length;
    case strategies::ParamKind::Angle:
        return FieldQuantity::Angle;
    case strategies::ParamKind::Integer:
        return FieldQuantity::Integer;
    case strategies::ParamKind::Time:
        return FieldQuantity::Time;
    case strategies::ParamKind::Area:
        return FieldQuantity::Area;
    case strategies::ParamKind::SurfaceSpeed:
        return FieldQuantity::SurfaceSpeed;
    case strategies::ParamKind::Feed:
        return FieldQuantity::Feed;
    case strategies::ParamKind::Boolean:
    case strategies::ParamKind::Choice:
        break;
    }
    return std::nullopt;
}

/// How many of a parameter's units (as the parameter object has it: mm, degrees, seconds, m/min,
/// mm/min) one shown unit is.
double parameterScale(FieldQuantity quantity, LengthUnit unit) {
    if (unit != LengthUnit::Inch) {
        return 1.0;
    }
    switch (quantity) {
    case FieldQuantity::Length:
    case FieldQuantity::Feed:
        return kMmPerInch; // mm per inch, mm/min per in/min
    case FieldQuantity::Area:
        return kMmPerInch * kMmPerInch; // mm² per in²
    case FieldQuantity::SurfaceSpeed:
        return 0.3048; // m/min per ft/min
    default:
        return 1.0;
    }
}

/// Length fields (LengthSpinBox) show one decimal more than lengths elsewhere.
int lengthFieldDecimals(LengthUnit unit) {
    return unit == LengthUnit::Inch ? 5 : 4;
}

struct Context {
    const tooling::Tool* tool = nullptr;
    const tooling::CuttingPreset* preset = nullptr;
    const strategies::StrategyInfo* info = nullptr;
    /// Its setup's variables and the project's (DL-0126), after the operation's own.
    std::vector<FormulaVariable> outer;
};

/// The operation's tool, preset and strategy; with `geometry`, also the variables of the scopes
/// around it (`outer`).
Context contextOf(const Project& project, const Operation& op,
                  const FormulaGeometry* geometry = nullptr, const Setup* in = nullptr) {
    Context c;
    if (geometry) {
        const Setup* setup = nullptr;
        if (!project.findOperation(op.id, &setup)) {
            setup = in; // one being added to it
        }
        c.outer = setup ? setupVariables(project, *setup, *geometry)
                        : projectScopeVariables(project, *geometry);
    }
    c.tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
    c.preset = c.tool && op.presetId ? c.tool->findPreset(*op.presetId) : nullptr;
    c.info = strategies::findStrategy(op.type);
    return c;
}

bool isOverride(std::string_view key) {
    return key.substr(0, kOverrides.size()) == kOverrides;
}

std::optional<double> PresetOverrides::*overrideMember(std::string_view field) {
    static const std::map<std::string, std::optional<double> PresetOverrides::*, std::less<>>
        members{{"surface_speed", &PresetOverrides::surfaceSpeed},
                {"spindle_rpm", &PresetOverrides::surfaceSpeed},
                {"feed_per_tooth", &PresetOverrides::feedPerTooth},
                {"feed_per_rev", &PresetOverrides::feedPerTooth},
                {"feed_rate", &PresetOverrides::feedPerTooth},
                {"plunge_feed", &PresetOverrides::plungeFeed},
                {"ramp_feed", &PresetOverrides::rampFeed},
                {"lead_feed", &PresetOverrides::leadFeed},
                {"link_feed", &PresetOverrides::linkFeed},
                {"pull_feed", &PresetOverrides::pullFeed},
                {"lead_feed_per_rev", &PresetOverrides::leadFeedPerRev},
                {"part_off_end_feed", &PresetOverrides::partOffEndFeed},
                {"axial_depth", &PresetOverrides::axialDepth},
                {"radial_depth", &PresetOverrides::radialDepth}};
    const auto it = members.find(field);
    return it == members.end() ? nullptr : it->second;
}

HeightSetting* heightOf(OperationHeights& h, std::string_view name) {
    if (name == "clearance") {
        return &h.clearance;
    }
    if (name == "retract") {
        return &h.retract;
    }
    if (name == "feed") {
        return &h.feed;
    }
    if (name == "top") {
        return &h.top;
    }
    if (name == "bottom") {
        return &h.bottom;
    }
    return nullptr;
}

LimitSetting* limitOf(OperationLimits& l, std::string_view name) {
    if (name == "front") {
        return &l.front;
    }
    if (name == "back") {
        return &l.back;
    }
    return nullptr;
}

std::vector<OperationField> fieldsOf(const Context& c, const Operation& op, LengthUnit unit) {
    std::vector<OperationField> out;
    if (c.info) {
        for (const strategies::ParamDef& def : c.info->params) {
            const auto q = quantityOf(def.kind);
            if (!q) {
                continue;
            }
            const double scale = parameterScale(*q, unit);
            out.push_back({def.key, def.label, *q, parameterDecimals(*q, unit), def.min / scale,
                           def.max / scale});
        }
    }
    if (c.preset) {
        const bool inch = unit == LengthUnit::Inch;
        const int len = lengthFieldDecimals(unit);
        const int feed = inch ? 2 : 0;
        const double maxLen = fromMm(kMaxLengthMm, unit);
        const auto add = [&](std::string field, std::string label, FieldQuantity q, int decimals,
                             double min, double max) {
            out.push_back(
                {std::string(kOverrides) + field, std::move(label), q, decimals, min, max});
        };
        add("surface_speed", "Cutting speed", FieldQuantity::SurfaceSpeed, 1, 0.1, 100000.0);
        add("spindle_rpm", "Spindle speed", FieldQuantity::SpindleSpeed, 0, 1.0, 200000.0);
        add("feed_per_tooth", "Feed per tooth", FieldQuantity::Length, len, 0.0, maxLen);
        add("feed_per_rev", "Feed per revolution", FieldQuantity::Length, len, 0.0, maxLen);
        add("feed_rate", "Feed rate", FieldQuantity::Feed, feed, 0.0, 1.0e6);
        add("plunge_feed", "Plunge feed", FieldQuantity::Feed, feed, 0.0, 1.0e6);
        add("ramp_feed", "Ramp feed", FieldQuantity::Feed, feed, 0.0, 1.0e6);
        add("lead_feed", "Lead feed", FieldQuantity::Feed, feed, 0.0, 1.0e6);
        add("link_feed", "Link feed", FieldQuantity::Feed, feed, 0.0, 1.0e6);
        add("pull_feed", "Pull feed", FieldQuantity::Feed, feed, 0.0, 1.0e6);
        add("lead_feed_per_rev", "Lead feed per revolution", FieldQuantity::Length, len, 0.0,
            maxLen);
        add("part_off_end_feed", "Part-off end feed", FieldQuantity::Length, len, 0.0, maxLen);
        add("axial_depth", "Axial depth (ap)", FieldQuantity::Length, len, 0.0, maxLen);
        add("radial_depth", "Radial depth (ae)", FieldQuantity::Length, len, 0.0, maxLen);
    }
    const double maxLen = fromMm(kMaxLengthMm, unit);
    const int len = lengthFieldDecimals(unit);
    for (const auto& [name, label] :
         {std::pair{"clearance", "Clearance height"}, std::pair{"retract", "Retract height"},
          std::pair{"feed", "Feed height"}, std::pair{"top", "Top height"},
          std::pair{"bottom", "Bottom height"}}) {
        out.push_back(
            {std::string(kHeights) + name, label, FieldQuantity::Length, len, -maxLen, maxLen});
    }
    if (usesAxialLimits(op.type)) {
        for (const auto& [name, label] :
             {std::pair{"front", "Front limit"}, std::pair{"back", "Back limit"}}) {
            out.push_back(
                {std::string(kLimits) + name, label, FieldQuantity::Length, len, -maxLen, maxLen});
        }
    }
    // Its own tool orientation's turns (DL-0105), within the ranges they are read back in.
    if (op.orientation) {
        for (const auto& [name, label, limit] :
             {std::tuple{"tilt", "Tilt", 180.0}, std::tuple{"lean", "Lean", 90.0},
              std::tuple{"spin", "Spin", 180.0}}) {
            out.push_back(
                {std::string(kOrientation) + name, label, FieldQuantity::Angle, 3, -limit, limit});
        }
    }
    // A contour's extensions past its ends (#117), by its number: its edges all carry them.
    std::set<int> contours;
    for (const ShapeRef& r : op.geometry) {
        if (r.contour > 0 && r.type == cad::SubShapeType::Edge) {
            contours.insert(r.contour);
        }
    }
    const int extendDecimals = unit == LengthUnit::Inch ? 3 : 2; // as its field shows it
    for (const int n : contours) {
        for (const auto& [end, label] :
             {std::pair{"start", "Extend start"}, std::pair{"end", "Extend end"}}) {
            out.push_back({fmt::format("{}{}.extend_{}", kContour, n, end),
                           fmt::format("{} (contour {})", label, n), FieldQuantity::Length,
                           extendDecimals, 0.0, fromMm(10000.0, unit)});
        }
    }
    return out;
}

/// The turn of an orientation field ("orientation.tilt"), or null.
double OrientationAngles::*orientationMember(std::string_view key) {
    const std::string_view name = key.substr(kOrientation.size());
    if (name == "tilt") {
        return &OrientationAngles::tilt;
    }
    if (name == "lean") {
        return &OrientationAngles::lean;
    }
    if (name == "spin") {
        return &OrientationAngles::spin;
    }
    return nullptr;
}

/// A contour field's contour number and whether it is its start ("contour.2.extend_start").
std::optional<std::pair<int, bool>> contourField(std::string_view key) {
    std::string_view rest = key.substr(kContour.size());
    const std::size_t dot = rest.find('.');
    if (dot == std::string_view::npos || dot == 0) {
        return std::nullopt;
    }
    int n = 0;
    for (const char c : rest.substr(0, dot)) {
        if (c < '0' || c > '9' || n > 100000) {
            return std::nullopt;
        }
        n = n * 10 + (c - '0');
    }
    const std::string_view end = rest.substr(dot + 1);
    if (end != "extend_start" && end != "extend_end") {
        return std::nullopt;
    }
    return std::pair{n, end == "extend_start"};
}

/// A cutting value of the effective preset as shown; nullopt when it needs a diameter or a
/// spindle speed the tool does not give.
std::optional<double> cuttingValue(std::string_view field, const tooling::CuttingPreset& p,
                                   const tooling::Tool& tool, LengthUnit unit) {
    const double d = tool.mill.diameter;
    const int z = std::max(tool.mill.flutes, 0);
    if (field == "spindle_rpm") {
        return d > 0.0 ? std::optional(
                             tooling::toShown(FieldQuantity::SpindleSpeed, p.spindleSpeed(d), unit))
                       : std::nullopt;
    }
    if (field == "feed_rate") {
        return d > 0.0
                   ? std::optional(tooling::toShown(FieldQuantity::Feed, p.feedRate(d, z), unit))
                   : std::nullopt;
    }
    if (field == "feed_per_rev") {
        return tooling::toShown(FieldQuantity::Length, p.feedPerTooth * z, unit);
    }
    const std::pair<std::string_view, std::pair<FieldQuantity, double>> values[] = {
        {"surface_speed", {FieldQuantity::SurfaceSpeed, p.surfaceSpeed}},
        {"feed_per_tooth", {FieldQuantity::Length, p.feedPerTooth}},
        {"plunge_feed", {FieldQuantity::Feed, p.plungeFeed}},
        {"ramp_feed", {FieldQuantity::Feed, p.rampFeed}},
        {"lead_feed", {FieldQuantity::Feed, p.leadFeed}},
        {"link_feed", {FieldQuantity::Feed, p.linkFeed}},
        {"pull_feed", {FieldQuantity::Feed, p.pullFeed}},
        {"lead_feed_per_rev", {FieldQuantity::Length, p.leadFeedPerRev}},
        {"part_off_end_feed", {FieldQuantity::Length, p.partOffEndFeed}},
        {"axial_depth", {FieldQuantity::Length, p.axialDepth}},
        {"radial_depth", {FieldQuantity::Length, p.radialDepth}},
    };
    for (const auto& [key, v] : values) {
        if (key == field) {
            return tooling::toShown(v.first, v.second, unit);
        }
    }
    return std::nullopt;
}

/// A parameter's value as its editor shows it: the value set, else the preset's, the tool's or
/// the default.
std::optional<double> parameterValue(const Context& c, const Operation& op,
                                     const strategies::ParamDef& def, FieldQuantity q,
                                     LengthUnit unit) {
    // In the parameter object's units.
    double stored = def.defaultFrom && c.info
                        ? c.info->withDefaults(def, op.parameters).defaultValue
                        : def.defaultValue;
    if (op.parameters.is_object() && op.parameters.contains(def.key) &&
        op.parameters.at(def.key).is_number()) {
        stored = op.parameters.at(def.key).get<double>();
    } else if (const auto fromPreset = strategies::presetValue(def.key, c.preset)) {
        stored = def.kind == strategies::ParamKind::Angle ? radToDeg(*fromPreset) : *fromPreset;
    } else if (def.toolDefault && c.tool) {
        try {
            stored = def.valueFromTool(*c.tool, op.parameters);
        } catch (const Error&) {
            // a tool without that size: the plain default, as the editor shows it
        }
    }
    // 3D roughing's Load limit and Largest engagement show the width cut and its angle (#440).
    if (op.type == "zlevel_rough" && c.tool &&
        (def.key == "load_limit" || def.key == "max_engagement")) {
        const std::optional<tooling::CuttingPreset> effective =
            c.preset ? std::optional(op.presetOverrides.appliedTo(*c.preset)) : std::nullopt;
        try {
            const double width = strategies::effectiveLoadLimit(op.parameters, *c.tool,
                                                                effective ? &*effective : nullptr);
            if (width > 0.0) {
                stored = def.key == "load_limit"
                             ? width
                             : radToDeg(strategies::engagementOf(width, *c.tool));
            }
        } catch (const Error&) {
            // a value out of range: as stored
        }
    }
    return stored / parameterScale(q, unit);
}

/// Stores a field's value (as shown) in the operation. Throws Error when it cannot be.
void storeField(const Context& c, Operation& op, const OperationField& f, double shown,
                LengthUnit unit) {
    if (isOverride(f.key)) {
        const std::string_view field = std::string_view(f.key).substr(kOverrides.size());
        auto member = overrideMember(field);
        const double d = c.tool ? c.tool->mill.diameter : 0.0;
        const int z = c.tool ? std::max(c.tool->mill.flutes, 0) : 0;
        double v = tooling::fromShown(f.quantity, shown, unit);
        if (field == "spindle_rpm") {
            if (d <= 0.0) {
                throw Error(ErrorCode::InvalidArgument,
                            "the tool has no diameter to give a spindle speed a cutting speed");
            }
            v = v * kPi * d;
        } else if (field == "feed_per_rev") {
            v /= std::max(1, z);
        } else if (field == "feed_rate") {
            const double n = op.presetOverrides.appliedTo(*c.preset).spindleSpeed(d);
            if (n <= 0.0 || z <= 0) {
                throw Error(ErrorCode::InvalidArgument,
                            "a feed rate needs a spindle speed and flutes to give a feed per "
                            "tooth");
            }
            v /= z * n;
        }
        op.presetOverrides.*member = v;
        return;
    }
    if (f.key.substr(0, kHeights.size()) == kHeights) {
        heightOf(op.heights, std::string_view(f.key).substr(kHeights.size()))->offset =
            toMm(shown, unit);
        return;
    }
    if (f.key.substr(0, kLimits.size()) == kLimits) {
        limitOf(op.limits, std::string_view(f.key).substr(kLimits.size()))->offset =
            toMm(shown, unit);
        return;
    }
    if (f.key.starts_with(kOrientation)) {
        OrientationAngles angles;
        int workOffset = 0;
        if (op.orientation) {
            workOffset = op.orientation->workOffset;
            try {
                angles = op.orientation->angles();
            } catch (const Error&) {
                // degenerate axes: the turns given set them right
            }
        }
        angles.*orientationMember(f.key) = degToRad(shown);
        op.orientation = ToolOrientation::fromAngles(angles, workOffset);
        return;
    }
    if (f.key.starts_with(kContour)) {
        const auto [n, start] = *contourField(f.key);
        for (ShapeRef& r : op.geometry) {
            if (r.contour == n && r.type == cad::SubShapeType::Edge) {
                (start ? r.extendStart : r.extendEnd) = toMm(shown, unit);
            }
        }
        return;
    }
    if (!op.parameters.is_object()) {
        op.parameters = Json::object();
    }
    if (f.quantity == FieldQuantity::Integer) {
        op.parameters[f.key] = static_cast<long long>(std::llround(shown));
    } else {
        op.parameters[f.key] = shown * parameterScale(f.quantity, unit);
    }
}

std::optional<double> fieldValue(const Context& c, const Operation& op, const OperationField& f,
                                 LengthUnit unit) {
    if (isOverride(f.key)) {
        if (!c.tool || !c.preset) {
            return std::nullopt;
        }
        return cuttingValue(std::string_view(f.key).substr(kOverrides.size()),
                            op.presetOverrides.appliedTo(*c.preset), *c.tool, unit);
    }
    if (f.key.substr(0, kHeights.size()) == kHeights) {
        OperationHeights h = op.heights;
        return fromMm(heightOf(h, std::string_view(f.key).substr(kHeights.size()))->offset, unit);
    }
    if (f.key.substr(0, kLimits.size()) == kLimits) {
        OperationLimits l = op.limits;
        return fromMm(limitOf(l, std::string_view(f.key).substr(kLimits.size()))->offset, unit);
    }
    if (f.key.starts_with(kOrientation)) {
        double OrientationAngles::*member = orientationMember(f.key);
        if (!op.orientation || !member) {
            return std::nullopt;
        }
        try {
            // As shown: read from the axes, a turn comes back with rounding noise.
            return roundToDecimals(radToDeg(op.orientation->angles().*member), f.decimals);
        } catch (const Error&) {
            return std::nullopt;
        }
    }
    if (f.key.starts_with(kContour)) {
        const auto field = contourField(f.key);
        for (const ShapeRef& r : op.geometry) {
            if (field && r.contour == field->first && r.type == cad::SubShapeType::Edge) {
                return fromMm(field->second ? r.extendStart : r.extendEnd, unit);
            }
        }
        return std::nullopt;
    }
    if (c.info) {
        if (const strategies::ParamDef* def = c.info->find(f.key)) {
            return parameterValue(c, op, *def, f.quantity, unit);
        }
    }
    return std::nullopt;
}

/// The cutting-value variables and the override fields they follow.
const std::vector<std::pair<std::string, std::vector<std::string>>>& cuttingDependencies() {
    static const std::vector<std::pair<std::string, std::vector<std::string>>> deps = [] {
        const std::vector<std::string> speed{"surface_speed", "spindle_rpm"};
        const std::vector<std::string> fz{"feed_per_tooth", "feed_per_rev", "feed_rate"};
        std::vector<std::string> both = speed;
        both.insert(both.end(), fz.begin(), fz.end());
        return std::vector<std::pair<std::string, std::vector<std::string>>>{
            {"spindle_rpm", speed},           {"surface_speed", speed},
            {"feed_per_tooth", fz},           {"feed_rate", both},
            {"plunge_feed", {"plunge_feed"}}, {"ramp_feed", {"ramp_feed"}},
            {"axial_depth", {"axial_depth"}}, {"radial_depth", {"radial_depth"}},
        };
    }();
    return deps;
}

std::vector<FormulaVariable> variablesOf(const Context& c, const Operation& op, LengthUnit unit) {
    std::vector<FormulaVariable> out;
    if (c.tool) {
        out = tooling::toolVariables(*c.tool, unit);
    } else {
        out = tooling::toolVariables(tooling::Tool{}, unit);
        for (FormulaVariable& v : out) {
            v.value.reset();
            v.missing = "the operation has no tool";
        }
    }
    const std::pair<std::string_view, std::string_view> cutting[] = {
        {"spindle_rpm", "the spindle speed"},
        {"surface_speed", "the cutting speed"},
        {"feed_per_tooth", "the feed per tooth"},
        {"feed_rate", "the cutting feed rate"},
        {"plunge_feed", "the plunge feed"},
        {"ramp_feed", "the ramp feed"},
        {"axial_depth", "the axial depth of cut (ap)"},
        {"radial_depth", "the radial depth of cut (ae)"},
    };
    const std::optional<tooling::CuttingPreset> effective =
        c.preset ? std::optional(op.presetOverrides.appliedTo(*c.preset)) : std::nullopt;
    for (const auto& [name, description] : cutting) {
        FormulaVariable v{
            std::string(name), std::string(description), FieldQuantity::Length, std::nullopt, {}};
        if (name == "spindle_rpm") {
            v.quantity = FieldQuantity::SpindleSpeed;
        } else if (name == "surface_speed") {
            v.quantity = FieldQuantity::SurfaceSpeed;
        } else if (name == "feed_rate" || name == "plunge_feed" || name == "ramp_feed") {
            v.quantity = FieldQuantity::Feed;
        }
        if (!c.tool) {
            v.missing = "the operation has no tool";
        } else if (!effective) {
            v.missing = "the operation has no cutting preset";
        } else if (const auto value = cuttingValue(name, *effective, *c.tool, unit)) {
            v.value = *value;
        } else {
            v.missing = "the tool has no diameter";
        }
        out.push_back(std::move(v));
    }
    if (c.info) {
        for (const strategies::ParamDef& def : c.info->params) {
            const auto q = quantityOf(def.kind);
            if (!q) {
                continue;
            }
            FormulaVariable v{def.key, def.label, *q, parameterValue(c, op, def, *q, unit), {}};
            // An operation's own parameter of the same name as a cutting value is the one it uses.
            const auto same = std::find_if(out.begin(), out.end(), [&](const FormulaVariable& o) {
                return o.name == def.key;
            });
            if (same != out.end()) {
                *same = std::move(v);
            } else {
                out.push_back(std::move(v));
            }
        }
    }
    // The setup's and the project's after the operation's own (DL-0126): a strategy's parameter
    // of the same name is the one used.
    for (const FormulaVariable& v : c.outer) {
        if (std::none_of(out.begin(), out.end(),
                         [&](const FormulaVariable& o) { return o.name == v.name; })) {
            out.push_back(v);
        }
    }
    return out;
}

/// The cutting-value variables' names (variablesOf).
constexpr std::string_view kCuttingNames[] = {"spindle_rpm", "surface_speed", "feed_per_tooth",
                                              "feed_rate",   "plunge_feed",   "ramp_feed",
                                              "axial_depth", "radial_depth"};

/// Evaluates one operation's formulas in dependency order, storing each value in `op`.
class OperationEvaluator {
public:
    OperationEvaluator(const Project& project, Operation& op, const FormulaGeometry& geometry,
                       const Setup* setup = nullptr)
        : op_(op), unit_(project.displayUnit), context_(contextOf(project, op, &geometry, setup)),
          fields_(fieldsOf(context_, op, unit_)) {}

    std::vector<FormulaProblem> run() {
        // An orientation reset or a contour removed takes its fields' formulas with it, as a
        // setup's item does (DL-0126).
        std::erase_if(op_.formulas, [&](const auto& f) {
            return (f.first.starts_with(kOrientation) || f.first.starts_with(kContour)) &&
                   !findField(f.first);
        });
        for (const auto& [key, text] : op_.formulas) {
            if (isOverride(key) && !context_.preset) {
                // Waits for a tool and its preset (#408): the operation's own problem is the
                // missing tool or preset, which generation names. Kept, and evaluated once
                // there is a preset to override.
                continue;
            }
            if (!findField(key)) {
                problems_.push_back(
                    {key, key, text, fmt::format("the operation has no field '{}'", key), 0});
            }
        }
        for (const OperationField& f : fields_) {
            if (op_.formulas.contains(f.key)) {
                (void)evaluate(f);
            }
        }
        return std::move(problems_);
    }

private:
    enum class State { Pending, Running, Done, Failed };

    const OperationField* findField(std::string_view key) const {
        const auto it = std::find_if(fields_.begin(), fields_.end(),
                                     [&](const OperationField& f) { return f.key == key; });
        return it == fields_.end() ? nullptr : &*it;
    }

    /// The fields whose formulas a variable's value follows.
    std::vector<const OperationField*> fieldsBehind(std::string_view name) const {
        std::vector<const OperationField*> out;
        if (context_.info && context_.info->find(name)) {
            if (const OperationField* f = findField(name)) {
                out.push_back(f);
            }
            return out;
        }
        for (const auto& [variable, fields] : cuttingDependencies()) {
            if (variable == name) {
                for (const std::string& field : fields) {
                    if (const OperationField* f = findField(std::string(kOverrides) + field)) {
                        out.push_back(f);
                    }
                }
            }
        }
        return out;
    }

    /// Evaluates the formulas behind a variable first. Throws Error for a cycle or a formula
    /// that fails.
    void settle(std::string_view name, const OperationField& asking) {
        for (const OperationField* f : fieldsBehind(name)) {
            if (!op_.formulas.contains(f->key)) {
                continue;
            }
            const State s = state_[f->key];
            if (s == State::Running) {
                throw Error(ErrorCode::InvalidArgument,
                            f->key == asking.key
                                ? fmt::format("#{} is this field itself", name)
                                : fmt::format("#{} depends on this field: a cycle through {}", name,
                                              f->label));
            }
            if (!evaluate(*f)) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("#{} has no value: the formula of {} cannot be evaluated",
                                        name, f->label));
            }
        }
    }

    bool evaluate(const OperationField& f) {
        State& s = state_[f.key];
        if (s == State::Done || s == State::Failed) {
            return s == State::Done;
        }
        s = State::Running;
        const std::string& text = op_.formulas.at(f.key);
        FormulaProblem problem{f.key, f.label, text, {}, 0};
        try {
            const Formula formula(text);
            const double raw = formula.evaluate(
                [&](std::string_view name) {
                    settle(name, f);
                    return tooling::variableValue(variablesOf(context_, op_, unit_), name);
                },
                tooling::lengthConstants(unit_));
            const double value = roundToDecimals(raw, f.decimals);
            if (value < f.min - 1e-9 || value > f.max + 1e-9) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("{} is outside the field's range ({} to {})", number(value),
                                        number(f.min), number(f.max)));
            }
            if (f.key == std::string(kOverrides) + "feed_rate") {
                // Its feed per tooth is for the spindle speed: that first.
                settle("spindle_rpm", f);
            }
            if (isOverride(f.key) && (!context_.tool || !context_.preset)) {
                throw Error(ErrorCode::InvalidArgument, "the operation has no cutting preset");
            }
            storeField(context_, op_, f, value, unit_);
            state_[f.key] = State::Done;
            return true;
        } catch (const FormulaError& e) {
            problem.message = e.what();
            problem.position = e.position();
        } catch (const Error& e) {
            problem.message = e.what();
        }
        state_[f.key] = State::Failed;
        problems_.push_back(std::move(problem));
        return false;
    }

    Operation& op_;
    LengthUnit unit_;
    Context context_;
    std::vector<OperationField> fields_;
    std::map<std::string, State, std::less<>> state_;
    std::vector<FormulaProblem> problems_;
};

// -- Scopes (DL-0126) ---------------------------------------------------------------------------

constexpr const char* kAxes[] = {"x", "y", "z"};
constexpr const char* kAxesUpper[] = {"X", "Y", "Z"};
constexpr int kVariableDecimals = 6; ///< A project variable's value computed by its formula.

FormulaVariable lengthVariable(std::string name, std::string description,
                               std::optional<double> value, const std::string& missing) {
    FormulaVariable v{std::move(name), std::move(description), FieldQuantity::Length, value, {}};
    if (!value) {
        v.missing = missing;
    }
    return v;
}

/// <prefix>_size_x … <prefix>_max_z of `box` (in its own coordinates, mm), in `unit`.
void addBoxVariables(std::vector<FormulaVariable>& out, const std::string& prefix,
                     const std::string& what, const std::optional<geom3d::Aabb3>& box,
                     LengthUnit unit, const std::string& missing) {
    const auto value = [&](auto get) -> std::optional<double> {
        return box ? std::optional(fromMm(get(*box), unit)) : std::nullopt;
    };
    for (int a = 0; a < 3; ++a) {
        out.push_back(lengthVariable(fmt::format("{}_size_{}", prefix, kAxes[a]),
                                     fmt::format("{}: its size along {}", what, kAxesUpper[a]),
                                     value([a](const geom3d::Aabb3& b) { return b.size()[a]; }),
                                     missing));
    }
    for (int a = 0; a < 3; ++a) {
        out.push_back(lengthVariable(fmt::format("{}_min_{}", prefix, kAxes[a]),
                                     fmt::format("{}: its lowest {}", what, kAxesUpper[a]),
                                     value([a](const geom3d::Aabb3& b) { return b.min[a]; }),
                                     missing));
    }
    for (int a = 0; a < 3; ++a) {
        out.push_back(lengthVariable(fmt::format("{}_max_{}", prefix, kAxes[a]),
                                     fmt::format("{}: its highest {}", what, kAxesUpper[a]),
                                     value([a](const geom3d::Aabb3& b) { return b.max[a]; }),
                                     missing));
    }
}

/// A model's bounds in its own frame (its file's coordinates); nullopt when it is not loaded or
/// its placement is not valid (only a formula that reads it cannot be evaluated then).
std::optional<geom3d::Aabb3> localBounds(const ModelEntry& model, const FormulaGeometry& g) {
    if (!g.bounds) {
        return std::nullopt;
    }
    Transform3 toProject;
    std::optional<geom3d::Aabb3> box;
    try {
        toProject = model.placement.toParent();
        box = g.bounds(model.id, toProject.linear());
    } catch (const Error&) {
        return std::nullopt;
    }
    const Mat3 axes = toProject.linear();
    if (!box || box->isEmpty()) {
        return std::nullopt;
    }
    // In the model's axes the box is offset by its origin: take that off.
    const Vec3 shift = axes.transpose() * toProject.translation();
    box->min -= shift;
    box->max -= shift;
    return box;
}

/// The project's part (DL-0126): the model every setup with a part takes, else the only model.
std::optional<Uuid> projectPart(const Project& project) {
    std::optional<Uuid> part;
    for (const Setup& s : project.setups) {
        if (s.modelId) {
            if (part && *part != *s.modelId) {
                return std::nullopt;
            }
            part = s.modelId;
        }
    }
    if (!part && project.models.size() == 1) {
        part = project.models.front().id;
    }
    return part;
}

/// The model variables' names a project's models give (without the variables' own suffixes).
std::vector<std::string> modelVariableStems(const Project& project) {
    std::vector<std::string> out;
    for (const auto& [id, name] : modelVariableNames(project)) {
        out.push_back(name);
    }
    return out;
}

bool isModelVariable(const Project& project, std::string_view name) {
    for (const std::string& stem : modelVariableStems(project)) {
        for (const char* kind : {"_size_", "_min_", "_max_"}) {
            for (const char* a : kAxes) {
                if (name == stem + kind + a) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// The part's and the models' variables at project scope.
std::vector<FormulaVariable> modelScopeVariables(const Project& project, const FormulaGeometry& g) {
    std::vector<FormulaVariable> out;
    const LengthUnit unit = project.displayUnit;
    const std::optional<Uuid> part = projectPart(project);
    const ModelEntry* partModel = part ? project.findModel(*part) : nullptr;
    addBoxVariables(out, "part", "The part", partModel ? localBounds(*partModel, g) : std::nullopt,
                    unit,
                    !partModel ? "the project has several parts: use a model's own variables"
                               : "the part's model is not loaded");
    for (const auto& [id, name] : modelVariableNames(project)) {
        const ModelEntry* model = project.findModel(id);
        std::vector<FormulaVariable> own;
        addBoxVariables(own, name, fmt::format("Model '{}'", model->name), localBounds(*model, g),
                        unit, "the model is not loaded");
        for (FormulaVariable& v : own) {
            if (std::none_of(out.begin(), out.end(),
                             [&](const FormulaVariable& o) { return o.name == v.name; })) {
                out.push_back(std::move(v));
            }
        }
    }
    return out;
}

/// Evaluates the project variables' formulas in dependency order (DL-0126).
class VariableEvaluator {
public:
    VariableEvaluator(const Project& project, const FormulaGeometry& geometry)
        : project_(project), unit_(project.displayUnit),
          models_(modelScopeVariables(project, geometry)), state_(project.variables.size()),
          results_(project.variables.size()), missing_(project.variables.size()) {
        for (std::size_t i = 0; i < project.variables.size(); ++i) {
            (void)evaluate(i);
        }
    }

    const std::vector<FormulaProblem>& problems() const { return problems_; }
    /// What each variable's formula computed (nullopt: none, or it cannot be evaluated).
    std::optional<double> computed(std::size_t i) const {
        return project_.variables[i].formula.empty() ? std::nullopt : results_[i];
    }

    /// The i-th project variable as the formulas read it; nullopt when its name is a built-in's
    /// or a model's, which the formulas read instead.
    std::optional<FormulaVariable> own(std::size_t i) const {
        const ProjectVariable& pv = project_.variables[i];
        if (hidden(pv.name)) {
            return std::nullopt;
        }
        FormulaVariable v{pv.name, {}, FieldQuantity::Number, results_[i], {}};
        if (!v.value) {
            v.missing = missing_[i];
        }
        return v;
    }

    /// The project scope's variables: the part's and the models', then the project's own (one
    /// with a built-in's name is not the project's: as unknown as a name it does not have).
    std::vector<FormulaVariable> variables() const {
        std::vector<FormulaVariable> out = models_;
        for (std::size_t i = 0; i < project_.variables.size(); ++i) {
            const ProjectVariable& pv = project_.variables[i];
            if (hidden(pv.name) || std::any_of(out.begin(), out.end(),
                                               [&](const auto& v) { return v.name == pv.name; })) {
                continue;
            }
            FormulaVariable v{pv.name, {}, FieldQuantity::Number, results_[i], {}};
            if (!v.value) {
                v.missing = missing_[i];
            }
            out.push_back(std::move(v));
        }
        return out;
    }

private:
    enum class State { Pending, Running, Done, Failed };

    bool hidden(std::string_view name) const {
        return isBuiltinVariable(name) ||
               std::any_of(models_.begin(), models_.end(),
                           [&](const FormulaVariable& v) { return v.name == name; });
    }

    std::optional<std::size_t> indexOf(std::string_view name) const {
        if (hidden(name)) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < project_.variables.size(); ++i) {
            if (project_.variables[i].name == name) {
                return i;
            }
        }
        return std::nullopt;
    }

    bool evaluate(std::size_t i) {
        if (state_[i] == State::Done || state_[i] == State::Failed) {
            return state_[i] == State::Done;
        }
        const ProjectVariable& v = project_.variables[i];
        if (v.formula.empty()) {
            results_[i] = projectVariableValue(v.value, unit_);
            if (!results_[i]) {
                missing_[i] = fmt::format("'{}' is not a number", v.value);
            }
            state_[i] = results_[i] ? State::Done : State::Failed;
            return results_[i].has_value();
        }
        state_[i] = State::Running;
        FormulaProblem problem{v.name, "#" + v.name, v.formula, {}, 0};
        try {
            const Formula formula(v.formula);
            const double raw = formula.evaluate(
                [&](std::string_view name) -> double {
                    if (const std::optional<std::size_t> j = indexOf(name)) {
                        if (state_[*j] == State::Running) {
                            throw Error(
                                ErrorCode::InvalidArgument,
                                *j == i ? fmt::format("#{} is this variable itself", name)
                                        : fmt::format("#{} depends on #{}: a cycle", name, v.name));
                        }
                        if (!evaluate(*j)) {
                            throw Error(ErrorCode::InvalidArgument,
                                        fmt::format("#{} has no value: {}", name, missing_[*j]));
                        }
                        return *results_[*j];
                    }
                    return tooling::variableValue(models_, name);
                },
                tooling::lengthConstants(unit_));
            results_[i] = roundToDecimals(raw, kVariableDecimals);
            state_[i] = State::Done;
            return true;
        } catch (const FormulaError& e) {
            problem.message = e.what();
            problem.position = e.position();
        } catch (const Error& e) {
            problem.message = e.what();
        }
        results_[i].reset();
        missing_[i] = "its formula cannot be evaluated";
        state_[i] = State::Failed;
        problems_.push_back(std::move(problem));
        return false;
    }

    const Project& project_;
    LengthUnit unit_;
    std::vector<FormulaVariable> models_;
    std::vector<State> state_;
    std::vector<std::optional<double>> results_;
    std::vector<std::string> missing_;
    std::vector<FormulaProblem> problems_;
};

/// A setup field: as shown, and how its stored value is read and written (mm, degrees, counts).
struct SetupAccess {
    SetupField field;
    std::function<std::optional<double>(const Setup&)> get;
    std::function<void(Setup&, double)> set;
};

/// A setup's fields that can hold a formula (setupFormulaFields), with their access.
std::vector<SetupAccess> setupAccess(const Project& project, const Setup& setup) {
    const LengthUnit unit = project.displayUnit;
    std::vector<SetupAccess> out;
    const int len = lengthFieldDecimals(unit);
    using Get = std::function<std::optional<double>(const Setup&)>;
    using Set = std::function<void(Setup&, double)>;
    const auto length = [&](std::string key, std::string label, double minMm, double maxMm, Get get,
                            Set set) {
        out.push_back({{std::move(key), std::move(label), FieldQuantity::Length, len,
                        fromMm(minMm, unit), fromMm(maxMm, unit)},
                       std::move(get),
                       std::move(set)});
    };
    constexpr double big = 100000.0;

    const Stock& stock = setup.stock;
    const bool sized = stock.kind != StockKind::FromSetup && stock.kind != StockKind::Model;
    // Stock of earlier files placed in the project frame has no such fields until it is edited.
    const bool legacy = stock.boxCorners || stock.cylinderPlacement;
    if (sized && !legacy) {
        const bool round = stock.kind != StockKind::Box;
        if (stock.size == StockSize::Fixed && !round) {
            const char* keys[] = {"stock_width", "stock_length", "stock_height"};
            const char* labels[] = {"Width (X)", "Length (Y)", "Height (Z)"};
            for (int a = 0; a < 3; ++a) {
                length(
                    keys[a], labels[a], 0.0, big,
                    [a](const Setup& s) { return s.stock.boxSize[a]; },
                    [a](Setup& s, double v) { s.stock.boxSize[a] = v; });
            }
        } else if (stock.size == StockSize::Fixed) {
            length(
                "stock_diameter", stock.kind == StockKind::Hex ? "Across flats" : "Diameter", 0.0,
                big, [](const Setup& s) { return s.stock.diameter; },
                [](Setup& s, double v) { s.stock.diameter = v; });
            length(
                "stock_length", "Length", 0.0, big, [](const Setup& s) { return s.stock.length; },
                [](Setup& s, double v) { s.stock.length = v; });
        }
        if (stock.kind == StockKind::Tube) {
            length(
                "stock_inner_diameter", "Inner diameter", 0.0, big,
                [](const Setup& s) { return s.stock.innerDiameter; },
                [](Setup& s, double v) { s.stock.innerDiameter = v; });
        }
        if (stock.size == StockSize::OffsetFromPart) {
            length(
                "stock_offset_side", "Side offset", 0.0, big,
                [](const Setup& s) { return s.stock.offsetSide; },
                [](Setup& s, double v) { s.stock.offsetSide = v; });
            length(
                "stock_offset_top", "Top offset", 0.0, big,
                [](const Setup& s) { return s.stock.offsetTop; },
                [](Setup& s, double v) { s.stock.offsetTop = v; });
            length(
                "stock_offset_bottom", "Bottom offset", 0.0, big,
                [](const Setup& s) { return s.stock.offsetBottom; },
                [](Setup& s, double v) { s.stock.offsetBottom = v; });
            length(
                "stock_round_to", "Round up to", 0.0, big,
                [](const Setup& s) { return s.stock.roundTo; },
                [](Setup& s, double v) { s.stock.roundTo = v; });
        }
        for (int a = 0; a < 3; ++a) {
            if (stockPositionUse(stock, a) == StockPositionUse::None) {
                continue;
            }
            const auto i = static_cast<std::size_t>(a);
            length(
                fmt::format("stock_position_{}", kAxes[a]),
                fmt::format("Position {}", kAxesUpper[a]), -big, big,
                [i](const Setup& s) { return s.stock.position[i].offset; },
                [i](Setup& s, double v) { s.stock.position[i].offset = v; });
        }
    }
    for (int a = 0; a < 3; ++a) {
        if (setup.originFrom) {
            length(
                fmt::format("wcs_offset_{}", kAxes[a]), fmt::format("Offset {}", kAxesUpper[a]),
                -big, big,
                [a](const Setup& s) {
                    return s.originFrom ? std::optional(s.originFrom->offset[a]) : std::nullopt;
                },
                [a](Setup& s, double v) { s.originFrom->offset[a] = v; });
        } else {
            length(
                fmt::format("wcs_origin_{}", kAxes[a]),
                fmt::format("Origin {} (part frame)", kAxesUpper[a]), -big, big,
                [a](const Setup& s) { return s.wcs.origin[a]; },
                [a](Setup& s, double v) { s.wcs.origin[a] = v; });
        }
    }
    length(
        "fixture_clearance", "Clearance", 0.0, 1000.0,
        [](const Setup& s) { return s.fixtureClearance; },
        [](Setup& s, double v) { s.fixtureClearance = v; });
    if (const auto& t = setup.tailstock) {
        length(
            "tailstock_tip_z", "Centre's point at Z", -big, big,
            [](const Setup& s) { return s.tailstock->tipZ; },
            [](Setup& s, double v) { s.tailstock->tipZ = v; });
        if (!t->centre) {
            length(
                "tailstock_centre_diameter", "Centre diameter", 0.01, 10000.0,
                [](const Setup& s) { return s.tailstock->centreDiameter; },
                [](Setup& s, double v) { s.tailstock->centreDiameter = v; });
        }
        length(
            "tailstock_quill_diameter", "Quill diameter", 0.01, 10000.0,
            [](const Setup& s) { return s.tailstock->quillDiameter; },
            [](Setup& s, double v) { s.tailstock->quillDiameter = v; });
        length(
            "tailstock_quill_length", "Quill length", 0.01, 10000.0,
            [](const Setup& s) { return s.tailstock->quillLength; },
            [](Setup& s, double v) { s.tailstock->quillLength = v; });
    }
    if (setup.steadyRest) {
        length(
            "steady_rest_z", "Steady rest at Z", -big, big,
            [](const Setup& s) { return s.steadyRest->z; },
            [](Setup& s, double v) { s.steadyRest->z = v; });
        length(
            "steady_rest_width", "Steady rest width", 0.01, 10000.0,
            [](const Setup& s) { return s.steadyRest->width; },
            [](Setup& s, double v) { s.steadyRest->width = v; });
        length(
            "steady_rest_grip_diameter", "Steady rest grips", 0.0, 10000.0,
            [](const Setup& s) { return s.steadyRest->gripDiameter; },
            [](Setup& s, double v) { s.steadyRest->gripDiameter = v; });
        length(
            "steady_rest_outer_diameter", "Steady rest outer diameter", 0.01, 10000.0,
            [](const Setup& s) { return s.steadyRest->outerDiameter; },
            [](Setup& s, double v) { s.steadyRest->outerDiameter = v; });
    }
    // A linked setup's workholding is its source's, never edited here: no fields of its own.
    if (const auto& w = linksWorkholding(setup) ? std::nullopt : setup.workholding) {
        if (w->jaws == JawSetting::Opening) {
            length(
                "workholding_opening", "Jaw opening", 0.0, big,
                [](const Setup& s) { return s.workholding->opening; },
                [](Setup& s, double v) { s.workholding->opening = v; });
        }
        length(
            "workholding_shift", "Shift along the jaws", -big, big,
            [](const Setup& s) { return s.workholding->shift; },
            [](Setup& s, double v) { s.workholding->shift = v; });
        if (w->jawSet) {
            length(
                "workholding_stop_offset", "From the stop", -big, big,
                [](const Setup& s) { return s.workholding->stopOffset; },
                [](Setup& s, double v) { s.workholding->stopOffset = v; });
        }
        if (w->gripDepth) {
            length(
                "workholding_grip_depth", "Grip depth", 0.0, big,
                [](const Setup& s) { return s.workholding->gripDepth; },
                [](Setup& s, double v) { s.workholding->gripDepth = v; });
        }
        // The soft jaws' bore (#345): a typed diameter, or the clearance on the held one. The
        // file needs the diameter, depth and clamping diameter more than 0.
        if (const auto& b = w->softBore) {
            constexpr double least = 0.001;
            if (b->diameter) {
                length(
                    "workholding_bore_diameter", "Bore diameter", least, big,
                    [](const Setup& s) { return s.workholding->softBore->diameter; },
                    [](Setup& s, double v) { s.workholding->softBore->diameter = v; });
            } else {
                length(
                    "workholding_bore_clearance", "Bore clearance", -100.0, big,
                    [](const Setup& s) { return s.workholding->softBore->clearance; },
                    [](Setup& s, double v) { s.workholding->softBore->clearance = v; });
            }
            length(
                "workholding_bore_depth", "Bore depth", least, big,
                [](const Setup& s) { return s.workholding->softBore->depth; },
                [](Setup& s, double v) { s.workholding->softBore->depth = v; });
            length(
                "workholding_bore_clamp_diameter", "Clamping while bored", least, big,
                [](const Setup& s) { return s.workholding->softBore->clampDiameter; },
                [](Setup& s, double v) { s.workholding->softBore->clampDiameter = v; });
        }
        // A member's travel (#345), by its name: an item of the workholding, so no variable.
        // Only a member set to a travel, within the template's range for it.
        const WorkholdingTemplate* t = project.findWorkholding(w->templateId);
        for (const auto& [name, travel] : w->travel) {
            const auto m =
                t ? std::find_if(t->members.begin(), t->members.end(),
                                 [&](const WorkholdingMember& o) { return o.name == name; })
                  : std::vector<WorkholdingMember>::const_iterator{};
            if (!t || m == t->members.end() || !m->linkedTo.empty()) {
                continue;
            }
            length(
                "workholding.travel." + name, name + " travel", m->minTravel, m->maxTravel,
                [name](const Setup& s) -> std::optional<double> {
                    const auto it = s.workholding->travel.find(name);
                    return it == s.workholding->travel.end() ? std::nullopt
                                                             : std::optional(it->second);
                },
                [name](Setup& s, double v) { s.workholding->travel[name] = v; });
        }
    }
    if (setup.placement) {
        for (int a = 0; a < 3; ++a) {
            length(
                fmt::format("placement_offset_{}", kAxes[a]),
                fmt::format("Placement offset {}", kAxesUpper[a]), -big, big,
                [a](const Setup& s) { return s.placement->offset[a]; },
                [a](Setup& s, double v) { s.placement->offset[a] = v; });
        }
        // Its turns before it is seated [deg] (#345), as the placement panel takes them.
        for (int a = 0; a < 3; ++a) {
            out.push_back({{fmt::format("placement_rotation_{}", kAxes[a]),
                            fmt::format("Placement rotation {}", kAxesUpper[a]),
                            FieldQuantity::Angle, 3, -360.0, 360.0},
                           [a](const Setup& s) { return s.placement->rotation[a]; },
                           [a](Setup& s, double v) {
                               s.placement->rotation[a] = v;
                           }});
        }
    }
    for (const TurretEntry& e : setup.turret) {
        const Uuid tool = e.tool;
        // A tool in the turret twice has no fields by its id: which entry would be ambiguous.
        if (std::count_if(setup.turret.begin(), setup.turret.end(),
                          [&](const TurretEntry& t) { return t.tool == tool; }) != 1) {
            continue;
        }
        const auto entry = [tool](auto& s) {
            const auto it = std::find_if(s.turret.begin(), s.turret.end(),
                                         [&](const TurretEntry& t) { return t.tool == tool; });
            return it == s.turret.end() ? nullptr : &*it;
        };
        const std::string key = "turret." + tool.toString();
        if (e.overhang) {
            length(
                key + ".overhang", "Stickout", 0.0, 5000.0,
                [entry](const Setup& s) {
                    const TurretEntry* t = entry(s);
                    return t ? t->overhang : std::nullopt;
                },
                [entry](Setup& s, double v) {
                    if (TurretEntry* t = entry(s)) {
                        t->overhang = v;
                    }
                });
        }
        if (e.tip) {
            for (const int i : {0, 1}) {
                length(
                    key + (i == 0 ? ".tip_x" : ".tip_z"),
                    i == 0 ? "Tip towards the spindle" : "Tip along Z", -5000.0, 5000.0,
                    [entry, i](const Setup& s) -> std::optional<double> {
                        const TurretEntry* t = entry(s);
                        return t && t->tip ? std::optional((*t->tip)[i]) : std::nullopt;
                    },
                    [entry, i](Setup& s, double v) {
                        if (TurretEntry* t = entry(s); t && t->tip) {
                            (*t->tip)[i] = v;
                        }
                    });
            }
        }
    }
    for (const OperationFolder& f : setup.folders) {
        // A folder id twice in the setup (a file edited by hand) has no fields by it: which
        // folder they are would be ambiguous.
        if (!f.pattern ||
            std::count_if(setup.folders.begin(), setup.folders.end(),
                          [&](const OperationFolder& g) { return g.id == f.id; }) != 1) {
            continue;
        }
        const Uuid id = f.id;
        const auto pattern = [id](auto& s) -> auto& {
            return *std::find_if(s.folders.begin(), s.folders.end(), [&](const auto& g) {
                        return g.id == id;
                    })->pattern;
        };
        const std::string key = "pattern." + id.toString();
        const auto count = [&](std::string k, std::string label, Get get, Set set) {
            out.push_back(
                {{key + "." + k, std::move(label), FieldQuantity::Integer, 0, 1.0, 10000.0},
                 std::move(get),
                 std::move(set)});
        };
        if (f.pattern->kind == PatternKind::Linear) {
            for (int d = 1; d <= (f.pattern->second ? 2 : 1); ++d) {
                const auto direction = [pattern, d](auto& s) -> auto& {
                    auto& p = pattern(s);
                    return d == 1 ? p.first : *p.second;
                };
                count(
                    fmt::format("count_{}", d), fmt::format("Count (direction {})", d),
                    [direction](const Setup& s) { return direction(s).count; },
                    [direction](Setup& s, double v) {
                        direction(s).count = static_cast<int>(std::llround(v));
                    });
                length(
                    fmt::format("{}.spacing_{}", key, d), fmt::format("Spacing (direction {})", d),
                    -big, big, [direction](const Setup& s) { return direction(s).spacing; },
                    [direction](Setup& s, double v) { direction(s).spacing = v; });
            }
        } else {
            count(
                "count", "Count", [pattern](const Setup& s) { return pattern(s).count; },
                [pattern](Setup& s, double v) {
                    pattern(s).count = static_cast<int>(std::llround(v));
                });
            out.push_back({{key + ".angle", "Angle", FieldQuantity::Angle, 3, -360.0, 360.0},
                           [pattern](const Setup& s) { return pattern(s).angle; },
                           [pattern](Setup& s, double v) {
                               pattern(s).angle = v;
                           }});
            if (f.pattern->axis == CircularAxis::SetupZ) {
                for (int a = 0; a < 2; ++a) {
                    length(
                        fmt::format("{}.centre_{}", key, kAxes[a]),
                        fmt::format("Centre {}", kAxesUpper[a]), -big, big,
                        [pattern, a](const Setup& s) { return pattern(s).centre[a]; },
                        [pattern, a](Setup& s, double v) { pattern(s).centre[a] = v; });
                }
            }
        }
    }
    return out;
}

/// A setup field's stored value as shown, and back.
std::optional<double> shownValue(const SetupAccess& a, const Setup& s, LengthUnit unit) {
    const std::optional<double> stored = a.get(s);
    if (!stored) {
        return std::nullopt;
    }
    return a.field.quantity == FieldQuantity::Length ? fromMm(*stored, unit) : *stored;
}

double storedValue(const SetupField& f, double shown, LengthUnit unit) {
    switch (f.quantity) {
    case FieldQuantity::Length:
        return toMm(shown, unit);
    case FieldQuantity::Integer:
        return static_cast<double>(std::llround(shown));
    default:
        return shown;
    }
}

/// Every name a setup field can have as a variable (isBuiltinVariable).
const std::set<std::string, std::less<>>& setupVariableNames() {
    static const std::set<std::string, std::less<>> names = [] {
        std::set<std::string, std::less<>> out{"stock_width",
                                               "stock_length",
                                               "stock_height",
                                               "stock_diameter",
                                               "stock_inner_diameter",
                                               "stock_offset_side",
                                               "stock_offset_top",
                                               "stock_offset_bottom",
                                               "stock_round_to",
                                               "fixture_clearance",
                                               "tailstock_tip_z",
                                               "tailstock_centre_diameter",
                                               "tailstock_quill_diameter",
                                               "tailstock_quill_length",
                                               "steady_rest_z",
                                               "steady_rest_width",
                                               "steady_rest_grip_diameter",
                                               "steady_rest_outer_diameter",
                                               "workholding_opening",
                                               "workholding_shift",
                                               "workholding_stop_offset",
                                               "workholding_grip_depth",
                                               "workholding_bore_diameter",
                                               "workholding_bore_clearance",
                                               "workholding_bore_depth",
                                               "workholding_bore_clamp_diameter",
                                               "part_length",
                                               "part_diameter"};
        for (const char* a : kAxes) {
            for (const char* stem :
                 {"stock_position_", "wcs_offset_", "wcs_origin_", "placement_offset_",
                  "placement_rotation_", "part_size_", "part_min_", "part_max_"}) {
                out.insert(std::string(stem) + a);
            }
        }
        return out;
    }();
    return names;
}

/// The part's variables in a setup: measured along its WCS axes from its WCS origin; on a lathe
/// also its length and diameter. Then the project scope's.
std::vector<FormulaVariable> setupOuterVariables(const Project& project, const Setup& setup,
                                                 const FormulaGeometry& g) {
    std::vector<FormulaVariable> out;
    const LengthUnit unit = project.displayUnit;
    std::optional<geom3d::Aabb3> box;
    std::optional<double> radius;
    std::string missing =
        !setup.modelId ? "the setup has no part" : "the part's model is not loaded";
    // Only a lathe has #part_diameter: measuring it meshes the part.
    const machine::Machine* m = findMachineFor(project, setup);
    const bool lathe = m && m->isLathe();
    std::optional<Frame> wcs;
    try {
        wcs = setup.wcs.normalized();
    } catch (const Error&) {
        missing = "the setup's WCS axes are not valid";
    }
    if (setup.modelId && wcs && g.bounds) {
        Mat3 axes;
        axes.col(0) = wcs->xAxis;
        axes.col(1) = wcs->yAxis();
        axes.col(2) = wcs->zAxis;
        try {
            // While the stock is an earlier version's, as that measured the part (#554).
            const geom3d::Aabb3* earlier = earlierBox(setup, *setup.modelId, axes);
            box = earlier ? std::optional(*earlier) : g.bounds(*setup.modelId, axes);
            if (box && !box->isEmpty()) {
                const Vec3 origin = axes.transpose() * wcs->origin;
                box->min -= origin;
                box->max -= origin;
            } else {
                box.reset();
            }
            if (box && lathe && g.radius) {
                radius = g.radius(*setup.modelId, wcs->origin, wcs->zAxis);
            }
        } catch (const Error&) {
            box.reset(); // its placement is not valid: only the formulas that read it fail
            radius.reset();
            missing = "the part's placement is not valid";
        }
    }
    addBoxVariables(out, "part", "The part in the setup's WCS", box, unit, missing);
    if (lathe) {
        out.push_back(lengthVariable(
            "part_length", "The part's length along the spindle (WCS Z)",
            box ? std::optional(fromMm(box->size().z(), unit)) : std::nullopt, missing));
        out.push_back(lengthVariable(
            "part_diameter", "The part's largest diameter about the spindle axis",
            radius ? std::optional(fromMm(2.0 * *radius, unit)) : std::nullopt, missing));
    }
    for (FormulaVariable& v : projectScopeVariables(project, g)) {
        if (std::none_of(out.begin(), out.end(),
                         [&](const FormulaVariable& o) { return o.name == v.name; })) {
            out.push_back(std::move(v));
        }
    }
    return out;
}

/// Evaluates a setup's formulas in dependency order, storing each value in `setup`.
class SetupEvaluator {
public:
    SetupEvaluator(const Project& project, Setup& setup, const FormulaGeometry& geometry)
        : setup_(setup), unit_(project.displayUnit), access_(setupAccess(project, setup)),
          outer_(setupOuterVariables(project, setup, geometry)) {}

    /// Removes the formulas of fields the setup does not have, then evaluates the others.
    std::vector<FormulaProblem> run(bool* changed) {
        std::erase_if(setup_.formulas, [&](const auto& f) { return !find(f.first); });
        const std::vector<OperationFolder> folders = setup_.folders; // as they were
        for (const SetupAccess& a : access_) {
            if (setup_.formulas.contains(a.field.key)) {
                (void)evaluate(a, &changed_);
            }
        }
        keepPatterns(folders);
        if (changed && !changed_.empty()) {
            *changed = true; // a value that stays changed: one a pattern kept is not
        }
        return std::move(problems_);
    }

private:
    enum class State { Pending, Running, Done, Failed };

    /// A pattern its formulas' values make no pattern of (a zero spacing for two instances)
    /// keeps the values it had; its formulas cannot be evaluated, and say why.
    void keepPatterns(const std::vector<OperationFolder>& was) {
        for (OperationFolder& f : setup_.folders) {
            if (!f.pattern) {
                continue;
            }
            const std::string prefix = "pattern." + f.id.toString() + ".";
            std::vector<const SetupAccess*> set;
            for (const SetupAccess& a : access_) {
                if (a.field.key.starts_with(prefix) && state_[a.field.key] == State::Done) {
                    set.push_back(&a);
                }
            }
            const std::string why = set.empty() ? std::string() : patternProblem(*f.pattern);
            if (why.empty()) {
                continue;
            }
            const auto before = std::find_if(
                was.begin(), was.end(), [&](const OperationFolder& o) { return o.id == f.id; });
            if (before != was.end()) {
                f.pattern = before->pattern;
            }
            for (const SetupAccess* a : set) {
                changed_.erase(a->field.key); // as it was
                state_[a->field.key] = State::Failed;
                problems_.push_back({a->field.key, a->field.label, setup_.formulas.at(a->field.key),
                                     fmt::format("the pattern it gives is not one: {}", why), 0});
            }
        }
    }

    const SetupAccess* find(std::string_view key) const {
        const auto it = std::find_if(access_.begin(), access_.end(),
                                     [&](const SetupAccess& a) { return a.field.key == key; });
        return it == access_.end() ? nullptr : &*it;
    }

    double lookup(std::string_view name, const SetupAccess& asking,
                  std::set<std::string>* changed) {
        if (const SetupAccess* a = find(name)) {
            if (setup_.formulas.contains(a->field.key)) {
                const State s = state_[a->field.key];
                if (s == State::Running) {
                    throw Error(ErrorCode::InvalidArgument,
                                a == &asking ? fmt::format("#{} is this field itself", name)
                                             : fmt::format("#{} depends on this field: a cycle "
                                                           "through {}",
                                                           name, a->field.label));
                }
                if (!evaluate(*a, changed)) {
                    throw Error(ErrorCode::InvalidArgument,
                                fmt::format("#{} has no value: the formula of {} cannot be "
                                            "evaluated",
                                            name, a->field.label));
                }
            }
            if (const auto v = shownValue(*a, setup_, unit_)) {
                return *v;
            }
            throw Error(ErrorCode::InvalidArgument, fmt::format("#{} has no value", name));
        }
        return tooling::variableValue(outer_, name);
    }

    bool evaluate(const SetupAccess& a, std::set<std::string>* changed) {
        State& s = state_[a.field.key];
        if (s == State::Done || s == State::Failed) {
            return s == State::Done;
        }
        s = State::Running;
        const SetupField& f = a.field;
        const std::string& text = setup_.formulas.at(f.key);
        FormulaProblem problem{f.key, f.label, text, {}, 0};
        try {
            const Formula formula(text);
            const double raw =
                formula.evaluate([&](std::string_view name) { return lookup(name, a, changed); },
                                 tooling::lengthConstants(unit_));
            const double value = roundToDecimals(raw, f.decimals);
            if (value < f.min - 1e-9 || value > f.max + 1e-9) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("{} is outside the field's range ({} to {})", number(value),
                                        number(f.min), number(f.max)));
            }
            const double stored = storedValue(f, value, unit_);
            const std::optional<double> was = a.get(setup_);
            if (changed && (!was || std::abs(*was - stored) > 1e-12)) {
                changed->insert(f.key);
            }
            a.set(setup_, stored);
            state_[f.key] = State::Done;
            return true;
        } catch (const FormulaError& e) {
            problem.message = e.what();
            problem.position = e.position();
        } catch (const Error& e) {
            problem.message = e.what();
        }
        state_[f.key] = State::Failed;
        problems_.push_back(std::move(problem));
        return false;
    }

    Setup& setup_;
    LengthUnit unit_;
    std::vector<SetupAccess> access_;
    std::vector<FormulaVariable> outer_;
    std::map<std::string, State, std::less<>> state_;
    std::vector<FormulaProblem> problems_;
    std::set<std::string> changed_; ///< The fields whose values the run changed.
};

std::string lowerName(std::string_view name) {
    std::string out(name);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

} // namespace

bool isVariableName(std::string_view name) noexcept {
    const auto letter = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    };
    if (name.empty() || !letter(name.front())) {
        return false;
    }
    return std::all_of(name.begin(), name.end(),
                       [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

bool isBuiltinVariable(std::string_view name) {
    for (const FormulaVariable& v :
         tooling::toolVariables(tooling::Tool{}, LengthUnit::Millimeter)) {
        if (v.name == name) {
            return true;
        }
    }
    if (std::find(std::begin(kCuttingNames), std::end(kCuttingNames), name) !=
            std::end(kCuttingNames) ||
        setupVariableNames().contains(name)) {
        return true;
    }
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        for (const strategies::ParamDef& def : info.params) {
            if (def.key == name && quantityOf(def.kind)) {
                return true;
            }
        }
    }
    return false;
}

std::optional<double> projectVariableValue(std::string_view text, LengthUnit unit) {
    // A number ("0.2", ".5", "1e-3"), signed or not, and a unit right after it or nothing.
    std::size_t i = 0;
    const auto skipSpace = [&] {
        while (i < text.size() && (text[i] == ' ' || text[i] == '\t')) {
            ++i;
        }
    };
    const auto digits = [&] {
        const std::size_t from = i;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            ++i;
        }
        return i > from;
    };
    skipSpace();
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) {
        ++i;
    }
    bool any = digits();
    if (i < text.size() && text[i] == '.') {
        ++i;
        any = digits() || any;
    }
    if (!any) {
        return std::nullopt;
    }
    if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
        const std::size_t mark = i++;
        if (i < text.size() && (text[i] == '-' || text[i] == '+')) {
            ++i;
        }
        if (!digits()) {
            i = mark; // not an exponent: "2em" is not a number
        }
    }
    const std::size_t unitFrom = i;
    while (i < text.size() &&
           ((text[i] >= 'a' && text[i] <= 'z') || (text[i] >= 'A' && text[i] <= 'Z'))) {
        ++i;
    }
    if (i == unitFrom && i < text.size() && text[i] == '"') {
        ++i; // inches, as formulas read it
    }
    skipSpace();
    if (i != text.size()) {
        return std::nullopt;
    }
    try {
        return evaluateFormula(text, {}, tooling::lengthConstants(unit));
    } catch (const Error&) {
        return std::nullopt;
    }
}

std::string replaceInFormula(std::string text, const std::string& name, const std::string& with) {
    const std::string from = "#" + name;
    // Names read in either case.
    const auto sameLetter = [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) ==
               std::tolower(static_cast<unsigned char>(b));
    };
    for (std::size_t at = 0;;) {
        const auto found = std::search(text.begin() + static_cast<std::ptrdiff_t>(at), text.end(),
                                       from.begin(), from.end(), sameLetter);
        if (found == text.end()) {
            return text;
        }
        at = static_cast<std::size_t>(found - text.begin());
        const std::size_t end = at + from.size();
        if (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) ||
                                  text[end] == '_' || text[end] == '.')) {
            at = end; // a longer name
            continue;
        }
        text.replace(at, from.size(), with);
        at += with.size();
    }
}

std::string formulaLength(double mm, LengthUnit unit) {
    const double value = fromMm(mm, unit);
    return value < 0.0 ? fmt::format("({:.10g})", value) : fmt::format("{:.10g}", value);
}

std::vector<FormulaVariable> projectVariables(const Project& project,
                                              const FormulaGeometry& geometry) {
    const VariableEvaluator evaluated(project, geometry);
    std::vector<FormulaVariable> out;
    for (std::size_t i = 0; i < project.variables.size(); ++i) {
        const ProjectVariable& pv = project.variables[i];
        // Each variable's own value, read by its place in the list, not by its name.
        if (std::optional<FormulaVariable> own = evaluated.own(i)) {
            out.push_back(std::move(*own));
        } else {
            // Hidden by a built-in of the same name: its value as it reads, for the lists.
            FormulaVariable v{pv.name,
                              {},
                              FieldQuantity::Number,
                              projectVariableValue(pv.value, project.displayUnit),
                              {}};
            if (!v.value) {
                v.missing = fmt::format("'{}' is not a number", pv.value);
            }
            out.push_back(std::move(v));
        }
    }
    return out;
}

std::vector<FormulaProblem> variableFormulaProblems(const Project& project,
                                                    const FormulaGeometry& geometry) {
    return VariableEvaluator(project, geometry).problems();
}

std::vector<FormulaVariable> projectScopeVariables(const Project& project,
                                                   const FormulaGeometry& geometry) {
    return VariableEvaluator(project, geometry).variables();
}

namespace {

/// A model's name made a variable name (DL-0126), before any "_2".
std::string modelBaseName(const std::string& modelName) {
    std::string stem = lowerName(modelName);
    for (const char* ext : {".step", ".stp"}) {
        const std::string_view e(ext);
        if (stem.size() > e.size() && stem.ends_with(e)) {
            stem.erase(stem.size() - e.size());
        }
    }
    std::string name;
    for (const char c : stem) {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (keep) {
            name += c;
        } else if (!name.empty() && name.back() != '_') {
            name += '_';
        }
    }
    while (!name.empty() && name.back() == '_') {
        name.pop_back();
    }
    if (name.empty() || (name.front() >= '0' && name.front() <= '9')) {
        name = "model_" + name;
        if (name.back() == '_') {
            name.pop_back();
        }
    }
    return name;
}

/// Whether `kept` is `base` with a number after it ("plate_2" of "plate").
bool numberedName(std::string_view kept, std::string_view base) {
    if (kept.size() < base.size() + 2 || !kept.starts_with(base) || kept[base.size()] != '_') {
        return false;
    }
    const std::string_view digits = kept.substr(base.size() + 1);
    return std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// Whether one of `stem`'s variables ("<stem>_size_x"...) is a built-in or a project variable.
bool stemReserved(const Project& project, const std::string& stem) {
    for (const char* kind : {"_size_", "_min_", "_max_"}) {
        for (const char* axis : kAxes) {
            const std::string variable = stem + kind + axis;
            if (isBuiltinVariable(variable) ||
                std::any_of(project.variables.begin(), project.variables.end(),
                            [&](const ProjectVariable& v) { return v.name == variable; })) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

std::vector<std::pair<Uuid, std::string>> modelVariableNames(const Project& project) {
    std::set<std::string, std::less<>> taken{"part"}; // #part_* is the part's
    const auto freeStem = [&](const std::string& stem) {
        return !taken.contains(stem) && !stemReserved(project, stem);
    };
    std::map<Uuid, std::string> names;
    // A numbered name a model was given stays its own while its name gives it (a model renamed
    // never takes over another's variables); then the others, in the project's order.
    for (const ModelEntry& m : project.models) {
        if (!m.variableName.empty() && numberedName(m.variableName, modelBaseName(m.name)) &&
            freeStem(m.variableName)) {
            taken.insert(m.variableName);
            names.emplace(m.id, m.variableName);
        }
    }
    for (const ModelEntry& m : project.models) {
        if (names.contains(m.id)) {
            continue;
        }
        // The first of "_2", "_3"... that no other model has and whose variables are no project
        // variable's or built-in's: a model never takes a name the formulas already read.
        const std::string name = modelBaseName(m.name);
        std::string chosen = name;
        for (int n = 2; !freeStem(chosen); ++n) {
            chosen = fmt::format("{}_{}", name, n);
        }
        taken.insert(chosen);
        names.emplace(m.id, chosen);
    }
    std::vector<std::pair<Uuid, std::string>> out;
    for (const ModelEntry& m : project.models) {
        out.emplace_back(m.id, names.at(m.id));
    }
    return out;
}

void keepModelVariableNames(Project& project) {
    const auto names = modelVariableNames(project);
    for (std::size_t i = 0; i < project.models.size(); ++i) {
        ModelEntry& m = project.models[i];
        // Kept only when numbered: a plain name follows the model's name.
        m.variableName = names[i].second == modelBaseName(m.name) ? "" : names[i].second;
    }
}

namespace {

/// The names (lower case, without '#') the project's formulas read: the project variables', the
/// models' placements' (#345), the setups' and the operations'. A formula that does not read is
/// left out.
std::set<std::string, std::less<>> namesRead(const Project& project) {
    std::set<std::string, std::less<>> out;
    const auto add = [&](const std::string& text) {
        try {
            const Formula formula(text); // variables() is a member of it
            for (const std::string& name : formula.variables()) {
                out.insert(lowerName(name));
            }
        } catch (const FormulaError&) {
        }
    };
    for (const ProjectVariable& v : project.variables) {
        if (!v.formula.empty()) {
            add(v.formula);
        }
    }
    for (const ModelEntry& m : project.models) {
        for (const auto& [key, formula] : m.formulas) {
            add(formula);
        }
    }
    for (const Setup& s : project.setups) {
        for (const auto& [key, formula] : s.formulas) {
            add(formula);
        }
        for (const Operation& op : s.operations) {
            for (const auto& [key, formula] : op.formulas) {
                add(formula);
            }
        }
    }
    return out;
}

} // namespace

void keepModelVariableNames(Project& project, const Project& before) {
    std::set<std::string, std::less<>> read;
    bool readKnown = false;
    std::map<std::string, Uuid, std::less<>> had; // a name, and the model it was before
    for (const auto& [id, name] : modelVariableNames(before)) {
        had.emplace(name, id);
    }
    for (ModelEntry& m : project.models) {
        if (before.findModel(m.id) || !m.variableName.empty()) {
            continue;
        }
        // A model added whose name was another's, which formulas still read: those formulas
        // keep failing, as when that model was renamed or removed, rather than read this one.
        const std::string base = modelBaseName(m.name);
        if (const auto owner = had.find(base); owner != had.end()) {
            const auto now = modelVariableNames(project);
            if (std::any_of(now.begin(), now.end(), [&](const auto& entry) {
                    return entry.first == owner->second && entry.second == base;
                })) {
                continue; // the other has it still: this one is numbered anyway
            }
        }
        if (!readKnown) {
            read = namesRead(project);
            readKnown = true;
        }
        const bool isRead = std::any_of(read.begin(), read.end(), [&](const std::string& name) {
            for (const char* kind : {"_size_", "_min_", "_max_"}) {
                for (const char* axis : kAxes) {
                    if (name == base + kind + axis) {
                        return true;
                    }
                }
            }
            return false;
        });
        if (!isRead) {
            continue;
        }
        std::set<std::string, std::less<>> taken;
        for (const auto& [id, name] : modelVariableNames(project)) {
            taken.insert(name);
        }
        std::string chosen;
        // A name modelVariableNames keeps: no other model's, none of its variables a project
        // variable or a built-in; and none the formulas read.
        for (int n = 2;
             chosen.empty() || taken.contains(chosen) || stemReserved(project, chosen) ||
             std::any_of(read.begin(), read.end(),
                         [&](const std::string& name) { return name.starts_with(chosen + "_"); });
             ++n) {
            chosen = fmt::format("{}_{}", base, n);
        }
        m.variableName = chosen;
    }
    keepModelVariableNames(project);
}

std::string checkProjectVariableName(const Project& project, std::string_view name,
                                     std::string_view renaming) {
    if (!isVariableName(name)) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("'{}' is not a variable name: a letter or '_', then letters, "
                                "digits and '_'",
                                name));
    }
    const std::string lower = lowerName(name);
    if (isBuiltinVariable(lower)) {
        throw Error(ErrorCode::InvalidArgument, fmt::format("#{} is a built-in variable", lower));
    }
    if (isModelVariable(project, lower)) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("#{} is a variable of one of the project's models", lower));
    }
    for (const ProjectVariable& v : project.variables) {
        if (v.name == lower && v.name != renaming) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the project has a variable #{} already", lower));
        }
    }
    return lower;
}

int parameterDecimals(FieldQuantity quantity, LengthUnit unit) noexcept {
    const bool inch = unit == LengthUnit::Inch;
    switch (quantity) {
    case FieldQuantity::Length:
        return inch ? 4 : 3;
    case FieldQuantity::Angle:
    case FieldQuantity::Time:
        return 2;
    case FieldQuantity::Feed:
        return inch ? 2 : 0;
    case FieldQuantity::Area:
        return inch ? 6 : 3;
    case FieldQuantity::SurfaceSpeed:
    case FieldQuantity::SpindleSpeed:
    case FieldQuantity::Integer:
        return 0;
    case FieldQuantity::Number:
        break;
    }
    return 3;
}

std::vector<OperationField> operationFormulaFields(const Project& project, const Operation& op) {
    return fieldsOf(contextOf(project, op), op, project.displayUnit);
}

std::optional<OperationField> findOperationField(const Project& project, const Operation& op,
                                                 std::string_view key) {
    for (OperationField& f : operationFormulaFields(project, op)) {
        if (f.key == key) {
            return std::move(f);
        }
    }
    return std::nullopt;
}

std::optional<double> operationFieldValue(const Project& project, const Operation& op,
                                          const OperationField& field) {
    return fieldValue(contextOf(project, op), op, field, project.displayUnit);
}

bool setOperationFieldValue(const Project& project, Operation& op, const OperationField& field,
                            double value) {
    try {
        storeField(contextOf(project, op), op, field, value, project.displayUnit);
        return true;
    } catch (const Error&) {
        return false;
    }
}

std::vector<FormulaVariable> operationVariables(const Project& project, const Operation& op,
                                                const FormulaGeometry& geometry) {
    return variablesOf(contextOf(project, op, &geometry), op, project.displayUnit);
}

std::vector<SetupField> setupFormulaFields(const Project& project, const Setup& setup) {
    std::vector<SetupField> out;
    for (SetupAccess& a : setupAccess(project, setup)) {
        out.push_back(std::move(a.field));
    }
    return out;
}

std::optional<SetupField> findSetupField(const Project& project, const Setup& setup,
                                         std::string_view key) {
    for (SetupField& f : setupFormulaFields(project, setup)) {
        if (f.key == key) {
            return std::move(f);
        }
    }
    return std::nullopt;
}

std::optional<double> setupFieldValue(const Project& project, const Setup& setup,
                                      const SetupField& field) {
    for (const SetupAccess& a : setupAccess(project, setup)) {
        if (a.field.key == field.key) {
            return shownValue(a, setup, project.displayUnit);
        }
    }
    return std::nullopt;
}

bool setSetupFieldValue(const Project& project, Setup& setup, const SetupField& field,
                        double value) {
    for (const SetupAccess& a : setupAccess(project, setup)) {
        if (a.field.key == field.key) {
            a.set(setup, storedValue(a.field, value, project.displayUnit));
            return true;
        }
    }
    return false;
}

std::vector<FormulaVariable> setupVariables(const Project& project, const Setup& setup,
                                            const FormulaGeometry& geometry) {
    std::vector<FormulaVariable> out;
    for (const SetupAccess& a : setupAccess(project, setup)) {
        if (!isVariableName(a.field.key)) {
            continue; // a turret tool's, a folder's: named by its item
        }
        FormulaVariable v{a.field.key,
                          a.field.label,
                          a.field.quantity,
                          shownValue(a, setup, project.displayUnit),
                          {}};
        if (!v.value) {
            v.missing = "the setup does not have it";
        }
        out.push_back(std::move(v));
    }
    for (FormulaVariable& v : setupOuterVariables(project, setup, geometry)) {
        if (std::none_of(out.begin(), out.end(),
                         [&](const FormulaVariable& o) { return o.name == v.name; })) {
            out.push_back(std::move(v));
        }
    }
    return out;
}

std::vector<FormulaProblem> applySetupFormulas(const Project& project, Setup& setup,
                                               const FormulaGeometry& geometry) {
    if (setup.formulas.empty()) {
        return {};
    }
    return SetupEvaluator(project, setup, geometry).run(nullptr);
}

std::vector<ModelField> modelFormulaFields(const Project& project) {
    const LengthUnit unit = project.displayUnit;
    const double maxLen = fromMm(kMaxLengthMm, unit);
    std::vector<ModelField> out;
    for (int a = 0; a < 3; ++a) {
        out.push_back({fmt::format("origin_{}", kAxes[a]), fmt::format("Origin {}", kAxesUpper[a]),
                       FieldQuantity::Length, lengthFieldDecimals(unit), -maxLen, maxLen});
    }
    for (int a = 0; a < 3; ++a) {
        const double limit = a == 1 ? 90.0 : 180.0;
        out.push_back({fmt::format("rotation_{}", kAxes[a]),
                       fmt::format("Rotation {}", kAxesUpper[a]), FieldQuantity::Angle, 3, -limit,
                       limit});
    }
    return out;
}

std::optional<ModelField> findModelField(const Project& project, std::string_view key) {
    for (ModelField& f : modelFormulaFields(project)) {
        if (f.key == key) {
            return std::move(f);
        }
    }
    return std::nullopt;
}

namespace {

/// A model field's axis (0 X, 1 Y, 2 Z) and whether it is a turn.
std::pair<int, bool> modelFieldAxis(const ModelField& field) {
    return {field.key.back() - 'x', field.key.starts_with("rotation_")};
}

} // namespace

std::optional<double> modelFieldValue(const Project& project, const ModelEntry& model,
                                      const ModelField& field) {
    const auto [a, turn] = modelFieldAxis(field);
    if (!turn) {
        return fromMm(model.placement.origin[a], project.displayUnit);
    }
    try {
        // As shown: read from the axes, a turn comes back with rounding noise.
        return roundToDecimals(radToDeg(placementAngles(model.placement)[a]), field.decimals);
    } catch (const Error&) {
        return std::nullopt;
    }
}

void setModelFieldValue(const Project& project, ModelEntry& model, const ModelField& field,
                        double value) {
    const auto [a, turn] = modelFieldAxis(field);
    if (!turn) {
        model.placement.origin[a] = toMm(value, project.displayUnit);
        return;
    }
    Vec3 angles = Vec3::Zero();
    try {
        angles = placementAngles(model.placement);
    } catch (const Error&) {
        // a degenerate placement: the turns given set it right
    }
    angles[a] = degToRad(value);
    model.placement = withPlacementAngles(model.placement, angles);
}

namespace {

/// Evaluates a model's formulas with the project scope's variables (`variables`), storing the
/// values in `model`. Removes the formulas of keys that are no field.
std::vector<FormulaProblem> evaluateModel(const Project& project, ModelEntry& model,
                                          const std::vector<FormulaVariable>& variables,
                                          bool* changed) {
    std::vector<FormulaProblem> out;
    std::erase_if(model.formulas, [&](const auto& f) { return !findModelField(project, f.first); });
    const LengthUnit unit = project.displayUnit;
    for (const ModelField& f : modelFormulaFields(project)) {
        const auto it = model.formulas.find(f.key);
        if (it == model.formulas.end()) {
            continue;
        }
        FormulaProblem problem{f.key, f.label, it->second, {}, 0};
        try {
            const Formula formula(it->second);
            const double raw = formula.evaluate(
                [&](std::string_view name) { return tooling::variableValue(variables, name); },
                tooling::lengthConstants(unit));
            const double value = roundToDecimals(raw, f.decimals);
            if (value < f.min - 1e-9 || value > f.max + 1e-9) {
                throw Error(ErrorCode::InvalidArgument,
                            fmt::format("{} is outside the field's range ({} to {})", number(value),
                                        number(f.min), number(f.max)));
            }
            const Frame was = model.placement;
            setModelFieldValue(project, model, f, value);
            if (changed && !(model.placement == was)) {
                *changed = true;
            }
            continue;
        } catch (const FormulaError& e) {
            problem.message = e.what();
            problem.position = e.position();
        } catch (const Error& e) {
            problem.message = e.what();
        }
        out.push_back(std::move(problem));
    }
    return out;
}

} // namespace

std::vector<FormulaProblem> modelFormulaProblems(const Project& project, const ModelEntry& model,
                                                 const FormulaGeometry& geometry) {
    if (model.formulas.empty()) {
        return {};
    }
    ModelEntry copy = model;
    return evaluateModel(project, copy, projectScopeVariables(project, geometry), nullptr);
}

FormulaGeometry formulaGeometry(const Document& doc) {
    return {[&doc](const Uuid& id, const Mat3& axes) { return doc.modelBounds(id, axes); },
            [&doc](const Uuid& id, const Vec3& point, const Vec3& direction) {
                return doc.modelRadius(id, point, direction);
            }};
}

std::vector<ProjectFormulaProblem> applyFormulas(Project& project, const FormulaGeometry& geometry,
                                                 bool* setupsChanged) {
    std::vector<ProjectFormulaProblem> out;
    for (tooling::Tool& tool : project.tools.tools) {
        for (tooling::CuttingPreset& preset : tool.presets) {
            if (preset.formulas.empty()) {
                continue;
            }
            for (FormulaProblem& p : tooling::presetFormulaProblems(tool, preset)) {
                out.push_back({std::nullopt, tool.id, preset.id, std::move(p), std::nullopt});
            }
        }
        (void)tooling::applyPresetFormulas(tool);
    }
    // The project variables, which the setups and operations see (DL-0126).
    if (std::any_of(project.variables.begin(), project.variables.end(),
                    [](const ProjectVariable& v) { return !v.formula.empty(); })) {
        const VariableEvaluator evaluated(project, geometry);
        std::vector<std::string> values;
        for (std::size_t i = 0; i < project.variables.size(); ++i) {
            const std::optional<double> v = evaluated.computed(i);
            values.push_back(v ? number(*v) : project.variables[i].value);
        }
        for (const FormulaProblem& p : evaluated.problems()) {
            out.push_back({std::nullopt, std::nullopt, std::nullopt, p, std::nullopt});
        }
        for (std::size_t i = 0; i < project.variables.size(); ++i) {
            project.variables[i].value = std::move(values[i]);
        }
    }
    bool changed = false;
    // The models' placements (#345), from the project scope's variables: those are measured in
    // each model's own frame, so no placement changes them.
    if (std::any_of(project.models.begin(), project.models.end(),
                    [](const ModelEntry& m) { return !m.formulas.empty(); })) {
        const std::vector<FormulaVariable> variables = projectScopeVariables(project, geometry);
        for (ModelEntry& model : project.models) {
            if (model.formulas.empty()) {
                continue;
            }
            for (FormulaProblem& p : evaluateModel(project, model, variables, &changed)) {
                ProjectFormulaProblem problem{std::nullopt, std::nullopt, std::nullopt,
                                              std::move(p), std::nullopt};
                problem.model = model.id;
                out.push_back(std::move(problem));
            }
        }
    }
    for (Setup& setup : project.setups) {
        // A linked setup's workholding is its source's as the source's formulas left it: the
        // source is an earlier setup, done already.
        if (linksWorkholding(setup)) {
            if (const Setup* source = workholdingSource(project, setup);
                source &&
                (setup.workholding != source->workholding || setup.fixtures != source->fixtures)) {
                setup.workholding = source->workholding;
                setup.fixtures = source->fixtures;
                changed = true;
            }
        }
        if (setup.formulas.empty()) {
            continue;
        }
        for (FormulaProblem& p : SetupEvaluator(project, setup, geometry).run(&changed)) {
            out.push_back({std::nullopt, std::nullopt, std::nullopt, std::move(p), setup.id});
        }
    }
    if (setupsChanged) {
        *setupsChanged = changed;
    }
    for (ProjectFormulaProblem& p : applyOperationFormulas(project, geometry)) {
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<ProjectFormulaProblem> applyOperationFormulas(Project& project,
                                                          const FormulaGeometry& geometry) {
    std::vector<ProjectFormulaProblem> out;
    for (Setup& setup : project.setups) {
        for (Operation& op : setup.operations) {
            if (op.formulas.empty()) {
                continue;
            }
            for (FormulaProblem& p : OperationEvaluator(project, op, geometry).run()) {
                out.push_back({op.id, std::nullopt, std::nullopt, std::move(p), std::nullopt});
            }
        }
    }
    return out;
}

std::vector<FormulaProblem> operationFormulaProblems(const Project& project, const Operation& op,
                                                     bool withPreset,
                                                     const FormulaGeometry& geometry,
                                                     const Setup* setup) {
    std::vector<FormulaProblem> out;
    const Context c = contextOf(project, op);
    if (withPreset && c.tool && c.preset) {
        out = tooling::presetFormulaProblems(*c.tool, *c.preset);
        for (FormulaProblem& p : out) {
            p.label =
                fmt::format("{} of preset '{}' of tool T{}", p.label.empty() ? p.field : p.label,
                            c.preset->name, c.tool->number);
        }
    }
    if (!op.formulas.empty()) {
        Operation copy = op;
        std::vector<FormulaProblem> own = OperationEvaluator(project, copy, geometry, setup).run();
        out.insert(out.end(), std::make_move_iterator(own.begin()),
                   std::make_move_iterator(own.end()));
    }
    return out;
}

std::vector<FormulaProblem> setupFormulaProblems(const Project& project, const Setup& setup,
                                                 const FormulaGeometry& geometry, bool settled) {
    if (setup.formulas.empty()) {
        return {};
    }
    Setup copy = setup;
    std::vector<FormulaProblem> out = SetupEvaluator(project, copy, geometry).run(nullptr);
    if (!settled) {
        return out;
    }
    // A value its formula does not give again has not settled: it moves the WCS origin its
    // formula measures from (DL-0126).
    for (const SetupAccess& a : setupAccess(project, setup)) {
        const auto formula = setup.formulas.find(a.field.key);
        if (formula == setup.formulas.end() ||
            std::any_of(out.begin(), out.end(),
                        [&](const FormulaProblem& p) { return p.field == a.field.key; })) {
            continue;
        }
        const std::optional<double> stored = shownValue(a, setup, project.displayUnit);
        const std::optional<double> again = shownValue(a, copy, project.displayUnit);
        if (stored && again &&
            std::abs(*stored - *again) > 1e-9 * std::max(1.0, std::abs(*stored))) {
            out.push_back({a.field.key, a.field.label, formula->second,
                           fmt::format("its value does not settle ({} then {}): it depends on the "
                                       "WCS origin, which depends on it",
                                       number(*stored), number(*again)),
                           0});
        }
    }
    return out;
}

void checkFormulas(const Project& project, const Operation& op, const FormulaGeometry& geometry) {
    const Setup* setup = nullptr;
    (void)project.findOperation(op.id, &setup);
    // Its setup's, and those of the setups its stock comes from: their values make the stock
    // it cuts (DL-0126).
    std::vector<const Setup*> setups;
    if (setup) {
        setups = stockSources(project, *setup);
        setups.push_back(setup);
    }
    // The placements of the models they take as their part, stock or fixtures (#345): they
    // place the work and what the tool keeps clear of.
    std::vector<Uuid> models;
    const auto take = [&](const std::optional<Uuid>& id) {
        if (id && std::find(models.begin(), models.end(), *id) == models.end()) {
            models.push_back(*id);
        }
    };
    for (const Setup* s : setups) {
        take(s->modelId);
        take(s->stock.kind == StockKind::Model ? s->stock.model : std::optional<Uuid>{});
        for (const Uuid& fixture : s->fixtures) {
            take(fixture);
        }
    }
    for (const Uuid& id : models) {
        const ModelEntry* model = project.findModel(id);
        const std::vector<FormulaProblem> problems =
            model ? modelFormulaProblems(project, *model, geometry) : std::vector<FormulaProblem>{};
        if (!problems.empty()) {
            const FormulaProblem& p = problems.front();
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the formula of {} of model '{}' cannot be evaluated: {} (at "
                                    "character {} of '{}'); correct it or type a value",
                                    p.label.empty() ? p.field : p.label, model->name, p.message,
                                    p.position + 1, p.formula));
        }
    }
    for (const Setup* s : setups) {
        const std::vector<FormulaProblem> problems = setupFormulaProblems(project, *s, geometry);
        if (!problems.empty()) {
            const FormulaProblem& p = problems.front();
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the formula of {} in setup '{}' cannot be evaluated: {} (at "
                                    "character {} of '{}'); correct it or type a value",
                                    p.label.empty() ? p.field : p.label, s->name, p.message,
                                    p.position + 1, p.formula));
        }
    }
    const std::vector<FormulaProblem> problems =
        operationFormulaProblems(project, op, true, geometry);
    if (problems.empty()) {
        return;
    }
    const FormulaProblem& p = problems.front();
    throw Error(ErrorCode::InvalidArgument,
                fmt::format("the formula of {} in operation '{}' cannot be evaluated: {} (at "
                            "character {} of '{}'); correct it or type a value",
                            p.label.empty() ? p.field : p.label, op.name, p.message, p.position + 1,
                            p.formula));
}

} // namespace ocam::document
