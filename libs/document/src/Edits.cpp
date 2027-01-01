// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Edits.hpp"

#include "DocumentEditor.hpp"
#include "Queries.hpp"
#include "Resolve.hpp"
#include "ocam/document/Commands.hpp"
#include "ocam/document/Folders.hpp"
#include "ocam/document/Formulas.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/GeometryIds.hpp"
#include "ocam/document/HoleSelection.hpp"
#include "ocam/document/Patterns.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/SoftJaws.hpp"
#include "ocam/document/Stock.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Sha256.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ocam::document::commands {

namespace {
thread_local bool tPanelEdit = false;
} // namespace

PanelEditScope::PanelEditScope() : was_(tPanelEdit) {
    tPanelEdit = true;
}

PanelEditScope::~PanelEditScope() {
    tPanelEdit = was_;
}

bool PanelEditScope::active() noexcept {
    return tPanelEdit;
}

} // namespace ocam::document::commands

namespace ocam::document::commands::edits {

using namespace detail;

namespace {

/// The face, edge and vertex references in a project-file form, without their sides.
void collectShapeRefs(const Json& j, std::vector<Json>& out) {
    if (j.is_object()) {
        if (j.contains("model") && j.contains("index") && j.contains("signature")) {
            Json shape = j;
            shape.erase("side");
            out.push_back(std::move(shape));
            return;
        }
        for (const auto& [key, value] : j.items()) {
            collectShapeRefs(value, out);
        }
    } else if (j.is_array()) {
        for (const Json& value : j) {
            collectShapeRefs(value, out);
        }
    }
}

/// `fields` may not bring in a face, edge or vertex: an agent names them by the ids a query gives,
/// which are checked against the model's revision (ADR-0010 section 2). Kept, moved or dropped
/// ones are fine; the property panel's picks (PanelEditScope) are too.
void refuseNewShapeRefs(const Json& before, const Json& after, std::string_view command,
                        std::string_view path) {
    if (PanelEditScope::active()) {
        return;
    }
    std::vector<Json> had;
    std::vector<Json> has;
    collectShapeRefs(before, had);
    collectShapeRefs(after, has);
    for (const Json& shape : has) {
        const auto it = std::find(had.begin(), had.end(), shape);
        if (it == had.end()) {
            refuse(command, path,
                   "faces, edges and points are chosen by the ids a query gives "
                   "(operation.geometry, the shape of operation.set's heights), not in "
                   "fields");
        }
        had.erase(it);
    }
}

std::filesystem::path pathFromUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

Vec3 vecArg(const Json& j) {
    return Vec3(j[0].get<double>(), j[1].get<double>(), j[2].get<double>());
}

/// The first of nth(1), nth(2), ... no operation (or setup) of the project is named: a name a
/// command chooses itself can always be used to refer to what it names.
std::string freeName(const Project& p, bool setups, const std::function<std::string(int)>& nth) {
    const auto taken = [&](const std::string& name) {
        for (const Setup& s : p.setups) {
            if (setups && s.name == name) {
                return true;
            }
            if (!setups && std::any_of(s.operations.begin(), s.operations.end(),
                                       [&](const Operation& op) { return op.name == name; })) {
                return true;
            }
        }
        return false;
    };
    for (int n = 1;; ++n) {
        std::string name = nth(n);
        if (!taken(name)) {
            return name;
        }
    }
}

std::string copyName(const Project& p, bool setups, const std::string& of) {
    return freeName(p, setups, [&](int n) {
        return n == 1 ? of + " (copy)" : fmt::format("{} (copy {})", of, n);
    });
}

/// Refuses a text that is empty or only spaces as a name.
std::string nameArg(const Json& value, std::string_view command, std::string_view path) {
    std::string name = value.get<std::string>();
    if (name.find_first_not_of(" \t") == std::string::npos) {
        refuse(command, path, "a name cannot be empty");
    }
    return name;
}

// -- Geometry ids -------------------------------------------------------------------------------

/// Whether a reference still finds its own sub-shape on the model's file now: one broken by a
/// change of the file (the face that kept its index but changed) is picked again, not kept.
bool stillFound(const Document& doc, const ShapeRef& r) {
    const cad::Model* model = doc.model(r.modelId);
    return model && cad::matchSubShape(*model, r.type, r.signature, r.index) == r.index;
}

/// A geometry id as the reference it names: a face, an edge or a vertex, with the signature it
/// has on the model's file now; a hole by its first wall face (as a click on it selects it). A
/// reference among `kept` (what the operation has picked already) on the same sub-shape is
/// taken as it is, with its own signature.
ShapeRef shapeRefFromId(const Document& doc, const Json& value, std::string_view command,
                        const std::string& path, const std::vector<ShapeRef>& kept = {}) {
    if (!value.is_string()) {
        refuse(command, path, "a geometry id must be a string, like part@3f9a1c:f12");
    }
    const std::string id = value.get<std::string>();
    // Ids are checked against the model's file now (stale ones refused) before anything else.
    if (const auto parsed = parseGeometryId(id)) {
        if (const ModelEntry* m = findModelByRef(doc.project(), parsed->model)) {
            if (parsed->revision != modelRevision(*m)) {
                (void)resolveGeometryId(doc, id, command, path); // refuses it, saying why
            }
            const cad::SubShapeType type =
                parsed->kind == GeometryKind::Edge     ? cad::SubShapeType::Edge
                : parsed->kind == GeometryKind::Vertex ? cad::SubShapeType::Vertex
                                                       : cad::SubShapeType::Face;
            const auto same = std::find_if(kept.begin(), kept.end(), [&](const ShapeRef& r) {
                return r.modelId == m->id && r.type == type && r.index == parsed->index &&
                       stillFound(doc, r);
            });
            if (same != kept.end()) {
                return *same;
            }
        }
    }
    const ResolvedGeometry g = resolveGeometryId(doc, id, command, path);
    ShapeRef ref;
    ref.modelId = g.model->id;
    ref.type = g.kind == GeometryKind::Edge     ? cad::SubShapeType::Edge
               : g.kind == GeometryKind::Vertex ? cad::SubShapeType::Vertex
                                                : cad::SubShapeType::Face;
    ref.index = g.index;
    const cad::Model* model = doc.model(g.model->id);
    if (!model) {
        throw CommandError(ErrorCode::Unsupported, std::string(command), path,
                           fmt::format("the model '{}' is not loaded", g.model->name));
    }
    ref.signature = cad::signatureOf(*model, ref.type, ref.index);
    return ref;
}

std::vector<ShapeRef> shapeRefsFromIds(const Document& doc, const Json& ids,
                                       std::string_view command, const std::string& path,
                                       const std::vector<ShapeRef>& kept = {}) {
    std::vector<ShapeRef> refs;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        refs.push_back(shapeRefFromId(doc, ids[i], command, fmt::format("{}/{}", path, i), kept));
    }
    return refs;
}

std::optional<GeometrySide> sideArg(const Json& args) {
    if (!args.contains("side")) {
        return std::nullopt;
    }
    const std::string side = args.at("side").get<std::string>();
    return side == "outside"  ? GeometrySide::Outside
           : side == "inside" ? GeometrySide::Inside
           : side == "left"   ? GeometrySide::Left
           : side == "right"  ? GeometrySide::Right
                              : GeometrySide::Default;
}

// -- Operations ---------------------------------------------------------------------------------

/// The unit a parameter's value is in, as the editor shows it.
std::string_view unitOf(strategies::ParamKind kind) {
    switch (kind) {
    case strategies::ParamKind::Length:
        return " mm";
    case strategies::ParamKind::Angle:
        return "°";
    case strategies::ParamKind::Time:
        return " s";
    case strategies::ParamKind::SurfaceSpeed:
        return " m/min";
    case strategies::ParamKind::Feed:
        return " mm/min";
    case strategies::ParamKind::Area:
        return " mm\xC2\xB2";
    default:
        return "";
    }
}

/// Checks the parameter values an edit sets against the strategy's ParamDefs, as generation
/// reads them (ParamReader): known keys only, each of its kind and in its range or choices. A
/// null value unsets the parameter (its default applies again).
void checkParameters(const std::string& type, const std::string& opName, const Json& given,
                     const Json& merged, std::string_view command, const std::string& path) {
    const strategies::StrategyInfo* info = strategies::findStrategy(type);
    if (!info) {
        refuse(command, "/type", fmt::format("no operation type '{}'", type));
    }
    const strategies::ParamReader reader(*info, merged);
    for (const auto& [key, value] : given.items()) {
        if (value.is_null()) {
            continue; // removing a parameter, one the type has or not, changes nothing wrong
        }
        const std::string at = path + "/" + key;
        // An NC insert's texts (DL-0122, Snippets.hpp): not ParamDefs, for they are not numbers.
        if (isNcInsert(type) && (key == "message" || key == "text" || key == "snippet")) {
            if (!value.is_string()) {
                refuse(command, at, fmt::format("{} of {}: must be text", key, opName));
            }
            continue;
        }
        if (isNcInsert(type) && key == "values") {
            const bool ok =
                value.is_object() && std::all_of(value.begin(), value.end(),
                                                 [](const Json& v) { return v.is_string(); });
            if (!ok) {
                refuse(command, at,
                       fmt::format("values of {}: must be {{placeholder: text}}", opName));
            }
            continue;
        }
        const strategies::ParamDef* d = info->find(key);
        if (!d) {
            std::string known;
            for (const strategies::ParamDef& p : info->params) {
                known += known.empty() ? p.key : ", " + p.key;
            }
            refuse(command, at,
                   fmt::format("{} has no parameter '{}' (it has {})", info->label, key, known));
        }
        const std::string what = fmt::format("{} of {}", d->label, opName);
        switch (d->kind) {
        case strategies::ParamKind::Boolean:
            if (!value.is_boolean()) {
                refuse(command, at, fmt::format("{}: must be true or false", what));
            }
            break;
        case strategies::ParamKind::Choice: {
            std::string allowed;
            for (const auto& [v, label] : d->choices) {
                allowed += allowed.empty() ? v : ", " + v;
            }
            try {
                (void)reader.choice(key);
            } catch (const Error&) {
                refuse(command, at, fmt::format("{}: must be one of {}", what, allowed));
            }
            break;
        }
        default: {
            const bool integer = d->kind == strategies::ParamKind::Integer;
            if (!value.is_number() || !std::isfinite(value.get<double>()) ||
                (integer && std::trunc(value.get<double>()) != value.get<double>())) {
                refuse(command, at,
                       fmt::format("{}: must be {}", what, integer ? "an integer" : "a number"));
            }
            const double v = value.get<double>();
            const std::string_view unit = unitOf(d->kind);
            if (v < d->min) {
                refuse(command, at,
                       fmt::format("{}: {}{} is below the minimum, {}{}", what, v, unit, d->min,
                                   unit));
            }
            if (v > d->max) {
                refuse(command, at,
                       fmt::format("{}: {}{} is above the maximum, {}{}", what, v, unit, d->max,
                                   unit));
            }
            (void)reader.number(key); // as generation reads it
            break;
        }
        }
    }
}

/// Applies a parameters object to an operation's: a value sets, null unsets.
void mergeParameters(Json& parameters, const Json& given) {
    if (!parameters.is_object()) {
        parameters = Json::object();
    }
    for (const auto& [key, value] : given.items()) {
        if (value.is_null()) {
            parameters.erase(key);
        } else {
            parameters[key] = value;
        }
    }
}

/// The preset overrides as operation.get names them, in the editors' units.
struct OverrideKey {
    const char* key;
    std::optional<double> PresetOverrides::*field;
    /// Divides the given value, as the GUI's editors do (a product would differ by an ulp for
    /// some values, and so would the project and its toolpath cache key).
    double divisor;
};
constexpr double kPerMinute = 60.0; // mm/min -> mm/s
const OverrideKey kOverrideKeys[] = {
    // as surfaceSpeedToMmPerSecond
    {"surface_speed_m_min", &PresetOverrides::surfaceSpeed, 0.06},
    {"feed_per_tooth_mm", &PresetOverrides::feedPerTooth, 1.0},
    // A turning tool's: one cutting edge, so its feed per tooth is per revolution.
    {"feed_per_rev_mm", &PresetOverrides::feedPerTooth, 1.0},
    {"axial_depth_mm", &PresetOverrides::axialDepth, 1.0},
    {"radial_depth_mm", &PresetOverrides::radialDepth, 1.0},
    {"plunge_feed_mm_min", &PresetOverrides::plungeFeed, kPerMinute},
    {"ramp_feed_mm_min", &PresetOverrides::rampFeed, kPerMinute},
    {"lead_feed_mm_min", &PresetOverrides::leadFeed, kPerMinute},
    {"link_feed_mm_min", &PresetOverrides::linkFeed, kPerMinute},
    {"part_off_end_feed_per_rev_mm", &PresetOverrides::partOffEndFeed, 1.0},
    {"lead_feed_per_rev_mm", &PresetOverrides::leadFeedPerRev, 1.0},
    {"pull_feed_mm_min", &PresetOverrides::pullFeed, kPerMinute},
};

/// The names of a machine's coolant options, for a refusal: "off, flood, Flood + TSC".
std::string coolantOptionNames(const machine::Machine& machine) {
    std::string names;
    for (const tooling::CoolantSet c : machine.coolantOptions()) {
        const machine::CoolantGroup* g = machine.coolantGroup(c);
        names += (names.empty() ? "" : ", ") +
                 (g && c.size() > 1 ? fmt::format("{} ({})", tooling::toString(c), g->name)
                                    : tooling::toString(c));
    }
    return names;
}

/// Applies preset overrides to an operation whose tool (`tool`, null for none) is already set:
/// a turning tool's feed is feed_per_rev_mm, any other tool's feed_per_tooth_mm (a drill's feed
/// per revolution, as operation.get derives it, is that times its flutes). A coolant must be one
/// of the setup's machine's options (`machine`, null when the setup has none).
void applyOverrides(PresetOverrides& o, const tooling::Tool* tool, const machine::Machine* machine,
                    const Json& given, std::string_view command) {
    const bool turning = tool && tooling::isTurningTool(tool->type);
    if (given.contains("feed_per_tooth_mm") && given.contains("feed_per_rev_mm")) {
        refuse(command, "/preset_overrides/feed_per_rev_mm",
               "give feed_per_tooth_mm or feed_per_rev_mm, not both: they set the same value");
    }
    for (const auto& [key, value] : given.items()) {
        const std::string at = "/preset_overrides/" + key;
        if (key == "coolant") { // DL-0116
            if (value.is_null()) {
                o.coolant = std::nullopt; // the preset's coolant again
                continue;
            }
            const auto coolant = tooling::coolantFromJson(value);
            if (!coolant) {
                refuse(command, at,
                       "coolant is a name (off, flood, mist, air, through_tool, "
                       "air_through_spindle, mql, vacuum), names joined with \"+\" or an array "
                       "of names; null takes the preset's coolant");
            }
            if (machine && !machine->hasCoolant(*coolant)) {
                refuse(command, at,
                       fmt::format("machine '{}' has no coolant {}: its coolants are {}",
                                   machine->name, tooling::toString(*coolant),
                                   coolantOptionNames(*machine)));
            }
            o.coolant = *coolant;
            continue;
        }
        const auto it = std::find_if(std::begin(kOverrideKeys), std::end(kOverrideKeys),
                                     [&](const OverrideKey& k) { return key == k.key; });
        if (it == std::end(kOverrideKeys)) {
            std::string known;
            for (const OverrideKey& k : kOverrideKeys) {
                known += known.empty() ? std::string(k.key) : ", " + std::string(k.key);
            }
            known += ", coolant";
            refuse(command, at, fmt::format("no preset override '{}' (there are {})", key, known));
        }
        if (key == "feed_per_rev_mm" && !turning) {
            refuse(command, at,
                   "feed_per_rev_mm is a turning tool's feed; this operation's tool takes "
                   "feed_per_tooth_mm (a drill's feed per revolution is that times its flutes)");
        }
        if (key == "feed_per_tooth_mm" && turning) {
            refuse(command, at,
                   "a turning tool's feed is per revolution: give feed_per_rev_mm instead");
        }
        if (value.is_null()) {
            o.*(it->field) = std::nullopt; // the preset's value again
            continue;
        }
        // 0 is a value like any other (ADR-0004): it saves, and generation refuses it where a
        // move or the spindle needs it, naming it.
        if (!value.is_number() || !std::isfinite(value.get<double>()) ||
            value.get<double>() < 0.0) {
            refuse(command, at, fmt::format("{} must be a number, 0 or more", key));
        }
        o.*(it->field) = value.get<double>() / it->divisor;
    }
}

HeightSetting* heightOf(OperationHeights& h, std::string_view key) {
    return key == "clearance" ? &h.clearance
           : key == "retract" ? &h.retract
           : key == "feed"    ? &h.feed
           : key == "top"     ? &h.top
           : key == "bottom"  ? &h.bottom
                              : nullptr;
}

void applyHeights(const Document& doc, Operation& op, const Json& given, std::string_view command) {
    for (const auto& [key, value] : given.items()) {
        const std::string at = "/heights/" + key;
        HeightSetting* h = heightOf(op.heights, key);
        if (!h) {
            refuse(command, at,
                   fmt::format("no height '{}' (there are clearance, retract, feed, "
                               "top and bottom)",
                               key));
        }
        if (value.is_null()) {
            OperationHeights defaults = defaultHeights(op);
            *h = *heightOf(defaults, key); // the operation's default again
            continue;
        }
        if (!value.is_object()) {
            refuse(command, at, "a height is an object: {from, offset, shape}");
        }
        HeightSetting next = *h;
        if (value.contains("from")) {
            const auto from = value.at("from").is_string()
                                  ? parseHeightRef(value.at("from").get<std::string>())
                                  : std::nullopt;
            if (!from || *from == HeightRef::Default) {
                refuse(command, at + "/from",
                       "from must be one of stock_top, stock_bottom, part_top, part_bottom, "
                       "geometry, origin, clearance, retract, top_height, picked, hole_top, "
                       "hole_bottom");
            }
            next.from = *from;
        }
        if (value.contains("offset")) {
            if (!value.at("offset").is_number()) {
                refuse(command, at + "/offset", "offset must be a number [mm]");
            }
            next.offset = value.at("offset").get<double>();
        }
        if (value.contains("shape")) {
            if (value.at("shape").is_null() ||
                (value.at("shape").is_string() && value.at("shape").get<std::string>().empty())) {
                next.shape.reset();
            } else {
                std::vector<ShapeRef> kept;
                if (h->shape) {
                    kept.push_back(*h->shape);
                }
                next.shape = shapeRefFromId(doc, value.at("shape"), command, at + "/shape", kept);
            }
        }
        for (const auto& [k, v] : value.items()) {
            if (k != "from" && k != "offset" && k != "shape") {
                refuse(command, at + "/" + k,
                       fmt::format("a height has from, offset and shape, not '{}'", k));
            }
        }
        if (next.from == HeightRef::Picked && !next.shape) {
            refuse(command, at + "/shape", "a picked height needs the face or edge: shape");
        }
        *h = next;
    }
}

void applyLimits(const Document& doc, const Setup& setup, Operation& op, const Json& given,
                 std::string_view command) {
    for (const auto& [key, value] : given.items()) {
        const std::string at = "/limits/" + key;
        LimitSetting* l = key == "front"  ? &op.limits.front
                          : key == "back" ? &op.limits.back
                                          : nullptr;
        if (!l) {
            refuse(command, at, fmt::format("no limit '{}' (there are front and back)", key));
        }
        if (value.is_null()) {
            const OperationLimits defaults = newOperationLimits(setup, op.type);
            *l = key == "front" ? defaults.front : defaults.back; // a new operation's again
            continue;
        }
        if (!value.is_object()) {
            refuse(command, at, "a limit is an object: {from, offset, end, shape}");
        }
        LimitSetting next = *l;
        if (value.contains("from")) {
            const auto from = value.at("from").is_string()
                                  ? parseLimitRef(value.at("from").get<std::string>())
                                  : std::nullopt;
            if (!from) {
                refuse(command, at + "/from",
                       "from must be one of part_front, part_back, stock_front, stock_back, "
                       "workholding, origin, picked");
            }
            next.from = *from;
        }
        if (value.contains("offset")) {
            if (!value.at("offset").is_number()) {
                refuse(command, at + "/offset", "offset must be a number [mm]");
            }
            next.offset = value.at("offset").get<double>();
        }
        if (value.contains("end")) {
            const auto end = value.at("end").is_string()
                                 ? parseLimitEnd(value.at("end").get<std::string>())
                                 : std::nullopt;
            if (!end) {
                refuse(command, at + "/end", "end must be open or stop");
            }
            next.end = *end;
        }
        if (value.contains("shape")) {
            if (value.at("shape").is_null() ||
                (value.at("shape").is_string() && value.at("shape").get<std::string>().empty())) {
                next.shape.reset();
            } else {
                std::vector<ShapeRef> kept;
                if (l->shape) {
                    kept.push_back(*l->shape);
                }
                next.shape = shapeRefFromId(doc, value.at("shape"), command, at + "/shape", kept);
            }
        }
        for (const auto& [k, v] : value.items()) {
            if (k != "from" && k != "offset" && k != "end" && k != "shape") {
                refuse(command, at + "/" + k,
                       fmt::format("a limit has from, offset, end and shape, not '{}'", k));
            }
        }
        if (next.from == LimitRef::Picked && !next.shape) {
            refuse(command, at + "/shape", "a picked limit needs the face or edge: shape");
        }
        if (next.from != LimitRef::Picked) {
            next.shape.reset();
        }
        *l = next;
    }
}

Frame frameArg(const Json& j, const Frame& base, std::string_view command,
               const std::string& path) {
    Frame f = base;
    for (const auto& [key, value] : j.items()) {
        const bool point =
            value.is_array() && value.size() == 3 &&
            std::all_of(value.begin(), value.end(), [](const Json& v) { return v.is_number(); });
        if (key != "origin" && key != "x_axis" && key != "z_axis") {
            refuse(command, path + "/" + key,
                   fmt::format("a frame has origin, x_axis and z_axis, not '{}'", key));
        }
        if (!point) {
            refuse(command, path + "/" + key, fmt::format("{} must be [x, y, z]", key));
        }
        (key == "origin" ? f.origin : key == "x_axis" ? f.xAxis : f.zAxis) = vecArg(value);
    }
    if (!j.contains("x_axis") && !j.contains("z_axis")) {
        return f; // a new origin: the axes as they are
    }
    // Axes already unit and square to each other are kept exactly as given (the GUI's, or a
    // frame read back from a query); others are made so.
    const bool orthonormal = std::abs(f.zAxis.norm() - 1.0) < 1e-12 &&
                             std::abs(f.xAxis.norm() - 1.0) < 1e-12 &&
                             std::abs(f.xAxis.dot(f.zAxis)) < 1e-12;
    if (orthonormal) {
        return f;
    }
    try {
        return f.normalized();
    } catch (const Error& e) {
        refuse(command, path, e.what());
    }
}

/// Applies the operation fields an add or a set gives (all but the operation and its setup).
/// Drops the values of parameters a strategy does not have: they would only lie in the file.
void pruneParameters(Operation& op, const strategies::StrategyInfo& info) {
    if (op.parameters.is_object()) {
        for (auto it = op.parameters.begin(); it != op.parameters.end();) {
            if (!info.find(it.key()) && it.key() != strategies::kMultipleStepDownsKey) {
                it = op.parameters.erase(it);
            } else {
                ++it;
            }
        }
    }
    // And the formulas of the parameters that went (issue #191).
    for (auto it = op.formulas.begin(); it != op.formulas.end();) {
        const bool parameter = it->first.find('.') == std::string::npos;
        it = parameter && !info.find(it->first) ? op.formulas.erase(it) : std::next(it);
    }
}

namespace {

/// The values of the fields that have formulas (as shown), to see which ones a command sets.
std::map<std::string, std::optional<double>> formulaFieldValues(const Project& p,
                                                                const Operation& op) {
    std::map<std::string, std::optional<double>> out;
    for (const auto& [key, text] : op.formulas) {
        if (const auto field = findOperationField(p, op, key)) {
            out[key] = operationFieldValue(p, op, *field);
        }
    }
    return out;
}

/// Sets the formulas given as {field: formula or null}: each checked for its syntax and for a
/// field the operation has.
void applyFormulaArgs(const Project& p, Operation& op, const Json& formulas,
                      std::string_view command) {
    for (const auto& [key, value] : formulas.items()) {
        const std::string path = "/formulas/" + key;
        if (value.is_null()) {
            op.formulas.erase(key);
            continue;
        }
        if (!value.is_string() || value.get<std::string>().empty()) {
            refuse(command, path, "a formula is a text, or null to remove it");
        }
        if (!findOperationField(p, op, key)) {
            std::string known;
            for (const OperationField& f : operationFormulaFields(p, op)) {
                known += known.empty() ? f.key : ", " + f.key;
            }
            refuse(command, path,
                   fmt::format("the operation has no field '{}' (it has {})", key, known));
        }
        const std::string text = value.get<std::string>();
        try {
            (void)Formula(text);
        } catch (const FormulaError& e) {
            refuse(command, path,
                   fmt::format("{} (at character {} of '{}')", e.what(), e.position() + 1, text));
        }
        op.formulas[key] = text;
    }
}

} // namespace

void applyOperationArgs(const Document& doc, const Setup& setup, Operation& op, const Json& args,
                        std::string_view command, const std::set<std::string>& formulasGiven = {},
                        bool cycleGiven = false) {
    const Project& p = doc.project();
    if (args.contains("name")) {
        op.name = nameArg(args.at("name"), command, "/name");
    }
    if (args.contains("comment")) {
        op.comment = args.at("comment").get<std::string>();
    }
    if (args.contains("enabled")) {
        op.enabled = args.at("enabled").get<bool>();
    }
    if (args.contains("type")) {
        const std::string type = args.at("type").get<std::string>();
        const strategies::StrategyInfo* info = strategies::findStrategy(type);
        if (!info) {
            refuse(command, "/type", fmt::format("no operation type '{}'", type));
        }
        op.type = type;
        pruneParameters(op, *info);
    }
    if (args.contains("tool")) {
        const std::string ref = args.at("tool").get<std::string>();
        if (ref.empty()) {
            op.toolId.reset();
            op.presetId.reset();
        } else {
            const tooling::Tool& tool = findToolArg(p, args.at("tool"), command, "/tool");
            if (op.toolId != tool.id) {
                Json given = op.parameters;
                assignTool(op, p.tools, tool); // its first preset
                if (cycleGiven) {
                    op.parameters = std::move(given); // the command's cycle, not the tool's
                }
            }
        }
    }
    if (args.contains("preset")) {
        const std::string ref = args.at("preset").get<std::string>();
        if (ref.empty()) {
            op.presetId.reset();
        } else {
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            if (!tool) {
                refuse(command, "/preset", "the operation has no tool to take a preset from");
            }
            op.presetId = findPresetArg(*tool, args.at("preset"), command, "/preset").id;
        }
    }
    // A value given for a field with a formula replaces the formula (as typing a number in the
    // field does), unless the command gives the formula too.
    const std::map<std::string, std::optional<double>> formulaValues = formulaFieldValues(p, op);
    if (args.contains("parameters")) {
        Json merged = op.parameters;
        mergeParameters(merged, args.at("parameters"));
        checkParameters(op.type, op.name, args.at("parameters"), merged, command, "/parameters");
        op.parameters = std::move(merged);
    }
    if (args.contains("preset_overrides")) {
        applyOverrides(op.presetOverrides, op.toolId ? p.tools.findTool(*op.toolId) : nullptr,
                       findMachineFor(p, setup), args.at("preset_overrides"), command);
    }
    if (args.contains("heights")) {
        applyHeights(doc, op, args.at("heights"), command);
    }
    if (args.contains("limits")) {
        applyLimits(doc, setup, op, args.at("limits"), command);
    }
    if (args.contains("start_point")) {
        const Json& v = args.at("start_point");
        if (v.get<std::string>().empty()) {
            op.startPoint.reset();
        } else {
            std::vector<ShapeRef> kept;
            if (op.startPoint) {
                kept.push_back(*op.startPoint);
            }
            op.startPoint = shapeRefFromId(doc, v, command, "/start_point", kept);
        }
    }
    if (args.contains("boundary_sketch")) {
        const std::string v = args.at("boundary_sketch").get<std::string>();
        if (v.empty()) {
            op.boundarySketch.reset();
        } else {
            const Sketch* found = nullptr;
            int named = 0;
            for (const Sketch& s : p.sketches) {
                if (s.id.toString() == v) {
                    found = &s;
                    named = 1;
                    break;
                }
                if (s.name == v) {
                    found = &s;
                    ++named;
                }
            }
            if (named > 1) {
                refuse(command, "/boundary_sketch",
                       fmt::format("{} sketches are named '{}': give its id", named, v));
            }
            if (!found) {
                refuse(command, "/boundary_sketch",
                       fmt::format("the project has no sketch '{}'", v));
            }
            op.boundarySketch = found->id;
        }
    }
    if (args.contains("tool_orientation")) {
        const Json& v = args.at("tool_orientation");
        if (v.is_null() || v.empty()) {
            op.orientation.reset(); // the setup's WCS
        } else {
            ToolOrientation o = op.orientation.value_or(ToolOrientation{});
            Json frame = v;
            if (frame.contains("work_offset")) {
                const Json& offset = frame.at("work_offset");
                if (!offset.is_number_integer() || offset.get<std::int64_t>() < 0 ||
                    offset.get<std::int64_t>() > std::numeric_limits<int>::max()) {
                    refuse(command, "/tool_orientation/work_offset",
                           "work_offset must be an integer, 0 or more");
                }
                o.workOffset = frame.at("work_offset").get<int>();
                frame.erase("work_offset");
            }
            if (frame.contains("origin")) {
                refuse(command, "/tool_orientation/origin",
                       "an operation's orientation turns the setup's WCS about its origin: it "
                       "has no origin of its own");
            }
            // Turns in degrees (DL-0105), those not given kept as they are.
            const bool byAngles =
                frame.contains("tilt") || frame.contains("lean") || frame.contains("spin");
            if (byAngles) {
                if (frame.contains("x_axis") || frame.contains("z_axis")) {
                    refuse(command, "/tool_orientation",
                           "give the axes (x_axis, z_axis) or the turns (tilt, lean, spin), "
                           "not both");
                }
                OrientationAngles a;
                try {
                    a = o.angles();
                } catch (const Error&) {
                    a = {};
                }
                for (auto [key, angle] : {std::pair{"tilt", &a.tilt}, std::pair{"lean", &a.lean},
                                          std::pair{"spin", &a.spin}}) {
                    if (frame.contains(key)) {
                        const Json& value = frame.at(key);
                        if (!value.is_number()) {
                            refuse(command, fmt::format("/tool_orientation/{}", key),
                                   fmt::format("{} must be a number of degrees", key));
                        }
                        *angle = degToRad(value.get<double>());
                        frame.erase(key);
                    }
                }
                o = ToolOrientation::fromAngles(a, o.workOffset);
                for (const auto& [key, value] : frame.items()) {
                    refuse(command, "/tool_orientation/" + key,
                           fmt::format("a tool orientation has x_axis, z_axis, tilt, lean, spin "
                                       "and work_offset, not '{}'",
                                       key));
                }
            } else {
                const Frame f = frameArg(frame, o.frame(), command, "/tool_orientation");
                o.xAxis = f.xAxis;
                o.zAxis = f.zAxis;
            }
            op.orientation = o;
        }
    }
    // After every value the command sets, the orientation's turns among them.
    std::set<std::string> given = formulasGiven;
    if (args.contains("formulas")) {
        for (const auto& [key, value] : args.at("formulas").items()) {
            given.insert(key);
        }
    }
    for (const auto& [key, was] : formulaFieldValues(p, op)) {
        const auto before = formulaValues.find(key);
        if (!given.contains(key) && before != formulaValues.end() && before->second != was) {
            op.formulas.erase(key);
        }
    }
    if (args.contains("formulas")) {
        applyFormulaArgs(p, op, args.at("formulas"), command);
        // A formula given must give its field a value (a cycle, an unknown variable or one
        // without a value is refused); one an input breaks later is the field's problem.
        for (const tooling::FormulaProblem& problem :
             operationFormulaProblems(p, op, true, formulaGeometry(doc), &setup)) {
            const Json& formulas = args.at("formulas");
            if (formulas.contains(problem.field) && !formulas.at(problem.field).is_null()) {
                refuse(command, "/formulas/" + problem.field, problem.text());
            }
        }
    }
}

/// The outline an edge is on (loop_of), as a click on it in the GUI selects it: the loop of the
/// planar face across the operation's tool axis that has the edge, or the loop of `loop_face`
/// that has it (the face-to-edge query).
std::vector<ShapeRef> edgeLoop(const Document& doc, const Setup& setup, const Operation& op,
                               const Json& args, std::string_view command, const std::string& at) {
    const ResolvedGeometry edge =
        resolveGeometryId(doc, args.at("loop_of").get<std::string>(), command, at + "/loop_of");
    if (edge.kind != GeometryKind::Edge) {
        refuse(command, at + "/loop_of", "loop_of is an edge id (e)");
    }
    const cad::Model* model = doc.model(edge.model->id);
    if (!model) {
        throw CommandError(ErrorCode::Unsupported, std::string(command), at + "/loop_of",
                           fmt::format("the model '{}' is not loaded", edge.model->name));
    }
    std::vector<int> loop;
    if (args.contains("loop_face")) {
        const ResolvedGeometry face = resolveGeometryId(
            doc, args.at("loop_face").get<std::string>(), command, at + "/loop_face");
        if (face.kind != GeometryKind::Face || face.model->id != edge.model->id) {
            refuse(command, at + "/loop_face",
                   fmt::format("loop_face is a face of {}", edge.model->name));
        }
        for (const std::vector<int>& l : cad::faceEdgeLoops(*model, face.index)) {
            if (std::find(l.begin(), l.end(), edge.index) != l.end()) {
                loop = l;
            }
        }
        if (loop.empty()) {
            refuse(command, at + "/loop_of",
                   fmt::format("{} does not bound {}", args.at("loop_of").get<std::string>(),
                               args.at("loop_face").get<std::string>()));
        }
    } else {
        // As the GUI's pick has it: around the rotary axis for a wrapped operation, else across
        // the tool axis.
        loop = outlineEdges(doc, setup, op, edge.model->id, edge.index);
    }
    std::vector<ShapeRef> refs;
    for (const int index : loop) {
        refs.push_back({edge.model->id, cad::SubShapeType::Edge, index,
                        cad::signatureOf(*model, cad::SubShapeType::Edge, index)});
    }
    return refs;
}

/// Sets, adds to or removes from an operation's geometry (operation.geometry, and the geometry
/// of operation.add).
void applyGeometry(const Document& doc, const Setup& setup, Operation& op, const Json& args,
                   std::string_view command, const std::string& at = "") {
    const std::optional<GeometrySide> side = sideArg(args);
    auto withSide = [&](std::vector<ShapeRef> refs) {
        if (side) {
            for (ShapeRef& r : refs) {
                r.side = *side;
            }
        }
        return refs;
    };
    if (args.contains("clear") && args.at("clear").get<bool>()) {
        op.geometry.clear();
    }
    const std::vector<ShapeRef> before = op.geometry;
    if (args.contains("set")) {
        op.geometry =
            withSide(shapeRefsFromIds(doc, args.at("set"), command, at + "/set", op.geometry));
    }
    if (args.contains("add")) {
        for (ShapeRef& r : withSide(shapeRefsFromIds(doc, args.at("add"), command, at + "/add"))) {
            const auto same = std::find_if(op.geometry.begin(), op.geometry.end(),
                                           [&](const ShapeRef& g) { return g.sameShape(r); });
            if (same == op.geometry.end()) {
                op.geometry.push_back(r);
            } else if (!stillFound(doc, *same)) {
                // Picked again where the reference broke: the new one repairs it.
                if (!side) {
                    r.side = same->side;
                }
                *same = r;
            } else if (side) {
                same->side = *side;
            }
        }
    }
    if (args.contains("remove")) {
        const std::vector<ShapeRef> gone =
            shapeRefsFromIds(doc, args.at("remove"), command, at + "/remove", op.geometry);
        std::erase_if(op.geometry, [&](const ShapeRef& g) {
            return std::any_of(gone.begin(), gone.end(),
                               [&](const ShapeRef& r) { return r.sameShape(g); });
        });
    }
    if (args.contains("same_size_as")) {
        const ShapeRef picked = shapeRefFromId(doc, args.at("same_size_as"), command,
                                               at + "/same_size_as", op.geometry);
        const bool sameZ = args.value("same_z", false);
        std::vector<ShapeRef> holes = sameSizeHoles(doc, operationSetup(setup, op), picked,
                                                    picksBosses(op), sameZ, op.geometry);
        if (holes.empty()) {
            refuse(command, at + "/same_size_as",
                   fmt::format("{} is not a wall of a hole the tool can enter along the "
                               "operation's tool axis",
                               args.at("same_size_as").get<std::string>()));
        }
        for (ShapeRef& r : withSide(std::move(holes))) {
            if (std::none_of(op.geometry.begin(), op.geometry.end(),
                             [&](const ShapeRef& g) { return g.sameShape(r); })) {
                op.geometry.push_back(r);
            }
        }
    }
    if (args.contains("loop_of")) {
        for (ShapeRef& r : withSide(edgeLoop(doc, setup, op, args, command, at))) {
            if (std::none_of(op.geometry.begin(), op.geometry.end(),
                             [&](const ShapeRef& g) { return g.sameShape(r); })) {
                op.geometry.push_back(r);
            }
        }
    } else if (args.contains("loop_face")) {
        refuse(command, at + "/loop_face", "loop_face goes with loop_of");
    }
    if (side && !args.contains("set") && !args.contains("add") && !args.contains("same_size_as") &&
        !args.contains("loop_of")) {
        for (ShapeRef& r : op.geometry) {
            r.side = *side; // the side of what is selected
        }
    }
    if (args.value("open", false)) {
        // The edges this call picked make one open contour, in the order given (#483), as the
        // GUI's open mode picks them.
        int next = 0;
        for (const ShapeRef& r : op.geometry) {
            next = std::max(next, r.contour);
        }
        ++next;
        bool any = false;
        for (ShapeRef& r : op.geometry) {
            const bool isNew = std::none_of(before.begin(), before.end(),
                                            [&](const ShapeRef& b) { return b.sameShape(r); });
            if (isNew || args.contains("set")) {
                if (r.type != cad::SubShapeType::Edge) {
                    refuse(command, at + "/open", "an open contour is made of edges");
                }
                r.contour = next;
                any = true;
            }
        }
        if (!any) {
            refuse(command, at + "/open", "open goes with the edges set or added");
        }
    }
    if (!op.geometry.empty()) {
        // Kept but never read would look picked (#483).
        const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
        if (info && !strategies::selectsGeometry(*info, op.parameters)) {
            refuse(command, at + (args.contains("set") ? "/set" : "/add"),
                   fmt::format("{} uses no selected geometry", info->label));
        }
    }
}

Json operationResult(const Document& doc, const Uuid& id) {
    return queries::operationGet(doc, Json{{"operation", id.toString()}});
}

Json setupResult(const Document& doc, const Uuid& id) {
    return queries::setupGet(doc, Json{{"setup", id.toString()}});
}

/// An operation with `patch` (its project.json form, internal units) merged into it, its id
/// kept. The parameters it changes are checked against their ParamDefs.
Operation patchedOperation(const Operation& op, const Json& patch, std::string_view command) {
    if (patch.contains("id")) {
        refuse(command, "/fields/id", "id cannot be changed");
    }
    static const SchemaValidator schema(projectSchemaDefinition("operation"));
    const Json was = operationToJson(op);
    Json merged = was;
    merged.merge_patch(patch);
    refuseNewShapeRefs(was, merged, command, "/fields");
    Operation next;
    try {
        schema.validate(merged, "the operation");
        next = operationFromJson(merged);
    } catch (const std::exception& e) {
        refuse(command, "/fields", e.what());
    }
    next.id = op.id;
    if (next.type != op.type) {
        // As the type argument does: the old type's parameters go.
        const strategies::StrategyInfo* info = strategies::findStrategy(next.type);
        if (!info) {
            refuse(command, "/fields/type", fmt::format("no operation type '{}'", next.type));
        }
        pruneParameters(next, *info);
    }
    // Written while unset, "multiple_step_downs": false stays unset unless the patch sets it.
    const std::string stepDowns(strategies::kMultipleStepDownsKey);
    const bool patched = patch.contains("parameters") && patch.at("parameters").is_object() &&
                         patch.at("parameters").contains(stepDowns);
    if (!patched && !op.parameters.contains(stepDowns) && next.parameters.is_object()) {
        next.parameters.erase(stepDowns);
    }
    // Likewise the machining boundary, written as none while unset.
    const std::string boundary(strategies::kBoundaryKey);
    const bool boundaryPatched = patch.contains("parameters") &&
                                 patch.at("parameters").is_object() &&
                                 patch.at("parameters").contains(boundary);
    if (!boundaryPatched && !op.parameters.contains(boundary) && next.parameters.is_object() &&
        next.parameters.value(boundary, Json()) == Json("none")) {
        next.parameters.erase(boundary);
    }
    // And a turning operation's Spindle speed, written as its default while unset.
    const std::string spindleRpm = "spindle_rpm";
    const bool rpmPatched = patch.contains("parameters") && patch.at("parameters").is_object() &&
                            patch.at("parameters").contains(spindleRpm);
    if (!rpmPatched && !op.parameters.contains(spindleRpm) && next.parameters.is_object() &&
        next.parameters.contains(spindleRpm)) {
        const strategies::StrategyInfo* info = strategies::findStrategy(next.type);
        const strategies::ParamDef* def = info ? info->find(spindleRpm) : nullptr;
        if (def && next.parameters.at(spindleRpm) == Json(static_cast<int>(def->defaultValue))) {
            next.parameters.erase(spindleRpm);
        }
    }
    Json changed = Json::object();
    if (next.parameters.is_object()) {
        for (const auto& [key, value] : next.parameters.items()) {
            if (!op.parameters.is_object() || !op.parameters.contains(key) ||
                op.parameters.at(key) != value) {
                changed[key] = value;
            }
        }
    }
    checkParameters(next.type, next.name, changed, next.parameters, command, "/fields/parameters");
    return next;
}

// -- Setups -------------------------------------------------------------------------------------

const SchemaValidator& setupSchema() {
    static const SchemaValidator validator(projectSchemaDefinition("setup"));
    return validator;
}

/// A setup with `json` (its project.json form) merged into it, its id and operations kept.
Setup patchedSetup(const Setup& setup, const Json& patch, std::string_view command,
                   std::string_view path) {
    for (const char* fixed : {"id", "operations", "worked_out_stock"}) {
        if (patch.contains(fixed)) {
            refuse(command, fmt::format("{}/{}", path, fixed),
                   fmt::format("{} cannot be changed here", fixed));
        }
    }
    const Json was = setupToJson(setup);
    if (patch.contains("wcs") && patch.at("wcs").is_object() &&
        patch.at("wcs").contains("origin") && setup.originFrom && !patch.contains("origin_from")) {
        // It would be put back where origin_from keeps it (#483).
        refuse(command, fmt::format("{}/wcs/origin", path),
               "the WCS origin is kept where origin_from puts it: set origin_from (a point of the "
               "stock's, the part's or the fixtures' box, or a picked point, and an offset)");
    }
    Json merged = was;
    merged.merge_patch(patch);
    refuseNewShapeRefs(was, merged, command, path);
    try {
        setupSchema().validate(merged, "the setup");
        Setup next = setupFromJson(merged);
        if (!merged.contains("fixture_clearance")) {
            // The file form leaves it out of a setup without fixtures: it is kept, not reset.
            next.fixtureClearance = setup.fixtureClearance;
        }
        next.id = setup.id;
        next.operations = setup.operations;
        return next;
    } catch (const CommandError&) {
        throw;
    } catch (const std::exception& e) {
        refuse(command, path, e.what());
    }
}

std::string libraryName(const tooling::Tool& tool) {
    return fmt::format("T{} {}", tool.number, tool.name);
}

/// A tool with `patch` (its tool-library form) merged into it, its id kept.
tooling::Tool patchedTool(const tooling::Tool& tool, const Json& patch, std::string_view command,
                          std::string_view path) {
    if (patch.contains("id")) {
        refuse(command, fmt::format("{}/id", path), "id cannot be changed");
    }
    Json merged = toolJson(tool);
    merged.merge_patch(patch);
    tooling::ToolLibrary lib;
    lib.tools.push_back(tool);
    Json doc = tooling::toJson(lib);
    doc["tools"] = Json::array({merged});
    try {
        tooling::Tool next = tooling::toolLibraryFromForm(doc, "the tool").tools.at(0);
        next.id = tool.id;
        return next;
    } catch (const std::exception& e) {
        refuse(command, path, e.what());
    }
}

void replaceTool(Document& doc, const tooling::Tool& tool, const std::string& label) {
    DocumentEditor::modify(doc, label, [&](Project& p) {
        if (tooling::Tool* t = p.tools.findTool(tool.id)) {
            *t = tool;
        }
    });
}

} // namespace

Json toolJson(const tooling::Tool& tool) {
    tooling::ToolLibrary lib;
    lib.tools.push_back(tool);
    return tooling::toJson(lib).at("tools").at(0);
}

Json holderJson(const tooling::Holder& holder) {
    tooling::ToolLibrary lib;
    lib.holders.push_back(holder);
    return tooling::toJson(lib).at("holders").at(0);
}

Json mergePatch(const Json& from, const Json& to) {
    if (!from.is_object() || !to.is_object()) {
        return to;
    }
    Json patch = Json::object();
    for (const auto& [key, value] : from.items()) {
        if (!to.contains(key)) {
            patch[key] = nullptr;
        }
    }
    for (const auto& [key, value] : to.items()) {
        const auto it = from.find(key);
        if (it == from.end()) {
            patch[key] = value;
        } else if (*it != value) {
            patch[key] = it->is_object() && value.is_object() ? mergePatch(*it, value) : value;
        }
    }
    return patch;
}

tooling::Tool toolThroughForm(const tooling::Tool& tool) {
    tooling::ToolLibrary lib;
    lib.tools.push_back(tool);
    tooling::Tool next = tooling::toolLibraryFromForm(tooling::toJson(lib), "the tool").tools.at(0);
    next.id = tool.id;
    return next;
}

tooling::Holder holderThroughForm(const tooling::Holder& holder) {
    tooling::ToolLibrary lib;
    lib.holders.push_back(holder);
    return tooling::toolLibraryFromForm(tooling::toJson(lib), "the holder").holders.at(0);
}

Json toolAddFields(const tooling::Tool& tool) {
    // From the tool .add starts with: the fields it does not have are taken away (null).
    Json fields =
        mergePatch(toolJson(tooling::makeDefaultTool(tool.type, tool.number)), toolJson(tool));
    fields["number"] = tool.number;
    fields["id"] = tool.id.toString();
    return fields;
}

// -- Project ------------------------------------------------------------------------------------

Json projectSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "project.set";
    std::optional<std::string> name;
    if (args.contains("name")) {
        name = nameArg(args.at("name"), command, "/name");
    }
    DocumentEditor::modify(doc, "Edit project", [&](Project& p) {
        if (name) {
            p.name = *name;
        }
        if (args.contains("display_unit")) {
            p.displayUnit = args.at("display_unit").get<std::string>() == "in"
                                ? LengthUnit::Inch
                                : LengthUnit::Millimeter;
        }
        if (args.contains("notes")) {
            p.notes = args.at("notes").get<std::string>();
        }
        for (const auto& [key, text] :
             {std::pair{"part", &p.part}, std::pair{"material", &p.material},
              std::pair{"programmer", &p.programmer}}) {
            if (args.contains(key)) {
                *text = args.at(key).get<std::string>();
            }
        }
    });
    return queries::projectGet(doc, Json::object());
}

// -- Project variables (issue #302) -------------------------------------------------------------

namespace {

std::size_t findVariableArg(const Project& p, const Json& value, std::string_view command,
                            std::string_view path) {
    std::string name = value.get<std::string>();
    if (!name.empty() && name.front() == '#') {
        name.erase(0, 1);
    }
    for (std::size_t i = 0; i < p.variables.size(); ++i) {
        if (p.variables[i].name == name) {
            return i;
        }
    }
    refuse(command, path, fmt::format("the project has no variable #{}", name));
}

std::string variableValueArg(const Project& p, const Json& value, std::string_view command,
                             std::string_view path) {
    std::string text = value.get<std::string>();
    if (!projectVariableValue(text, p.displayUnit)) {
        refuse(command, path,
               fmt::format("'{}' is not a number (a length may have its unit: 0.2mm)", text));
    }
    return text;
}

/// Gives `v` the formula, refused unless it can be evaluated with the project's variables (`v` in
/// place of the variable at `index`, or added).
void checkVariableFormula(const Document& doc, ProjectVariable& v, const std::string& formula,
                          std::string_view command,
                          std::size_t index = static_cast<std::size_t>(-1)) {
    try {
        (void)Formula(formula);
    } catch (const FormulaError& e) {
        refuse(command, "/formula",
               fmt::format("{} (at character {} of '{}')", e.what(), e.position() + 1, formula));
    }
    v.formula = formula;
    Project probe = doc.project();
    if (index < probe.variables.size()) {
        probe.variables[index] = v;
    } else {
        probe.variables.push_back(v);
    }
    for (const tooling::FormulaProblem& problem :
         variableFormulaProblems(probe, formulaGeometry(doc))) {
        if (problem.field == v.name) {
            refuse(command, "/formula", problem.text());
        }
    }
}

std::string variableNameArg(const Project& p, const Json& value, std::string_view command,
                            std::string_view path, std::string_view renaming = {}) {
    std::string name = value.get<std::string>();
    if (!name.empty() && name.front() == '#') {
        name.erase(0, 1);
    }
    try {
        return checkProjectVariableName(p, name, renaming);
    } catch (const Error& e) {
        refuse(command, path, e.what());
    }
}

} // namespace

Json variableAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "variable.add";
    const Project& p = doc.project();
    ProjectVariable v{variableNameArg(p, args.at("name"), command, "/name"), {}, {}};
    const std::string formula = args.value("formula", std::string());
    if (args.contains("value")) {
        v.value = variableValueArg(p, args.at("value"), command, "/value");
    } else if (formula.empty()) {
        refuse(command, "/value", "give a value or a formula");
    }
    if (!formula.empty()) {
        v.value = "0"; // what it computes, once it is there
        checkVariableFormula(doc, v, formula, command);
    }
    DocumentEditor::modify(doc, "Add variable #" + v.name,
                           [&](Project& pr) { pr.variables.push_back(v); });
    return queries::variableList(doc, Json::object());
}

Json variableSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "variable.set";
    const Project& p = doc.project();
    const std::size_t index = findVariableArg(p, args.at("variable"), command, "/variable");
    if (!args.contains("name") && !args.contains("value") && !args.contains("formula")) {
        refuse(command, "/value", "give name, value or formula");
    }
    ProjectVariable v = p.variables[index];
    const std::string was = v.name;
    if (args.contains("name")) {
        v.name = variableNameArg(p, args.at("name"), command, "/name", was);
    }
    if (args.contains("value")) {
        v.value = variableValueArg(p, args.at("value"), command, "/value");
        v.formula.clear(); // a value replaces the formula
    }
    if (args.contains("formula")) {
        v.formula.clear();
        if (const std::string formula = args.at("formula").get<std::string>(); !formula.empty()) {
            checkVariableFormula(doc, v, formula, command, index);
        }
    }
    // A formula with the old name keeps it: it is its field's problem, not rewritten.
    DocumentEditor::modify(doc, "Edit variable #" + was,
                           [&](Project& pr) { pr.variables[index] = v; });
    return queries::variableList(doc, Json::object());
}

Json variableRemove(Document& doc, const Json& args) {
    constexpr std::string_view command = "variable.remove";
    const Project& p = doc.project();
    const std::size_t index = findVariableArg(p, args.at("variable"), command, "/variable");
    const std::string name = p.variables[index].name;
    DocumentEditor::modify(doc, "Delete variable #" + name, [&](Project& pr) {
        pr.variables.erase(pr.variables.begin() + static_cast<std::ptrdiff_t>(index));
    });
    return queries::variableList(doc, Json::object());
}

// -- Models -------------------------------------------------------------------------------------

namespace {

Json modelResult(const Document& doc, const Uuid& id) {
    const Project& p = doc.project();
    const ModelEntry& m = *p.findModel(id);
    Json j{
        {"id", m.id.toString()},
        {"name", m.name},
        {"ref", modelRefName(p, m)},
        {"revision", modelRevision(m)},
        {"placement",
         {{"origin",
           Json::array({m.placement.origin.x(), m.placement.origin.y(), m.placement.origin.z()})},
          {"x_axis",
           Json::array({m.placement.xAxis.x(), m.placement.xAxis.y(), m.placement.xAxis.z()})},
          {"z_axis",
           Json::array({m.placement.zAxis.x(), m.placement.zAxis.y(), m.placement.zAxis.z()})}}}};
    if (const auto b = doc.modelBounds(id)) {
        j["bounds"] = Json{{"min", Json::array({b->min.x(), b->min.y(), b->min.z()})},
                           {"max", Json::array({b->max.x(), b->max.y(), b->max.z()})}};
    }
    if (m.blank) {
        const DovetailTenon& t = m.blank->tenon;
        Json blank{{"size", Json::array({m.blank->size.x(), m.blank->size.y(), m.blank->size.z()})},
                   {"tenon_width", t.width},
                   {"tenon_depth", t.depth},
                   {"angle_a_deg", radToDeg(t.angleA)},
                   {"angle_b_deg", radToDeg(t.angleB)}};
        if (!t.slotOffsets.empty()) {
            blank["slot_width"] = t.slotWidth;
            blank["slot_offsets"] = t.slotOffsets;
            std::vector<double> across;
            for (std::size_t i = 0; i < t.slotOffsets.size(); ++i) {
                across.push_back(t.slotAcrossAt(i));
            }
            blank["slot_across"] = across;
        }
        j["dovetail_blank"] = std::move(blank);
    }
    if (const auto& soft = m.softJaws) {
        j["soft_jaws"] = {{"gap", soft->gap},
                          {"clearance", soft->clearance},
                          {"corner_relief", soft->relief},
                          {"stops", soft->stops},
                          {"solid_stops", soft->solidStops},
                          {"reliefs", soft->reliefs.size()},
                          {"walls", soft->walls.size()},
                          {"moving_jaw", soft->flat ? "flat" : "part_shape"},
                          {"out_of_date", softJawsModelOutOfDate(doc, id)}};
    }
    queries::addModelFormulas(doc, m, j);
    return j;
}

/// The values of a dovetail blank the arguments give, over `spec`.
void readBlankArgs(DovetailBlankSpec& spec, const Json& args) {
    if (args.contains("size")) {
        for (int k = 0; k < 3; ++k) {
            spec.size[k] = args.at("size").at(static_cast<std::size_t>(k)).get<double>();
        }
    }
    DovetailTenon& t = spec.tenon;
    t.width = args.value("tenon_width", t.width);
    t.depth = args.value("tenon_depth", t.depth);
    if (args.contains("angle_a_deg")) {
        t.angleA = degToRad(args.at("angle_a_deg").get<double>());
    }
    if (args.contains("angle_b_deg")) {
        t.angleB = degToRad(args.at("angle_b_deg").get<double>());
    }
    t.slotWidth = args.value("slot_width", t.slotWidth);
    if (args.contains("slot_offsets")) {
        t.slotOffsets = args.at("slot_offsets").get<std::vector<double>>();
        if (!args.contains("slot_across")) {
            // The slots that stay keep their place across; new ones are on the middle.
            t.slotAcross.resize(t.slotOffsets.size(), 0.0);
        }
    }
    if (args.contains("slot_across")) {
        t.slotAcross = args.at("slot_across").get<std::vector<double>>();
    }
    // Slots all on the middle have no positions across, as the project's file keeps them.
    // (One per slot: another number of them is left for the blank's check to refuse.)
    if (t.slotAcross.size() == t.slotOffsets.size() &&
        std::all_of(t.slotAcross.begin(), t.slotAcross.end(), [](double v) { return v == 0.0; })) {
        t.slotAcross.clear();
    }
    // A flank the blank takes as straight (within its tolerance over 90 degrees) is kept as 90:
    // the project's file takes no more.
    const double straight = std::numbers::pi / 2.0;
    for (double* angle : {&t.angleA, &t.angleB}) {
        if (*angle > straight && *angle <= straight + 1e-9) {
            *angle = straight;
        }
    }
}

ImportedModel readModel(const Json& path, std::string_view command) {
    CancelToken cancel;
    NullProgress progress;
    try {
        return importModelFile(pathFromUtf8(path.get<std::string>()), cancel, progress);
    } catch (const Error& e) {
        throw CommandError(e.code(), std::string(command), "/path", e.what());
    }
}

/// The file at `path`, imported, or taken from the document when it has imported the same bytes
/// already (Document::keepImported: the GUI imports in the background).
ImportedModel readModelOrKept(const Document& doc, const Json& path, std::string_view command) {
    const std::filesystem::path file = pathFromUtf8(path.get<std::string>());
    std::string bytes;
    try {
        bytes = readFileBytes(file);
    } catch (const Error& e) {
        throw CommandError(e.code(), std::string(command), "/path", e.what());
    }
    const std::string sha = sha256Hex(bytes);
    const cad::Model* kept = doc.modelData(sha);
    if (!kept || !doc.modelFile(sha)) {
        return readModel(path, command);
    }
    ImportedModel m;
    const std::u8string stem = file.stem().u8string();
    const std::u8string whole = file.u8string();
    m.name = std::string(stem.begin(), stem.end());
    m.sourcePath = std::string(whole.begin(), whole.end());
    m.bytes = std::move(bytes);
    m.sha256 = sha;
    m.model = *kept;
    return m;
}

} // namespace

Json modelImport(Document& doc, const Json& args) {
    constexpr std::string_view command = "model.import";
    std::optional<Uuid> fixtureOf;
    if (args.contains("fixture_of")) {
        fixtureOf = findSetupArg(doc.project(), args.at("fixture_of"), command, "/fixture_of").id;
    }
    ImportedModel imported = readModelOrKept(doc, args.at("path"), command);
    if (args.contains("name")) {
        imported.name = nameArg(args.at("name"), command, "/name");
    }
    const Uuid id = fixtureOf
                        ? DocumentEditor::addImportedFixture(doc, std::move(imported), *fixtureOf)
                        : DocumentEditor::addImportedModel(doc, std::move(imported));
    return modelResult(doc, id);
}

Json modelReplace(Document& doc, const Json& args) {
    constexpr std::string_view command = "model.replace";
    const ModelEntry& entry = findModelArg(doc.project(), args.at("model"), command, "/model");
    const Uuid id = entry.id;
    const std::string oldRevision = modelRevision(entry);
    const ModelEntry before = entry;
    const ModelReplacement report =
        DocumentEditor::replaceModel(doc, id, readModelOrKept(doc, args.at("path"), command));
    const Project& p = doc.project();
    const ModelEntry& now = *p.findModel(id);
    const auto kindOf = [](cad::SubShapeType t) {
        return t == cad::SubShapeType::Edge     ? GeometryKind::Edge
               : t == cad::SubShapeType::Vertex ? GeometryKind::Vertex
                                                : GeometryKind::Face;
    };
    Json moved = Json::array();
    for (const ModelReplacement::Moved& m : report.moved) {
        moved.push_back(Json{{"from", geometryId(p, before, kindOf(m.type), m.from)},
                             {"to", geometryId(p, now, kindOf(m.type), m.to)}});
    }
    Json broken = Json::array();
    for (const ShapeRef& r : report.broken) {
        broken.push_back(geometryId(p, before, kindOf(r.type), r.index));
    }
    Json result = modelResult(doc, id);
    result["previous_revision"] = oldRevision;
    result["kept"] = report.kept;
    result["moved"] = moved;
    result["broken"] = broken;
    return result;
}

namespace {

/// What became of the references picked on generated models made again, `before` the models as they
/// were.
void addPicks(const Document& doc, const std::vector<ModelEntry>& before,
              const ModelReplacement& report, Json& result) {
    const Project& p = doc.project();
    const auto kindOf = [](cad::SubShapeType t) {
        return t == cad::SubShapeType::Edge     ? GeometryKind::Edge
               : t == cad::SubShapeType::Vertex ? GeometryKind::Vertex
                                                : GeometryKind::Face;
    };
    const auto was = [&](const Uuid& id) -> const ModelEntry& {
        return *std::find_if(before.begin(), before.end(),
                             [&](const ModelEntry& m) { return m.id == id; });
    };
    Json moved = Json::array();
    for (const ModelReplacement::Moved& m : report.moved) {
        moved.push_back(Json{{"from", geometryId(p, was(m.model), kindOf(m.type), m.from)},
                             {"to", geometryId(p, *p.findModel(m.model), kindOf(m.type), m.to)}});
    }
    Json broken = Json::array();
    for (const ShapeRef& r : report.broken) {
        broken.push_back(geometryId(p, was(r.modelId), kindOf(r.type), r.index));
    }
    result["kept"] = report.kept;
    result["moved"] = std::move(moved);
    result["broken"] = std::move(broken);
}

} // namespace

Json modelAddDovetailBlank(Document& doc, const Json& args) {
    constexpr std::string_view command = "model.add_dovetail_blank";
    DovetailBlankSpec spec;
    Frame placement;
    if (args.contains("setup")) {
        const Setup& setup = findSetupArg(doc.project(), args.at("setup"), command, "/setup");
        const std::optional<StockShape> stock = doc.stockShape(setup.id);
        if (!stock || !stock->prepared) {
            refuse(command, "/setup",
                   fmt::format("the stock of setup '{}' is not prepared for a dovetail holding",
                               setup.name));
        }
        const PreparedStock& prepared = *stock->prepared;
        if (!prepared.problem.empty()) {
            refuse(command, "/setup",
                   fmt::format("the stock of setup '{}' cannot be prepared for its dovetail "
                               "holding: {}",
                               setup.name, prepared.problem));
        }
        spec.tenon = prepared.tenon;
        spec.size = prepared.size;
        placement.origin = prepared.origin;
        placement.xAxis = prepared.frame.col(0);
        placement.zAxis = prepared.frame.col(2);
    } else {
        for (const char* key : {"size", "tenon_width", "tenon_depth", "angle_a_deg"}) {
            if (!args.contains(key)) {
                refuse(command, fmt::format("/{}", key),
                       fmt::format("{} is required without a setup to take it from", key));
            }
        }
    }
    readBlankArgs(spec, args);
    if (!args.contains("setup") && !args.contains("angle_b_deg")) {
        spec.tenon.angleB = spec.tenon.angleA;
    }
    const std::string name =
        args.contains("name") ? nameArg(args.at("name"), command, "/name") : "Dovetail blank";
    return modelResult(doc, DocumentEditor::addDovetailBlank(doc, name, spec, placement));
}

Json modelSetDovetailBlank(Document& doc, const Json& args) {
    constexpr std::string_view command = "model.set_dovetail_blank";
    const ModelEntry& entry = findModelArg(doc.project(), args.at("model"), command, "/model");
    if (!entry.blank) {
        refuse(command, "/model",
               fmt::format("the model '{}' is not a generated dovetail blank", entry.name));
    }
    const Uuid id = entry.id;
    const ModelEntry before = entry;
    DovetailBlankSpec spec = *entry.blank;
    readBlankArgs(spec, args);
    const ModelReplacement report = DocumentEditor::setDovetailBlank(doc, id, spec);
    Json result = modelResult(doc, id);
    result["previous_revision"] = modelRevision(before);
    addPicks(doc, {before}, report, result);
    return result;
}

Json setupGenerateSoftJaws(Document& doc, const Json& args) {
    constexpr std::string_view command = "setup.generate_soft_jaws";
    const Uuid id = findSetupArg(doc.project(), args.at("setup"), command, "/setup").id;
    const std::vector<ModelEntry> before = doc.project().models;
    SoftJawsReport made;
    try {
        CancelToken never;
        NullProgress quiet;
        made = DocumentEditor::generateSoftJaws(doc, id, never, quiet);
    } catch (const SoftJawStopError& e) {
        const Project& p = doc.project();
        refuse(command, "/setup",
               fmt::format("{} ({}){}", e.what(),
                           geometryId(p, *p.findModel(*p.findSetup(id)->modelId),
                                      GeometryKind::Face, e.face()),
                           e.overhang() ? ": keep_solid of setup.workholding keeps it solid "
                                          "there, and the part then goes in and out from above"
                                        : ""));
    } catch (const Error& e) {
        if (e.code() != ErrorCode::InvalidArgument) {
            throw;
        }
        refuse(command, "/setup", e.what());
    }
    Json result{{"model", modelResult(doc, made.model)},
                {"blanks", modelResult(doc, made.blanks)},
                {"setup", setupResult(doc, made.setup)}};
    if (!made.warnings.empty()) {
        result["warnings"] = made.warnings;
    }
    addPicks(doc, before, made.picks, result);
    return result;
}

Json modelRemove(Document& doc, const Json& args) {
    const ModelEntry& entry =
        findModelArg(doc.project(), args.at("model"), "model.remove", "/model");
    const std::string name = entry.name;
    DocumentEditor::removeModel(doc, entry.id);
    return Json{{"removed", name}};
}

Json modelSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "model.set";
    const ModelEntry& entry = findModelArg(doc.project(), args.at("model"), command, "/model");
    const Uuid id = entry.id;
    std::optional<std::string> name;
    if (args.contains("name")) {
        name = nameArg(args.at("name"), command, "/name");
    }
    Json frame = Json::object();
    for (const char* key : {"origin", "x_axis", "z_axis"}) {
        if (args.contains(key)) {
            frame[key] = args.at(key);
        }
    }
    const Frame placement =
        frame.empty() ? entry.placement : frameArg(frame, entry.placement, command, "");
    // Its placement's formulas (#345): as setup.set takes a setup's, {field: formula or null}. A
    // value the placement given changes replaces its formula unless the formula is given too.
    const Project& p = doc.project();
    ModelEntry next = entry;
    next.placement = placement;
    const Json given = args.value("formulas", Json::object());
    if (!given.is_object()) {
        refuse(command, "/formulas", "an object of field keys to formulas (null removes one)");
    }
    for (auto it = next.formulas.begin(); it != next.formulas.end();) {
        const auto field = findModelField(p, it->first);
        const bool replaced = field && !given.contains(it->first) &&
                              modelFieldValue(p, entry, *field) != modelFieldValue(p, next, *field);
        it = replaced ? next.formulas.erase(it) : std::next(it);
    }
    for (const auto& [key, value] : given.items()) {
        const std::string path = "/formulas/" + key;
        if (!findModelField(p, key)) {
            std::string known;
            for (const ModelField& f : modelFormulaFields(p)) {
                known += known.empty() ? f.key : ", " + f.key;
            }
            refuse(command, path, fmt::format("a model has no field '{}' (it has {})", key, known));
        }
        if (value.is_null()) {
            next.formulas.erase(key);
            continue;
        }
        if (!value.is_string() || value.get<std::string>().empty()) {
            refuse(command, path, "a formula is a text, or null to remove it");
        }
        const std::string text = value.get<std::string>();
        try {
            (void)Formula(text);
        } catch (const FormulaError& e) {
            refuse(command, path,
                   fmt::format("{} (at character {} of '{}')", e.what(), e.position() + 1, text));
        }
        next.formulas[key] = text;
    }
    // A formula given must give its field a value; one an input breaks later is its problem.
    for (const tooling::FormulaProblem& problem :
         modelFormulaProblems(p, next, formulaGeometry(doc))) {
        if (given.contains(problem.field) && !given.at(problem.field).is_null()) {
            refuse(command, "/formulas/" + problem.field, problem.text());
        }
    }
    const std::string label = frame.empty() && given.empty() ? "Rename " : "Place ";
    DocumentEditor::modify(doc, label + entry.name, [&](Project& pr) {
        for (ModelEntry& m : pr.models) {
            if (m.id == id) {
                m.placement = next.placement;
                m.formulas = next.formulas;
                if (name) {
                    m.name = *name;
                }
            }
        }
    });
    return modelResult(doc, id);
}

// -- Setups -------------------------------------------------------------------------------------

namespace {

/// The formula keys of `was` whose fields `change` sets, to their value or another (DL-0126):
/// `change` applied to the setup with the field marked (moved off its value) overwrites the mark
/// or not. Two marks: a value given equals one of them at most, so it is never taken for one.
std::set<std::string> formulaFieldsSetBy(const Project& p, const Setup& was,
                                         const std::function<Setup(const Setup&)>& change) {
    std::set<std::string> out;
    std::optional<Setup> plain; // `change` of the setup itself, when a marked one is refused
    const auto differ = [](double a, double b) {
        return std::abs(a - b) > 1e-9 * std::max(1.0, std::abs(a));
    };
    for (const auto& [key, formula] : was.formulas) {
        const auto field = findSetupField(p, was, key);
        const auto value = field ? setupFieldValue(p, was, *field) : std::nullopt;
        if (!value) {
            continue;
        }
        try {
            bool set = false;
            for (const double offset : {7.0, 13.0}) {
                Setup marked = was;
                (void)setSetupFieldValue(p, marked, *field, *value + offset);
                const std::optional<double> mark = setupFieldValue(p, marked, *field);
                const Setup after = change(marked);
                const auto again = findSetupField(p, after, key);
                const auto now = again ? setupFieldValue(p, after, *again) : std::nullopt;
                set = set || (mark && now && differ(*now, *mark));
            }
            if (set) {
                out.insert(key);
            }
        } catch (const Error&) {
            // Not a change the marked setup takes: by the value it gives.
            if (!plain) {
                plain = change(was);
            }
            const auto after = findSetupField(p, *plain, key);
            if (after && setupFieldValue(p, *plain, *after) != value) {
                out.insert(key);
            }
        }
    }
    return out;
}

/// Pattern formulas of `from`'s folders given new ids (`newIds`) in `to`, under the new ids
/// (DL-0126: pattern.<folder id>.<field>); `move` takes them out of `from`.
void carryPatternFormulas(Setup& from, Setup& to, const std::map<Uuid, Uuid>& newIds, bool move) {
    std::map<std::string, std::string> carried;
    for (auto it = from.formulas.begin(); it != from.formulas.end();) {
        bool taken = false;
        for (const auto& [was, now] : newIds) {
            const std::string prefix = "pattern." + was.toString() + ".";
            if (it->first.starts_with(prefix)) {
                carried["pattern." + now.toString() + "." + it->first.substr(prefix.size())] =
                    it->second;
                taken = move;
            }
        }
        it = taken ? from.formulas.erase(it) : std::next(it);
    }
    to.formulas.insert(carried.begin(), carried.end());
}

/// The setup's formulas after a setup.set (DL-0126): a value given for a field with a formula
/// replaces the formula unless the formula is given too; a formula given must be of a field the
/// setup has and read as a formula.
void applySetupFormulaArgs(const Document& doc, const Setup& was, Setup& next, const Json& given,
                           const std::function<Setup(const Setup&)>& patched,
                           std::string_view command, std::string_view path) {
    const Project& p = doc.project();
    const auto isGiven = [&](const std::string& key) {
        return given.is_object() && given.contains(key);
    };
    const std::set<std::string> setByPatch = formulaFieldsSetBy(p, was, patched);
    for (auto it = next.formulas.begin(); it != next.formulas.end();) {
        const bool replaced = !isGiven(it->first) && setByPatch.contains(it->first);
        it = replaced ? next.formulas.erase(it) : std::next(it);
    }
    if (!given.is_object()) {
        return;
    }
    for (const auto& [key, value] : given.items()) {
        if (value.is_null()) {
            continue;
        }
        const std::string at = fmt::format("{}/{}", path, key);
        if (!findSetupField(p, next, key)) {
            std::string known;
            for (const SetupField& f : setupFormulaFields(p, next)) {
                known += known.empty() ? f.key : ", " + f.key;
            }
            refuse(command, at, fmt::format("the setup has no field '{}' (it has {})", key, known));
        }
        const std::string text = value.get<std::string>();
        try {
            (void)Formula(text);
        } catch (const FormulaError& e) {
            refuse(command, at,
                   fmt::format("{} (at character {} of '{}')", e.what(), e.position() + 1, text));
        }
    }
    // Their values are checked once the edit is made (setSetup): against the WCS it resolves.
}

/// What setup.set makes of a vise's parallels (DL-0144): a height or thickness the vise does not
/// have is refused, naming those it has, and so is a grip depth typed where parallels give it.
/// `given` is the workholding as the command gives it, `formulas` its formulas.
void checkParallels(const Project& p, const Setup& was, Setup& next, const Json& given,
                    const Json& formulas, std::string_view command, const std::string& path,
                    const std::string& formulasPath) {
    if (!next.workholding || workholdingSource(p, next)) {
        return;
    }
    const auto isGiven = [](const Json& in, const char* key) {
        return in.is_object() && in.contains(key) && !in.at(key).is_null();
    };
    constexpr const char* kGripFormula = "workholding_grip_depth";
    const SetupWorkholding* before = was.workholding ? &*was.workholding : nullptr;
    SetupWorkholding& now = *next.workholding;
    const SetupWorkholding asked = now;
    const WorkholdingTemplate* w = p.findWorkholding(now.templateId);
    const StockHolding* h = w ? holdingUsed(*w, now) : nullptr;
    if (!h) {
        return; // said by the project's own checks
    }
    startParallels(p, before, now);
    if (isGiven(given, "parallel_height")) {
        now.parallelHeight = asked.parallelHeight;
    }
    if (isGiven(given, "parallel_thickness")) {
        now.parallelThickness = asked.parallelThickness;
    }
    if (isGiven(given, "grip_depth")) {
        now.gripDepth = asked.gripDepth;
    }
    static constexpr double kUnset = -1.0; // neither is negative
    const auto same = [](const std::optional<double>& a, double b) {
        return std::abs(a.value_or(kUnset) - b) <= 1e-3;
    };
    const double gripBefore = before ? before->gripDepth.value_or(kUnset) : kUnset;
    const double heightBefore = before ? before->parallelHeight.value_or(kUnset) : kUnset;
    const double thicknessBefore = before ? before->parallelThickness : 0.0;
    const bool gripFormula =
        isGiven(formulas, kGripFormula) &&
        (!was.formulas.contains(kGripFormula) ||
         was.formulas.at(kGripFormula) != formulas.at(kGripFormula).get<std::string>());
    if (!takesParallels(*w, *h)) {
        if (h->kind != HoldingKind::Jaws && isGiven(given, "parallel_height") &&
            now.parallelHeight == 0.0) {
            now.parallelHeight.reset(); // none: the holding was one that took them once
            now.parallelThickness = 0.0;
            return;
        }
        const bool chosen =
            (isGiven(given, "parallel_height") &&
             now.parallelHeight.value_or(kUnset) != heightBefore) ||
            (isGiven(given, "parallel_thickness") && now.parallelThickness != thicknessBefore);
        if (chosen) {
            refuse(
                command, path + "/parallel_height",
                fmt::format("'{}' takes no parallels in '{}': set grip_depth", w->name, h->name));
        }
        if (now.parallelHeight && (isGiven(given, "grip_depth") || gripFormula)) {
            now.parallelHeight.reset(); // the vise took them once: its grip depth is typed again
            now.parallelThickness = 0.0;
        }
        return;
    }
    const std::string instead =
        fmt::format("the grip depth in '{}' follows from the parallels: set parallel_height (0 for "
                    "none)",
                    w->name);
    if (!now.parallelHeight) {
        // From before the vise took parallels, and none chosen yet: its grip depth stays.
        if (heightBefore >= 0.0) {
            refuse(command, path + "/parallel_height",
                   "parallel_height is 0 for none, not left out");
        }
        if (!same(now.gripDepth, gripBefore)) {
            refuse(command, path + "/grip_depth", instead);
        }
    }
    if (gripFormula) {
        refuse(command, formulasPath + "/" + kGripFormula, instead);
    }
    if (now.parallelHeight.value_or(0.0) > 0.0 && !(now.parallelThickness > 0.0) &&
        w->parallels.thicknesses.size() == 1) {
        now.parallelThickness = w->parallels.thicknesses.front();
    }
    const bool changed = now.parallelHeight.value_or(kUnset) != heightBefore ||
                         now.parallelThickness != thicknessBefore || !before ||
                         before->templateId != now.templateId || before->holding != now.holding;
    if (changed) {
        if (const auto problem = parallelHeightProblem(*w, *h, now, p.displayUnit);
            !problem.empty()) {
            refuse(command, path + "/parallel_height", problem);
        }
        if (now.parallelThickness > 0.0 && now.parallelThickness != thicknessBefore) {
            // Checked also while there are none under the stock: it is kept for when there are.
            SetupWorkholding probe = now;
            probe.parallelHeight = w->parallels.increment;
            if (const auto problem = parallelThicknessProblem(*w, *h, probe, p.displayUnit);
                !problem.empty()) {
                refuse(command, path + "/parallel_thickness", problem);
            }
        }
        if (const auto problem = parallelThicknessProblem(*w, *h, now, p.displayUnit);
            !problem.empty()) {
            refuse(command, path + "/parallel_thickness", problem);
        }
        // The parallel itself, without the rounding of what was given.
        for (const double v : parallelHeights(*w, *h)) {
            if (now.parallelHeight && std::abs(v - *now.parallelHeight) <= 1e-3) {
                now.parallelHeight = v;
            }
        }
        for (const double v : w->parallels.thicknesses) {
            if (std::abs(v - now.parallelThickness) <= 1e-3) {
                now.parallelThickness = v;
            }
        }
    }
    if (now.parallelHeight && isGiven(given, "grip_depth") && !same(asked.gripDepth, gripBefore) &&
        std::abs(*asked.gripDepth - gripDepthInUse(*w, *h, now)) > 1e-3) {
        refuse(command, path + "/grip_depth", instead);
    }
}

/// What setup.set makes of a vise's soft jaws (DL-0145): refused for a vise without them, and so
/// are jaws that are not in the project. Another vise starts without the ones cut for this.
void checkSoftJaws(const Project& p, const Setup& was, Setup& next, const Json& given,
                   const Json& givenFormulas, std::string_view command, const std::string& path,
                   const std::string& formulasPath) {
    if (!next.workholding || workholdingSource(p, next)) {
        return;
    }
    SetupWorkholding& now = *next.workholding;
    const auto isGiven = [&](const char* key) {
        return given.is_object() && given.contains(key) && !given.at(key).is_null();
    };
    // A null resets the value: a change like any other.
    const auto isNamed = [&](const char* key) {
        return given.is_object() && given.contains(key);
    };
    const SetupWorkholding asked = now;
    startSoftJaws(was.workholding ? &*was.workholding : nullptr, now);
    if (isGiven("soft_jaws")) {
        now.softJaws = asked.softJaws;
    }
    if (isGiven("cuts_jaws")) {
        now.cutsJaws = asked.cutsJaws;
    }
    const WorkholdingTemplate* w = p.findWorkholding(now.templateId);
    const StockHolding* h = w ? holdingUsed(*w, now) : nullptr;
    if (!h) {
        return; // said by the project's own checks
    }
    const auto check = [&](const char* key, const std::optional<Uuid>& model) {
        if (!isGiven(key)) {
            return;
        }
        if (!hasSoftJaws(*w, *h)) {
            refuse(command, path + "/" + key, fmt::format("'{}' has no soft jaws", w->name));
        }
        const ModelEntry* jaws = model ? p.findModel(*model) : nullptr;
        if (model && (!jaws || !jaws->softJaws)) {
            refuse(command, path + "/" + key,
                   "the model given is not generated soft jaws: use setup.generate_soft_jaws");
        }
    };
    check("soft_jaws", now.softJaws ? now.softJaws->model : std::nullopt);
    check("cuts_jaws", now.cutsJaws);
    const bool wasFlat =
        was.workholding && was.workholding->softJaws && was.workholding->softJaws->flat;
    if (isGiven("soft_jaws") && now.softJaws && now.softJaws->flat && !wasFlat &&
        !fixedSoftJaw(*w, *h)) {
        refuse(command, path + "/soft_jaws/moving_jaw",
               fmt::format("both jaws of '{}' move, and both set the part: they are cut to its "
                           "shape",
                           w->name));
    }
    if (isGiven("soft_jaws") && now.softJaws) {
        const SoftJaws had =
            was.workholding && was.workholding->softJaws ? *was.workholding->softJaws : SoftJaws{};
        // (Another vise's are cleared.)
        if ((now.softJaws->blanks && now.softJaws->blanks != had.blanks) ||
            (now.softJaws->cutIn && now.softJaws->cutIn != had.cutIn)) {
            refuse(command, path + "/soft_jaws",
                   "blanks and cut_in are set by setup.generate_soft_jaws");
        }
    }
    // Generated jaws stand as they were cut: a position for them would do nothing (ADR-0013).
    const SetupWorkholding& before = was.workholding ? *was.workholding : now;
    if (now.cutsJaws && now.cutsJaws == before.cutsJaws) {
        constexpr const char* kThere = "the setup cuts the soft jaws, held in the vise as in the "
                                       "setup that holds the part: change it there";
        const std::pair<const char*, bool> fields[] = {
            {"soft_jaws", now.softJaws.has_value()},
            {"grip_depth", now.gripDepth != before.gripDepth},
            {"rotation", now.rotation != before.rotation},
            {"shift", now.shift != before.shift},
            {"up", now.up != before.up}};
        for (const auto& [key, changed] : fields) {
            if (isNamed(key) && changed) {
                refuse(command, path + "/" + key, kThere);
            }
        }
        for (const char* key : {"workholding_grip_depth", "workholding_shift"}) {
            if (givenFormulas.is_object() && givenFormulas.contains(key) &&
                !givenFormulas.at(key).is_null()) {
                refuse(command, formulasPath + "/" + key, kThere);
            }
        }
    }
    if (hasSoftJaws(*w, *h) && ((now.softJaws && now.softJaws->model) || now.cutsJaws)) {
        if (isNamed("jaws") && now.jaws != before.jaws) {
            refuse(command, path + "/jaws",
                   "generated soft jaws stay where they were cut: change soft_jaws/gap instead");
        }
        if (isNamed("opening") && now.opening != before.opening) {
            refuse(command, path + "/opening",
                   "generated soft jaws stay where they were cut: change soft_jaws/gap instead");
        }
    }
}

/// setup.set, and setup.stock (its stock alone) under its own name in errors.
Json setSetup(Document& doc, const Json& args, std::string_view command) {
    const Project& p = doc.project();
    const Setup& setup = findSetupArg(p, args.at("setup"), command, "/setup");
    const Uuid id = setup.id;
    Json patch = args.value("fields", Json::object());
    if (args.contains("name")) {
        patch["name"] = nameArg(args.at("name"), command, "/name");
    }
    if (args.contains("model")) {
        const std::string ref = args.at("model").get<std::string>();
        patch["model"] =
            ref.empty() ? Json()
                        : Json(findModelArg(p, args.at("model"), command, "/model").id.toString());
    }
    if (args.contains("machine")) {
        patch["machine"] = args.at("machine");
    }
    if (args.contains("work_offset")) {
        if (args.at("work_offset").get<int>() < 1) {
            refuse(command, "/work_offset", "work_offset is 1 (G54) or more");
        }
        patch["work_offset"] = args.at("work_offset");
    }
    if (args.contains("fixture_clearance")) {
        if (args.at("fixture_clearance").get<double>() < 0.0) {
            refuse(command, "/fixture_clearance", "fixture_clearance must be 0 or more");
        }
        patch["fixture_clearance"] = args.at("fixture_clearance");
    }
    if (args.contains("stock")) {
        patch["stock"] = args.at("stock");
    }
    if (args.contains("formulas")) {
        patch["formulas"] = args.at("formulas");
    }
    const std::string fieldsPath = args.contains("fields") ? "/fields" : "";
    Setup next = patchedSetup(setup, patch, command, fieldsPath);
    const Json givenFormulas = patch.value("formulas", Json::object());
    const std::string formulasPath = args.contains("formulas") ? "/formulas" : "/fields/formulas";
    applySetupFormulaArgs(
        doc, setup, next, givenFormulas,
        [&](const Setup& from) { return patchedSetup(from, patch, command, fieldsPath); }, command,
        formulasPath);
    if (patch.contains("workholding") || givenFormulas.is_object()) {
        checkParallels(p, setup, next, patch.value("workholding", Json::object()), givenFormulas,
                       command, fieldsPath + "/workholding", formulasPath);
    }
    if (patch.contains("workholding") || givenFormulas.is_object()) {
        checkSoftJaws(p, setup, next, patch.value("workholding", Json::object()), givenFormulas,
                      command, fieldsPath + "/workholding", formulasPath);
    }
    if (next.machine != setup.machine) {
        Project probe = p;
        *probe.findSetup(id) = next;
        if (const std::string problem = machineProblem(probe, next); !problem.empty()) {
            refuse(command, args.contains("machine") ? "/machine" : "/fields/machine", problem);
        }
    }
    const std::string label = "Edit " + setup.name;
    doc.transaction(label, [&] {
        DocumentEditor::modify(doc, label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                *s = next;
            }
        });
        // A formula given that the setup's values do not settle with (DL-0126) is refused, all
        // of the edit with it; a problem the edit did not give stays the setup's.
        const Setup& now = *doc.project().findSetup(id);
        for (const tooling::FormulaProblem& problem :
             setupFormulaProblems(doc.project(), now, formulaGeometry(doc))) {
            if (givenFormulas.is_object() && givenFormulas.contains(problem.field) &&
                !givenFormulas.at(problem.field).is_null()) {
                refuse(command, fmt::format("{}/{}", formulasPath, problem.field), problem.text());
            }
        }
    });
    return setupResult(doc, id);
}

} // namespace

Json setupSet(Document& doc, const Json& args) {
    return setSetup(doc, args, "setup.set");
}

Json setupStock(Document& doc, const Json& args) {
    return setSetup(doc, args, "setup.stock");
}

Json setupMachineCoolant(Document& doc, const Json& args) {
    constexpr std::string_view command = "setup.machine_coolant";
    const Project& p = doc.project();
    const Setup& setup = findSetupArg(p, args.at("setup"), command, "/setup");
    const machine::Machine* onMachine = findMachineFor(p, setup);
    if (!onMachine) {
        refuse(command, "/setup", machineProblem(p, setup));
    }
    machine::Machine next = *onMachine;
    const auto setOf = [&](const Json& names, const std::string& at) {
        tooling::CoolantSet set;
        if (!names.is_array()) {
            refuse(command, at, "a list of basic coolants' names");
        }
        for (const Json& n : names) {
            const auto c =
                n.is_string() ? tooling::parseCoolant(n.get<std::string>()) : std::nullopt;
            if (!c || *c == tooling::Coolant::Off) {
                refuse(command, at,
                       "the basic coolants are flood, mist, air, through_tool, "
                       "air_through_spindle, mql and vacuum (off the machine always has)");
            }
            set.insert(*c);
        }
        return set;
    };
    if (args.contains("coolants")) {
        next.coolants = setOf(args.at("coolants"), "/coolants");
    }
    if (args.contains("groups")) {
        next.coolantGroups.clear();
        const Json& groups = args.at("groups");
        for (std::size_t k = 0; k < groups.size(); ++k) {
            const std::string at = fmt::format("/groups/{}", k);
            const Json& g = groups[k];
            if (!g.is_object() || !g.contains("name") || !g.at("name").is_string() ||
                !g.contains("coolants")) {
                refuse(command, at, "a group is {\"name\": ..., \"coolants\": [...]}");
            }
            next.coolantGroups.push_back(
                {g.at("name").get<std::string>(), setOf(g.at("coolants"), at + "/coolants")});
        }
    }
    if (const auto issues = next.validate(); !issues.empty()) {
        refuse(command, args.contains("groups") ? "/groups" : "/coolants", issues.front());
    }
    const bool builtIn = !p.findMachine(setup.machine);
    DocumentEditor::modify(doc, "Edit machine coolants", [&](Project& pr) {
        if (builtIn) {
            // A built-in machine becomes the project's own copy, which the setups on it then
            // use (they may name it another way: "" is the generic mill).
            for (Setup& s : pr.setups) {
                if (!pr.findMachine(s.machine) && machine::builtinMachine(s.machine) == onMachine) {
                    s.machine = next.id;
                }
            }
        }
        const auto it = std::find_if(pr.machines.begin(), pr.machines.end(),
                                     [&](const machine::Machine& m) { return m.id == next.id; });
        if (it == pr.machines.end()) {
            pr.machines.push_back(next);
        } else {
            *it = next;
        }
    });
    return machineCoolantJson(next);
}

Json setupAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "setup.add";
    const Project& p = doc.project();
    std::optional<Uuid> model;
    if (args.contains("model")) {
        if (!args.at("model").get<std::string>().empty()) {
            model = findModelArg(p, args.at("model"), command, "/model").id;
        }
    } else if (!p.models.empty()) {
        model = p.models.front().id; // as the GUI's Add setup: the first model
    }
    // The stock, machine and stock axes given decide whether it starts with an earlier setup's.
    const Uuid id = DocumentEditor::addSetup(doc, model, [&](const Setup& added) {
        const Json fields = args.value("fields", Json::object());
        Json patch = Json::object();
        for (const char* key : {"stock", "machine", "model"}) {
            if (fields.contains(key)) {
                patch[key] = fields.at(key);
            }
            if (args.contains(key) && std::string_view(key) != "model") {
                patch[key] = args.at(key);
            }
        }
        Setup next = patchedSetup(added, patch, "setup.set", "");
        if (fields.contains("stock_axes")) {
            next.stockAxes = StockAxes{};
        }
        return next;
    });
    Json rest = args;
    rest.erase("model");
    if (!rest.empty()) {
        rest["setup"] = id.toString();
        (void)setupSet(doc, rest);
    }
    return setupResult(doc, id);
}

Json setupRemove(Document& doc, const Json& args) {
    const Setup& setup = findSetupArg(doc.project(), args.at("setup"), "setup.remove", "/setup");
    const Uuid id = setup.id;
    const std::string name = setup.name;
    DocumentEditor::modify(doc, "Delete " + name, [&](Project& pr) {
        std::erase_if(pr.setups, [&](const Setup& s) { return s.id == id; });
    });
    return Json{{"removed", name}};
}

Json setupDuplicate(Document& doc, const Json& args) {
    constexpr std::string_view command = "setup.duplicate";
    const Setup& source = findSetupArg(doc.project(), args.at("setup"), command, "/setup");
    Setup copy = source;
    copy.id = Uuid::generate();
    copy.name = args.contains("name") ? nameArg(args.at("name"), command, "/name")
                                      : copyName(doc.project(), true, source.name);
    // The post's options of each operation are kept by its id: they go with the copy's new ids.
    const Json* options = copy.postOptions.is_object() && copy.postOptions.contains("operations")
                              ? &copy.postOptions.at("operations")
                              : nullptr;
    Json copiedOptions = Json::object();
    // Its folders get new ids too, and what refers to them follows (#194).
    std::map<Uuid, Uuid> newIds;
    for (OperationFolder& f : copy.folders) {
        const Uuid id = Uuid::generate();
        newIds.emplace(f.id, id);
        f.id = id;
    }
    // Its pattern formulas follow its folders' new ids (DL-0126).
    copy.formulas.clear();
    {
        Setup from = source;
        carryPatternFormulas(from, copy, newIds, true);
        copy.formulas.insert(from.formulas.begin(), from.formulas.end());
    }
    for (Operation& op : copy.operations) {
        const std::string was = op.id.toString();
        const Uuid id = Uuid::generate();
        newIds.emplace(op.id, id);
        op.id = id;
        if (options && options->is_object() && options->contains(was)) {
            copiedOptions[op.id.toString()] = options->at(was);
        }
    }
    const auto mapped = [&](std::optional<Uuid>& ref) {
        if (ref) {
            const auto it = newIds.find(*ref);
            ref = it == newIds.end() ? std::nullopt : std::optional<Uuid>(it->second);
        }
    };
    for (Operation& op : copy.operations) {
        mapped(op.folder);
    }
    for (OperationFolder& f : copy.folders) {
        mapped(f.parent);
        mapped(f.before);
    }
    if (options) {
        copy.postOptions["operations"] = std::move(copiedOptions);
    }
    const Uuid sourceId = source.id;
    DocumentEditor::modify(doc, "Duplicate " + source.name, [&](Project& pr) {
        const auto it = std::find_if(pr.setups.begin(), pr.setups.end(),
                                     [&](const Setup& s) { return s.id == sourceId; });
        pr.setups.insert(it == pr.setups.end() ? it : std::next(it), copy);
    });
    return setupResult(doc, copy.id);
}

Json setupMove(Document& doc, const Json& args) {
    constexpr std::string_view command = "setup.move";
    const Setup& setup = findSetupArg(doc.project(), args.at("setup"), command, "/setup");
    const int index = args.at("index").get<int>();
    if (index < 0) {
        refuse(command, "/index", "index is 0 (first) or more");
    }
    const Uuid id = setup.id;
    DocumentEditor::modify(doc, "Move " + setup.name, [&](Project& pr) {
        const auto it = std::find_if(pr.setups.begin(), pr.setups.end(),
                                     [&](const Setup& s) { return s.id == id; });
        Setup moved = std::move(*it);
        pr.setups.erase(it);
        const std::size_t to = std::min(static_cast<std::size_t>(index), pr.setups.size());
        pr.setups.insert(pr.setups.begin() + static_cast<std::ptrdiff_t>(to), std::move(moved));
    });
    return setupResult(doc, id);
}

// -- Tools --------------------------------------------------------------------------------------

Json toolAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "tool.add";
    const Project& p = doc.project();
    const auto type = tooling::parseToolType(args.at("type").get<std::string>());
    if (!type) {
        refuse(command, "/type",
               fmt::format("no tool type '{}'", args.at("type").get<std::string>()));
    }
    int number = p.tools.nextFreeNumber();
    if (args.contains("number")) {
        number = args.at("number").get<int>();
        if (number < 1) {
            refuse(command, "/number", "a tool number is 1 or more");
        }
    }
    // A number another tool has is a consistency problem (validate): refused for agents by
    // runEdit, shown by the editors, as tool.set's.
    // As the GUI's New tool: its starting sizes and its Default preset (ADR-0010 section 6).
    tooling::Tool tool =
        args.contains("diameter")
            ? tooling::makeDefaultTool(*type, number, args.at("diameter").get<double>())
            : tooling::makeDefaultTool(*type, number);
    if (args.contains("name")) {
        tool.name = nameArg(args.at("name"), command, "/name");
    }
    if (args.contains("fields")) {
        Json fields = args.at("fields");
        if (fields.contains("id")) {
            // Its own id, new to the project (the GUI's tool library window chose it).
            const auto id = fields.at("id").is_string()
                                ? Uuid::parse(fields.at("id").get<std::string>())
                                : std::nullopt;
            if (!id) {
                refuse(command, "/fields/id", "id is a UUID");
            }
            if (p.tools.findTool(*id)) {
                refuse(command, "/fields/id",
                       fmt::format("the project has a tool {} already", id->toString()));
            }
            tool.id = *id;
            fields.erase("id");
        }
        tool = patchedTool(tool, fields, command, "/fields");
    }
    DocumentEditor::modify(doc, "Add " + libraryName(tool),
                           [&](Project& pr) { pr.tools.tools.push_back(tool); });
    return toolJson(tool);
}

Json toolSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "tool.set";
    const tooling::Tool& tool = findToolArg(doc.project(), args.at("tool"), command, "/tool");
    Json patch = args.value("fields", Json::object());
    if (args.contains("name")) {
        patch["name"] = nameArg(args.at("name"), command, "/name");
    }
    if (args.contains("number")) {
        patch["number"] = args.at("number");
    }
    const tooling::Tool next = patchedTool(tool, patch, command, "/fields");
    replaceTool(doc, next, "Edit " + libraryName(tool));
    return toolJson(next);
}

Json toolRemove(Document& doc, const Json& args) {
    const tooling::Tool& tool = findToolArg(doc.project(), args.at("tool"), "tool.remove", "/tool");
    const Uuid id = tool.id;
    const std::string name = libraryName(tool);
    Json released = Json::array();
    DocumentEditor::modify(doc, "Delete " + name, [&](Project& pr) {
        std::erase_if(pr.tools.tools, [&](const tooling::Tool& t) { return t.id == id; });
        // Operations that had it have no tool now (and say so), rather than a missing one.
        for (Setup& s : pr.setups) {
            for (Operation& op : s.operations) {
                if (op.toolId == id) {
                    op.toolId.reset();
                    op.presetId.reset();
                    released.push_back(Json{{"id", op.id.toString()}, {"name", op.name}});
                }
            }
            std::erase_if(s.turret, [&](const TurretEntry& e) { return e.tool == id; });
        }
    });
    return Json{{"removed", name}, {"operations_without_tool", released}};
}

Json toolFromLibrary(Document& doc, const Json& args) {
    constexpr std::string_view command = "tool.from_library";
    tooling::ToolLibrary lib;
    try {
        lib = tooling::loadToolLibrary(pathFromUtf8(args.at("library").get<std::string>()));
    } catch (const Error& e) {
        throw CommandError(e.code(), std::string(command), "/library", e.what());
    }
    Project fromLib;
    fromLib.tools = lib;
    tooling::Tool tool = findToolArg(fromLib, args.at("tool"), command, "/tool");
    const Project& p = doc.project();
    if (p.tools.findTool(tool.id)) {
        tool.id = Uuid::generate(); // a second copy of the same library tool
    }
    if (args.contains("number")) {
        tool.number = args.at("number").get<int>();
        if (tool.number < 1) {
            refuse(command, "/number", "a tool number is 1 or more");
        }
    }
    // A library tool with no number (0), or with one the project has, gets the next free one.
    if (tool.number < 1 || p.tools.findToolByNumber(tool.number)) {
        if (args.contains("number")) {
            refuse(command, "/number", fmt::format("the project has a T{} already", tool.number));
        }
        tool.number = p.tools.nextFreeNumber();
    }
    tool.folder.clear();                   // folders organize a library, not a project's tools
    std::optional<tooling::Holder> holder; // its holder comes along
    if (tool.holderId) {
        if (const tooling::Holder* h = lib.findHolder(*tool.holderId)) {
            holder = *h;
        }
    }
    DocumentEditor::modify(doc, "Add " + libraryName(tool), [&](Project& pr) {
        if (holder && !pr.tools.findHolder(holder->id)) {
            pr.tools.holders.push_back(*holder);
        }
        pr.tools.tools.push_back(tool);
    });
    return toolJson(tool);
}

Json presetAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "preset.add";
    const tooling::Tool& tool = findToolArg(doc.project(), args.at("tool"), command, "/tool");
    tooling::Tool next = tool;
    tooling::CuttingPreset preset = tooling::defaultPreset(tool);
    preset.id = Uuid::generate();
    if (args.contains("name")) {
        preset.name = nameArg(args.at("name"), command, "/name");
    }
    next.presets.push_back(preset);
    if (args.contains("fields")) {
        Json patch = Json{{"presets", toolJson(next).at("presets")}};
        patch["presets"].back().merge_patch(args.at("fields"));
        next = patchedTool(next, patch, command, "/fields");
    }
    replaceTool(doc, next, "Add preset to " + libraryName(tool));
    return toolJson(next);
}

Json presetSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "preset.set";
    const tooling::Tool& tool = findToolArg(doc.project(), args.at("tool"), command, "/tool");
    const tooling::CuttingPreset& preset =
        findPresetArg(tool, args.at("preset"), command, "/preset");
    const auto index = static_cast<std::size_t>(&preset - tool.presets.data());
    Json fields = args.value("fields", Json::object());
    if (args.contains("name")) {
        fields["name"] = nameArg(args.at("name"), command, "/name");
    }
    if (fields.contains("id")) {
        refuse(command, "/fields/id", "id cannot be changed");
    }
    Json patch = Json{{"presets", toolJson(tool).at("presets")}};
    patch["presets"][index].merge_patch(fields);
    const tooling::Tool next = patchedTool(tool, patch, command, "/fields");
    replaceTool(doc, next, "Edit preset of " + libraryName(tool));
    return toolJson(next);
}

// -- Operations ---------------------------------------------------------------------------------

Json operationAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "operation.add";
    const Project& p = doc.project();
    const Setup& setup = findSetupArg(p, args.at("setup"), command, "/setup");
    const std::string type = args.at("type").get<std::string>();
    const strategies::StrategyInfo* info = strategies::findStrategy(type);
    if (!info) {
        std::string known;
        for (const strategies::StrategyInfo& s : strategies::strategies()) {
            known += known.empty() ? s.id : ", " + s.id;
        }
        refuse(command, "/type", fmt::format("no operation type '{}' (there are {})", type, known));
    }
    const std::string name =
        args.contains("name")
            ? nameArg(args.at("name"), command, "/name")
            : freeName(p, false, [&](int n) {
                  return n == 1 ? info->label : fmt::format("{} {}", info->label, n);
              });
    const Json parameters = args.value("parameters", Json::object());
    checkParameters(type, name, parameters, parameters, command, "/parameters");
    // As the GUI's Add operation: the setup's last operation's tool and preset when the tool
    // suits the type, else the first suitable tool and its first preset; measured heights.
    Operation op = newOperation(p, type, name, parameters,
                                setup.operations.empty() ? nullptr : &setup.operations.back());
    op.limits = newOperationLimits(setup, type);
    Json rest = args;
    for (const char* done : {"setup", "type", "name", "parameters", "geometry"}) {
        rest.erase(done);
    }
    applyOperationArgs(doc, setup, op, rest, command, {}, parameters.contains("cycle"));
    if (args.contains("geometry")) {
        // operation.geometry's arguments, checked against its declaration.
        const Json& geometry = args.at("geometry");
        Json probe = geometry;
        probe["operation"] = "";
        try {
            checkArgs(*findCommand("operation.geometry"), probe);
        } catch (const CommandError& e) {
            throw CommandError(e.code(), std::string(command), "/geometry" + e.path(), e.what());
        }
        if (geometry.contains("operation")) {
            refuse(command, "/geometry/operation", "the geometry of a new operation is its own");
        }
        applyGeometry(doc, setup, op, geometry, command, "/geometry");
    }
    const Uuid setupId = setup.id;
    DocumentEditor::modify(doc, "Add " + op.name, [&](Project& pr) {
        if (Setup* s = pr.findSetup(setupId)) {
            s->operations.push_back(op);
        }
    });
    return operationResult(doc, op.id);
}

Json operationSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "operation.set";
    const OperationIn in =
        findOperationArg(doc.project(), args.at("operation"), command, "/operation");
    Operation op = *in.op;
    std::set<std::string> formulasGiven;
    bool cycleGiven = false;
    if (args.contains("fields")) {
        op = patchedOperation(op, args.at("fields"), command);
        const Json& fields = args.at("fields");
        const tooling::ToolLibrary& tools = doc.project().tools;
        const tooling::Tool* tool = op.toolId ? tools.findTool(*op.toolId) : nullptr;
        const Json patched = fields.value("parameters", Json::object());
        cycleGiven = patched.is_object() && patched.contains("cycle");
        if (tool && op.toolId != in.op->toolId && !cycleGiven) {
            setCycleForTool(op, in.op->toolId ? tools.findTool(*in.op->toolId) : nullptr, *tool);
        }
        if (fields.contains("formulas") && fields.at("formulas").is_object()) {
            for (const auto& [key, value] : fields.at("formulas").items()) {
                formulasGiven.insert(key);
            }
        }
    }
    Json rest = args;
    rest.erase("operation");
    rest.erase("fields");
    applyOperationArgs(doc, *in.setup, op, rest, command, formulasGiven, cycleGiven);
    const Uuid id = op.id;
    DocumentEditor::modify(doc, "Edit " + in.op->name, [&](Project& pr) {
        if (Operation* o = pr.findOperation(id)) {
            *o = op;
        }
    });
    return operationResult(doc, id);
}

Json operationGeometry(Document& doc, const Json& args) {
    constexpr std::string_view command = "operation.geometry";
    const OperationIn in =
        findOperationArg(doc.project(), args.at("operation"), command, "/operation");
    Operation op = *in.op;
    applyGeometry(doc, *in.setup, op, args, command);
    const Uuid id = op.id;
    DocumentEditor::modify(doc, "Select geometry of " + op.name, [&](Project& pr) {
        if (Operation* o = pr.findOperation(id)) {
            o->geometry = op.geometry;
        }
    });
    return operationResult(doc, id);
}

namespace {

/// Every face, edge or vertex an operation refers to: its geometry, start point and picked
/// heights and limits.
std::vector<ShapeRef*> shapeRefsOf(Operation& op) {
    std::vector<ShapeRef*> refs;
    for (ShapeRef& r : op.geometry) {
        refs.push_back(&r);
    }
    if (op.startPoint) {
        refs.push_back(&*op.startPoint);
    }
    for (HeightSetting* h : {&op.heights.clearance, &op.heights.retract, &op.heights.feed,
                             &op.heights.top, &op.heights.bottom}) {
        if (h->shape) {
            refs.push_back(&*h->shape);
        }
    }
    for (LimitSetting* l : {&op.limits.front, &op.limits.back}) {
        if (l->shape) {
            refs.push_back(&*l->shape);
        }
    }
    return refs;
}

/// Whether the setup holds the model: its part, a fixture or its stock.
bool holdsModel(const Setup& setup, const Uuid& model) {
    return setup.modelId == model ||
           std::find(setup.fixtures.begin(), setup.fixtures.end(), model) != setup.fixtures.end() ||
           (setup.stock.kind == StockKind::Model && setup.stock.model == model);
}

bool sameAxes(const Frame& a, const Frame& b) {
    try {
        return (a.toParent().linear() - b.toParent().linear()).cwiseAbs().maxCoeff() < 1e-9;
    } catch (const Error&) {
        return false;
    }
}

/// Fits an operation that comes from setup `from` (nullptr: unknown, such as a setup deleted
/// since it was copied) into setup `to` (#140). What it refers to on the models (geometry, picked
/// heights and limits, a sketch) stays where it is on the part, and what is measured from the
/// setup (stock and part heights, the WCS origin, limits) is measured in `to`: the operation is
/// computed in `to`'s frame, never in `from`'s.
/// - A tool orientation of its own is given in the setup's WCS: it is turned so that it keeps its
///   direction on the part, and the formulas of its turns are removed.
/// - When the tool axis would change on the part (the setups' WCS axes differ and it has no
///   orientation of its own), when it refers to a model `to` does not hold, or when where it came
///   from is unknown, it is turned off, and a note says why: it is not computed or posted until
///   the user has checked it and turns it on.
/// Returns the notes.
std::vector<std::string> fitToSetup(const Project& p, const Setup* from, const Setup& to,
                                    Operation& op) {
    std::vector<std::string> notes;
    if (from && from->id == to.id) {
        return notes;
    }
    std::vector<std::string> why;
    if (!from) {
        why.emplace_back("the setup it was copied from is no longer in the project");
    } else if (!sameAxes(from->wcs, to.wcs)) {
        if (op.orientation) {
            try {
                const Mat3 fromWcs = from->wcs.toParent().linear();
                const Mat3 toWcs = to.wcs.toParent().linear();
                const Mat3 turn = toWcs.transpose() * fromWcs;
                op.orientation->xAxis = turn * op.orientation->xAxis;
                op.orientation->zAxis = turn * op.orientation->zAxis;
                // Its turns' formulas gave them in the other WCS: the turned values stay.
                std::erase_if(op.formulas,
                              [](const auto& f) { return f.first.starts_with("orientation."); });
            } catch (const Error&) {
                why.emplace_back("its tool orientation could not be turned into the WCS of '" +
                                 to.name + "'");
            }
        } else {
            why.push_back(fmt::format("the WCS of '{}' is turned on the part from that of '{}', "
                                      "so its tool axis would change on the part",
                                      to.name, from->name));
        }
    }
    std::vector<Uuid> missing;
    for (ShapeRef* r : shapeRefsOf(op)) {
        if (!holdsModel(to, r->modelId) &&
            std::find(missing.begin(), missing.end(), r->modelId) == missing.end()) {
            missing.push_back(r->modelId);
        }
    }
    for (const Uuid& m : missing) {
        const ModelEntry* model = p.findModel(m);
        why.push_back(fmt::format("it refers to faces or edges of '{}', which '{}' does not hold",
                                  model ? model->name : m.toString(), to.name));
    }
    if (!why.empty() && op.enabled) {
        op.enabled = false;
        notes.push_back(fmt::format("'{}' is turned off: {}. Check its geometry and heights in "
                                    "'{}', then turn it on.",
                                    op.name, fmt::join(why, "; "), to.name));
    }
    return notes;
}

/// Whether the two setups post with the same post and machine (an operation's post option values
/// are the post's).
bool samePost(const Setup& a, const Setup& b) {
    return a.machine == b.machine && a.post == b.post;
}

/// Moves an operation's post option values from setup `from` to `to` (#140); when they post
/// with another post they are dropped, and a note says so.
void movePostOptions(Setup& from, Setup& to, const Operation& op, std::vector<std::string>& notes) {
    if (&from == &to || !from.postOptions.is_object() || !from.postOptions.contains("operations")) {
        return;
    }
    Json& ops = from.postOptions["operations"];
    const std::string key = op.id.toString();
    if (!ops.is_object() || !ops.contains(key)) {
        return;
    }
    Json values = ops.at(key);
    ops.erase(key);
    if (samePost(from, to)) {
        if (!to.postOptions.is_object()) {
            to.postOptions = Json::object();
        }
        to.postOptions["operations"][key] = std::move(values);
    } else if (!values.empty()) {
        notes.push_back(fmt::format("'{}': its post option values are not kept, as '{}' posts "
                                    "with another post or machine than '{}'",
                                    op.name, to.name, from.name));
    }
}

/// Where operation.move, operation.paste and the folder commands put what they move in `to`: the
/// folder it goes into (unset: the top level), the operation of `to` it goes in front of (an
/// index of to.operations, counted before the move) and the item it goes in front of (for an
/// empty folder's `before`).
struct Place {
    std::optional<Uuid> container;
    std::size_t index = 0;
    std::optional<Uuid> before;
};

/// The place args give in `to` (#194): in front of `before` (an operation or folder of `to`, in
/// its folder), else at `index` (in the folder `folderKey` names, else in `keep`), else at the end
/// of the folder `folderKey` names ("" or absent: the top level).
Place placeArg(const Project& p, const Setup& to, const Json& args, std::string_view command,
               const char* folderKey, const std::optional<Uuid>& keep) {
    const std::string folderPath = fmt::format("/{}", folderKey);
    std::optional<std::optional<Uuid>> folder; // given: the folder, or the top level
    if (args.contains(folderKey)) {
        const Json& value = args.at(folderKey);
        if (value.get<std::string>().empty()) {
            folder.emplace(std::nullopt);
        } else {
            folder.emplace(findFolderArg(p, value, command, folderPath, &to).folder->id);
        }
    }
    Place place;
    if (args.contains("before")) {
        const ItemIn before = findItemArg(to, args.at("before"), command, "/before");
        place.container = containerOf(to, before.id);
        if (folder && *folder != place.container) {
            refuse(command, "/before",
                   fmt::format("'{}' is not in the folder {} gives", before.name, folderKey));
        }
        place.index = *operationsBefore(to, before.id);
        place.before = before.id;
        return place;
    }
    if (args.contains("index")) {
        const int index = args.at("index").get<int>();
        if (index < 0) {
            refuse(command, "/index", "index is 0 (first) or more");
        }
        place.index = static_cast<std::size_t>(index);
        place.container = folder ? *folder : keep;
        // For an empty folder: in front of the item of the container that holds the operation
        // at the index; none there, at the container's end.
        if (place.index < to.operations.size()) {
            std::optional<Uuid> item = to.operations[place.index].id;
            while (item && containerOf(to, *item) != place.container) {
                item = containerOf(to, *item);
            }
            place.before = item;
        }
        return place;
    }
    place.container = folder ? *folder : std::nullopt;
    if (place.container) {
        place.index =
            *operationsBefore(to, *place.container) + folderOperations(to, *place.container).size();
    } else {
        place.index = to.operations.size();
    }
    return place;
}

/// A name for a new folder of the setup: the first of nth(1), nth(2), ... none of its folders
/// has.
std::string freeFolderName(const Setup& setup, const std::function<std::string(int)>& nth) {
    for (int n = 1;; ++n) {
        std::string name = nth(n);
        if (std::none_of(setup.folders.begin(), setup.folders.end(),
                         [&](const OperationFolder& f) { return f.name == name; })) {
            return name;
        }
    }
}

/// Moves the operations `ids` (in this order) of setup `from` in front of position `index` of
/// `to`'s operations (counted before the move).
void moveBlock(Setup& from, Setup& to, const std::vector<Uuid>& ids, std::size_t index) {
    std::vector<Operation> block;
    for (const Uuid& id : ids) {
        const auto it = std::find_if(from.operations.begin(), from.operations.end(),
                                     [&](const Operation& o) { return o.id == id; });
        if (it == from.operations.end()) {
            continue;
        }
        if (&from == &to && static_cast<std::size_t>(it - from.operations.begin()) < index) {
            --index; // it leaves its place first
        }
        block.push_back(std::move(*it));
        from.operations.erase(it);
    }
    index = std::min(index, to.operations.size());
    to.operations.insert(to.operations.begin() + static_cast<std::ptrdiff_t>(index),
                         std::make_move_iterator(block.begin()),
                         std::make_move_iterator(block.end()));
}

Json withNotes(Json result, const std::vector<std::string>& notes) {
    if (!notes.empty()) {
        result["notes"] = notes;
    }
    return result;
}

} // namespace

Json operationMove(Document& doc, const Json& args) {
    constexpr std::string_view command = "operation.move";
    const Project& p = doc.project();
    const OperationIn in = findOperationArg(p, args.at("operation"), command, "/operation");
    const Setup& to =
        args.contains("setup") ? findSetupArg(p, args.at("setup"), command, "/setup") : *in.setup;
    if (!args.contains("index") && !args.contains("before") && !args.contains("folder")) {
        refuse(command, "/index", "give index, before or folder");
    }
    const Place place = placeArg(p, to, args, command, "folder",
                                 to.id == in.setup->id ? in.op->folder : std::nullopt);
    const Uuid id = in.op->id;
    const Uuid fromId = in.setup->id;
    const Uuid setupId = to.id;
    std::vector<std::string> notes;
    DocumentEditor::modify(doc, "Move " + in.op->name, [&](Project& pr) {
        const bool moved = pr.moveOperation(id, setupId, place.index);
        if (Operation* op = pr.findOperation(id)) {
            op->folder = place.container;
        }
        if (!moved || fromId == setupId) {
            return;
        }
        Setup* from = pr.findSetup(fromId);
        Setup* target = pr.findSetup(setupId);
        Operation* op = pr.findOperation(id);
        if (from && target && op) {
            notes = fitToSetup(pr, from, *target, *op);
            movePostOptions(*from, *target, *op, notes);
        }
    });
    return withNotes(setupResult(doc, setupId), notes);
}

Json operationPaste(Document& doc, const Json& args) {
    constexpr std::string_view command = "operation.paste";
    const Project& p = doc.project();
    const Setup& to = findSetupArg(p, args.at("setup"), command, "/setup");
    const Place place = placeArg(p, to, args, command, "folder", std::nullopt);
    const std::size_t index = std::min(place.index, to.operations.size());
    // The setup they were copied from; none when it has gone since (they are turned off).
    const Setup* from = nullptr;
    if (const auto fromId = Uuid::parse(args.at("from_setup").get<std::string>())) {
        from = p.findSetup(*fromId);
    }
    const Json& given = args.at("operations");
    const Json givenFolders = args.value("folders", Json::array());
    if (given.empty() && givenFolders.empty()) {
        refuse(command, "/operations", "no operations to paste");
    }
    // The folders, with new ids: those in a pasted folder stay in it, the others go where the
    // operations go.
    std::map<Uuid, Uuid> folderIds; // folder ids as copied -> pasted
    std::map<Uuid, Uuid> itemIds;   // and those of the operations (what `before` may name)
    std::vector<OperationFolder> folders;
    for (std::size_t i = 0; i < givenFolders.size(); ++i) {
        const Json& fj = givenFolders[i];
        const std::string path = fmt::format("/folders/{}", i);
        OperationFolder f;
        const auto uuidAt = [&](const char* key) -> std::optional<Uuid> {
            if (!fj.is_object() || !fj.contains(key)) {
                return std::nullopt;
            }
            const Json& v = fj.at(key);
            const auto id = v.is_string() ? Uuid::parse(v.get<std::string>()) : std::nullopt;
            if (!id) {
                refuse(command, fmt::format("{}/{}", path, key), "not an id");
            }
            return id;
        };
        if (!fj.is_object() || !fj.contains("id") || !fj.contains("name") ||
            !fj.at("name").is_string()) {
            refuse(command, path, "a folder is {id, name, parent, before} as the file has it");
        }
        f.id = *uuidAt("id");
        f.name = fj.at("name").get<std::string>();
        f.parent = uuidAt("parent");
        f.before = uuidAt("before");
        if (folderIds.contains(f.id)) {
            refuse(command, path, "a folder is given twice");
        }
        folderIds.emplace(f.id, Uuid::generate());
        itemIds.emplace(f.id, folderIds.at(f.id));
        folders.push_back(std::move(f));
    }
    // Faces, edges and points are what the models have now, or what an operation of the project
    // has (ADR-0010 section 2: no reference is made up).
    std::vector<ShapeRef> known;
    for (const Setup& s : p.setups) {
        for (Operation op : s.operations) {
            for (const ShapeRef* r : shapeRefsOf(op)) {
                known.push_back(*r);
            }
        }
    }
    const Json postOptions =
        args.contains("post_options") ? args.at("post_options") : Json::object();
    std::vector<Operation> ops;
    std::vector<Json> optionValues;
    for (std::size_t i = 0; i < given.size(); ++i) {
        const std::string path = fmt::format("/operations/{}", i);
        Operation op;
        try {
            op = operationFromJson(given[i]);
        } catch (const std::exception& e) {
            refuse(command, path, fmt::format("not an operation: {}", e.what()));
        }
        for (const ShapeRef* r : shapeRefsOf(op)) {
            const bool ok = std::any_of(known.begin(), known.end(),
                                        [&](const ShapeRef& k) {
                                            return k.sameShape(*r) && k.signature == r->signature;
                                        }) ||
                            (p.findModel(r->modelId) && stillFound(doc, *r));
            if (!ok) {
                refuse(command, path,
                       fmt::format("'{}' refers to a face, edge or point that is not on the "
                                   "project's models",
                                   op.name));
            }
        }
        const std::string was = op.id.toString();
        optionValues.push_back(
            postOptions.is_object() && postOptions.contains(was) ? postOptions.at(was) : Json());
        const Uuid pastedId = Uuid::generate();
        itemIds.emplace(op.id, pastedId);
        op.id = pastedId;
        const auto inPasted = op.folder ? folderIds.find(*op.folder) : folderIds.end();
        op.folder =
            inPasted != folderIds.end() ? std::optional<Uuid>(inPasted->second) : place.container;
        ops.push_back(std::move(op));
    }
    for (OperationFolder& f : folders) {
        f.id = folderIds.at(f.id);
        const auto parent = f.parent ? folderIds.find(*f.parent) : folderIds.end();
        const bool inPasted = parent != folderIds.end() && parent->second != f.id;
        f.parent = inPasted ? std::optional<Uuid>(parent->second) : place.container;
        const auto before = f.before ? itemIds.find(*f.before) : itemIds.end();
        f.before = before != itemIds.end() ? std::optional<Uuid>(before->second)
                   : inPasted              ? std::nullopt
                                           : place.before;
    }
    const Uuid setupId = to.id;
    const std::optional<Uuid> fromId = from ? std::optional<Uuid>(from->id) : std::nullopt;
    std::vector<std::string> notes;
    const std::string label = ops.empty()       ? "Paste folder"
                              : ops.size() == 1 ? "Paste " + ops.front().name
                                                : fmt::format("Paste {} operations", ops.size());
    DocumentEditor::modify(doc, label, [&](Project& pr) {
        Setup* target = pr.findSetup(setupId);
        if (!target) {
            return;
        }
        target->folders.insert(target->folders.end(), folders.begin(), folders.end());
        std::size_t at = index;
        for (std::size_t i = 0; i < ops.size(); ++i) {
            Operation op = ops[i];
            // Named as Duplicate names a copy, after the ones pasted before it.
            op.name = copyName(pr, false, op.name);
            const Setup* source = fromId ? pr.findSetup(*fromId) : nullptr;
            const std::vector<std::string> fit = fitToSetup(pr, source, *target, op);
            notes.insert(notes.end(), fit.begin(), fit.end());
            if (optionValues[i].is_object() && !optionValues[i].empty()) {
                if (source && samePost(*source, *target)) {
                    if (!target->postOptions.is_object()) {
                        target->postOptions = Json::object();
                    }
                    target->postOptions["operations"][op.id.toString()] = optionValues[i];
                } else {
                    notes.push_back(fmt::format("'{}': its post option values are not kept, as "
                                                "'{}' posts with another post or machine",
                                                op.name, target->name));
                }
            }
            target->operations.insert(
                target->operations.begin() + static_cast<std::ptrdiff_t>(at++), std::move(op));
        }
    });
    Json pasted = Json::array();
    for (const Operation& op : ops) {
        pasted.push_back(operationResult(doc, op.id));
    }
    Json result{{"operations", pasted}};
    if (!folders.empty()) {
        Json ids = Json::array();
        for (const OperationFolder& f : folders) {
            ids.push_back(f.id.toString());
        }
        result["folders"] = ids;
    }
    return withNotes(result, notes);
}

Json operationDuplicate(Document& doc, const Json& args) {
    constexpr std::string_view command = "operation.duplicate";
    const OperationIn in =
        findOperationArg(doc.project(), args.at("operation"), command, "/operation");
    Operation copy = *in.op;
    copy.id = Uuid::generate();
    copy.name = args.contains("name") ? nameArg(args.at("name"), command, "/name")
                                      : copyName(doc.project(), false, in.op->name);
    const Uuid sourceId = in.op->id;
    const Uuid setupId = in.setup->id;
    DocumentEditor::modify(doc, "Duplicate " + in.op->name, [&](Project& pr) {
        if (Setup* s = pr.findSetup(setupId)) {
            const auto it = std::find_if(s->operations.begin(), s->operations.end(),
                                         [&](const Operation& o) { return o.id == sourceId; });
            s->operations.insert(it == s->operations.end() ? it : std::next(it), copy);
        }
    });
    return operationResult(doc, copy.id);
}

Json operationRemove(Document& doc, const Json& args) {
    const OperationIn in =
        findOperationArg(doc.project(), args.at("operation"), "operation.remove", "/operation");
    const Uuid id = in.op->id;
    const std::string name = in.op->name;
    DocumentEditor::modify(doc, "Delete " + name, [&](Project& pr) {
        for (Setup& s : pr.setups) {
            std::erase_if(s.operations, [&](const Operation& o) { return o.id == id; });
        }
    });
    return Json{{"removed", name}};
}

// -- Folders (#194) -----------------------------------------------------------------------------

namespace {

Json folderResult(const Document& doc, const Uuid& setupId, const Uuid& folderId) {
    const Setup* setup = doc.project().findSetup(setupId);
    const OperationFolder* folder = setup ? findFolder(*setup, folderId) : nullptr;
    if (!folder) {
        return Json::object();
    }
    Json ops = Json::array();
    for (const Uuid& id : folderOperations(*setup, folderId)) {
        for (const Operation& op : setup->operations) {
            if (op.id == id) {
                ops.push_back(op.name);
            }
        }
    }
    Json j{{"id", folder->id.toString()},
           {"name", folder->name},
           {"setup", setup->name},
           {"operations", ops}};
    if (folder->parent) {
        if (const OperationFolder* parent = findFolder(*setup, *folder->parent)) {
            j["parent"] = parent->name;
        }
    }
    if (folder->pattern) {
        j["pattern"] = queries::patternJson(doc, *folder->pattern);
    }
    return j;
}

/// A geometry id or one of `keywords` (as they are written).
bool isKeyword(const Json& v, std::initializer_list<std::string_view> keywords) {
    return v.is_string() && std::find(keywords.begin(), keywords.end(),
                                      std::string_view(v.get<std::string>())) != keywords.end();
}

int countArg(const Json& v, std::string_view command, const std::string& path) {
    if (!v.is_number_integer() || v.get<long long>() < 1 || v.get<long long>() > 10000) {
        refuse(command, path, "a count must be a whole number from 1 to 10000");
    }
    return v.get<int>();
}

double numberArgOf(const Json& v, std::string_view command, const std::string& path) {
    if (!v.is_number()) {
        refuse(command, path, "must be a number");
    }
    return v.get<double>();
}

bool flagArg(const Json& v, std::string_view command, const std::string& path) {
    if (!v.is_boolean()) {
        refuse(command, path, "must be true or false");
    }
    return v.get<bool>();
}

PatternDirection directionArg(const Document& doc, const Json& v, PatternDirection d,
                              std::string_view command, const std::string& path) {
    if (!v.is_object()) {
        refuse(command, path, "a direction is an object: {axis, flip, count, spacing, spacing_is}");
    }
    for (const auto& [key, value] : v.items()) {
        const std::string at = path + "/" + key;
        if (key == "axis") {
            if (isKeyword(value, {"x", "y", "z"})) {
                d.axis = *parsePatternAxis(value.get<std::string>());
                d.shape.reset();
            } else {
                d.axis = PatternAxis::Picked;
                d.shape = shapeRefFromId(doc, value, command, at);
                if (d.shape->type == cad::SubShapeType::Vertex) {
                    refuse(command, at,
                           "a direction is a WCS axis (x, y, z), a straight edge or "
                           "a flat face");
                }
            }
        } else if (key == "flip") {
            d.flip = flagArg(value, command, at);
        } else if (key == "count") {
            d.count = countArg(value, command, at);
        } else if (key == "spacing") {
            d.spacing = numberArgOf(value, command, at);
        } else if (key == "spacing_is") {
            const auto spacing =
                value.is_string() ? parsePatternSpacing(value.get<std::string>()) : std::nullopt;
            if (!spacing) {
                refuse(command, at, "spacing_is is between or total");
            }
            d.spacingIs = *spacing;
        } else {
            refuse(command, at, fmt::format("a direction has no '{}'", key));
        }
    }
    return d;
}

/// A pattern folder's pattern (DL-0121) from a command's `pattern`, over `was` (the folder's,
/// when it has one of the same type): what is not given stays as it was, or a new pattern's.
OperationPattern patternArg(const Document& doc, const Setup& setup, const Json& v,
                            const std::optional<OperationPattern>& was, std::string_view command,
                            const std::string& path) {
    if (!v.is_object()) {
        refuse(command, path, "a pattern is an object (see describe_command)");
    }
    if (const machine::Machine* m = findMachineFor(doc.project(), setup); m && m->isLathe()) {
        refuse(command, path,
               fmt::format("setup '{}' is on a lathe: patterns are for mills (a 3-axis or a "
                           "4th-axis mill) for now",
                           setup.name));
    }
    OperationPattern p;
    if (v.contains("type")) {
        const auto kind = v.at("type").is_string()
                              ? parsePatternKind(v.at("type").get<std::string>())
                              : std::nullopt;
        if (!kind) {
            refuse(command, path + "/type", "type is linear or circular");
        }
        if (was && was->kind == *kind) {
            p = *was;
        }
        p.kind = *kind;
    } else if (was) {
        p = *was;
    } else {
        refuse(command, path + "/type", "give the pattern's type: linear or circular");
    }
    for (const auto& [key, value] : v.items()) {
        const std::string at = path + "/" + key;
        const bool linear = p.kind == PatternKind::Linear;
        const auto only = [&](bool forLinear) {
            if (forLinear != linear) {
                refuse(command, at, fmt::format("a {} pattern has no '{}'", toString(p.kind), key));
            }
        };
        if (key == "type") {
            continue;
        }
        if (key == "direction1") {
            only(true);
            p.first = directionArg(doc, value, p.first, command, at);
        } else if (key == "direction2") {
            only(true);
            if (value.is_null() || (value.is_object() && value.empty())) {
                p.second.reset();
            } else {
                PatternDirection base;
                base.axis = PatternAxis::Y;
                p.second = directionArg(doc, value, p.second.value_or(base), command, at);
            }
        } else if (key == "axis") {
            only(false);
            if (isKeyword(value, {"z", "rotary"})) {
                p.axis = *parseCircularAxis(value.get<std::string>());
                p.axisShape.reset();
            } else {
                p.axis = CircularAxis::Picked;
                p.axisShape = shapeRefFromId(doc, value, command, at);
                if (p.axisShape->type == cad::SubShapeType::Vertex) {
                    refuse(command, at,
                           "the axis is z, rotary, a cylindrical face or a circular "
                           "edge");
                }
            }
        } else if (key == "centre" || key == "center") {
            only(false);
            if (!value.is_array() || value.size() < 2 || value.size() > 3 ||
                !std::all_of(value.begin(), value.end(),
                             [](const Json& c) { return c.is_number(); })) {
                refuse(command, at, "the centre is [x, y] or [x, y, z] in the setup's WCS (mm)");
            }
            p.centre = Vec3(value[0].get<double>(), value[1].get<double>(),
                            value.size() > 2 ? value[2].get<double>() : 0.0);
        } else if (key == "count") {
            only(false);
            p.count = countArg(value, command, at);
        } else if (key == "angle") {
            only(false);
            p.angle = numberArgOf(value, command, at);
        } else if (key == "equal_spacing") {
            only(false);
            p.equalSpacing = flagArg(value, command, at);
        } else if (key == "direction") {
            only(false);
            if (!isKeyword(value, {"clockwise", "anticlockwise"})) {
                refuse(command, at, "direction is clockwise or anticlockwise");
            }
            p.clockwise = value.get<std::string>() == "clockwise";
        } else if (key == "skip") {
            if (!value.is_array() || !std::all_of(value.begin(), value.end(), [](const Json& n) {
                    return n.is_number_integer();
                })) {
                refuse(command, at, "skip is a list of instance numbers (2, 3, ...)");
            }
            std::set<int> numbers;
            for (const Json& n : value) {
                numbers.insert(n.get<int>());
            }
            p.skip.assign(numbers.begin(), numbers.end());
        } else if (key == "order") {
            const auto order =
                value.is_string() ? parsePatternOrder(value.get<std::string>()) : std::nullopt;
            if (!order) {
                refuse(command, at, "order is by_operation or by_instance");
            }
            p.order = *order;
        } else {
            refuse(command, at, fmt::format("a pattern has no '{}'", key));
        }
    }
    if (const std::string problem = patternProblem(p); !problem.empty()) {
        refuse(command, path, problem);
    }
    // Picked shapes are checked for their kind now, not first when generating.
    try {
        (void)patternAxes(doc, setup, p);
    } catch (const Error& e) {
        refuse(command, path, e.what());
    }
    return p;
}

} // namespace

Json folderAdd(Document& doc, const Json& args) {
    constexpr std::string_view command = "folder.add";
    const Project& p = doc.project();
    const Setup& setup = findSetupArg(p, args.at("setup"), command, "/setup");
    OperationFolder folder;
    folder.name = args.contains("name")
                      ? nameArg(args.at("name"), command, "/name")
                      : freeFolderName(setup, [](int n) {
                            return n == 1 ? std::string("Folder") : fmt::format("Folder {}", n);
                        });
    if (args.contains("pattern")) {
        folder.pattern =
            patternArg(doc, setup, args.at("pattern"), std::nullopt, command, "/pattern");
    }
    // What it groups: operations and folders of the setup.
    std::vector<Uuid> items;
    for (const char* key : {"operations", "folders"}) {
        const Json list = args.value(key, Json::array());
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::string path = fmt::format("/{}/{}", key, i);
            const ItemIn item =
                findItemArg(setup, list[i], command, path, std::string_view(key) == "folders");
            if (std::find(items.begin(), items.end(), item.id) == items.end()) {
                items.push_back(item.id);
            }
        }
    }
    // In the tree's order (a folder before what is in it); the first is where the folder goes.
    std::map<Uuid, std::size_t> rank;
    for (const Uuid& id : treeOrder(setup)) {
        rank.emplace(id, rank.size());
    }
    std::sort(items.begin(), items.end(),
              [&](const Uuid& a, const Uuid& b) { return rank.at(a) < rank.at(b); });
    std::vector<Uuid> grouped; // the items whose container is not grouped too
    for (const Uuid& item : items) {
        const std::optional<Uuid> container = containerOf(setup, item);
        if (std::none_of(items.begin(), items.end(), [&](const Uuid& other) {
                return other != item && isWithin(setup, container, other);
            })) {
            grouped.push_back(item);
        }
    }
    if (args.contains("parent") && !args.at("parent").get<std::string>().empty()) {
        folder.parent = findFolderArg(p, args.at("parent"), command, "/parent", &setup).folder->id;
    } else if (args.contains("parent") || grouped.empty()) {
        folder.parent.reset();
    } else {
        folder.parent = containerOf(setup, grouped.front());
    }
    for (const Uuid& item : grouped) {
        if (isWithin(setup, folder.parent, item)) {
            refuse(command, "/parent", "a folder cannot go into a folder it would hold");
        }
    }
    std::optional<std::size_t> index;
    if (grouped.empty()) {
        if (args.contains("before")) {
            const ItemIn before = findItemArg(setup, args.at("before"), command, "/before");
            if (containerOf(setup, before.id) != folder.parent) {
                refuse(command, "/before",
                       fmt::format("'{}' is not in the folder it goes into", before.name));
            }
            folder.before = before.id;
        }
    } else {
        index = *operationsBefore(setup, grouped.front());
        // Grouped without operations: in front of what came after the first of them.
        folder.before = itemAfter(setup, grouped.front(), items);
    }
    std::vector<Uuid> block; // the grouped operations, in order
    for (const Uuid& item : grouped) {
        if (const OperationFolder* f = findFolder(setup, item)) {
            const std::vector<Uuid> inner = folderOperations(setup, f->id);
            block.insert(block.end(), inner.begin(), inner.end());
        } else {
            block.push_back(item);
        }
    }
    const Uuid setupId = setup.id;
    DocumentEditor::modify(doc, "New folder " + folder.name, [&](Project& pr) {
        Setup* s = pr.findSetup(setupId);
        if (!s) {
            return;
        }
        if (index) {
            moveBlock(*s, *s, block, *index);
        }
        for (std::size_t i = 0; i < grouped.size(); ++i) {
            const Uuid& item = grouped[i];
            if (OperationFolder* f = findFolder(*s, item)) {
                f->parent = folder.id;
                // An empty one keeps its place among the others: in front of the next.
                f->before =
                    i + 1 < grouped.size() ? std::optional<Uuid>(grouped[i + 1]) : std::nullopt;
            }
            for (Operation& op : s->operations) {
                if (op.id == item) {
                    op.folder = folder.id;
                }
            }
        }
        s->folders.push_back(folder);
    });
    return folderResult(doc, setupId, folder.id);
}

Json folderRename(Document& doc, const Json& args) {
    constexpr std::string_view command = "folder.rename";
    const FolderIn in = findFolderArg(doc.project(), args.at("folder"), command, "/folder");
    const std::string name = nameArg(args.at("name"), command, "/name");
    const Uuid setupId = in.setup->id;
    const Uuid id = in.folder->id;
    DocumentEditor::modify(doc, "Rename " + in.folder->name, [&](Project& pr) {
        if (Setup* s = pr.findSetup(setupId)) {
            if (OperationFolder* f = findFolder(*s, id)) {
                f->name = name;
            }
        }
    });
    return folderResult(doc, setupId, id);
}

Json folderSet(Document& doc, const Json& args) {
    constexpr std::string_view command = "folder.set";
    const FolderIn in = findFolderArg(doc.project(), args.at("folder"), command, "/folder");
    if (!args.contains("name") && !args.contains("pattern")) {
        refuse(command, "/pattern", "give name or pattern");
    }
    const std::string name =
        args.contains("name") ? nameArg(args.at("name"), command, "/name") : in.folder->name;
    std::optional<OperationPattern> pattern = in.folder->pattern;
    if (args.contains("pattern")) {
        const Json& v = args.at("pattern");
        if (v.is_null() || (v.is_object() && v.empty())) {
            pattern.reset(); // a plain folder
        } else {
            pattern = patternArg(doc, *in.setup, v, in.folder->pattern, command, "/pattern");
        }
    }
    const Uuid setupId = in.setup->id;
    const Uuid id = in.folder->id;
    // A value given replaces its formula (DL-0126), as in setup.set.
    std::set<std::string> replaced;
    if (args.contains("pattern")) {
        const Json& v = args.at("pattern");
        replaced = formulaFieldsSetBy(doc.project(), *in.setup, [&](const Setup& s) {
            Setup out = s;
            if (OperationFolder* f = findFolder(out, id)) {
                f->pattern =
                    v.is_null() || (v.is_object() && v.empty())
                        ? std::nullopt
                        : std::optional(patternArg(doc, out, v, f->pattern, command, "/pattern"));
            }
            return out;
        });
    }
    DocumentEditor::modify(doc, "Change " + in.folder->name, [&](Project& pr) {
        if (Setup* s = pr.findSetup(setupId)) {
            if (OperationFolder* f = findFolder(*s, id)) {
                f->name = name;
                f->pattern = pattern;
            }
            for (const std::string& key : replaced) {
                s->formulas.erase(key);
            }
        }
    });
    return folderResult(doc, setupId, id);
}

Json folderRemove(Document& doc, const Json& args) {
    constexpr std::string_view command = "folder.remove";
    const FolderIn in = findFolderArg(doc.project(), args.at("folder"), command, "/folder");
    const bool deleteOperations = args.at("operations").get<std::string>() == "delete";
    const Setup& setup = *in.setup;
    const Uuid setupId = setup.id;
    const Uuid id = in.folder->id;
    const std::optional<Uuid> parent = containerOf(setup, id);
    const std::vector<Uuid> inner = folderAndInner(setup, id);
    const std::vector<Uuid> ops = folderOperations(setup, id);
    // Kept: an empty folder in it at its end stays where the folder was.
    const std::optional<Uuid> after = itemAfter(setup, id, {});
    // What was in front of the folder goes in front of what it held, when that is kept.
    std::optional<Uuid> firstInner;
    const std::vector<Uuid> order = treeOrder(setup);
    if (const auto at = std::find(order.begin(), order.end(), id);
        at != order.end() && std::next(at) != order.end() &&
        containerOf(setup, *std::next(at)) == id) {
        firstInner = *std::next(at);
    }
    const std::string name = in.folder->name;
    DocumentEditor::modify(doc, "Delete " + name, [&](Project& pr) {
        Setup* s = pr.findSetup(setupId);
        if (!s) {
            return;
        }
        if (deleteOperations) {
            std::erase_if(s->operations, [&](const Operation& o) {
                return std::find(ops.begin(), ops.end(), o.id) != ops.end();
            });
            std::erase_if(s->folders, [&](const OperationFolder& f) {
                return std::find(inner.begin(), inner.end(), f.id) != inner.end();
            });
        } else {
            for (Operation& op : s->operations) {
                if (op.folder == id) {
                    op.folder = parent;
                }
            }
            for (OperationFolder& f : s->folders) {
                if (f.parent == id) {
                    f.parent = parent;
                    if (!f.before) {
                        f.before = after;
                    }
                }
            }
            std::erase_if(s->folders, [&](const OperationFolder& f) { return f.id == id; });
        }
        for (OperationFolder& f : s->folders) {
            if (f.before == id) {
                f.before = !deleteOperations && firstInner ? firstInner : after;
            }
        }
    });
    Json result{{"removed", name}};
    if (deleteOperations) {
        result["operations_removed"] = ops.size();
    }
    return result;
}

Json folderMove(Document& doc, const Json& args) {
    constexpr std::string_view command = "folder.move";
    const Project& p = doc.project();
    const FolderIn in = findFolderArg(p, args.at("folder"), command, "/folder");
    const Setup& to =
        args.contains("setup") ? findSetupArg(p, args.at("setup"), command, "/setup") : *in.setup;
    if (!args.contains("index") && !args.contains("before") && !args.contains("parent") &&
        !args.contains("setup")) {
        refuse(command, "/index", "give index, before, parent or setup");
    }
    const bool sameSetup = to.id == in.setup->id;
    const Uuid id = in.folder->id;
    const Place place = placeArg(p, to, args, command, "parent",
                                 sameSetup ? containerOf(*in.setup, id) : std::nullopt);
    if (sameSetup && isWithin(to, place.container, id)) {
        refuse(command, args.contains("before") ? "/before" : "/parent",
               fmt::format("'{}' cannot go into itself or a folder in it", in.folder->name));
    }
    const std::vector<Uuid> inner = folderAndInner(*in.setup, id);
    const std::vector<Uuid> ops = folderOperations(*in.setup, id);
    const Uuid fromId = in.setup->id;
    const Uuid setupId = to.id;
    std::vector<std::string> notes;
    DocumentEditor::modify(doc, "Move " + in.folder->name, [&](Project& pr) {
        Setup* from = pr.findSetup(fromId);
        Setup* target = pr.findSetup(setupId);
        if (!from || !target) {
            return;
        }
        moveBlock(*from, *target, ops, place.index);
        if (from != target) {
            for (const Uuid& f : inner) {
                const auto it =
                    std::find_if(from->folders.begin(), from->folders.end(),
                                 [&](const OperationFolder& folder) { return folder.id == f; });
                if (it != from->folders.end()) {
                    target->folders.push_back(*it);
                    from->folders.erase(it);
                }
            }
            std::map<Uuid, Uuid> same; // their pattern formulas go with them (DL-0126)
            for (const Uuid& f : inner) {
                same.emplace(f, f);
            }
            carryPatternFormulas(*from, *target, same, true);
            for (Operation& op : target->operations) {
                if (std::find(ops.begin(), ops.end(), op.id) != ops.end()) {
                    const std::vector<std::string> fit = fitToSetup(pr, from, *target, op);
                    notes.insert(notes.end(), fit.begin(), fit.end());
                    movePostOptions(*from, *target, op, notes);
                }
            }
        }
        if (OperationFolder* f = findFolder(*target, id)) {
            f->parent = place.container;
            f->before = place.before;
        }
    });
    Json result = folderResult(doc, setupId, id);
    return withNotes(result, notes);
}

Json folderDuplicate(Document& doc, const Json& args) {
    constexpr std::string_view command = "folder.duplicate";
    const Project& p = doc.project();
    const FolderIn in = findFolderArg(p, args.at("folder"), command, "/folder");
    const Setup& setup = *in.setup;
    const Uuid id = in.folder->id;
    std::map<Uuid, Uuid> newIds;
    std::vector<OperationFolder> folders;
    for (const Uuid& f : folderAndInner(setup, id)) {
        if (const OperationFolder* folder = findFolder(setup, f)) {
            newIds.emplace(f, Uuid::generate());
            folders.push_back(*folder);
        }
    }
    if (folders.empty() || folders.front().id != id) {
        refuse(command, "/folder",
               fmt::format("'{}' is not found in the tree of setup '{}' (does an operation have "
                           "its id?)",
                           in.folder->name, setup.name));
    }
    const std::vector<Uuid> opIds = folderOperations(setup, id);
    for (const Uuid& op : opIds) {
        newIds.emplace(op, Uuid::generate());
    }
    const auto mapped = [&](const std::optional<Uuid>& ref) -> std::optional<Uuid> {
        if (!ref) {
            return std::nullopt;
        }
        const auto it = newIds.find(*ref);
        return it == newIds.end() ? std::nullopt : std::optional<Uuid>(it->second);
    };
    for (OperationFolder& f : folders) {
        f.parent = f.id == id ? f.parent : mapped(f.parent);
        f.before = f.id == id ? itemAfter(setup, id, {}) : mapped(f.before);
        f.id = newIds.at(f.id);
    }
    folders.front().name =
        args.contains("name") ? nameArg(args.at("name"), command, "/name")
                              : freeFolderName(setup, [&](int n) {
                                    return n == 1 ? in.folder->name + " (copy)"
                                                  : fmt::format("{} (copy {})", in.folder->name, n);
                                });
    const std::size_t index = *operationsBefore(setup, id) + opIds.size();
    const Uuid setupId = setup.id;
    const Uuid copyId = folders.front().id;
    DocumentEditor::modify(doc, "Duplicate " + in.folder->name, [&](Project& pr) {
        Setup* s = pr.findSetup(setupId);
        if (!s) {
            return;
        }
        const Json* options = s->postOptions.is_object() && s->postOptions.contains("operations")
                                  ? &s->postOptions.at("operations")
                                  : nullptr;
        Json copiedOptions = Json::object();
        std::size_t at = std::min(index, s->operations.size());
        for (const Uuid& opId : opIds) {
            const auto it = std::find_if(s->operations.begin(), s->operations.end(),
                                         [&](const Operation& o) { return o.id == opId; });
            if (it == s->operations.end()) {
                continue;
            }
            Operation copy = *it;
            copy.id = newIds.at(opId);
            copy.folder = mapped(it->folder);
            // Named as Duplicate names a copy, after the copies made before it.
            copy.name = copyName(pr, false, it->name);
            if (options && options->is_object() && options->contains(opId.toString())) {
                copiedOptions[copy.id.toString()] = options->at(opId.toString());
            }
            s->operations.insert(s->operations.begin() + static_cast<std::ptrdiff_t>(at++),
                                 std::move(copy));
        }
        for (const auto& [key, value] : copiedOptions.items()) {
            s->postOptions["operations"][key] = value;
        }
        s->folders.insert(s->folders.end(), folders.begin(), folders.end());
        carryPatternFormulas(*s, *s, newIds, false); // the copies' patterns keep their formulas
    });
    return folderResult(doc, setupId, copyId);
}

tooling::Tool patchTool(const tooling::Tool& tool, const Json& patch, std::string_view command,
                        std::string_view path) {
    return patchedTool(tool, patch, command, path);
}

std::string checkedName(const Json& value, std::string_view command, std::string_view path) {
    return nameArg(value, command, path);
}

// -- For the other edits' files ----------------------------------------------------------------

std::vector<ShapeRef> geometryRefs(const Document& doc, const Json& ids, std::string_view command,
                                   const std::string& path, const std::vector<ShapeRef>& kept) {
    return shapeRefsFromIds(doc, ids, command, path, kept);
}

void refuseNewShapes(const Json& before, const Json& after, std::string_view command,
                     std::string_view path) {
    refuseNewShapeRefs(before, after, command, path);
}

} // namespace ocam::document::commands::edits
