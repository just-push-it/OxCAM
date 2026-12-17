// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Formulas.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace ocam::document {
namespace {

using tooling::FieldQuantity;
using tooling::FormulaProblem;
using tooling::FormulaVariable;

constexpr std::string_view kOverrides = "preset_overrides.";
constexpr std::string_view kHeights = "heights.";
constexpr std::string_view kLimits = "limits.";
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
    std::vector<FormulaVariable> project; ///< The project's variables (issue #302).
};

Context contextOf(const Project& project, const Operation& op) {
    Context c;
    // A name the program has as a built-in (a file from before it had it keeps the variable)
    // is not the project's: as unknown as a name the project does not have.
    c.project = projectVariables(project);
    std::erase_if(c.project, [](const FormulaVariable& v) { return isBuiltinVariable(v.name); });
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
    return out;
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
    double stored = def.defaultValue; // in the parameter object's units
    if (op.parameters.is_object() && op.parameters.contains(def.key) &&
        op.parameters.at(def.key).is_number()) {
        stored = op.parameters.at(def.key).get<double>();
    } else if (const auto fromPreset = strategies::presetValue(def.key, c.preset)) {
        stored = def.kind == strategies::ParamKind::Angle ? radToDeg(*fromPreset) : *fromPreset;
    } else if (def.toolDefault && c.tool) {
        try {
            stored = def.toolDefault(*c.tool);
        } catch (const Error&) {
            // a tool without that size: the plain default, as the editor shows it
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
    // The project's own after the built-in ones, which a name of the project's cannot be
    // (checkProjectVariableName): a strategy's parameter of the same name is the one used.
    for (const FormulaVariable& v : c.project) {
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
    OperationEvaluator(const Project& project, Operation& op)
        : op_(op), unit_(project.displayUnit), context_(contextOf(project, op)),
          fields_(fieldsOf(context_, op, unit_)) {}

    std::vector<FormulaProblem> run() {
        for (const auto& [key, text] : op_.formulas) {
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
        std::end(kCuttingNames)) {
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

std::vector<FormulaVariable> projectVariables(const Project& project) {
    std::vector<FormulaVariable> out;
    for (const ProjectVariable& pv : project.variables) {
        FormulaVariable v{pv.name, {}, FieldQuantity::Number, std::nullopt, {}};
        v.value = projectVariableValue(pv.value, project.displayUnit);
        if (!v.value) {
            v.missing = fmt::format("'{}' is not a number", pv.value);
        }
        out.push_back(std::move(v));
    }
    return out;
}

std::string checkProjectVariableName(const Project& project, std::string_view name,
                                     std::string_view renaming) {
    if (!isVariableName(name)) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("'{}' is not a variable name: a letter or '_', then letters, "
                                "digits and '_'",
                                name));
    }
    std::string lower(name);
    for (char& c : lower) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    if (isBuiltinVariable(lower)) {
        throw Error(ErrorCode::InvalidArgument, fmt::format("#{} is a built-in variable", lower));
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

std::vector<FormulaVariable> operationVariables(const Project& project, const Operation& op) {
    return variablesOf(contextOf(project, op), op, project.displayUnit);
}

std::vector<ProjectFormulaProblem> applyFormulas(Project& project) {
    std::vector<ProjectFormulaProblem> out;
    for (tooling::Tool& tool : project.tools.tools) {
        for (tooling::CuttingPreset& preset : tool.presets) {
            if (preset.formulas.empty()) {
                continue;
            }
            for (FormulaProblem& p : tooling::presetFormulaProblems(tool, preset)) {
                out.push_back({std::nullopt, tool.id, preset.id, std::move(p)});
            }
        }
        (void)tooling::applyPresetFormulas(tool);
    }
    for (Setup& setup : project.setups) {
        for (Operation& op : setup.operations) {
            if (op.formulas.empty()) {
                continue;
            }
            for (FormulaProblem& p : OperationEvaluator(project, op).run()) {
                out.push_back({op.id, std::nullopt, std::nullopt, std::move(p)});
            }
        }
    }
    return out;
}

std::vector<FormulaProblem> operationFormulaProblems(const Project& project, const Operation& op,
                                                     bool withPreset) {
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
        std::vector<FormulaProblem> own = OperationEvaluator(project, copy).run();
        out.insert(out.end(), std::make_move_iterator(own.begin()),
                   std::make_move_iterator(own.end()));
    }
    return out;
}

void checkFormulas(const Project& project, const Operation& op) {
    const std::vector<FormulaProblem> problems = operationFormulaProblems(project, op);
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
