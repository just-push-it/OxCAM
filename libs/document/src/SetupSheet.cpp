// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The setup sheet data (DL-0124). The speeds, feeds and parameters are operation.get's
// (Queries.cpp): what the editors show and generation uses (ADR-0004).

#include "ocam/document/SetupSheet.hpp"

#include "Queries.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/LatheMachine.hpp"
#include "ocam/document/Patterns.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Stock.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/Tool.hpp>
#include <ocam/toolpath/Toolpath.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <vector>

namespace ocam::document {
namespace {

constexpr double kMmPerInch = 25.4;
constexpr double kMPerFoot = 0.3048;

/// Now as ISO 8601 UTC, to the second.
std::string utcNow() {
    using namespace std::chrono;
    const auto now = floor<seconds>(system_clock::now());
    const auto day = floor<days>(now);
    const year_month_day date{day};
    const hh_mm_ss time{now - day};
    return fmt::format("{:04}-{:02}-{:02}T{:02}:{:02}:{:02}Z", static_cast<int>(date.year()),
                       static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                       time.hours().count(), time.minutes().count(), time.seconds().count());
}

/// A number for the data: rounded to 1e-6 (no -0, no 12.000000000001 from transforms).
double num(double v) {
    const double r = std::round(v * 1e6) / 1e6;
    return r == 0.0 ? 0.0 : r;
}

/// How values are shown in the project's display unit, with the decimals of the editors that
/// show them (DL-0124).
struct Shown {
    bool inch = false;

    double length(double mm) const { return num(inch ? mm / kMmPerInch : mm); }
    Json vec(const Vec3& mm) const {
        return Json::array({length(mm.x()), length(mm.y()), length(mm.z())});
    }
    static Json direction(const Vec3& v) {
        return Json::array({num(v.x()), num(v.y()), num(v.z())});
    }
    int lengthDecimals() const { return inch ? 4 : 3; }

    static Json value(double v, int decimals) {
        return Json{{"value", num(v)}, {"text", shownNumber(v, decimals)}};
    }
    /// Spindle speed [rpm].
    static Json rpm(double v) { return value(v, 0); }
    /// A feed rate given in mm/min.
    Json feed(double mmPerMin) const {
        return value(inch ? mmPerMin / kMmPerInch : mmPerMin, inch ? 2 : 0);
    }
    /// A cutting speed given in m/min.
    Json surfaceSpeed(double mPerMin) const {
        return value(inch ? mPerMin / kMPerFoot : mPerMin, 1);
    }
    /// A feed per tooth or per revolution given in mm.
    Json perTurn(double mm) const { return value(inch ? mm / kMmPerInch : mm, inch ? 5 : 4); }

    Json units() const {
        return Json{{"length", inch ? "in" : "mm"},
                    {"feed", inch ? "in/min" : "mm/min"},
                    {"feed_per_tooth", inch ? "in" : "mm"},
                    {"feed_per_rev", inch ? "in/rev" : "mm/rev"},
                    {"surface_speed", inch ? "ft/min" : "m/min"},
                    {"spindle_speed", "rpm"},
                    {"angle", "deg"},
                    {"time", "s"}};
    }
};

std::string_view stockSizeName(StockSize size) {
    return toString(size);
}

/// Where the WCS origin is set from, as the setup page's Origin from has it; null for an origin
/// of an earlier version's file, which has only its coordinates.
Json originFromJson(const Setup& s, const Shown& shown) {
    if (!s.originFrom) {
        return Json();
    }
    const WcsOrigin& o = *s.originFrom;
    // The names the project file has for them.
    const char* reference = "stock_box";
    switch (o.from) {
    case OriginFrom::StockBox:
        break;
    case OriginFrom::PartBox:
        reference = "part_box";
        break;
    case OriginFrom::FixtureBox:
        reference = "fixture_box";
        break;
    case OriginFrom::Point:
        reference = "point";
        break;
    }
    Json j{{"reference", reference}, {"offset", shown.vec(o.offset)}};
    if (o.from == OriginFrom::Point) {
        j["point"] = o.label;
    } else {
        j["box"] = o.box;
    }
    return j;
}

/// The resolved stock: its shape and size, or the setup it comes from.
Json stockJson(const Document& doc, const Setup& s, const Shown& shown) {
    const Project& p = doc.project();
    Json j{{"source", toString(s.stock.kind)}};
    if (s.stock.kind != StockKind::FromSetup && s.stock.kind != StockKind::Model) {
        j["size_from"] = stockSizeName(s.stock.size);
    }
    if (s.stock.kind == StockKind::FromSetup && s.stock.sourceSetup) {
        const Setup* from = p.findSetup(*s.stock.sourceSetup);
        j["from_setup"] = from ? Json(from->name) : Json();
    }
    try {
        const auto stock = doc.stockShape(s.id);
        if (!stock) {
            return j;
        }
        switch (stock->kind) {
        case StockShape::Kind::Box: {
            j["kind"] = "box";
            const Vec3 size = stock->box.size();
            j["size"] = Json::array(
                {shown.length(size.x()), shown.length(size.y()), shown.length(size.z())});
            break;
        }
        case StockShape::Kind::Cylinder:
            j["kind"] = stock->innerDiameter > 0.0 ? "tube" : "cylinder";
            j["diameter"] = shown.length(stock->diameter);
            j["length"] = shown.length(stock->length);
            if (stock->innerDiameter > 0.0) {
                j["inner_diameter"] = shown.length(stock->innerDiameter);
            }
            break;
        case StockShape::Kind::Hex:
            j["kind"] = "hex";
            j["across_flats"] = shown.length(stock->diameter);
            j["length"] = shown.length(stock->length);
            break;
        case StockShape::Kind::Model:
            j["kind"] = "model";
            if (stock->model) {
                if (const ModelEntry* m = p.findModel(*stock->model)) {
                    j["model"] = m->name;
                }
            }
            const Vec3 size = stock->bounds().size();
            j["size"] = Json::array(
                {shown.length(size.x()), shown.length(size.y()), shown.length(size.z())});
            break;
        }
    } catch (const OperationCancelled&) {
        throw;
    } catch (const std::exception& e) {
        j["problem"] = e.what();
    }
    return j;
}

/// The setup's workholding, or null.
Json workholdingJson(const Project& p, const Setup& s, const Shown& shown) {
    if (!s.workholding) {
        return Json();
    }
    const SetupWorkholding& h = *s.workholding;
    const WorkholdingTemplate* w = p.findWorkholding(h.templateId);
    Json j{{"name", w ? Json(w->name) : Json()}};
    if (w && w->type) {
        j["type"] = toString(*w->type);
    } else {
        j["type"] = nullptr;
    }
    std::string holding = h.holding;
    if (holding.empty() && w && !w->holdings.empty()) {
        holding = w->holdings.front().name;
    }
    j["holding"] = holding;
    if (w) {
        if (const StockHolding* held = w->findHolding(holding)) {
            j["holding_kind"] = toString(held->kind);
        }
    }
    j["jaws"] = h.jaws == JawSetting::OnStock ? "on_stock" : "opening";
    if (h.jaws == JawSetting::Opening) {
        j["opening"] = shown.length(h.opening);
    }
    j["grip_depth"] = h.gripDepth && !h.cutsJaws ? Json(shown.length(*h.gripDepth)) : Json();
    // Generated soft jaws stand as they were cut (DL-0145): at the gap while they are, in by the
    // clearance on the part.
    const std::optional<Uuid> soft = h.cutsJaws   ? h.cutsJaws
                                     : h.softJaws ? h.softJaws->model
                                                  : std::nullopt;
    if (const ModelEntry* made = soft ? p.findModel(*soft) : nullptr; made && made->softJaws) {
        const SoftJawsSpec& spec = *made->softJaws;
        j["jaws"] = "opening";
        j["opening"] = shown.length(h.cutsJaws ? spec.gap : spec.gap - 2.0 * spec.clearance);
    }
    const StockHolding* used = w ? holdingUsed(*w, h) : nullptr;
    const bool parallels =
        h.parallelHeight.value_or(0.0) > 0.0 && used && takesParallels(*w, *used);
    j["parallel_height"] = parallels ? Json(shown.length(*h.parallelHeight)) : Json();
    j["parallel_thickness"] = parallels ? Json(shown.length(h.parallelThickness)) : Json();
    if (h.jawSet) {
        const WorkholdingTemplate* set = p.findWorkholding(*h.jawSet);
        Json js{{"name", set ? Json(set->name) : Json()}};
        std::string option = h.jawOption;
        if (option.empty() && set && set->jawSet && !set->jawSet->options.empty()) {
            option = set->jawSet->options.front().name;
        }
        js["option"] = option;
        js["grip"] = h.grip == GripSide::Outside ? "outside" : "inside";
        js["step"] = h.step;
        js["stop_offset"] = shown.length(h.stopOffset);
        j["jaw_set"] = std::move(js);
    }
    if (const Setup* from = workholdingSource(p, s)) {
        j["from_setup"] = from->name;
    }
    return j;
}

Json toolJson(const Project& p, const tooling::Tool& t, const Shown& shown) {
    Json j{{"id", t.id.toString()},
           {"number", t.number},
           {"name", t.name},
           {"comment", t.comment},
           {"type", tooling::toString(t.type)},
           {"type_label", tooling::displayName(t.type)},
           {"vendor", t.vendor},
           {"part_number", t.partNumber}};
    if (tooling::isTurningTool(t.type)) {
        j["turning"] = true;
        j["insert"] =
            Json{{"shape", t.insert.shape}, {"nose_radius", shown.length(t.insert.noseRadius)}};
    } else {
        j["turning"] = false;
        j["diameter"] = shown.length(t.mill.diameter);
        j["corner_radius"] = shown.length(t.mill.cornerRadius);
        j["flutes"] = t.mill.flutes;
        j["flute_length"] = shown.length(t.mill.fluteLength);
    }
    const tooling::Holder* holder = t.holderId ? p.tools.findHolder(*t.holderId) : nullptr;
    j["holder"] = holder ? Json(holder->name) : Json();
    j["stickout"] = t.stickout > 0.0 ? Json(shown.length(t.stickout)) : Json();
    j["gauge_length"] = shown.length(tooling::gaugeLength(t, holder));
    return j;
}

/// The value of an operation.get number, or nullopt.
std::optional<double> number(const Json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_number()) {
        return std::nullopt;
    }
    return it->get<double>();
}

/// A parameter as the operation's editor shows it.
Json parameterJson(const Json& p, const Shown& shown) {
    const std::string kind = p.at("kind").get<std::string>();
    Json j{{"key", p.at("key")}, {"label", p.at("label")}, {"kind", kind}};
    const Json& value = p.at("value");
    if (kind == "choice") {
        j["value"] = value;
        std::string label = value.is_string() ? value.get<std::string>() : std::string();
        for (const Json& c : p.value("choices", Json::array())) {
            if (c.at("value") == value) {
                label = c.at("label").get<std::string>();
            }
        }
        j["text"] = label;
        return j;
    }
    if (kind == "boolean") {
        j["value"] = value;
        return j;
    }
    const double v = value.is_number() ? value.get<double>() : 0.0;
    double shownValue = v;
    int decimals = 3;
    std::string unit;
    if (kind == "length") {
        shownValue = shown.inch ? v / kMmPerInch : v;
        decimals = shown.lengthDecimals();
        unit = shown.inch ? "in" : "mm";
    } else if (kind == "feed") {
        shownValue = shown.inch ? v / kMmPerInch : v;
        decimals = shown.inch ? 2 : 0;
        unit = shown.inch ? "in/min" : "mm/min";
    } else if (kind == "surface_speed") {
        shownValue = shown.inch ? v / kMPerFoot : v;
        decimals = 0;
        unit = shown.inch ? "ft/min" : "m/min";
    } else if (kind == "angle") {
        decimals = 2;
        unit = "deg";
    } else if (kind == "time") {
        decimals = 2;
        unit = "s";
    } else if (kind == "integer") {
        decimals = 0;
    }
    j["value"] = num(shownValue);
    j["text"] = shownNumber(shownValue, decimals);
    j["unit"] = unit;
    return j;
}

/// The preset's values with the operation's overrides over them (operation.get's).
Json effectivePreset(const Json& op) {
    Json effective = op.value("preset", Json());
    if (!effective.is_object()) {
        return Json::object();
    }
    // Kept: items() of a temporary would outlive it.
    const Json overrides = op.value("preset_overrides", Json::object());
    for (const auto& [key, value] : overrides.items()) {
        effective[key] = value;
    }
    return effective;
}

/// Speeds and feeds of an operation: operation.get's derived values (strategies::feedsFor on
/// the preset with the overrides, as generation) and the preset values the editors show.
void cuttingJson(Json& out, const Json& op, const std::string& type, const Json& parameters,
                 const Shown& shown) {
    const Json effective = effectivePreset(op);
    const Json derived = op.value("derived", Json::object());
    if (const auto v = number(derived, "spindle_rpm")) {
        out["spindle"] = Shown::rpm(*v);
    } else if (const strategies::StrategyInfo* info = strategies::findStrategy(type);
               info && info->find("spindle_rpm") &&
               !strategies::constantSurfaceSpeed(type, parameters)) {
        // Turning at a constant rpm (G97): the Spindle speed as set, as generation uses it.
        out["spindle"] = Shown::rpm(
            static_cast<double>(strategies::ParamReader(*info, parameters).integer("spindle_rpm")));
    }
    if (const auto v = number(effective, "surface_speed_m_min")) {
        out["surface_speed"] = shown.surfaceSpeed(*v);
    }
    if (const auto drilling = number(derived, "feed_per_rev_mm")) {
        // Drilling: the editor shows the feed per revolution (per tooth times flutes).
        out["feed_per_rev"] = shown.perTurn(*drilling);
    } else if (const auto turning = number(effective, "feed_per_rev_mm")) {
        out["feed_per_rev"] = shown.perTurn(*turning);
    } else if (const auto perTooth = number(effective, "feed_per_tooth_mm")) {
        out["feed_per_tooth"] = shown.perTurn(*perTooth);
    }
    Json feeds = Json::object();
    const auto feed = [&](const char* name, const char* key) {
        // Derived where operation.get derives it, else the preset's value as set.
        if (const auto v = number(derived, key)) {
            feeds[name] = shown.feed(*v);
        } else if (derived.empty()) {
            if (const auto set = number(effective, key)) {
                feeds[name] = shown.feed(*set);
            }
        }
    };
    feed("cut", "cut_feed_mm_min");
    feed("plunge", "plunge_feed_mm_min");
    feed("ramp", "ramp_feed_mm_min");
    feed("lead", "lead_feed_mm_min");
    feed("pull", "pull_feed_mm_min");
    if (const auto v = number(effective, "lead_feed_per_rev_mm")) {
        feeds["lead_per_rev"] = shown.perTurn(*v);
    }
    if (const auto v = number(effective, "part_off_end_feed_per_rev_mm")) {
        feeds["part_off_end_per_rev"] = shown.perTurn(*v);
    }
    out["feeds"] = std::move(feeds);
    if (const auto v = number(effective, "axial_depth_mm")) {
        out["axial_depth"] = shown.length(*v);
    }
    if (const auto v = number(effective, "radial_depth_mm")) {
        out["radial_depth"] = shown.length(*v);
    }
}

} // namespace

std::string shownNumber(double value, int decimals) {
    const double scale = std::pow(10.0, decimals);
    double rounded = std::round(value * scale) / scale; // half away from zero
    if (rounded == 0.0) {
        rounded = 0.0; // no "-0"
    }
    return fmt::format("{:.{}f}", rounded, decimals);
}

Json setupSheetData(const Document& doc, const SetupSheetOptions& options, CancelToken& cancel,
                    ProgressSink& progress) {
    const Project& p = doc.project();
    const Shown shown{p.displayUnit == LengthUnit::Inch};

    Json project{{"name", p.name},
                 {"notes", p.notes},
                 {"part", p.part},
                 {"material", p.material},
                 {"programmer", p.programmer},
                 {"display_unit", toString(p.displayUnit)}};
    if (doc.path()) {
        const std::u8string file = doc.path()->filename().u8string();
        project["file"] = std::string(file.begin(), file.end());
    } else {
        project["file"] = nullptr;
    }

    std::size_t operationCount = 0;
    std::size_t operationsDone = 0;
    for (const Setup& s : p.setups) {
        operationCount += s.operations.size();
    }

    Json setups = Json::array();
    std::set<Uuid> programTools;
    std::optional<double> programTime = 0.0;
    for (std::size_t index = 0; index < p.setups.size(); ++index) {
        const Setup& s = p.setups[index];
        Json setup{{"id", s.id.toString()}, {"name", s.name}, {"index", index + 1}};
        if (const ModelEntry* m = s.modelId ? p.findModel(*s.modelId) : nullptr) {
            setup["part"] = m->name;
        } else {
            setup["part"] = nullptr;
        }
        // A sub-spindle setup a transfer hands its part to runs in the program of the setup it
        // comes from (ADR-0007), as posting has it.
        const Setup* programSetup = &s;
        std::size_t programIndex = index;
        if (const Setup* from = nullptr; transferInto(p, s, &from) && from) {
            programSetup = from;
            for (std::size_t i = 0; i < p.setups.size(); ++i) {
                if (&p.setups[i] == from) {
                    programIndex = i;
                }
            }
        }
        setup["program"] =
            Json{{"name", programName(p, *programSetup)}, {"number", programNumber(programIndex)}};

        const machine::Machine* m = findMachineFor(p, s);
        if (m) {
            setup["machine"] = Json{{"id", m->id},
                                    {"name", m->name},
                                    {"kinematics", machine::toString(m->kinematics)},
                                    {"lathe", m->isLathe()}};
            try {
                const post::PostScript post = postFor(p, s, *m);
                setup["post"] = Json{{"id", post.manifest().id},
                                     {"name", post.manifest().name},
                                     {"version", post.manifest().version}};
            } catch (const std::exception& e) {
                setup["post"] = nullptr;
                setup["post_problem"] = e.what();
            }
        } else {
            setup["machine"] = nullptr;
            setup["machine_problem"] = machineProblem(p, s);
            setup["post"] = nullptr;
        }
        setup["work_offset"] =
            Json{{"number", s.workOffset}, {"code", workOffsetName(p, s, s.workOffset)}};
        setup["wcs"] = Json{{"origin", shown.vec(s.wcs.origin)},
                            {"x_axis", Shown::direction(s.wcs.xAxis)},
                            {"y_axis", Shown::direction(s.wcs.yAxis())},
                            {"z_axis", Shown::direction(s.wcs.zAxis)},
                            {"from", originFromJson(s, shown)}};
        setup["stock"] = stockJson(doc, s, shown);
        setup["workholding"] = workholdingJson(p, s, shown);
        Json fixtures = Json::array();
        for (const Uuid& id : s.fixtures) {
            if (const ModelEntry* f = p.findModel(id)) {
                fixtures.push_back(f->name);
            }
        }
        setup["fixtures"] = std::move(fixtures);
        setup["tailstock"] = s.tailstock.has_value();
        setup["steady_rest"] = s.steadyRest.has_value();

        // Operations in program order, with their speeds, feeds, parameters and times.
        Json operations = Json::array();
        std::vector<Uuid> toolOrder;                     // tools in order of first use
        std::map<Uuid, std::vector<std::string>> usedBy; // tool -> enabled operations
        std::vector<Uuid> timed;                         // operations with a toolpath
        double operationsTime = 0.0;
        bool allTimed = true;
        for (const Operation& op : s.operations) {
            cancel.throwIfCancelled();
            progress.report(operationCount ? static_cast<double>(operationsDone) /
                                                 static_cast<double>(operationCount)
                                           : 0.0,
                            fmt::format("Setup sheet: {}", op.name));
            ++operationsDone;
            const Json got =
                commands::queries::operationGet(doc, Json{{"operation", op.id.toString()}});
            Json o{
                {"id", op.id.toString()}, {"name", op.name},
                {"comment", op.comment},  {"enabled", op.enabled},
                {"strategy", op.type},    {"strategy_label", got.value("strategy", std::string())}};
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            o["tool"] = tool ? Json(tool->number) : Json();
            const Json preset = got.value("preset", Json());
            o["preset"] = preset.is_object() ? preset.value("name", Json()) : Json();
            if (const auto c = got.find("coolant"); c != got.end() && c->is_object()) {
                o["coolant"] = Json{{"id", c->value("coolant", std::string())},
                                    {"name", c->value("name", c->value("coolant", std::string()))}};
            } else {
                o["coolant"] = nullptr;
            }
            if (preset.is_object()) {
                cuttingJson(o, got, op.type, op.parameters, shown);
            } else {
                o["feeds"] = Json::object();
            }
            Json parameters = Json::array();
            for (const Json& param : got.value("parameters", Json::array())) {
                if (param.value("applies", false)) {
                    parameters.push_back(parameterJson(param, shown));
                }
            }
            o["parameters"] = std::move(parameters);
            Json heights = Json::object();
            if (const auto h = got.find("heights"); h != got.end()) {
                const Json values = h->value("values", Json::object());
                for (const auto& [key, value] : values.items()) {
                    if (value.is_number()) {
                        heights[key] = shown.length(value.get<double>());
                    }
                }
            }
            o["heights"] = std::move(heights);

            o["time"] = nullptr;
            // An NC insert uses no tool, but a dwell's time counts (DL-0122).
            const bool insert = isNcInsert(op.type);
            if (op.enabled) {
                if (tool && !insert) {
                    if (std::ranges::find(toolOrder, tool->id) == toolOrder.end()) {
                        toolOrder.push_back(tool->id);
                    }
                    usedBy[tool->id].push_back(op.name);
                }
                try {
                    const auto tp = cachedToolpath(doc, s, op, cancel, progress);
                    const double each =
                        toolpath::computeStats(*tp, machineLimitsFor(p, s)).totalTime;
                    const std::size_t times = timesMachined(doc, s, op);
                    o["time"] = num(each * static_cast<double>(times));
                    o["times_machined"] = times;
                    operationsTime += each * static_cast<double>(times);
                    if (!tp->moves.empty() && !insert) {
                        timed.push_back(op.id);
                    }
                } catch (const OperationCancelled&) {
                    throw;
                } catch (const std::exception& e) {
                    o["time_problem"] = e.what();
                    allTimed = false;
                }
            }
            operations.push_back(std::move(o));
        }

        Json tools = Json::array();
        for (const Uuid& id : toolOrder) {
            if (const tooling::Tool* t = p.tools.findTool(id)) {
                Json tj = toolJson(p, *t, shown);
                tj["operations"] = usedBy[id];
                tools.push_back(std::move(tj));
                programTools.insert(id);
            }
        }
        setup["tools"] = std::move(tools);
        setup["operations"] = std::move(operations);

        const ToolChangeEstimate changes = toolChangeEstimate(doc, s, [&](const Operation& o) {
            return std::ranges::find(timed, o.id) != timed.end();
        });
        Json totals{{"tools", toolOrder.size()},
                    {"tool_changes", changes.count},
                    {"tool_change_time", num(changes.each)},
                    {"operations_time", num(operationsTime)}};
        if (allTimed) {
            const double time = operationsTime + changes.total();
            totals["time"] = num(time);
            if (programTime) {
                *programTime += time;
            }
        } else {
            totals["time"] = nullptr;
            programTime.reset();
        }
        setup["totals"] = std::move(totals);
        setups.push_back(std::move(setup));
    }
    progress.report(1.0, "Setup sheet");

    return Json{{"version", kSetupSheetDataVersion},
                {"time", options.time.empty() ? utcNow() : options.time},
                {"units", shown.units()},
                {"project", std::move(project)},
                {"setups", std::move(setups)},
                {"totals",
                 {{"tools", programTools.size()},
                  {"time", programTime ? Json(num(*programTime)) : Json()}}}};
}

} // namespace ocam::document
