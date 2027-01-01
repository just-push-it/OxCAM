// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Queries.hpp"

#include "Resolve.hpp"
#include "ocam/document/Commands.hpp"
#include "ocam/document/Folders.hpp"
#include "ocam/document/Formulas.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/GeometryIds.hpp"
#include "ocam/document/HoleSelection.hpp"
#include "ocam/document/Inspection.hpp"
#include "ocam/document/Patterns.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/SoftJaws.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/strategies/Common.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <type_traits>
#include <utility>

namespace ocam::document::commands::queries {

using namespace detail;

namespace {

constexpr double kRadToDeg = 180.0 / std::numbers::pi;

/// A number for output: rounded to 1e-6 (no -0, no 12.000000000001 from transforms).
double num(double v) {
    const double r = std::round(v * 1e6) / 1e6;
    return r == 0.0 ? 0.0 : r;
}

Json vec(const Vec3& v) {
    return Json::array({num(v.x()), num(v.y()), num(v.z())});
}

const cad::Model& loadedModel(const Document& doc, const ModelEntry& entry,
                              std::string_view command) {
    const cad::Model* m = doc.model(entry.id);
    if (!m) {
        throw CommandError(ErrorCode::Unsupported, std::string(command), "",
                           fmt::format("the model '{}' is not loaded", entry.name));
    }
    return *m;
}

std::string toolLabel(const tooling::Tool& t) {
    return t.name.empty() ? fmt::format("T{}", t.number) : fmt::format("T{} {}", t.number, t.name);
}

Json modelJson(const Document& doc, const ModelEntry& m) {
    Json j{{"id", m.id.toString()},
           {"name", m.name},
           {"ref", modelRefName(doc.project(), m)},
           {"revision", modelRevision(m)},
           {"loaded", doc.model(m.id) != nullptr}};
    if (const auto bounds = doc.modelBounds(m.id)) {
        j["bounds"] = Json{{"min", vec(bounds->min)}, {"max", vec(bounds->max)}};
        j["size"] = vec(bounds->size());
    }
    addModelFormulas(doc, m, j);
    return j;
}

Json toolJson(const tooling::Tool& t) {
    Json presets = Json::array();
    for (const auto& preset : t.presets) {
        presets.push_back(Json{{"id", preset.id.toString()}, {"name", preset.name}});
    }
    Json j{{"id", t.id.toString()},
           {"number", t.number},
           {"name", t.name},
           {"type", tooling::toString(t.type)},
           {"label", tooling::displayName(t.type)},
           {"presets", presets}};
    if (!tooling::isTurningTool(t.type)) {
        j["diameter"] = num(t.mill.diameter);
        j["flutes"] = t.mill.flutes;
    }
    return j;
}

Json operationSummary(const Project& p, const Operation& op) {
    Json j{{"id", op.id.toString()}, {"name", op.name}, {"type", op.type}, {"enabled", op.enabled}};
    if (op.toolId) {
        if (const tooling::Tool* t = p.tools.findTool(*op.toolId)) {
            j["tool"] = toolLabel(*t);
        }
    }
    return j;
}

std::string_view surfaceKind(cad::SubShapeGeometry::Kind kind) {
    using K = cad::SubShapeGeometry::Kind;
    switch (kind) {
    case K::Plane:
        return "plane";
    case K::Cylinder:
        return "cylinder";
    case K::Cone:
        return "cone";
    case K::Sphere:
        return "sphere";
    case K::Surface:
        return "surface";
    case K::Line:
        return "line";
    case K::Circle:
        return "circle";
    case K::Curve:
        return "curve";
    case K::Point:
        return "point";
    }
    return "surface";
}

GeometryKind geometryKind(cad::SubShapeType type) {
    switch (type) {
    case cad::SubShapeType::Face:
        return GeometryKind::Face;
    case cad::SubShapeType::Edge:
        return GeometryKind::Edge;
    case cad::SubShapeType::Vertex:
        return GeometryKind::Vertex;
    }
    return GeometryKind::Face;
}

std::string_view sideName(GeometrySide side) {
    switch (side) {
    case GeometrySide::Default:
        return "default";
    case GeometrySide::Outside:
        return "outside";
    case GeometrySide::Inside:
        return "inside";
    case GeometrySide::Left:
        return "left";
    case GeometrySide::Right:
        return "right";
    }
    return "default";
}

/// A stored pick as an id, found again on the model as it is now (DL-0005).
Json shapeRefJson(const Document& doc, const ShapeRef& ref) {
    const Project& p = doc.project();
    const ModelEntry* entry = p.findModel(ref.modelId);
    if (!entry) {
        return Json{{"broken", true}, {"reason", "its model is not in the project"}};
    }
    const GeometryKind kind = geometryKind(ref.type);
    Json j{{"side", sideName(ref.side)}};
    if (ref.contour > 0) {
        j["contour"] = ref.contour; // its edges make one contour (DL-0109)
    }
    if (ref.reverse) {
        j["reverse"] = true;
    }
    if (ref.extendStart > 0.0) {
        j["extend_start"] = ref.extendStart;
    }
    if (ref.extendEnd > 0.0) {
        j["extend_end"] = ref.extendEnd;
    }
    const cad::Model* model = doc.model(entry->id);
    const std::optional<int> index =
        model ? cad::matchSubShape(*model, ref.type, ref.signature, ref.index) : std::nullopt;
    if (index) {
        j["id"] = geometryId(p, *entry, kind, *index);
    } else {
        j["broken"] = true;
        j["was"] = geometryId(p, *entry, kind, ref.index);
        j["reason"] = model ? "no face or edge of the model matches it any more: select again"
                            : "its model is not loaded";
    }
    return j;
}

} // namespace

Json patternJson(const Document& doc, const OperationPattern& pattern) {
    Json j = patternToJson(pattern);
    // Picked shapes as ids, the way they are given (operation geometry's form).
    const auto picked = [&](Json& at, const std::optional<ShapeRef>& shape) {
        at.erase("shape");
        if (shape) {
            const Json ref = shapeRefJson(doc, *shape);
            at["axis"] = ref.contains("id") ? ref.at("id") : Json("picked");
            if (ref.value("broken", false)) {
                at["axis_broken"] = ref.value("reason", "");
            }
        }
    };
    if (pattern.kind == PatternKind::Linear) {
        picked(j["direction1"], pattern.first.shape);
        if (pattern.second) {
            picked(j["direction2"], pattern.second->shape);
        }
    } else {
        picked(j, pattern.axisShape);
        j.erase("clockwise");
        j["direction"] = pattern.clockwise ? "clockwise" : "anticlockwise";
    }
    j["instances"] = instanceCount(pattern);
    j["summary"] = patternSummary(pattern, doc.project().displayUnit);
    if (const std::string problem = patternProblem(pattern); !problem.empty()) {
        j["problem"] = problem;
    }
    return j;
}

namespace {

/// The frame sub-shapes are given in: the setup's WCS, or the project frame.
Transform3 outputFrame(const Document& doc, const ModelEntry& entry, const Json& args,
                       std::string_view command) {
    if (args.contains("setup")) {
        const Setup& s = findSetupArg(doc.project(), args.at("setup"), command, "/setup");
        return modelToWcs(entry, s);
    }
    return entry.placement.toParent();
}

Json subShapes(const Document& doc, const Json& args, cad::SubShapeType type,
               std::string_view command) {
    const Project& p = doc.project();
    const ModelEntry& entry = findModelArg(p, args.at("model"), command, "/model");
    const cad::Model& model = loadedModel(doc, entry, command);
    const Transform3 xf = outputFrame(doc, entry, args, command);
    const std::string wantKind = args.value("kind", std::string());
    const std::optional<Vec3> near =
        args.contains("near") ? std::optional<Vec3>(Vec3(args.at("near")[0].get<double>(),
                                                         args.at("near")[1].get<double>(),
                                                         args.at("near")[2].get<double>()))
                              : std::nullopt;
    const double limitValue = args.value("limit", 200.0);
    if (limitValue < 0.0) {
        refuse(command, "/limit", "limit must be 0 or more");
    }
    // More than any model has: all of them.
    const auto limit = static_cast<std::size_t>(std::min(limitValue, 1.0e9));
    struct Found {
        Json json;
        double distance = 0.0;
    };
    std::vector<Found> found;
    // The edges of one face (on_face): the face-to-edge query.
    std::optional<std::vector<int>> onFace;
    if (args.contains("on_face")) {
        const ResolvedGeometry face =
            resolveGeometryId(doc, args.at("on_face").get<std::string>(), command, "/on_face");
        if (face.kind != GeometryKind::Face || face.model->id != entry.id) {
            refuse(command, "/on_face", fmt::format("on_face is a face of {}", entry.name));
        }
        onFace = cad::faceEdges(model, face.index);
    }
    const int count = cad::subShapeCount(model, type);
    for (int i = 1; i <= count; ++i) {
        if (onFace && std::find(onFace->begin(), onFace->end(), i) == onFace->end()) {
            continue;
        }
        const cad::SubShapeGeometry g = cad::subShapeGeometry(model, type, i);
        const std::string_view kind = surfaceKind(g.kind);
        if (!wantKind.empty() && kind != wantKind) {
            continue;
        }
        const cad::ShapeSignature sig = cad::signatureOf(model, type, i);
        Json j{{"id", geometryId(p, entry, geometryKind(type), i)},
               {"kind", kind},
               {"point", vec(xf * g.point)}};
        if (g.direction.squaredNorm() > 0.0) {
            j["direction"] = vec(xf.linear() * g.direction);
        }
        if (g.radius > 0.0) {
            j["radius"] = num(g.radius);
        }
        j[type == cad::SubShapeType::Face ? "area" : "length"] = num(sig.measure);
        if (type == cad::SubShapeType::Face && g.hasAxis()) {
            j["axis_start"] = vec(xf * g.axisStart);
            j["axis_end"] = vec(xf * g.axisEnd);
        }
        Found f{std::move(j), 0.0};
        if (near) {
            f.distance = (xf * sig.centroid - *near).norm();
            f.json["distance"] = num(f.distance);
        }
        found.push_back(std::move(f));
    }
    if (near) {
        std::stable_sort(found.begin(), found.end(),
                         [](const Found& a, const Found& b) { return a.distance < b.distance; });
    }
    Json list = Json::array();
    for (std::size_t i = 0; i < found.size() && i < static_cast<std::size_t>(limit); ++i) {
        list.push_back(found[i].json);
    }
    return Json{{"model", modelRefName(p, entry)},
                {"revision", modelRevision(entry)},
                {"frame", args.contains("setup") ? "setup" : "project"},
                {"total", found.size()},
                {"truncated", found.size() > list.size()},
                {type == cad::SubShapeType::Face ? "faces" : "edges", list}};
}

std::string_view paramKindName(strategies::ParamKind kind) {
    using K = strategies::ParamKind;
    switch (kind) {
    case K::Length:
        return "length";
    case K::Angle:
        return "angle";
    case K::Integer:
        return "integer";
    case K::Boolean:
        return "boolean";
    case K::Choice:
        return "choice";
    case K::Time:
        return "time";
    case K::SurfaceSpeed:
        return "surface_speed";
    case K::Feed:
        return "feed";
    case K::Area:
        return "area";
    }
    return "length";
}

std::string_view paramUnit(strategies::ParamKind kind) {
    using K = strategies::ParamKind;
    switch (kind) {
    case K::Length:
        return "mm";
    case K::Angle:
        return "deg";
    case K::Time:
        return "s";
    case K::SurfaceSpeed:
        return "m/min";
    case K::Feed:
        return "mm/min";
    case K::Area:
        return "mm2";
    case K::Integer:
    case K::Boolean:
    case K::Choice:
        break;
    }
    return "";
}

std::string_view placeName(strategies::ParamPlace place) {
    switch (place) {
    case strategies::ParamPlace::Settings:
        return "settings";
    case strategies::ParamPlace::Cutting:
        return "cutting";
    case strategies::ParamPlace::Heights:
        return "heights";
    case strategies::ParamPlace::Geometry:
        return "geometry";
    }
    return "settings";
}

/// The value a parameter takes from the tool while not set (ParamDef::toolDefault); none without
/// one, or for a tool without that size (the editors then show the plain default too).
std::optional<double> toolDefault(const strategies::ParamDef& d, const tooling::Tool* tool,
                                  const Json& parameters) {
    if (!d.toolDefault || !tool) {
        return std::nullopt;
    }
    try {
        return d.valueFromTool(*tool, parameters);
    } catch (const Error&) {
        return std::nullopt;
    }
}

/// Every parameter of the operation's strategy with the value generation uses: the operation's
/// own, else the cutting preset's (strategies::presetValue), else the default its tool or its
/// ParamDef gives (ADR-0004).
Json parametersJson(const Operation& op, const tooling::Tool* tool,
                    const tooling::CuttingPreset* preset) {
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    Json list = Json::array();
    if (!info) {
        return list;
    }
    const Json values = op.parameters.is_object() ? op.parameters : Json::object();
    const strategies::ParamReader reader(*info, values);
    for (const strategies::ParamDef& def : info->params) {
        const strategies::ParamDef d = info->withDefaults(def, values);
        Json j{{"key", d.key},
               {"label", d.label},
               {"kind", paramKindName(d.kind)},
               {"place", placeName(d.place)},
               {"applies", info->applies(d, values)}};
        if (const std::string_view unit = paramUnit(d.kind); !unit.empty()) {
            j["unit"] = unit;
        }
        const bool set = reader.isSet(d.key);
        j["set"] = set;
        const std::optional<double> fromPreset = strategies::presetValue(d.key, preset);
        if (set) {
            j["value"] = values.at(d.key);
            j["from"] = "operation";
        } else if (fromPreset) {
            j["value"] =
                num(d.kind == strategies::ParamKind::Angle ? radToDeg(*fromPreset) : *fromPreset);
            j["from"] = "preset";
        } else if (d.kind == strategies::ParamKind::Choice) {
            j["value"] = d.defaultChoice;
            j["from"] = "default";
        } else if (d.kind == strategies::ParamKind::Boolean) {
            j["value"] = d.defaultValue != 0.0;
            j["from"] = "default";
        } else if (const auto fromTool = toolDefault(d, tool, values)) {
            j["value"] = num(*fromTool);
            j["from"] = "tool";
        } else if (d.kind == strategies::ParamKind::Integer) {
            j["value"] = std::lround(d.defaultValue);
            j["from"] = "default";
        } else {
            j["value"] = num(d.defaultValue);
            j["from"] = "default";
        }
        if (d.kind == strategies::ParamKind::Choice) {
            Json choices = Json::array();
            for (const auto& [value, label] : d.choices) {
                choices.push_back(Json{{"value", value}, {"label", label}});
            }
            j["choices"] = choices;
        } else if (d.kind != strategies::ParamKind::Boolean) {
            j["min"] = num(d.min);
            j["max"] = num(d.max);
        }
        // A value the operation sets, checked as generation reads it (ParamReader). Unset ones
        // are not: generation reads many of them only when set (a peck depth, a lead radius).
        if (set) {
            try {
                switch (d.kind) {
                case strategies::ParamKind::Boolean:
                    (void)reader.flag(d.key);
                    break;
                case strategies::ParamKind::Choice:
                    (void)reader.choice(d.key);
                    break;
                default:
                    (void)reader.number(d.key);
                    break;
                }
            } catch (const Error& e) {
                j["problem"] = e.what();
            }
        }
        list.push_back(j);
    }
    return list;
}

Json heightSettingJson(const HeightSetting& h) {
    return Json{{"from", toString(h.from)}, {"offset", num(h.offset)}};
}

Json limitsJson(const Document& doc, const Setup& setup, const Operation& op) {
    auto setting = [](const LimitSetting& l) {
        return Json{
            {"from", toString(l.from)}, {"offset", num(l.offset)}, {"end", toString(l.end)}};
    };
    Json j{{"settings", {{"front", setting(op.limits.front)}, {"back", setting(op.limits.back)}}}};
    try {
        const AxialLimitValues v = operationLimits(doc, setup, op);
        j["values"] = Json{{"axis", v.axis.x() != 0.0 ? "x" : "z"},
                           {"front", num(v.front)},
                           {"back", num(v.back)}};
    } catch (const Error& e) {
        j["error"] = e.what();
    }
    return j;
}

Json heightsJson(const Document& doc, const Setup& setup, const Operation& op) {
    const OperationHeights settings = effectiveHeights(op);
    Json j{{"settings",
            {{"clearance", heightSettingJson(settings.clearance)},
             {"retract", heightSettingJson(settings.retract)},
             {"feed", heightSettingJson(settings.feed)},
             {"top", heightSettingJson(settings.top)},
             {"bottom", heightSettingJson(settings.bottom)}}}};
    try {
        const OperationHeightValues v = operationHeights(doc, setup, op);
        Json values{{"clearance", num(v.clearance)}, {"retract", num(v.retract)}};
        if (v.feed) {
            values["feed"] = num(*v.feed);
        }
        if (v.holeFeed) {
            values["hole_feed"] = num(*v.holeFeed);
        }
        if (v.top) {
            values["top"] = num(*v.top);
        }
        if (v.bottom) {
            values["bottom"] = num(*v.bottom);
        }
        if (v.holeBottomFrom) {
            values["hole_bottom_from"] = toString(*v.holeBottomFrom);
            values["hole_bottom_offset"] = num(v.holeBottomOffset);
        }
        if (!v.warnings.empty()) {
            values["warnings"] = v.warnings;
        }
        j["values"] = values;
    } catch (const Error& e) {
        j["problem"] = e.what();
    }
    return j;
}

/// What a tool's speeds and feeds are set as, as the speeds and feeds editor shows them.
enum class FeedsKind {
    Milling,   ///< Feed per tooth; the spindle speed and feed rate follow from the diameter.
    Drilling,  ///< Feed per revolution into the hole (drills, reamers and boring bars boring).
    Tapping,   ///< The feed is the thread pitch times the spindle speed.
    Turning,   ///< Feed per revolution; the spindle speed follows the cutting diameter.
    BarPuller, ///< The spindle stands still: a feed onto the bar and a pull feed.
};

FeedsKind feedsKind(const tooling::Tool& tool, const Operation& op) {
    if (tool.type == tooling::ToolType::BarPuller) {
        return FeedsKind::BarPuller;
    }
    if (tooling::isTurningTool(tool.type)) {
        return FeedsKind::Turning;
    }
    if (tool.type == tooling::ToolType::Tap) {
        return FeedsKind::Tapping;
    }
    if (op.type == "drill" || (op.type == "bore" && (tool.type == tooling::ToolType::Reamer ||
                                                     tool.type == tooling::ToolType::BoringBar))) {
        return FeedsKind::Drilling;
    }
    return FeedsKind::Milling;
}

/// The preset values of what `kind` uses, in the units the editors show: m/min, mm, mm/min,
/// mm per revolution. The values are a preset's (double) or the operation's overrides of one
/// (optional, only those it sets).
template <typename Value>
void putFeeds(Json& j, FeedsKind kind, const Operation& op, Value surfaceSpeed, Value feedPerTooth,
              Value axialDepth, Value radialDepth, Value plungeFeed, Value rampFeed, Value leadFeed,
              Value linkFeed, Value partOffEndFeed, Value leadFeedPerRev, Value pullFeed) {
    const auto put = [&](const char* key, const Value& v, double scale) {
        if constexpr (std::is_same_v<std::remove_cvref_t<Value>, std::optional<double>>) {
            if (v) {
                j[key] = num(*v * scale);
            }
        } else {
            j[key] = num(v * scale);
        }
    };
    constexpr double perMinute = 60.0;
    if (kind == FeedsKind::BarPuller) {
        put("plunge_feed_mm_min", plungeFeed, perMinute);
        put("pull_feed_mm_min", pullFeed, perMinute);
        return;
    }
    put("surface_speed_m_min", surfaceSpeed, 60.0 / 1000.0);
    switch (kind) {
    case FeedsKind::Milling:
    case FeedsKind::Drilling: // the feed per revolution (derived) is per tooth times flutes
        put("feed_per_tooth_mm", feedPerTooth, 1.0);
        break;
    case FeedsKind::Turning: // one cutting edge: the feed per tooth is per revolution
        put("feed_per_rev_mm", feedPerTooth, 1.0);
        break;
    case FeedsKind::Tapping:
    case FeedsKind::BarPuller:
        break;
    }
    if (kind != FeedsKind::Drilling && kind != FeedsKind::Tapping) {
        put("axial_depth_mm", axialDepth, 1.0);
    }
    if (kind == FeedsKind::Milling) {
        put("radial_depth_mm", radialDepth, 1.0);
    }
    put("plunge_feed_mm_min", plungeFeed, perMinute);
    put("ramp_feed_mm_min", rampFeed, perMinute);
    if (kind == FeedsKind::Turning) {
        put("lead_feed_per_rev_mm", leadFeedPerRev, 1.0);
        if (op.type == "turn_partoff") {
            put("part_off_end_feed_per_rev_mm", partOffEndFeed, 1.0);
        }
    } else {
        put("lead_feed_mm_min", leadFeed, perMinute);
    }
    if (kind == FeedsKind::Milling) {
        put("link_feed_mm_min", linkFeed, perMinute);
    }
}

Json presetJson(const tooling::CuttingPreset& preset, FeedsKind kind, const Operation& op) {
    Json j{{"id", preset.id.toString()},
           {"name", preset.name},
           {"coolant", tooling::toString(preset.coolant)}};
    putFeeds<double>(j, kind, op, preset.surfaceSpeed, preset.feedPerTooth, preset.axialDepth,
                     preset.radialDepth, preset.plungeFeed, preset.rampFeed, preset.leadFeed,
                     preset.linkFeed, preset.partOffEndFeed, preset.leadFeedPerRev,
                     preset.pullFeed);
    if (kind == FeedsKind::Milling || kind == FeedsKind::Turning) {
        j["ramp_angle_deg"] = num(radToDeg(preset.rampAngle));
    }
    return j;
}

Json overridesJson(const PresetOverrides& o, FeedsKind kind, const Operation& op) {
    Json j = Json::object();
    putFeeds<const std::optional<double>&>(
        j, kind, op, o.surfaceSpeed, o.feedPerTooth, o.axialDepth, o.radialDepth, o.plungeFeed,
        o.rampFeed, o.leadFeed, o.linkFeed, o.partOffEndFeed, o.leadFeedPerRev, o.pullFeed);
    if (o.coolant) {
        j["coolant"] = tooling::toString(*o.coolant);
    }
    return j;
}

/// The values the editors show next to their inputs, exactly as generation computes them
/// (strategies::feedsFor on the preset with the operation's overrides). None for turning: its
/// spindle speed follows the cutting diameter, its feeds are per revolution.
std::optional<Json> derivedJson(const tooling::Tool& tool, FeedsKind kind,
                                const tooling::CuttingPreset& effective) {
    const strategies::Feeds f = strategies::feedsFor(tool, &effective);
    switch (kind) {
    case FeedsKind::Turning:
        return std::nullopt;
    case FeedsKind::BarPuller:
        return Json{{"spindle_rpm", 0},
                    {"plunge_feed_mm_min", num(f.plunge * 60.0)},
                    {"pull_feed_mm_min", num(f.pull * 60.0)}};
    case FeedsKind::Tapping:
        return Json{{"spindle_rpm", num(f.spindle * 60.0)},
                    {"plunge_feed_mm_min", num(f.plunge * 60.0)},
                    {"coolant", tooling::toString(f.coolant)}};
    case FeedsKind::Drilling:
        return Json{
            {"spindle_rpm", num(f.spindle * 60.0)},
            {"feed_per_rev_mm", num(effective.feedPerTooth * std::max(0, tool.mill.flutes))},
            {"cut_feed_mm_min", num(f.cut * 60.0)},
            {"coolant", tooling::toString(f.coolant)}};
    case FeedsKind::Milling:
        break;
    }
    return Json{
        {"spindle_rpm", num(f.spindle * 60.0)},       {"cut_feed_mm_min", num(f.cut * 60.0)},
        {"plunge_feed_mm_min", num(f.plunge * 60.0)}, {"ramp_feed_mm_min", num(f.ramp * 60.0)},
        {"lead_feed_mm_min", num(f.lead * 60.0)},     {"link_feed_mm_min", num(f.link * 60.0)},
        {"coolant", tooling::toString(f.coolant)}};
}

/// The setup's machine, or why it has none (an unknown machine is reported, never replaced).
Json machineJson(const Project& p, const Setup& s) {
    if (const machine::Machine* m = findMachineFor(p, s)) {
        return Json{{"id", m->id}, {"name", m->name}};
    }
    return Json{{"id", nullptr}, {"name", nullptr}, {"problem", machineProblem(p, s)}};
}

std::string_view holeBottomName(cad::HoleBottom b) {
    switch (b) {
    case cad::HoleBottom::Through:
        return "through";
    case cad::HoleBottom::Flat:
        return "flat";
    case cad::HoleBottom::Cone:
        return "cone";
    }
    return "through";
}

} // namespace

Json variableList(const Document& doc, const Json& /*args*/) {
    const Project& p = doc.project();
    const FormulaGeometry geometry = formulaGeometry(doc);
    const std::vector<tooling::FormulaVariable> values = projectVariables(p, geometry);
    const std::vector<tooling::FormulaProblem> problems = variableFormulaProblems(p, geometry);
    Json list = Json::array();
    for (std::size_t i = 0; i < p.variables.size(); ++i) {
        Json v{{"name", p.variables[i].name}, {"value", p.variables[i].value}};
        if (values[i].value) {
            v["value_in_display_unit"] = *values[i].value;
        }
        if (!p.variables[i].formula.empty()) {
            v["formula"] = p.variables[i].formula; // DL-0126
            for (const tooling::FormulaProblem& problem : problems) {
                if (problem.field == p.variables[i].name) {
                    v["formula_problem"] = problem.text();
                }
            }
        }
        list.push_back(std::move(v));
    }
    return Json{{"display_unit", toString(p.displayUnit)}, {"variables", std::move(list)}};
}

void addModelFormulas(const Document& doc, const ModelEntry& m, Json& j) {
    if (m.formulas.empty()) {
        return;
    }
    const Project& p = doc.project();
    Json formulas = Json::array();
    for (const auto& [key, text] : m.formulas) {
        Json f{{"field", key}, {"formula", text}};
        if (const auto field = findModelField(p, key)) {
            f["label"] = field->label;
            if (const auto value = modelFieldValue(p, m, *field)) {
                f["value"] = num(*value);
            }
            f["unit"] = tooling::quantityUnit(field->quantity, p.displayUnit);
        }
        formulas.push_back(std::move(f));
    }
    j["formulas"] = std::move(formulas);
    Json list = Json::array();
    for (const tooling::FormulaProblem& problem :
         modelFormulaProblems(p, m, formulaGeometry(doc))) {
        list.push_back(problem.text());
    }
    if (!list.empty()) {
        j["formula_problems"] = std::move(list);
    }
}

namespace {

/// A setup's soft jaws (DL-0145): how they are cut, their model once generated, and whether that is
/// out of date. Null in a vise without them and in the setup that cuts them.
Json softJawsJson(const Document& doc, const Setup& s) {
    if (!s.workholding || !s.workholding->softJaws) {
        return Json();
    }
    const SoftJaws& soft = *s.workholding->softJaws;
    Json stops = Json::array();
    for (const SoftJawStop& r : soft.stops) {
        stops.push_back(shapeRefJson(doc, r));
        stops.back()["keep_solid"] = r.keepSolid;
    }
    Json reliefs = Json::array();
    for (const SoftJawRelief& r : soft.reliefs) {
        reliefs.push_back(shapeRefJson(doc, r));
        reliefs.back()["size"] = r.size;
        if (r.into) {
            reliefs.back()["into"] = shapeRefJson(doc, *r.into);
        }
    }
    Json walls = Json::array();
    for (const SoftJawWall& w : soft.walls) {
        walls.push_back({{"face", shapeRefJson(doc, w)},
                         {"depth", w.depth},
                         {"from", w.from},
                         {"start", {w.start.x(), w.start.y(), w.start.z()}}});
        if (w.to) {
            walls.back()["to"] = *w.to;
        }
    }
    Json solid = Json::array();
    for (const ShapeRef& r : soft.solid) {
        solid.push_back(shapeRefJson(doc, r));
    }
    Json j{{"gap", soft.gap},
           {"clearance", soft.clearance},
           {"corner_relief", soft.relief},
           {"stops", std::move(stops)},
           {"reliefs", std::move(reliefs)},
           {"walls", std::move(walls)},
           {"solid", std::move(solid)},
           {"moving_jaw", soft.flat ? "flat" : "part_shape"}};
    if (const ModelEntry* m = soft.model ? doc.project().findModel(*soft.model) : nullptr) {
        j["model"] = modelRefName(doc.project(), *m);
        j["out_of_date"] = softJawsOutOfDate(doc, s);
    }
    return j;
}

} // namespace

Json projectGet(const Document& doc, const Json& /*args*/) {
    const Project& p = doc.project();
    Json models = Json::array();
    for (const ModelEntry& m : p.models) {
        models.push_back(modelJson(doc, m));
    }
    Json tools = Json::array();
    for (const tooling::Tool& t : p.tools.tools) {
        tools.push_back(toolJson(t));
    }
    Json setups = Json::array();
    for (const Setup& s : p.setups) {
        Json setup{{"id", s.id.toString()},
                   {"name", s.name},
                   {"machine", machineJson(p, s)},
                   {"work_offset", workOffsetName(p, s, s.workOffset)},
                   {"operations", s.operations.size()}};
        if (s.workholding) {
            // Its name, and how far its jaws open for this stock (or why it cannot be placed).
            const WorkholdingTemplate* w = p.findWorkholding(s.workholding->templateId);
            const std::string name = w ? w->name : "?";
            try {
                const auto pose = setupWorkholdingPose(doc, s);
                setup["workholding"] =
                    Json{{"name", name}, {"opening", pose ? pose->opening : 0.0}};
            } catch (const Error& e) {
                setup["workholding"] = Json{{"name", name}, {"problem", e.what()}};
            }
            if (s.workholding->parallelHeight) {
                setup["workholding"]["parallel_height"] = *s.workholding->parallelHeight;
                setup["workholding"]["parallel_thickness"] = s.workholding->parallelThickness;
                setup["workholding"]["grip_depth"] = s.workholding->gripDepth.value_or(0.0);
            }
            if (Json jaws = softJawsJson(doc, s); !jaws.is_null()) {
                setup["workholding"]["soft_jaws"] = std::move(jaws);
            }
        }
        setups.push_back(std::move(setup));
    }
    Json j{{"id", p.id.toString()},   {"name", p.name}, {"display_unit", toString(p.displayUnit)},
           {"models", models},        {"tools", tools}, {"setups", setups},
           {"problems", p.validate()}};
    if (!p.sketches.empty()) {
        Json sketches = Json::array();
        for (const Sketch& s : p.sketches) {
            sketches.push_back({{"id", s.id.toString()}, {"name", s.name}});
        }
        j["sketches"] = std::move(sketches);
    }
    if (!p.variables.empty()) {
        j["variables"] = variableList(doc, Json::object()).at("variables");
    }
    // What opening an older file changed (DL-0097), for a headless caller as for the window:
    // said with every summary of the document, before it is saved or acted on.
    if (!doc.openNotes().empty()) {
        j["opened_notes"] = doc.openNotes();
    }
    if (doc.path()) {
        const std::u8string path = doc.path()->u8string();
        j["path"] = std::string(path.begin(), path.end());
    }
    if (!p.notes.empty()) {
        j["notes"] = p.notes;
    }
    for (const auto& [key, text] : {std::pair{"part", &p.part}, std::pair{"material", &p.material},
                                    std::pair{"programmer", &p.programmer}}) {
        if (!text->empty()) {
            j[key] = *text;
        }
    }
    return j;
}

Json inspectionGet(const Document& doc, const Json& /*args*/) {
    const Inspection& inspection = doc.project().inspection;
    const auto verdict = [](Verdict v) {
        return v == Verdict::Pass ? Json("pass") : v == Verdict::Fail ? Json("fail") : Json();
    };
    Json j = toJson(inspection);
    for (std::size_t i = 0; i < inspection.characteristics.size(); ++i) {
        const ToleranceLimits limits = toleranceLimits(inspection.characteristics[i]);
        j["characteristics"][i]["lower_limit"] = limits.lower;
        j["characteristics"][i]["upper_limit"] = limits.upper;
    }
    for (std::size_t i = 0; i < inspection.parts.size(); ++i) {
        const InspectedPart& part = inspection.parts[i];
        Json& values = j["parts"][i]["values"];
        for (std::size_t k = 0; k < part.values.size(); ++k) {
            const Characteristic* c = inspection.findCharacteristic(part.values[k].characteristic);
            values[k]["result"] = c ? verdict(judge(*c, &part.values[k])) : Json();
        }
        j["parts"][i]["result"] = verdict(judgePart(inspection, part));
    }
    return j;
}

Json sketchGet(const Document& doc, const Json& args) {
    constexpr std::string_view command = "sketch.get";
    const std::string text = args.at("sketch").get<std::string>();
    const Sketch* found = nullptr;
    int named = 0;
    for (const Sketch& s : doc.project().sketches) {
        if (s.id.toString() == text) {
            found = &s;
            named = 1;
            break;
        }
        if (s.name == text) {
            found = &s;
            ++named;
        }
    }
    if (named > 1) {
        refuse(command, "/sketch",
               fmt::format("{} sketches are named '{}': give its id", named, text));
    }
    if (!found) {
        refuse(command, "/sketch", fmt::format("the project has no sketch '{}'", text));
    }
    Json j = sketchToJson(*found);
    Sketch solved = *found;
    try {
        const SketchStatus st = solveSketch(solved);
        j["status"] = Json{{"solved", st.solved},
                           {"dof", st.dof},
                           {"freedom", std::string(freedomName(st.freedom))},
                           {"redundant", st.redundant},
                           {"conflicting", st.conflicting},
                           {"free_entities", st.freeEntities}};
    } catch (const Error& e) {
        j["status"] = Json{{"problem", e.what()}};
    }
    const SketchProfiles profiles = sketchProfiles(*found, 1e-3);
    Json areas = Json::array();
    for (const geom2d::Region& region : profiles.regions) {
        areas.push_back(region.area());
    }
    j["profiles"] = Json{{"count", profiles.regions.size()}, {"areas", areas}};
    if (!profiles.openEnds.empty()) {
        Json ends = Json::array();
        for (const Vec2& p : profiles.openEnds) {
            ends.push_back({p.x(), p.y()});
        }
        j["profiles"]["open_ends"] = std::move(ends);
    }
    return j;
}

Json projectCheck(const Document& doc, const Json& /*args*/) {
    const Project& p = doc.project();
    Json broken = Json::array();
    const auto check = [&](const Setup& s, const Operation* op, const std::string& what,
                           const ShapeRef& ref) {
        Json j = shapeRefJson(doc, ref);
        if (!j.value("broken", false)) {
            return;
        }
        j.erase("broken");
        j["setup"] = Json{{"id", s.id.toString()}, {"name", s.name}};
        if (op) {
            j["operation"] = Json{{"id", op->id.toString()}, {"name", op->name}};
        }
        j["what"] = what;
        broken.push_back(std::move(j));
    };
    for (const Setup& s : p.setups) {
        if (s.originFrom && s.originFrom->point) {
            check(s, nullptr, "origin", *s.originFrom->point);
        }
        if (s.workholding && s.workholding->softJaws) {
            for (const ShapeRef& stop : s.workholding->softJaws->stops) {
                check(s, nullptr, "soft_jaws/stops", stop);
            }
            for (const SoftJawRelief& r : s.workholding->softJaws->reliefs) {
                check(s, nullptr, "soft_jaws/reliefs", r);
                if (r.into) {
                    check(s, nullptr, "soft_jaws/reliefs", *r.into);
                }
            }
            for (const ShapeRef& r : s.workholding->softJaws->walls) {
                check(s, nullptr, "soft_jaws/walls", r);
            }
            for (const ShapeRef& r : s.workholding->softJaws->solid) {
                check(s, nullptr, "soft_jaws/solid", r);
            }
        }
        for (const Operation& op : s.operations) {
            for (const ShapeRef& ref : op.geometry) {
                check(s, &op, "geometry", ref);
            }
            if (op.startPoint) {
                check(s, &op, "start_point", *op.startPoint);
            }
            const std::pair<const char*, const HeightSetting*> heights[] = {
                {"clearance", &op.heights.clearance},
                {"retract", &op.heights.retract},
                {"feed", &op.heights.feed},
                {"top", &op.heights.top},
                {"bottom", &op.heights.bottom}};
            for (const auto& [name, h] : heights) {
                if (h->shape) {
                    check(s, &op, std::string("heights/") + name, *h->shape);
                }
            }
            if (op.limits.front.shape) {
                check(s, &op, "limits/front", *op.limits.front.shape);
            }
            if (op.limits.back.shape) {
                check(s, &op, "limits/back", *op.limits.back.shape);
            }
        }
    }
    const std::vector<std::string> problems = p.validate();
    return Json{
        {"ok", problems.empty() && broken.empty()}, {"problems", problems}, {"broken", broken}};
}

Json setupGet(const Document& doc, const Json& args) {
    const Project& p = doc.project();
    const Setup& s = findSetupArg(p, args.at("setup"), "setup.get", "/setup");
    Json j{{"id", s.id.toString()},
           {"name", s.name},
           {"machine", machineJson(p, s)},
           {"work_offset", workOffsetName(p, s, s.workOffset)},
           {"wcs",
            {{"origin", vec(s.wcs.origin)},
             {"x_axis", vec(s.wcs.xAxis)},
             {"y_axis", vec(s.wcs.yAxis())},
             {"z_axis", vec(s.wcs.zAxis)}}}};
    if (const machine::Machine* m = findMachineFor(p, s)) {
        j["machine"]["coolant"] = machineCoolantJson(*m); // DL-0116
    }
    if (s.stockAxes) {
        // What the stock, the workholding and the placement's box points lie along (DL-0103).
        j["stock_axes"] = {{"x_axis", vec(s.stockAxes->x)},
                           {"y_axis", vec(s.stockAxes->y())},
                           {"z_axis", vec(s.stockAxes->z)}};
    }
    if (s.modelId) {
        if (const ModelEntry* m = p.findModel(*s.modelId)) {
            j["part"] = modelRefName(p, *m);
        }
    }
    Json fixtures = Json::array();
    for (const Uuid& id : s.fixtures) {
        if (const ModelEntry* m = p.findModel(id)) {
            fixtures.push_back(modelRefName(p, *m));
        }
    }
    j["fixtures"] = fixtures;
    if (s.workholding) {
        const WorkholdingTemplate* w = p.findWorkholding(s.workholding->templateId);
        j["workholding"] = w ? w->name : std::string("(missing)");
        if (Json jaws = softJawsJson(doc, s); !jaws.is_null()) {
            j["soft_jaws"] = std::move(jaws);
        }
    }
    // The fields that take a formula (DL-0126), and the formulas with their values.
    Json formulaFields = Json::array();
    const WorkholdingTemplate* vise =
        s.workholding ? p.findWorkholding(s.workholding->templateId) : nullptr;
    const StockHolding* holding = vise ? holdingUsed(*vise, *s.workholding) : nullptr;
    const bool parallels = holding && takesParallels(*vise, *holding); // they give the grip depth
    for (const SetupField& f : setupFormulaFields(p, s)) {
        if (f.key != "workholding_grip_depth" || !parallels) {
            formulaFields.push_back(f.key);
        }
    }
    j["formula_fields"] = std::move(formulaFields);
    if (!s.formulas.empty()) {
        Json formulas = Json::array();
        for (const auto& [key, text] : s.formulas) {
            Json f{{"field", key}, {"formula", text}};
            if (const auto field = findSetupField(p, s, key)) {
                f["label"] = field->label;
                if (const auto value = setupFieldValue(p, s, *field)) {
                    f["value"] = num(*value);
                }
                f["unit"] = tooling::quantityUnit(field->quantity, p.displayUnit);
            }
            formulas.push_back(std::move(f));
        }
        j["formulas"] = std::move(formulas);
        Json list = Json::array();
        for (const tooling::FormulaProblem& problem :
             setupFormulaProblems(p, s, formulaGeometry(doc))) {
            list.push_back(problem.text());
        }
        if (!list.empty()) {
            j["formula_problems"] = std::move(list);
        }
    }
    try {
        if (const auto stock = doc.stockShape(s.id)) {
            Json st{
                {"bounds", {{"min", vec(stock->bounds().min)}, {"max", vec(stock->bounds().max)}}}};
            switch (stock->kind) {
            case StockShape::Kind::Box:
                st["kind"] = "box";
                st["size"] = vec(stock->box.size());
                if (const auto& blank = stock->prepared) {
                    // Prepared for the setup's dovetail holding (DL-0113).
                    Json tenon{{"width", num(blank->tenon.width)},
                               {"depth", num(blank->tenon.depth)},
                               {"angle_a_deg", num(radToDeg(blank->tenon.angleA))},
                               {"angle_b_deg", num(radToDeg(blank->tenon.angleB))}};
                    if (!blank->tenon.slotOffsets.empty()) {
                        tenon["slot_width"] = num(blank->tenon.slotWidth);
                        tenon["slot_offsets"] = blank->tenon.slotOffsets;
                        std::vector<double> across;
                        for (std::size_t i = 0; i < blank->tenon.slotOffsets.size(); ++i) {
                            across.push_back(blank->tenon.slotAcrossAt(i));
                        }
                        tenon["slot_across"] = across;
                    }
                    if (!blank->problem.empty()) {
                        tenon["problem"] = blank->problem;
                    }
                    st["prepared"] = std::move(tenon);
                }
                break;
            case StockShape::Kind::Cylinder:
                st["kind"] = "cylinder";
                st["diameter"] = num(stock->diameter);
                st["length"] = num(stock->length);
                if (stock->innerDiameter > 0.0) {
                    st["inner_diameter"] = num(stock->innerDiameter);
                }
                break;
            case StockShape::Kind::Hex:
                st["kind"] = "hex";
                st["across_flats"] = num(stock->diameter);
                st["length"] = num(stock->length);
                break;
            case StockShape::Kind::Model:
                st["kind"] = "model";
                if (stock->model) {
                    if (const ModelEntry* m = p.findModel(*stock->model)) {
                        st["model"] = modelRefName(p, *m);
                    }
                }
                break;
            }
            j["stock"] = st;
        }
    } catch (const Error& e) {
        j["stock"] = Json{{"problem", e.what()}};
    }
    Json ops = Json::array();
    for (const Operation& op : s.operations) {
        Json summary = operationSummary(p, op);
        if (op.folder) {
            if (const OperationFolder* f = findFolder(s, *op.folder)) {
                summary["folder"] = f->name;
            }
        }
        ops.push_back(std::move(summary));
    }
    j["operations"] = ops;
    if (!s.folders.empty()) {
        // The tree the project tree shows (#194): folders with what is in them, in order.
        std::function<Json(const std::vector<SetupItem>&)> tree =
            [&](const std::vector<SetupItem>& items) {
                Json out = Json::array();
                for (const SetupItem& item : items) {
                    if (item.isFolder) {
                        const OperationFolder* f = findFolder(s, item.id);
                        Json fj{{"folder", f ? f->name : std::string()},
                                {"id", item.id.toString()},
                                {"items", tree(item.items)}};
                        if (f && f->pattern) {
                            fj["pattern"] = patternJson(doc, *f->pattern);
                        }
                        out.push_back(std::move(fj));
                    } else {
                        for (const Operation& op : s.operations) {
                            if (op.id == item.id) {
                                out.push_back(Json{{"operation", op.name}});
                            }
                        }
                    }
                }
                return out;
            };
        j["tree"] = tree(setupTree(s));
    }
    return j;
}

Json operationGet(const Document& doc, const Json& args) {
    const Project& p = doc.project();
    const OperationIn in = findOperationArg(p, args.at("operation"), "operation.get", "/operation");
    const Operation& op = *in.op;
    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    Json j{{"id", op.id.toString()},  {"name", op.name},
           {"type", op.type},         {"strategy", info ? info->label : std::string()},
           {"setup", in.setup->name}, {"enabled", op.enabled}};
    if (!op.comment.empty()) {
        j["comment"] = op.comment;
    }
    const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
    const tooling::CuttingPreset* preset = nullptr;
    if (tool) {
        j["tool"] = Json{{"id", tool->id.toString()},
                         {"number", tool->number},
                         {"name", tool->name},
                         {"label", toolLabel(*tool)}};
        if (op.presetId) {
            const auto it =
                std::find_if(tool->presets.begin(), tool->presets.end(),
                             [&](const tooling::CuttingPreset& c) { return c.id == *op.presetId; });
            preset = it == tool->presets.end() ? nullptr : &*it;
        }
        if (preset) {
            const FeedsKind kind = feedsKind(*tool, op);
            j["preset"] = presetJson(*preset, kind, op);
            j["preset_overrides"] = overridesJson(op.presetOverrides, kind, op);
            if (auto derived = derivedJson(*tool, kind, op.presetOverrides.appliedTo(*preset))) {
                j["derived"] = std::move(*derived);
            }
            // The operation's coolant, as its setup's machine calls it (DL-0116).
            const tooling::CoolantSet coolant = op.presetOverrides.appliedTo(*preset).coolant;
            Json c{{"coolant", tooling::toString(coolant)}};
            if (const machine::Machine* m = findMachineFor(p, *in.setup)) {
                c["name"] = m->coolantName(coolant);
                c["on_machine"] = m->hasCoolant(coolant);
            }
            j["coolant"] = std::move(c);
        } else {
            j["preset"] = nullptr;
        }
    } else {
        j["tool"] = nullptr;
    }
    j["parameters"] = parametersJson(op, tool, preset);
    j["heights"] = heightsJson(doc, *in.setup, op);
    if (usesAxialLimits(op.type)) {
        j["limits"] = limitsJson(doc, *in.setup, op);
    }
    Json geometry = Json::array();
    for (const ShapeRef& ref : op.geometry) {
        geometry.push_back(shapeRefJson(doc, ref));
    }
    j["geometry"] = geometry;
    if (op.startPoint) {
        j["start_point"] = shapeRefJson(doc, *op.startPoint);
    }
    // Formulas (issue #191): each with the value it gives the field, as the field shows it.
    if (!op.formulas.empty()) {
        Json formulas = Json::array();
        for (const auto& [key, text] : op.formulas) {
            Json f{{"field", key}, {"formula", text}};
            if (const auto field = findOperationField(p, op, key)) {
                f["label"] = field->label;
                if (const auto value = operationFieldValue(p, op, *field)) {
                    f["value"] = num(*value);
                }
                f["unit"] = tooling::quantityUnit(field->quantity, p.displayUnit);
            }
            formulas.push_back(std::move(f));
        }
        j["formulas"] = std::move(formulas);
    }
    // What cannot be evaluated (also of its preset's formulas): generation refuses it.
    const std::vector<tooling::FormulaProblem> problems =
        operationFormulaProblems(p, op, true, formulaGeometry(doc));
    if (!problems.empty()) {
        Json list = Json::array();
        for (const tooling::FormulaProblem& problem : problems) {
            list.push_back(problem.text());
        }
        j["formula_problems"] = std::move(list);
    }
    return j;
}

Json modelFaces(const Document& doc, const Json& args) {
    return subShapes(doc, args, cad::SubShapeType::Face, "model.faces");
}

Json modelEdges(const Document& doc, const Json& args) {
    return subShapes(doc, args, cad::SubShapeType::Edge, "model.edges");
}

Json modelHoles(const Document& doc, const Json& args) {
    constexpr std::string_view command = "model.holes";
    const Project& p = doc.project();
    const Setup* setup = nullptr;
    const Operation* op = nullptr;
    if (args.contains("operation")) {
        const OperationIn in = findOperationArg(p, args.at("operation"), command, "/operation");
        setup = in.setup;
        op = in.op;
    } else {
        setup = &findSetupArg(p, args.at("setup"), command, "/setup");
    }
    // The operation's own tool orientation, if it has one, gives the tool axis.
    const Setup frame = op ? operationSetup(*setup, *op) : *setup;
    const ModelEntry* entry = nullptr;
    if (args.contains("model")) {
        entry = &findModelArg(p, args.at("model"), command, "/model");
    } else if (setup->modelId) {
        entry = p.findModel(*setup->modelId);
    }
    if (!entry) {
        refuse(command, "/model",
               fmt::format("setup '{}' has no part: name the model", setup->name));
    }
    const cad::Model& model = loadedModel(doc, *entry, command);
    const Transform3 toFrame = modelToWcs(*entry, frame);
    const Vec3 axisInModel = toFrame.linear().transpose() * Vec3::UnitZ();
    const bool bosses =
        args.contains("bosses") ? args.at("bosses").get<bool>() : (op ? picksBosses(*op) : false);
    Json holes = Json::array();
    for (const cad::Hole& h : holesAlongToolAxis(model, axisInModel, bosses)) {
        if (h.faces.empty()) {
            continue;
        }
        Json faces = Json::array();
        for (const int f : h.faces) {
            faces.push_back(geometryId(p, *entry, GeometryKind::Face, f));
        }
        const Vec3 entryPoint = toFrame * h.entry;
        Json j{{"id", geometryId(p, *entry, GeometryKind::Hole, h.faces.front())},
               {"entry", vec(entryPoint)},
               {"top_z", num(entryPoint.z())},
               {"direction", vec(toFrame.linear() * h.direction)},
               {"diameter", num(h.diameter)},
               {"depth", num(h.depth)},
               {"bottom", holeBottomName(h.bottom)},
               {"faces", faces}};
        if (h.bottom == cad::HoleBottom::Cone) {
            j["tip_angle_deg"] = num(h.tipAngle * kRadToDeg);
        }
        holes.push_back(j);
    }
    return Json{{"model", modelRefName(p, *entry)},
                {"revision", modelRevision(*entry)},
                {"setup", setup->name},
                {"frame", op ? "operation" : "setup"},
                {"bosses", bosses},
                {"holes", holes}};
}

} // namespace ocam::document::commands::queries
