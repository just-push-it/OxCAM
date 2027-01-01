// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/ProjectIo.hpp"

#include "ocam/document/Folders.hpp"
#include "ocam/document/Formulas.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/Inspection.hpp"
#include "ocam/document/LatheFitting.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Snippets.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Sha256.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/strategies/Strategies.hpp>
#include <ocam/strategies/Turning.hpp>

#include <fmt/format.h>
#include <miniz.h>

#include <algorithm>
#include <map>
#include <memory>
#include <regex>
#include <utility>

namespace ocam::embedded {
extern const std::string_view projectSchemaV16;
}

namespace ocam::document {
namespace {

// Refuse archive entries above this size (guards against decompression bombs).
constexpr mz_uint64 kMaxEntryBytes = 4ULL * 1024 * 1024 * 1024;

Json vec(const Vec3& v) {
    return Json::array({v.x(), v.y(), v.z()});
}

Vec3 vecFrom(const Json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

/// One of the six axes as written ("+x" ... "-z"); a setup's workholding up is one of them.
constexpr const char* kAxisNames[] = {"+x", "-x", "+y", "-y", "+z", "-z"};

std::string axisText(const Vec3& axis) {
    const int i = modelAxisIndex(axis);
    if (i < 0) {
        throw Error(ErrorCode::InvalidArgument,
                    "a setup's workholding up must lie along a WCS axis to be saved");
    }
    return kAxisNames[i];
}

Vec3 axisFromText(const std::string& text) {
    for (int i = 0; i < 6; ++i) {
        if (text == kAxisNames[i]) {
            return modelAxis(i);
        }
    }
    throw Error(ErrorCode::Parse, fmt::format("unknown axis '{}'", text));
}

Json frameJson(const Frame& f) {
    return {{"origin", vec(f.origin)}, {"x_axis", vec(f.xAxis)}, {"z_axis", vec(f.zAxis)}};
}

Frame frameFrom(const Json& j) {
    return {vecFrom(j.at("origin")), vecFrom(j.at("x_axis")), vecFrom(j.at("z_axis"))};
}

Uuid uuidFrom(const Json& j) {
    const auto id = Uuid::parse(j.get<std::string>());
    if (!id) {
        throw Error(ErrorCode::Parse, "invalid UUID: " + j.get<std::string>());
    }
    return *id;
}

Json stockJson(const Stock& s) {
    Json j{{"shape", std::string(toString(s.kind))}};
    if (s.kind == StockKind::FromSetup) {
        if (s.sourceSetup) {
            j["source_setup"] = s.sourceSetup->toString();
        }
        if (s.workholdingFromSource) {
            j["workholding_from_source"] = true;
        }
        return j;
    }
    if (s.kind == StockKind::Model) {
        if (s.model) {
            j["model"] = s.model->toString();
        }
        return j;
    }
    j["size"] = std::string(toString(s.size));
    j["box_size"] = vec(s.boxSize);
    j["axis"] = std::string(1, static_cast<char>('x' + std::clamp(s.axis, 0, 2)));
    if (s.kind == StockKind::Hex) {
        j["flats"] = std::string(1, static_cast<char>('x' + std::clamp(s.flats, 0, 2)));
    }
    j["diameter"] = s.diameter;
    j["length"] = s.length;
    j["inner_diameter"] = s.innerDiameter;
    j["offset_side"] = s.offsetSide;
    j["offset_top"] = s.offsetTop;
    j["offset_bottom"] = s.offsetBottom;
    j["round_to"] = s.roundTo;
    Json position = Json::array();
    for (const StockPosition& at : s.position) {
        position.push_back({{"side", std::string(toString(at.side))}, {"offset", at.offset}});
    }
    j["position"] = std::move(position);
    if (s.kind == StockKind::Box && s.prepared) {
        j["prepared"] = true;
    }
    if (s.boxCorners) {
        j["box_min"] = vec((*s.boxCorners)[0]);
        j["box_max"] = vec((*s.boxCorners)[1]);
    }
    if (s.cylinderPlacement) {
        j["cylinder_base"] = vec((*s.cylinderPlacement)[0]);
        j["cylinder_axis"] = vec((*s.cylinderPlacement)[1]);
    }
    return j;
}

Stock stockFrom(const Json& j) {
    Stock s;
    auto v3 = [&](const char* key, const Vec3& def) {
        return j.contains(key) ? vecFrom(j.at(key)) : def;
    };
    s.offsetSide = j.value("offset_side", s.offsetSide);
    s.offsetTop = j.value("offset_top", s.offsetTop);
    s.offsetBottom = j.value("offset_bottom", s.offsetBottom);
    s.roundTo = j.value("round_to", s.roundTo);
    if (j.contains("source_setup")) {
        s.sourceSetup = uuidFrom(j.at("source_setup"));
    }
    s.workholdingFromSource = j.value("workholding_from_source", false);
    if (j.contains("model")) {
        s.model = uuidFrom(j.at("model"));
    }
    s.prepared = j.value("prepared", false);
    if (j.contains("shape")) {
        s.kind = parseStockKind(j.at("shape").get<std::string>()).value();
        if (j.contains("size")) {
            s.size = parseStockSize(j.at("size").get<std::string>()).value();
        }
        s.axis = j.value("axis", std::string("z")).at(0) - 'x';
        s.flats = j.value("flats", std::string("y")).at(0) - 'x';
        s.boxSize = v3("box_size", s.boxSize);
        s.diameter = j.value("diameter", s.diameter);
        s.length = j.value("length", s.length);
        s.innerDiameter = j.value("inner_diameter", s.innerDiameter);
        if (const auto position = j.find("position"); position != j.end()) {
            for (std::size_t a = 0; a < 3; ++a) {
                const Json& at = position->at(a);
                const std::string side = at.at("side").get<std::string>();
                const auto parsed = parseStockSide(side);
                if (!parsed) {
                    throw Error(ErrorCode::Parse, "unknown stock side: " + side);
                }
                s.position[a] = {*parsed, at.at("offset").get<double>()};
            }
        }
        if (j.contains("box_min") && j.contains("box_max")) {
            s.boxCorners = {vecFrom(j.at("box_min")), vecFrom(j.at("box_max"))};
        }
        if (j.contains("cylinder_base") && j.contains("cylinder_axis")) {
            s.cylinderPlacement = {vecFrom(j.at("cylinder_base")), vecFrom(j.at("cylinder_axis"))};
        }
        return s;
    }
    // Files of earlier versions: one 'kind' for the shape and the size (the same stock).
    const std::string kind = j.at("kind").get<std::string>();
    if (kind == "offset_from_model") {
        s.kind = StockKind::Box;
        s.size = StockSize::OffsetFromPart;
    } else if (kind == "box") {
        s.kind = StockKind::Box;
        s.size = StockSize::Fixed;
        s.boxSize = v3("box_size", s.boxSize);
        // Moved from centred ("Base X/Y/Z"): the same position from the centre.
        const Vec3 shift = v3("box_shift", Vec3::Zero());
        for (int a = 0; a < 3; ++a) {
            s.position[static_cast<std::size_t>(a)] = {StockSide::Centre, shift[a]};
        }
        if (!(s.boxSize.array() > 0.0).any()) {
            s.boxCorners = {v3("box_min", Vec3::Zero()), v3("box_max", Vec3::Zero())};
        }
    } else if (kind == "cylinder") {
        s.kind = StockKind::Cylinder;
        s.size = StockSize::Fixed;
        s.diameter = j.value("cylinder_diameter", s.diameter);
        s.length = j.value("cylinder_length", s.length);
        s.cylinderPlacement = {v3("cylinder_base", Vec3::Zero()),
                               v3("cylinder_axis", Vec3::UnitZ())};
    } else if (kind == "from_setup") {
        s.kind = StockKind::FromSetup;
    } else {
        throw Error(ErrorCode::Parse, "unknown stock kind: " + kind);
    }
    return s;
}

Json axesJson(const Mat3& m) {
    return Json::array({vec(m.col(0)), vec(m.col(1)), vec(m.col(2))});
}

Mat3 axesFrom(const Json& j) {
    Mat3 m;
    for (int k = 0; k < 3; ++k) {
        m.col(k) = vecFrom(j.at(static_cast<std::size_t>(k)));
    }
    return m;
}

void boxInto(Json& j, const geom3d::Aabb3& box) {
    j["min"] = vec(box.min);
    j["max"] = vec(box.max);
}

geom3d::Aabb3 boxFrom(const Json& j) {
    geom3d::Aabb3 box;
    box.min = vecFrom(j.at("min"));
    box.max = vecFrom(j.at("max"));
    return box;
}

constexpr std::pair<StockShape::Kind, const char*> kStockShapes[] = {
    {StockShape::Kind::Box, "box"},
    {StockShape::Kind::Cylinder, "cylinder"},
    {StockShape::Kind::Hex, "hex"},
    {StockShape::Kind::Model, "model"},
};

Json workedOutJson(const WorkedOutStock& w) {
    Json j = Json::object();
    if (const auto& s = w.shape) {
        for (const auto& [kind, name] : kStockShapes) {
            if (kind == s->kind) {
                j["shape"] = name;
            }
        }
        if (s->kind == StockShape::Kind::Box || s->kind == StockShape::Kind::Model) {
            boxInto(j, s->box);
            j["axes"] = axesJson(s->axes);
            if (s->model) {
                j["model"] = s->model->toString();
            }
        } else {
            j["base"] = vec(s->base);
            j["axis"] = vec(s->axis);
            j["diameter"] = s->diameter;
            j["length"] = s->length;
            if (s->kind == StockShape::Kind::Hex) {
                j["flat_normal"] = vec(s->flatNormal);
            }
            if (s->innerDiameter != 0.0) {
                j["inner_diameter"] = s->innerDiameter;
            }
        }
    }
    if (!w.earlier.empty()) {
        Json boxes = Json::array();
        for (const EarlierBox& e : w.earlier) {
            Json b{{"model", e.model.toString()}, {"axes", axesJson(e.axes)}};
            boxInto(b, e.box);
            boxes.push_back(std::move(b));
        }
        j["earlier_boxes"] = std::move(boxes);
    }
    return j;
}

WorkedOutStock workedOutFrom(const Json& j) {
    WorkedOutStock w;
    if (j.contains("shape")) {
        StockShape s;
        const std::string shape = j.at("shape").get<std::string>();
        for (const auto& [kind, name] : kStockShapes) {
            if (shape == name) {
                s.kind = kind;
            }
        }
        if (s.kind == StockShape::Kind::Box || s.kind == StockShape::Kind::Model) {
            s.box = boxFrom(j);
            s.axes = axesFrom(j.at("axes"));
            if (j.contains("model")) {
                s.model = uuidFrom(j.at("model"));
            }
        } else {
            s.base = vecFrom(j.at("base"));
            s.axis = vecFrom(j.at("axis"));
            s.diameter = j.at("diameter").get<double>();
            s.length = j.at("length").get<double>();
            if (j.contains("flat_normal")) {
                s.flatNormal = vecFrom(j.at("flat_normal"));
            }
            s.innerDiameter = j.value("inner_diameter", 0.0);
            const bool hex = s.kind == StockShape::Kind::Hex;
            if (s.axis.norm() < 1e-9 || (hex && s.axis.cross(s.flatNormal).norm() < 1e-9)) {
                throw Error(
                    ErrorCode::Parse,
                    hex ? "worked_out_stock: a hex needs an axis and a flat_normal across it"
                        : "worked_out_stock: a cylinder needs an axis");
            }
        }
        w.shape = s;
    }
    for (const Json& b : j.value("earlier_boxes", Json::array())) {
        w.earlier.push_back({uuidFrom(b.at("model")), axesFrom(b.at("axes")), boxFrom(b)});
    }
    return w;
}

Json shapeRefJson(const ShapeRef& r) {
    Json j{{"model", r.modelId.toString()},
           {"type", r.type == cad::SubShapeType::Face   ? "face"
                    : r.type == cad::SubShapeType::Edge ? "edge"
                                                        : "vertex"},
           {"index", r.index},
           {"signature",
            {{"centroid", vec(r.signature.centroid)},
             {"direction", vec(r.signature.direction)},
             {"measure", r.signature.measure}}}};
    if (r.side != GeometrySide::Default) {
        j["side"] = r.side == GeometrySide::Outside  ? "outside"
                    : r.side == GeometrySide::Inside ? "inside"
                    : r.side == GeometrySide::Left   ? "left"
                                                     : "right";
    }
    if (r.contour > 0) {
        j["contour"] = r.contour;
    }
    if (r.reverse) {
        j["reverse"] = true;
    }
    if (r.extendStart > 0.0) {
        j["extend_start"] = r.extendStart;
    }
    if (r.extendEnd > 0.0) {
        j["extend_end"] = r.extendEnd;
    }
    return j;
}

ShapeRef shapeRefFrom(const Json& j) {
    ShapeRef r;
    r.modelId = uuidFrom(j.at("model"));
    const std::string type = j.at("type").get<std::string>();
    r.type = type == "edge"     ? cad::SubShapeType::Edge
             : type == "vertex" ? cad::SubShapeType::Vertex
                                : cad::SubShapeType::Face;
    r.index = j.at("index").get<int>();
    const Json& sig = j.at("signature");
    r.signature.centroid = vecFrom(sig.at("centroid"));
    r.signature.direction = vecFrom(sig.at("direction"));
    r.signature.measure = sig.at("measure").get<double>();
    const std::string side = j.value("side", "");
    r.side = side == "outside"  ? GeometrySide::Outside
             : side == "inside" ? GeometrySide::Inside
             : side == "left"   ? GeometrySide::Left
             : side == "right"  ? GeometrySide::Right
                                : GeometrySide::Default;
    r.contour = j.value("contour", 0);
    r.reverse = j.value("reverse", false);
    r.extendStart = j.value("extend_start", 0.0);
    r.extendEnd = j.value("extend_end", 0.0);
    return r;
}

Json patternDirectionJson(const PatternDirection& d) {
    Json j{{"axis", std::string(toString(d.axis))}, {"count", d.count}, {"spacing", d.spacing}};
    if (d.shape) {
        j["shape"] = shapeRefJson(*d.shape);
    }
    if (d.flip) {
        j["flip"] = true;
    }
    if (d.spacingIs != PatternSpacing::Between) {
        j["spacing_is"] = std::string(toString(d.spacingIs));
    }
    return j;
}

PatternDirection patternDirectionFrom(const Json& j) {
    PatternDirection d;
    d.axis = parsePatternAxis(j.at("axis").get<std::string>()).value();
    if (j.contains("shape")) {
        d.shape = shapeRefFrom(j.at("shape"));
    }
    d.flip = j.value("flip", false);
    d.count = j.at("count").get<int>();
    d.spacing = j.at("spacing").get<double>();
    d.spacingIs = parsePatternSpacing(j.value("spacing_is", "between")).value();
    return d;
}

} // namespace

Json patternToJson(const OperationPattern& p) {
    Json j{{"type", std::string(toString(p.kind))}};
    if (p.kind == PatternKind::Linear) {
        j["direction1"] = patternDirectionJson(p.first);
        if (p.second) {
            j["direction2"] = patternDirectionJson(*p.second);
        }
    } else {
        j["axis"] = std::string(toString(p.axis));
        if (p.axis == CircularAxis::SetupZ) {
            j["centre"] = vec(p.centre);
        }
        if (p.axisShape) {
            j["shape"] = shapeRefJson(*p.axisShape);
        }
        j["count"] = p.count;
        j["angle"] = p.angle;
        j["equal_spacing"] = p.equalSpacing;
        j["clockwise"] = p.clockwise;
    }
    if (!p.skip.empty()) {
        j["skip"] = p.skip;
    }
    j["order"] = std::string(toString(p.order));
    return j;
}

OperationPattern patternFromJson(const Json& j) {
    OperationPattern p;
    const auto kind = parsePatternKind(j.at("type").get<std::string>());
    if (!kind) {
        throw Error(ErrorCode::Parse, "unknown pattern type: " + j.at("type").dump());
    }
    p.kind = *kind;
    if (p.kind == PatternKind::Linear) {
        p.first = patternDirectionFrom(j.at("direction1"));
        if (j.contains("direction2")) {
            p.second = patternDirectionFrom(j.at("direction2"));
        }
    } else {
        p.axis = parseCircularAxis(j.value("axis", "z")).value();
        if (j.contains("centre")) {
            p.centre = vecFrom(j.at("centre"));
        }
        if (j.contains("shape")) {
            p.axisShape = shapeRefFrom(j.at("shape"));
        }
        p.count = j.at("count").get<int>();
        p.angle = j.value("angle", 360.0);
        p.equalSpacing = j.value("equal_spacing", true);
        p.clockwise = j.value("clockwise", false);
    }
    p.skip = j.value("skip", std::vector<int>{});
    p.order = parsePatternOrder(j.value("order", "by_operation")).value();
    return p;
}

namespace {

/// Whether operations of `type` have the 2D "multiple_step_downs" flag.
bool hasStepDownsFlag(const std::string& type) {
    const strategies::StrategyInfo* info = strategies::findStrategy(type);
    return info && info->find(strategies::kMultipleStepDownsKey);
}

/// Whether operations of `type` had their machining boundary default to the selected faces
/// (3D finishing, until #141); it is none now.
bool hadFacesBoundary(const std::string& type) {
    return type == "parallel3d" || type == "waterline3d" || type == "contour3d" ||
           type == "flat3d" || type == "pencil3d" || type == "steep_shallow3d";
}

Json operationJson(const Operation& op) {
    Json geometry = Json::array();
    for (const auto& r : op.geometry) {
        geometry.push_back(shapeRefJson(r));
    }
    Json parameters = op.parameters;
    // Written even while unset (off): a file without it is older, where these always stepped
    // down (adoptStepDowns).
    const std::string stepDowns(strategies::kMultipleStepDownsKey);
    if (hasStepDownsFlag(op.type) && parameters.is_object() && !parameters.contains(stepDowns)) {
        parameters[stepDowns] = false;
    }
    // Written even while unset (none): a file without it is older, where the boundary was the
    // selected faces (adoptFaceBoundaries).
    const std::string boundary(strategies::kBoundaryKey);
    if (hadFacesBoundary(op.type) && parameters.is_object() && !parameters.contains(boundary)) {
        parameters[boundary] = "none";
    }
    // Written even while unset (its ParamDef's default): a turning file without it is older,
    // where a constant rpm came from the cutting speed (earlierSpindleSpeeds, at open).
    if (op.type.rfind("turn_", 0) == 0 && parameters.is_object() &&
        !parameters.contains("spindle_rpm")) {
        if (const strategies::StrategyInfo* info = strategies::findStrategy(op.type)) {
            if (const strategies::ParamDef* rpm = info->find("spindle_rpm")) {
                parameters["spindle_rpm"] = static_cast<int>(rpm->defaultValue);
            }
        }
    }
    Json j{{"id", op.id.toString()},
           {"name", op.name},
           {"type", op.type},
           {"enabled", op.enabled},
           {"geometry", std::move(geometry)},
           {"parameters", std::move(parameters)},
           {"comment", op.comment}};
    if (op.folder) {
        j["folder"] = op.folder->toString();
    }
    if (op.toolId) {
        j["tool"] = op.toolId->toString();
    }
    if (op.presetId) {
        j["preset"] = op.presetId->toString();
    }
    if (!op.heights.isDefault()) {
        Json heights = Json::object();
        const std::pair<const char*, const HeightSetting*> all[] = {
            {"clearance", &op.heights.clearance},
            {"retract", &op.heights.retract},
            {"feed", &op.heights.feed},
            {"top", &op.heights.top},
            {"bottom", &op.heights.bottom}};
        for (const auto& [key, h] : all) {
            if (!h->isDefault()) {
                heights[key] =
                    Json{{"from", std::string(toString(h->from))}, {"offset", h->offset}};
                if (h->shape) {
                    heights[key]["shape"] = shapeRefJson(*h->shape);
                }
            }
        }
        j["heights"] = std::move(heights);
    }
    if (!op.limits.isDefault()) {
        Json limits = Json::object();
        for (const auto& [key, l] :
             {std::pair<const char*, const LimitSetting*>{"front", &op.limits.front},
              {"back", &op.limits.back}}) {
            limits[key] = Json{{"from", std::string(toString(l->from))},
                               {"offset", l->offset},
                               {"end", std::string(toString(l->end))}};
            if (l->shape) {
                limits[key]["shape"] = shapeRefJson(*l->shape);
            }
        }
        j["limits"] = std::move(limits);
    }
    if (op.startPoint) {
        j["start_point"] = shapeRefJson(*op.startPoint);
    }
    if (op.orientation) {
        j["tool_orientation"] = Json{{"frame", frameJson(op.orientation->frame())},
                                     {"work_offset", op.orientation->workOffset}};
    }
    if (op.boundarySketch) {
        j["boundary_sketch"] = op.boundarySketch->toString();
    }
    if (!op.presetOverrides.empty()) {
        Json o = Json::object();
        const PresetOverrides& po = op.presetOverrides;
        const std::pair<const char*, const std::optional<double>*> all[] = {
            {"surface_speed", &po.surfaceSpeed},
            {"feed_per_tooth", &po.feedPerTooth},
            {"axial_depth", &po.axialDepth},
            {"radial_depth", &po.radialDepth},
            {"plunge_feed", &po.plungeFeed},
            {"ramp_feed", &po.rampFeed},
            {"lead_feed", &po.leadFeed},
            {"link_feed", &po.linkFeed},
            {"part_off_end_feed", &po.partOffEndFeed},
            {"lead_feed_per_rev", &po.leadFeedPerRev},
            {"pull_feed", &po.pullFeed}};
        for (const auto& [key, v] : all) {
            if (*v) {
                o[key] = **v;
            }
        }
        if (po.coolant) {
            o["coolant"] = tooling::coolantJson(*po.coolant);
        }
        j["preset_overrides"] = std::move(o);
    }
    if (!op.formulas.empty()) {
        j["formulas"] = op.formulas;
    }
    return j;
}

Operation operationFrom(const Json& j) {
    Operation op;
    op.id = uuidFrom(j.at("id"));
    op.name = j.value("name", "");
    op.type = j.at("type").get<std::string>();
    op.enabled = j.value("enabled", true);
    if (j.contains("folder")) {
        op.folder = uuidFrom(j.at("folder"));
    }
    if (j.contains("tool")) {
        op.toolId = uuidFrom(j.at("tool"));
    }
    if (j.contains("preset")) {
        op.presetId = uuidFrom(j.at("preset"));
    }
    for (const Json& r : j.value("geometry", Json::array())) {
        op.geometry.push_back(shapeRefFrom(r));
    }
    op.parameters = j.value("parameters", Json::object());
    if (j.contains("heights")) {
        const Json& h = j.at("heights");
        const std::pair<const char*, HeightSetting*> all[] = {{"clearance", &op.heights.clearance},
                                                              {"retract", &op.heights.retract},
                                                              {"feed", &op.heights.feed},
                                                              {"top", &op.heights.top},
                                                              {"bottom", &op.heights.bottom}};
        for (const auto& [key, setting] : all) {
            if (h.contains(key)) {
                const Json& v = h.at(key);
                setting->from =
                    parseHeightRef(v.at("from").get<std::string>()).value_or(HeightRef::Default);
                setting->offset = v.value("offset", 0.0);
                if (v.contains("shape")) {
                    setting->shape = shapeRefFrom(v.at("shape"));
                }
            }
        }
    }
    if (j.contains("limits")) {
        // Files without them, or without one of them, have the part's ends, open (DL-0108).
        const Json& l = j.at("limits");
        for (const auto& [key, setting] :
             {std::pair<const char*, LimitSetting*>{"front", &op.limits.front},
              {"back", &op.limits.back}}) {
            if (!l.contains(key)) {
                continue;
            }
            const Json& v = l.at(key);
            if (const auto from = parseLimitRef(v.value("from", std::string()))) {
                setting->from = *from;
            }
            setting->offset = v.value("offset", 0.0);
            setting->end = parseLimitEnd(v.value("end", std::string())).value_or(LimitEnd::Open);
            if (v.contains("shape")) {
                setting->shape = shapeRefFrom(v.at("shape"));
            }
        }
    }
    if (j.contains("start_point")) {
        op.startPoint = shapeRefFrom(j.at("start_point"));
    }
    if (j.contains("tool_orientation")) {
        const Json& o = j.at("tool_orientation");
        // A rotation of the setup's WCS only (DL-0105): the origin of earlier files is dropped.
        const Frame f = frameFrom(o.at("frame"));
        op.orientation = ToolOrientation{f.xAxis, f.zAxis, o.value("work_offset", 0)};
    }
    if (j.contains("boundary_sketch")) {
        op.boundarySketch = uuidFrom(j.at("boundary_sketch"));
    }
    if (j.contains("preset_overrides")) {
        const Json& o = j.at("preset_overrides");
        PresetOverrides& po = op.presetOverrides;
        const std::pair<const char*, std::optional<double>*> all[] = {
            {"surface_speed", &po.surfaceSpeed},
            {"feed_per_tooth", &po.feedPerTooth},
            {"axial_depth", &po.axialDepth},
            {"radial_depth", &po.radialDepth},
            {"plunge_feed", &po.plungeFeed},
            {"ramp_feed", &po.rampFeed},
            {"lead_feed", &po.leadFeed},
            {"link_feed", &po.linkFeed},
            {"part_off_end_feed", &po.partOffEndFeed},
            {"lead_feed_per_rev", &po.leadFeedPerRev},
            {"pull_feed", &po.pullFeed}};
        for (const auto& [key, v] : all) {
            if (o.contains(key)) {
                *v = o.at(key).get<double>();
            }
        }
        if (const auto it = o.find("coolant"); it != o.end()) {
            // The schema allows only tooling::coolantJson's form.
            po.coolant = tooling::coolantFromJson(*it);
        }
    }
    op.comment = j.value("comment", "");
    if (j.contains("formulas")) {
        op.formulas = j.at("formulas").get<std::map<std::string, std::string>>();
    }
    return op;
}

Json axisPickJson(const AxisPick& a) {
    Json j{{"label", a.label}, {"direction", vec(a.direction)}, {"flip", a.flip}};
    if (a.shape) {
        j["shape"] = shapeRefJson(*a.shape);
    }
    if (a.current) {
        j["current"] = true;
    }
    return j;
}

AxisPick axisPickFrom(const Json& j) {
    AxisPick a;
    a.label = j.value("label", "");
    a.direction = vecFrom(j.at("direction"));
    a.flip = j.value("flip", false);
    a.current = j.value("current", false);
    if (j.contains("shape")) {
        a.shape = shapeRefFrom(j.at("shape"));
    }
    return a;
}

constexpr std::pair<OriginFrom, const char*> kOriginFrom[] = {
    {OriginFrom::StockBox, "stock_box"},
    {OriginFrom::PartBox, "part_box"},
    {OriginFrom::FixtureBox, "fixture_box"},
    {OriginFrom::Point, "point"},
};

Json orientationJson(const WcsOrientation& o) {
    Json oj{{"mode", o.mode == OrientationMode::XZ   ? "xz"
                     : o.mode == OrientationMode::YZ ? "yz"
                                                     : "part"}};
    if (o.first) {
        oj["first"] = axisPickJson(*o.first);
    }
    if (o.z) {
        oj["z"] = axisPickJson(*o.z);
    }
    return oj;
}

WcsOrientation orientationFrom(const Json& oj) {
    WcsOrientation o;
    const std::string mode = oj.value("mode", "part");
    o.mode = mode == "xz"   ? OrientationMode::XZ
             : mode == "yz" ? OrientationMode::YZ
                            : OrientationMode::Default;
    if (oj.contains("first")) {
        o.first = axisPickFrom(oj.at("first"));
    }
    if (oj.contains("z")) {
        o.z = axisPickFrom(oj.at("z"));
    }
    return o;
}

Json setupJson(const Setup& s) {
    Json ops = Json::array();
    for (const auto& op : s.operations) {
        ops.push_back(operationJson(op));
    }
    Json j{{"id", s.id.toString()},
           {"name", s.name},
           {"wcs", frameJson(s.wcs)},
           {"work_offset", s.workOffset},
           {"stock", stockJson(s.stock)},
           {"clearance_height", s.clearanceHeight},
           {"retract_height", s.retractHeight},
           {"machine", s.machine},
           {"operations", std::move(ops)}};
    if (!s.folders.empty()) {
        // Left out without folders: such a setup is written as before them (#194).
        Json folders = Json::array();
        for (const OperationFolder& f : s.folders) {
            Json fj{{"id", f.id.toString()}, {"name", f.name}};
            if (f.parent) {
                fj["parent"] = f.parent->toString();
            }
            if (f.before) {
                fj["before"] = f.before->toString();
            }
            if (f.pattern) {
                fj["pattern"] = patternToJson(*f.pattern);
            }
            folders.push_back(std::move(fj));
        }
        j["folders"] = std::move(folders);
    }
    if (s.workedOut) {
        j["worked_out_stock"] = workedOutJson(*s.workedOut);
    }
    if (const auto& o = s.orientation) {
        j["orientation"] = orientationJson(*o);
    }
    if (const auto& a = s.stockAxes) {
        Json aj{{"x", vec(a->x)}, {"z", vec(a->z)}};
        if (a->from) {
            aj["from"] = orientationJson(*a->from);
        }
        j["stock_axes"] = std::move(aj);
    }
    if (const auto& o = s.originFrom) {
        const char* from = "stock_box";
        for (const auto& [value, name] : kOriginFrom) {
            if (value == o->from) {
                from = name;
            }
        }
        Json oj{{"from", from},
                {"box", Json::array({o->box[0], o->box[1], o->box[2]})},
                {"offset", vec(o->offset)}};
        if (o->point) {
            oj["point"] = shapeRefJson(*o->point);
        }
        if (o->workholdingPoint) {
            oj["workholding_point"] = toJson(*o->workholdingPoint);
        }
        if (!o->label.empty()) {
            oj["label"] = o->label;
        }
        j["origin_from"] = std::move(oj);
    }
    if (s.modelId) {
        j["model"] = s.modelId->toString();
    }
    if (!s.fixtures.empty()) {
        Json fixtures = Json::array();
        for (const Uuid& f : s.fixtures) {
            fixtures.push_back(f.toString());
        }
        j["fixtures"] = std::move(fixtures);
    }
    // Without fixtures too when it is not the default or has a formula: formulas read it
    // (DL-0126). A file of a setup without either stays as it was.
    if (hasFixtures(s) || s.fixtureClearance != Setup{}.fixtureClearance ||
        s.formulas.contains("fixture_clearance")) {
        j["fixture_clearance"] = s.fixtureClearance;
    }
    if (const auto& t = s.tailstock) {
        j["tailstock"] = {{"tip_z", t->tipZ},
                          {"centre_diameter", t->centreDiameter},
                          {"centre_angle_deg", radToDeg(t->centreAngle)},
                          {"quill_diameter", t->quillDiameter},
                          {"quill_length", t->quillLength}};
        if (t->centre) {
            j["tailstock"]["centre"] = t->centre->toString();
        }
    }
    if (const auto& r = s.steadyRest) {
        j["steady_rest"] = {{"z", r->z},
                            {"width", r->width},
                            {"grip_diameter", r->gripDiameter},
                            {"outer_diameter", r->outerDiameter}};
    }
    if (!s.turret.empty()) {
        Json turret = Json::array();
        for (const TurretEntry& e : s.turret) {
            Json entry{{"tool", e.tool.toString()}};
            if (e.across) {
                entry["across"] = *e.across;
            }
            if (e.tip) {
                entry["tip"] = {e.tip->x(), e.tip->y()};
            }
            if (e.overhang) {
                entry["overhang"] = *e.overhang;
            }
            turret.push_back(std::move(entry));
        }
        j["turret"] = std::move(turret);
    }
    if (!s.turretBlocks.empty()) {
        Json blocks = Json::array();
        for (const StationBlock& b : s.turretBlocks) {
            blocks.push_back({{"station", b.station}, {"block", b.block.toString()}});
        }
        j["turret_blocks"] = std::move(blocks);
    }
    if (const auto& w = s.workholding) {
        Json wj{{"template", w->templateId.toString()},
                {"jaws", w->jaws == JawSetting::OnStock ? "stock" : "opening"},
                {"opening", w->opening},
                {"rotation", w->rotation},
                {"shift", w->shift}};
        if (!w->holding.empty()) {
            wj["holding"] = w->holding;
        }
        if (w->gripDepth) {
            wj["grip_depth"] = *w->gripDepth;
        }
        if (w->parallelHeight) {
            wj["parallel_height"] = *w->parallelHeight;
        }
        if (w->parallelThickness > 0.0) {
            wj["parallel_thickness"] = w->parallelThickness;
        }
        if (const auto& soft = w->softJaws) {
            Json sj{{"gap", soft->gap}};
            if (soft->clearance != 0.0) {
                sj["clearance"] = soft->clearance;
            }
            if (soft->relief != 0.0) {
                sj["corner_relief"] = soft->relief;
            }
            if (!soft->stops.empty()) {
                Json stops = Json::array();
                for (const SoftJawStop& r : soft->stops) {
                    stops.push_back(shapeRefJson(r));
                    if (r.keepSolid) {
                        stops.back()["keep_solid"] = true;
                    }
                }
                sj["stops"] = std::move(stops);
            }
            for (const SoftJawRelief& r : soft->reliefs) {
                Json relief = shapeRefJson(r);
                relief["size"] = r.size;
                if (r.into) {
                    relief["into"] = shapeRefJson(*r.into);
                }
                sj["reliefs"].push_back(std::move(relief));
            }
            for (const SoftJawWall& wall : soft->walls) {
                sj["walls"].push_back({{"face", shapeRefJson(wall)},
                                       {"depth", wall.depth},
                                       {"from", wall.from},
                                       {"start", vec(wall.start)}});
                if (wall.to) {
                    sj["walls"].back()["to"] = *wall.to;
                }
            }
            for (const ShapeRef& r : soft->solid) {
                sj["solid"].push_back(shapeRefJson(r));
            }
            if (soft->flat) {
                sj["moving_jaw"] = "flat";
            }
            if (soft->model) {
                sj["model"] = soft->model->toString();
            }
            if (soft->blanks) {
                sj["blanks"] = soft->blanks->toString();
            }
            if (soft->cutIn) {
                sj["cut_in"] = soft->cutIn->toString();
            }
            wj["soft_jaws"] = std::move(sj);
        }
        if (w->cutsJaws) {
            wj["cuts_jaws"] = w->cutsJaws->toString();
        }
        if (!w->up.isApprox(Vec3::UnitZ(), 1e-12)) {
            wj["up"] = axisText(w->up);
        }
        if (!w->travel.empty()) {
            Json travel = Json::object();
            for (const auto& [member, t] : w->travel) {
                travel[member] = t;
            }
            wj["travel"] = std::move(travel);
        }
        if (w->jawSet) {
            wj["jaw_set"] = w->jawSet->toString();
            if (!w->jawOption.empty()) {
                wj["jaw_option"] = w->jawOption;
            }
            wj["grip"] = w->grip == GripSide::Outside ? "od" : "id";
            if (!w->step.empty()) {
                wj["step"] = w->step;
            }
            if (w->stopOffset != 0.0) {
                wj["stop_offset"] = w->stopOffset;
            }
            if (const auto& b = w->softBore) {
                Json bj{{"clearance", b->clearance},
                        {"depth", b->depth},
                        {"clamp_diameter", b->clampDiameter}};
                if (b->diameter) {
                    bj["diameter"] = *b->diameter;
                }
                wj["soft_bore"] = std::move(bj);
            }
        }
        j["workholding"] = std::move(wj);
    }
    if (const auto& pl = s.placement) {
        Json pj{{"target", vec(pl->target)}};
        if (!pl->carrier.empty()) {
            pj["carrier"] = pl->carrier;
        }
        if (!pl->targetOn.empty()) {
            pj["target_on"] = pl->targetOn;
        }
        if (pl->workPoint) {
            pj["work_point"] = vec(*pl->workPoint);
        }
        if (!pl->workPointOn.empty()) {
            pj["work_point_on"] = pl->workPointOn;
        }
        if (pl->mountPoint != MountPoint::WcsOrigin) {
            pj["mount_point"] = std::string(toString(pl->mountPoint));
        }
        if (pl->resolvedFromWork() && pl->mountPoint != MountPoint::WorkholdingDatum) {
            pj["mount_box"] = pl->mountBox;
        }
        if (pl->seat != Vec3::Zero()) {
            pj["seat"] = vec(pl->seat);
        }
        if (pl->offset != Vec3::Zero()) {
            pj["offset"] = vec(pl->offset);
        }
        if (pl->rotation != Vec3::Zero()) {
            pj["rotation"] = vec(pl->rotation);
        }
        j["placement"] = std::move(pj);
    }
    if (s.post) {
        j["post"] = {{"id", s.post->id}, {"source", s.post->inProject ? "project" : "builtin"}};
    }
    if (!s.postOptions.empty()) {
        j["post_options"] = s.postOptions;
    }
    if (!s.formulas.empty()) {
        j["formulas"] = s.formulas;
    }
    return j;
}

Setup setupFrom(const Json& j) {
    Setup s;
    s.id = uuidFrom(j.at("id"));
    s.name = j.value("name", "");
    if (j.contains("model")) {
        s.modelId = uuidFrom(j.at("model"));
    }
    s.wcs = frameFrom(j.at("wcs"));
    if (j.contains("orientation")) {
        s.orientation = orientationFrom(j.at("orientation"));
    }
    if (j.contains("stock_axes")) {
        const Json& aj = j.at("stock_axes");
        StockAxes a;
        a.x = vecFrom(aj.at("x"));
        a.z = vecFrom(aj.at("z"));
        if (aj.contains("from")) {
            a.from = orientationFrom(aj.at("from"));
        }
        s.stockAxes = a;
    }
    if (j.contains("origin_from")) {
        const Json& oj = j.at("origin_from");
        WcsOrigin o;
        const std::string from = oj.value("from", "stock_box");
        for (const auto& [value, name] : kOriginFrom) {
            if (from == name) {
                o.from = value;
            }
        }
        if (oj.contains("box")) {
            for (std::size_t k = 0; k < 3; ++k) {
                o.box[k] = oj.at("box").at(k).get<int>();
            }
        }
        if (oj.contains("offset")) {
            o.offset = vecFrom(oj.at("offset"));
        }
        if (oj.contains("point")) {
            o.point = shapeRefFrom(oj.at("point"));
        }
        if (oj.contains("workholding_point")) {
            o.workholdingPoint = datumFromJson(oj.at("workholding_point"));
        }
        o.label = oj.value("label", "");
        s.originFrom = o;
    }
    s.workOffset = j.value("work_offset", 1);
    s.stock = stockFrom(j.at("stock"));
    if (const auto it = j.find("worked_out_stock"); it != j.end()) {
        s.workedOut = workedOutFrom(*it);
    }
    s.clearanceHeight = j.value("clearance_height", s.clearanceHeight);
    s.retractHeight = j.value("retract_height", s.retractHeight);
    s.machine = j.value("machine", "");
    for (const Json& f : j.value("fixtures", Json::array())) {
        s.fixtures.push_back(uuidFrom(f));
    }
    s.fixtureClearance = j.value("fixture_clearance", s.fixtureClearance);
    if (const auto it = j.find("tailstock"); it != j.end()) {
        LatheTailstock t;
        t.tipZ = it->value("tip_z", t.tipZ);
        t.centreDiameter = it->value("centre_diameter", t.centreDiameter);
        t.centreAngle = degToRad(it->value("centre_angle_deg", radToDeg(t.centreAngle)));
        t.quillDiameter = it->value("quill_diameter", t.quillDiameter);
        t.quillLength = it->value("quill_length", t.quillLength);
        if (const auto c = it->find("centre"); c != it->end()) {
            t.centre = uuidFrom(*c);
        }
        s.tailstock = t;
    }
    if (const auto it = j.find("steady_rest"); it != j.end()) {
        LatheSteadyRest r;
        r.z = it->value("z", r.z);
        r.width = it->value("width", r.width);
        r.gripDiameter = it->value("grip_diameter", r.gripDiameter);
        r.outerDiameter = it->value("outer_diameter", r.outerDiameter);
        s.steadyRest = r;
    }
    for (const Json& e : j.value("turret", Json::array())) {
        TurretEntry entry;
        entry.tool = uuidFrom(e.at("tool"));
        if (const auto it = e.find("across"); it != e.end()) {
            entry.across = it->get<bool>();
        }
        if (const auto it = e.find("tip"); it != e.end()) {
            entry.tip = Vec2(it->at(0).get<double>(), it->at(1).get<double>());
        }
        if (const auto it = e.find("overhang"); it != e.end()) {
            entry.overhang = it->get<double>();
        }
        s.turret.push_back(std::move(entry));
    }
    for (const Json& b : j.value("turret_blocks", Json::array())) {
        s.turretBlocks.push_back({b.at("station").get<int>(), uuidFrom(b.at("block"))});
    }
    if (j.contains("workholding")) {
        const Json& w = j.at("workholding");
        SetupWorkholding sw;
        sw.templateId = uuidFrom(w.at("template"));
        sw.jaws = w.value("jaws", "stock") == "opening" ? JawSetting::Opening : JawSetting::OnStock;
        sw.opening = w.value("opening", sw.opening);
        sw.holding = w.value("holding", "");
        if (w.contains("grip_depth")) {
            sw.gripDepth = w.at("grip_depth").get<double>();
        }
        if (w.contains("parallel_height")) {
            sw.parallelHeight = w.at("parallel_height").get<double>();
        }
        sw.parallelThickness = w.value("parallel_thickness", sw.parallelThickness);
        if (w.contains("soft_jaws")) {
            const Json& sj = w.at("soft_jaws");
            SoftJaws soft;
            soft.gap = sj.at("gap").get<double>();
            soft.clearance = sj.value("clearance", soft.clearance);
            soft.relief = sj.value("corner_relief", soft.relief);
            for (const Json& r : sj.value("stops", Json::array())) {
                soft.stops.push_back({shapeRefFrom(r), r.value("keep_solid", false)});
            }
            for (const Json& r : sj.value("reliefs", Json::array())) {
                SoftJawRelief relief{shapeRefFrom(r), r.at("size").get<double>(), {}};
                if (r.contains("into")) {
                    relief.into = shapeRefFrom(r.at("into"));
                }
                soft.reliefs.push_back(std::move(relief));
            }
            for (const Json& r : sj.value("walls", Json::array())) {
                SoftJawWall wall{shapeRefFrom(r.at("face")),
                                 r.at("depth").get<double>(),
                                 r.value("from", 0.0),
                                 {},
                                 vecFrom(r.at("start"))};
                if (r.contains("to")) {
                    wall.to = r.at("to").get<double>();
                }
                soft.walls.push_back(std::move(wall));
            }
            for (const Json& r : sj.value("solid", Json::array())) {
                soft.solid.push_back(shapeRefFrom(r));
            }
            soft.flat = sj.value("moving_jaw", "part_shape") == "flat";
            if (sj.contains("model")) {
                soft.model = uuidFrom(sj.at("model"));
            }
            if (sj.contains("blanks")) {
                soft.blanks = uuidFrom(sj.at("blanks"));
            }
            if (sj.contains("cut_in")) {
                soft.cutIn = uuidFrom(sj.at("cut_in"));
            }
            sw.softJaws = soft;
        }
        if (w.contains("cuts_jaws")) {
            sw.cutsJaws = uuidFrom(w.at("cuts_jaws"));
        }
        if (w.contains("up")) {
            sw.up = axisFromText(w.at("up").get<std::string>());
        }
        sw.rotation = w.value("rotation", sw.rotation);
        sw.shift = w.value("shift", sw.shift);
        const Json travel = w.value("travel", Json::object());
        for (const auto& [member, t] : travel.items()) {
            sw.travel[member] = t.get<double>();
        }
        if (w.contains("jaw_set")) {
            sw.jawSet = uuidFrom(w.at("jaw_set"));
            // An earlier draft's "jaw_reversed" and "serration" are not read.
            sw.jawOption = w.value("jaw_option", "");
            sw.grip = w.value("grip", "od") == "id" ? GripSide::Inside : GripSide::Outside;
            sw.step = w.value("step", "");
            sw.stopOffset = w.value("stop_offset", sw.stopOffset);
            if (w.contains("soft_bore")) {
                const Json& b = w.at("soft_bore");
                SoftBore bore;
                if (b.contains("diameter")) {
                    bore.diameter = b.at("diameter").get<double>();
                }
                bore.clearance = b.value("clearance", 0.0);
                bore.depth = b.at("depth").get<double>();
                bore.clampDiameter = b.at("clamp_diameter").get<double>();
                sw.softBore = bore;
            }
        }
        // Written for a few days before origin_from: the WCS origin kept on a workholding point.
        if (w.contains("origin") && !j.contains("origin_from")) {
            WcsOrigin o;
            o.from = OriginFrom::Point;
            o.workholdingPoint = datumFromJson(w.at("origin"));
            o.label = "a point of the workholding";
            s.originFrom = o;
        }
        s.workholding = sw;
    }
    if (j.contains("placement")) {
        const Json& pj = j.at("placement");
        SetupPlacement pl;
        pl.carrier = pj.value("carrier", "");
        pl.target = vecFrom(pj.at("target"));
        pl.targetOn = pj.value("target_on", "");
        if (pj.contains("work_point")) {
            pl.workPoint = vecFrom(pj.at("work_point"));
        }
        pl.workPointOn = pj.value("work_point_on", "");
        if (pj.contains("mount_point")) {
            pl.mountPoint = parseMountPoint(pj.at("mount_point").get<std::string>()).value();
        } else if (pj.value("on_workholding", false)) {
            pl.mountPoint = MountPoint::WorkholdingDatum; // files of earlier versions
        }
        if (pj.contains("mount_box")) {
            pl.mountBox = pj.at("mount_box").get<std::array<int, 3>>();
        }
        if (pj.contains("seat")) {
            pl.seat = vecFrom(pj.at("seat"));
        }
        if (pj.contains("offset")) {
            pl.offset = vecFrom(pj.at("offset"));
        }
        if (pj.contains("rotation")) {
            pl.rotation = vecFrom(pj.at("rotation"));
        }
        s.placement = pl;
    }
    if (j.contains("post")) {
        const Json& pj = j.at("post");
        s.post = PostChoice{pj.at("id").get<std::string>(), pj.value("source", "") == "project"};
    }
    s.postOptions = j.value("post_options", Json::object());
    if (j.contains("formulas")) {
        s.formulas = j.at("formulas").get<std::map<std::string, std::string>>();
    }
    for (const Json& op : j.value("operations", Json::array())) {
        Operation read = operationFrom(op);
        if (read.type == "bore" && read.heights.feed.isDefault()) {
            // A Bore saved before it had a Top height (#473) and no Feed of its own: it keeps
            // feeding from above each hole's top, as it did when it was saved.
            read.heights.feed = {HeightRef::HoleTop, defaultHeights(read).feed.offset,
                                 std::nullopt};
        }
        s.operations.push_back(std::move(read));
    }
    for (const Json& fj : j.value("folders", Json::array())) {
        OperationFolder f;
        f.id = uuidFrom(fj.at("id"));
        f.name = fj.value("name", "");
        if (fj.contains("parent")) {
            f.parent = uuidFrom(fj.at("parent"));
        }
        if (fj.contains("before")) {
            f.before = uuidFrom(fj.at("before"));
        }
        if (fj.contains("pattern")) {
            f.pattern = patternFromJson(fj.at("pattern"));
        }
        s.folders.push_back(std::move(f));
    }
    normalizeFolders(s);
    return s;
}

struct ZipReader {
    mz_zip_archive zip{};
    ~ZipReader() { mz_zip_reader_end(&zip); }
};

struct ZipWriter {
    mz_zip_archive zip{};
    ~ZipWriter() { mz_zip_writer_end(&zip); }
};

// Older files set the step down and stepover as strategy parameters ("step_down",
// "depth_of_cut", "stepover_ratio", "stepover"). They are the cutting preset's axial and radial
// depth now, changed per operation through its overrides: an operation's values move there
// (unless it has overrides already) and the parameters are dropped.
void adoptStepParameters(Project& p) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            Json& params = op.parameters;
            if (!params.is_object()) {
                continue;
            }
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            const double diameter = tool ? tool->mill.diameter : 0.0;
            auto take = [&](const char* key, std::optional<double>& into, double scale) {
                if (!params.contains(key)) {
                    return;
                }
                const Json v = params.at(key);
                params.erase(key);
                if (!into && v.is_number() && v.get<double>() > 0.0 && scale > 0.0) {
                    into = v.get<double>() * scale;
                }
            };
            take("step_down", op.presetOverrides.axialDepth, 1.0);
            take("depth_of_cut", op.presetOverrides.axialDepth, 1.0);
            take("stepover", op.presetOverrides.radialDepth, 1.0);
            take("stepover_ratio", op.presetOverrides.radialDepth, diameter);
        }
    }
}

// 3D roughing keeps its engagement limit as a width, the Load limit (#440). An older file's
// Largest engagement becomes that angle's width on the operation's tool, and a radial depth the
// operation set for itself (no longer shown for it) becomes its Load limit, so it cuts as before.
// A 0 is unset: the preset's radial depth. An angle a formula gives is left as it is (read as its
// width when the toolpath is made).
void adoptLoadLimits(Project& p) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            Json& params = op.parameters;
            if (op.type != "zlevel_rough" || !params.is_object()) {
                continue;
            }
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            const auto number = [&](const char* key) {
                const auto it = params.find(key);
                return it != params.end() && it->is_number() ? it->get<double>() : 0.0;
            };
            if (number("load_limit") <= 0.0 && !op.formulas.contains("load_limit")) {
                params.erase("load_limit");
            }
            if (!op.formulas.contains("max_engagement")) {
                const double degrees = number("max_engagement");
                if (degrees > 0.0 && tool && !params.contains("load_limit")) {
                    params["load_limit"] = strategies::loadLimitOf(degToRad(degrees), *tool);
                }
                if (degrees <= 0.0 || tool) {
                    params.erase("max_engagement");
                }
            }
            if (op.presetOverrides.radialDepth) {
                if (!params.contains("load_limit") && !params.contains("max_engagement")) {
                    // The stepover was at most the tool's diameter.
                    params["load_limit"] =
                        tool ? std::min(*op.presetOverrides.radialDepth, tool->mill.diameter)
                             : *op.presetOverrides.radialDepth;
                    if (const auto f = op.formulas.find("radial_depth"); f != op.formulas.end()) {
                        op.formulas["load_limit"] =
                            tool ? "min(" + f->second + ", #tool_diameter)" : f->second;
                    }
                }
                op.presetOverrides.radialDepth.reset();
                op.formulas.erase("radial_depth");
            }
        }
    }
}

// Older files: facing, 2D pockets, contours and traces always cut in levels a step down apart.
// Multiple step downs are an option now, off unless set; files written since always have it, so
// an operation without it is an older one and keeps its levels. Off as written is unset again
// (as it was before saving).
void adoptStepDowns(Project& p) {
    const std::string key(strategies::kMultipleStepDownsKey);
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            if (!hasStepDownsFlag(op.type) || !op.parameters.is_object()) {
                continue;
            }
            const auto it = op.parameters.find(key);
            if (it == op.parameters.end()) {
                op.parameters[key] = true;
            } else if (it->is_boolean() && !it->get<bool>()) {
                op.parameters.erase(it);
            }
        }
    }
}

// 3D finishing's machining boundary is none by default now; it was the selected faces. Files
// written since always have it, so a finishing operation without it is an older one: with faces
// selected it keeps them as its boundary (without, the faces meant everywhere, as none does).
// None as written is unset again (as it was before saving).
void adoptFaceBoundaries(Project& p) {
    const std::string key(strategies::kBoundaryKey);
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            if (!hadFacesBoundary(op.type) || !op.parameters.is_object()) {
                continue;
            }
            const auto it = op.parameters.find(key);
            if (it == op.parameters.end()) {
                if (!op.geometry.empty()) {
                    op.parameters[key] = "faces";
                }
            } else if (it->is_string() && it->get<std::string>() == "none") {
                op.parameters.erase(it);
            }
        }
    }
}

// Version 1 to 2: drilling and boring went down to a "hole_depth" below each hole's top, tapping
// to a "thread_depth" and thread milling for a "thread_depth" (its thread length), 0 meaning as
// deep as each hole goes (a boss's length); the Bottom height they had was not used. Each
// becomes the operation's Bottom height: N below each hole's top, or each hole's bottom for 0,
// so the holes are made as they were.
void migrateHoleDepths(Json& doc) {
    if (!doc.contains("setups") || !doc.at("setups").is_array()) {
        return;
    }
    for (Json& setup : doc.at("setups")) {
        if (!setup.is_object() || !setup.contains("operations") ||
            !setup.at("operations").is_array()) {
            continue;
        }
        for (Json& op : setup.at("operations")) {
            if (!op.is_object() || !op.contains("type") || !op.at("type").is_string()) {
                continue;
            }
            const std::string type = op.at("type").get<std::string>();
            if (type != "drill" && type != "bore" && type != "tap" && type != "threadmill") {
                continue;
            }
            const char* key = type == "drill" || type == "bore" ? "hole_depth" : "thread_depth";
            double depth = 0.0;
            if (op.contains("parameters") && op.at("parameters").is_object()) {
                Json& params = op.at("parameters");
                if (const auto it = params.find(key); it != params.end()) {
                    if (it->is_number()) {
                        depth = it->get<double>();
                    }
                    params.erase(it);
                }
            }
            if (!op.contains("heights") || !op.at("heights").is_object()) {
                op["heights"] = Json::object();
            }
            op.at("heights")["bottom"] = depth > 0.0
                                             ? Json{{"from", "hole_top"}, {"offset", -depth}}
                                             : Json{{"from", "hole_bottom"}, {"offset", 0.0}};
        }
    }
}

// Version 4 to 5: hole operations have a Top height (DL-0135), as only boring had. Each height of
// the others keeps the value it had: the Top they stored and never used goes, for the default, each
// hole's own, and a height from the Top height, which quietly meant the stock's top, says so.
void migrateHoleTops(Json& doc) {
    if (!doc.contains("setups") || !doc.at("setups").is_array()) {
        return;
    }
    for (Json& setup : doc.at("setups")) {
        if (!setup.is_object() || !setup.contains("operations") ||
            !setup.at("operations").is_array()) {
            continue;
        }
        for (Json& op : setup.at("operations")) {
            if (!op.is_object() || !op.contains("type") || !op.at("type").is_string() ||
                !op.contains("heights") || !op.at("heights").is_object()) {
                continue;
            }
            const std::string type = op.at("type").get<std::string>();
            if (!isHoleOperation(type) || type == "bore") {
                continue;
            }
            Json& heights = op.at("heights");
            heights.erase("top");
            if (op.contains("formulas") && op.at("formulas").is_object()) {
                op.at("formulas").erase("heights.top");
            }
            for (const char* key : {"feed", "retract"}) {
                if (heights.contains(key) && heights.at(key).is_object() &&
                    heights.at(key).value("from", Json()) == Json("top")) {
                    heights.at(key)["from"] = "stock_top";
                }
            }
        }
    }
}

// Version 5 to 6: a drilling operation went to the drill's full diameter and 1 mm past through
// holes, and a bore 0.5 mm, unless it said otherwise (DL-0140). One that did not say so now does.
void migrateHoleBreakthrough(Json& doc) {
    if (!doc.contains("setups") || !doc.at("setups").is_array()) {
        return;
    }
    for (Json& setup : doc.at("setups")) {
        if (!setup.is_object() || !setup.contains("operations") ||
            !setup.at("operations").is_array()) {
            continue;
        }
        for (Json& op : setup.at("operations")) {
            if (!op.is_object()) {
                continue;
            }
            const bool drill = op.value("type", Json()) == Json("drill");
            if (!drill && op.value("type", Json()) != Json("bore")) {
                continue;
            }
            Json& parameters = op["parameters"];
            if (parameters.is_null()) {
                parameters = Json::object();
            }
            if (!parameters.is_object()) {
                continue; // refused by the schema
            }
            // A null is not set either (strategies::ParamReader::isSet).
            const auto was = [&parameters](const char* key, const Json& value) {
                if (parameters.value(key, Json()).is_null()) {
                    parameters[key] = value;
                }
            };
            was("breakthrough", drill ? 1.0 : 0.5);
            if (drill) {
                was("depth_mode", "full_diameter");
            }
        }
    }
}

// Version 6 to 7: "cycle" has Drill as its default (DL-0141). A drilling operation without one was
// Automatic; Document::open, which has the models, gives it the cycle that chose.
void migrateDrillCycles(Json& doc) {
    if (!doc.contains("setups") || !doc.at("setups").is_array()) {
        return;
    }
    for (Json& setup : doc.at("setups")) {
        if (!setup.is_object() || !setup.contains("operations") ||
            !setup.at("operations").is_array()) {
            continue;
        }
        for (Json& op : setup.at("operations")) {
            if (!op.is_object() || op.value("type", Json()) != Json("drill")) {
                continue;
            }
            Json& parameters = op["parameters"];
            if (parameters.is_null()) {
                parameters = Json::object();
            }
            // A null is not set either (strategies::ParamReader::isSet).
            if (parameters.is_object() && parameters.value("cycle", Json()).is_null()) {
                parameters["cycle"] = kEarlierAutomaticCycle;
            }
        }
    }
}

// Version 8 to 9: a 2D contour compensated at the control has vertical lead arcs too (DL-0142). It
// had none, whatever its hidden fields held, and keeps none: its radii become 0.
void migrateCompensatedLeads(Json& doc) {
    if (!doc.contains("setups") || !doc.at("setups").is_array()) {
        return;
    }
    for (Json& setup : doc.at("setups")) {
        if (!setup.is_object() || !setup.contains("operations") ||
            !setup.at("operations").is_array()) {
            continue;
        }
        for (Json& op : setup.at("operations")) {
            if (!op.is_object() || op.value("type", Json()) != Json("contour2d") ||
                !op.contains("parameters") || !op.at("parameters").is_object()) {
                continue;
            }
            Json& params = op.at("parameters");
            const Json mode = params.value("compensation", Json("computer"));
            if (!mode.is_string() || mode == Json("computer")) {
                continue;
            }
            for (const char* key : {"vertical_lead_in", "vertical_lead_out"}) {
                params[key] = 0.0;
                if (op.contains("formulas") && op.at("formulas").is_object()) {
                    op.at("formulas").erase(key);
                }
            }
        }
    }
}

// Version 15 to 16: a 2D pocket leaves 0.3 mm by default, has an Order and lets its helix shrink
// (DL-0152). One that did not say left nothing; its helix did not shrink, whatever its radius.
// Document::open gives it the order it had, which its floors' heights tell.
void migratePockets(Json& doc) {
    if (!doc.contains("setups") || !doc.at("setups").is_array()) {
        return;
    }
    for (Json& setup : doc.at("setups")) {
        if (!setup.is_object() || !setup.contains("operations") ||
            !setup.at("operations").is_array()) {
            continue;
        }
        for (Json& op : setup.at("operations")) {
            if (!op.is_object() || op.value("type", Json()) != Json("pocket2d")) {
                continue;
            }
            Json& params = op["parameters"];
            if (params.is_null()) {
                params = Json::object();
            }
            if (!params.is_object()) {
                continue;
            }
            for (const char* key : {"stock_to_leave_xy", "stock_to_leave_z"}) {
                if (params.value(key, Json()).is_null()) {
                    params[key] = 0.0;
                }
            }
            if (const Json helix = params.value("helix_radius", Json()); !helix.is_null()) {
                params["min_helix_radius"] = helix;
                if (op.contains("formulas") && op.at("formulas").is_object() &&
                    op.at("formulas").contains("helix_radius")) {
                    op["formulas"]["min_helix_radius"] = op.at("formulas").at("helix_radius");
                }
            }
            params["order"] = kEarlierPocketOrder;
        }
    }
}

// Version 1 to 2: box, cylinder and tube stock was moved from centred by a "shift" along the WCS
// axes (Base X, Y and Z). It is placed by a "position" per axis now: from the centre by the same
// offsets, so it stays where it was.
void migrateStockPositions(Json& doc) {
    if (!doc.contains("setups") || !doc.at("setups").is_array()) {
        return;
    }
    for (Json& setup : doc.at("setups")) {
        if (!setup.is_object() || !setup.contains("stock") || !setup.at("stock").is_object()) {
            continue;
        }
        Json& stock = setup.at("stock");
        const auto shift = stock.find("shift");
        if (shift == stock.end()) {
            continue;
        }
        Json position = Json::array();
        for (const Json& offset : *shift) {
            position.push_back({{"side", "centre"}, {"offset", offset}});
        }
        stock.erase(shift);
        stock["position"] = std::move(position);
    }
}

// Older files gave some sizes as multiples of the tool ("helix_radius_ratio" of its radius,
// "lead_radius_ratio", "peck_ratio" and "pitch_ratio" of its diameter, "step_ratio" of a
// grooving insert's width). They are lengths now: the operation's value times its tool's size
// (dropped without a tool, so the tool's default applies).
void adoptToolLengths(Project& p) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            Json& params = op.parameters;
            if (!params.is_object()) {
                continue;
            }
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            const double diameter = tool ? tool->mill.diameter : 0.0;
            const double width = tool ? tool->insert.width : 0.0;
            auto convert = [&](const char* from, const char* to, double size) {
                if (!params.contains(from)) {
                    return;
                }
                const Json v = params.at(from);
                params.erase(from);
                if (v.is_number() && size > 0.0 && !params.contains(to)) {
                    params[to] = v.get<double>() * size;
                }
            };
            const bool ratio = params.contains("helix_radius_ratio");
            convert("helix_radius_ratio", "helix_radius", 0.5 * diameter);
            if (ratio && op.type == "pocket2d" && params.contains("helix_radius") &&
                !params.contains("min_helix_radius")) {
                params["min_helix_radius"] = params.at("helix_radius"); // as in migratePockets
            }
            convert("lead_radius_ratio", "lead_radius", diameter);
            convert("peck_ratio", "peck_depth", diameter);
            convert("pitch_ratio", "plunge_spacing", diameter);
            convert("step_ratio", "plunge_step", width);
        }
    }
}

// Before version 9, a 2D contour with In control led in and out on an arc of at least
// kControlLeadShare of the tool's diameter, whatever its Lead radius said (DL-0142): a smaller one
// becomes the one that was cut. A formula is the user's and stays.
void adoptControlLeadRadius(Project& p) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            if (op.type != "contour2d" || !tool || !op.parameters.is_object() ||
                op.parameters.value("compensation", Json()) != Json("control") ||
                op.formulas.contains("lead_radius")) {
                continue;
            }
            const auto radius = op.parameters.find("lead_radius");
            const double least = strategies::kControlLeadShare * tool->mill.diameter;
            if (radius == op.parameters.end() || !radius->is_number() ||
                radius->get<double>() >= least) {
                continue;
            }
            *radius = least;
        }
    }
}

// Back boring had two methods (#185): "method": "interpolated" is its own operation now, in the
// 2D group, with the same parameters and toolpath; the oriented bar's stays `backbore`.
void adoptBackBoreMethods(Project& p) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            if (op.type != "backbore" || !op.parameters.is_object() ||
                !op.parameters.contains("method")) {
                continue;
            }
            const Json method = op.parameters.at("method");
            op.parameters.erase("method");
            if (method == "interpolated") {
                op.type = "backbore_interpolated";
            }
        }
    }
}

// Contours and chamfers had one side for all their outlines ("side"); each outline has its own
// now (the side it opens to while not flipped). An operation's side goes onto its outlines
// without one, so they cut as before.
void adoptOutlineSides(Project& p) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            if ((op.type != "chamfer2d" && op.type != "contour2d") || !op.parameters.is_object() ||
                !op.parameters.contains("side")) {
                continue;
            }
            const Json side = op.parameters.at("side");
            op.parameters.erase("side");
            if (!side.is_string()) {
                continue;
            }
            const GeometrySide value =
                side.get<std::string>() == "inside" ? GeometrySide::Inside : GeometrySide::Outside;
            for (ShapeRef& ref : op.geometry) {
                if (ref.side == GeometrySide::Default) {
                    ref.side = value;
                }
            }
        }
    }
}

// Turning kept one Clearance, the air gap to each side, and a Z range with two heights; they are
// rows of the Heights tab now (DL-0133), with their formulas. Formulas that read them by name go on
// reading the row, or the value they read where there is no row for it: a Z range that was not
// limited, a clearance left at its default.
// `zRanges`: the operations that had a Z range (earlierZEnd, at open).
void adoptTurningHeights(Project& p, std::vector<Uuid>* zRanges) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            if (op.type.rfind("turn_", 0) != 0 || !op.parameters.is_object()) {
                continue;
            }
            if (zRanges && op.parameters.value("z_range", Json()) == Json("limited")) {
                zRanges->push_back(op.id);
            }
            const std::map<std::string, std::string> before = op.formulas;
            const Json saved = op.parameters;
            std::map<std::string, std::string> names; // what formulas read for the old parameters
            const bool changed = strategies::adoptTurningHeights(
                op.type, op.parameters,
                [&](const std::string& from, const std::string& to, double factor) {
                    const auto old = before.find(from);
                    if (to.empty()) {
                        op.formulas.erase(from);
                        return;
                    }
                    if (old != before.end()) {
                        op.formulas[to] = factor == 1.0
                                              ? old->second
                                              : fmt::format("({}) * {:g}", old->second, factor);
                    }
                    names.emplace(from, factor == 1.0 ? "#" + to
                                                      : fmt::format("(#{} / {:g})", to, factor));
                });
            std::vector<std::pair<std::string, double>> earlier{{"clearance", 1.0}};
            if (op.type == "turn_rough" || op.type == "turn_finish") {
                earlier.insert(earlier.end(), {{"z_front", 0.0}, {"z_back", 0.0}});
            }
            for (const auto& [name, usual] : earlier) {
                // One of the project's own by that name, in a file that has the rows already.
                const bool own = !changed && std::any_of(p.variables.begin(), p.variables.end(),
                                                         [&key = name](const ProjectVariable& v) {
                                                             return v.name == key;
                                                         });
                if (own || names.contains(name)) {
                    continue;
                }
                const auto formula = before.find(name);
                const Json value = saved.value(name, Json());
                names.emplace(name,
                              formula != before.end()
                                  ? fmt::format("({})", formula->second)
                                  : formulaLength(value.is_number() ? value.get<double>() : usual,
                                                  p.displayUnit));
            }
            // More than once: a formula put in for a name may read another.
            for (int pass = 0; pass < 3; ++pass) {
                for (auto& [key, text] : op.formulas) {
                    for (const auto& [from, to] : names) {
                        text = replaceInFormula(text, from, to);
                    }
                }
            }
        }
    }
}

// Version 14 to 15: turning's Stock to leave, the same on a side as along Z, is a value on the
// diameter and one along Z now (DL-0149), with its formulas. Those that read it read the one
// along Z, which holds what it did. `earlierFile`: saved before version 15, where the operation's
// own value came before a variable of the project's by that name, also when left at its default.
void adoptTurningStockToLeave(Project& p, bool earlierFile) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            const std::map<std::string, std::string> before = op.formulas;
            // Else one of the project's own by that name, in a file that has the two already.
            const bool earlier =
                earlierFile || before.contains("stock_to_leave") ||
                (op.parameters.is_object() && op.parameters.contains("stock_to_leave"));
            bool renamed = false;
            strategies::adoptTurningStockToLeave(
                op.type, op.parameters,
                [&](const std::string& from, const std::string& to, double factor) {
                    renamed = true;
                    const auto old = before.find(from);
                    if (to.empty()) {
                        op.formulas.erase(from);
                    } else if (old != before.end()) {
                        op.formulas[to] = factor == 1.0
                                              ? old->second
                                              : fmt::format("({}) * {:g}", old->second, factor);
                    }
                });
            for (auto& [key, text] : op.formulas) {
                if (renamed && earlier) {
                    text = replaceInFormula(text, "stock_to_leave", "#stock_to_leave_z");
                }
            }
        }
    }
}

// Drilling, tapping and boring on a lathe chose what turns themselves: first with "drive"
// ("spindle", the default, or "live"), then with their own Live tool ("live_tool"). Live or
// static is the tool's own setting now (DL-0097, #278), and both go. An operation on a lathe
// that chose otherwise than its tool now cuts otherwise: it is said once, in `notes`, never
// switched silently; one that agreed goes quietly.
void adoptLiveTool(Project& p, std::vector<std::string>* notes) {
    for (Setup& s : p.setups) {
        const machine::Machine* onMachine = findMachineFor(p, s);
        const bool lathe = onMachine && onMachine->isLathe();
        for (Operation& op : s.operations) {
            if (!op.parameters.is_object()) {
                continue;
            }
            // Only a choice the file saved is weighed: a file written since saves none, and
            // before the tool's Live tool (DL-0097) no tool was live, so none to differ from.
            std::optional<bool> chose;
            for (const char* key : {"drive", "live_tool"}) {
                if (const auto it = op.parameters.find(key); it != op.parameters.end()) {
                    chose = it->is_boolean() ? it->get<bool>()
                                             : it->is_string() && it->get<std::string>() == "live";
                    op.parameters.erase(it);
                }
            }
            if (!chose || (op.type != "drill" && op.type != "tap" && op.type != "bore")) {
                continue;
            }
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            if (!lathe || !tool || !notes || tooling::isLive(*tool) == *chose) {
                continue;
            }
            notes->push_back(fmt::format(
                "Operation '{}' (setup '{}') was set on the operation to {}, and its tool T{} "
                "'{}' is {}. Live or static is now set on the tool only (Live tool, in the tool's "
                "settings), so the operation now {}. Check the tool's setting.",
                op.name, s.name, *chose ? "cut with a live tool" : "cut on the spindle's axis",
                tool->number, tool->name, *chose ? "static" : "a live tool",
                *chose ? "cuts on the spindle's axis, the part turning"
                       : "cuts with the tool turning, the part standing still"));
        }
    }
}

// 3D roughing feeds its links at depth at its cutting preset's Link feed (#331), which tool
// libraries before version 7 (0.4.0) did not have: it reads as 0, and generating refuses a
// toolpath that links at depth. Each 3D roughing operation it leaves at 0 is said once, at open
// (#412), not after the wait for generating; nothing is set.
void noteZeroLinkFeeds(const Project& p, std::vector<std::string>* notes) {
    for (const Setup& s : p.setups) {
        for (const Operation& op : s.operations) {
            const tooling::Tool* tool =
                op.type == "zlevel_rough" && op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            const tooling::CuttingPreset* preset =
                tool && op.presetId ? tool->findPreset(*op.presetId) : nullptr;
            if (!preset || op.presetOverrides.appliedTo(*preset).linkFeed > 0.0) {
                continue;
            }
            notes->push_back(fmt::format(
                "Operation '{}' (setup '{}') runs its links at depth at the Link feed, which "
                "earlier versions did not have: that of the cutting preset '{}' of T{} is 0. Set "
                "it in the preset or in the operation's speeds and feeds; until then a toolpath "
                "that links at depth is refused.",
                op.name, s.name, preset->name, tool->number));
        }
    }
}

// A 3D operation's machining boundary had a side, "boundary_side" (DL-0103): the tool kept
// inside the boundary, or outside it. Outside is no longer offered (#373). An operation that
// machined inside keeps its containment as it was. One that machined outside would cut
// elsewhere now, so its containment is left to choose (kNoContainment), with a note: it refuses
// to generate until one is chosen.
void adoptBoundarySides(Project& p, std::vector<std::string>* notes) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            if (!op.parameters.is_object()) {
                continue;
            }
            const auto it = op.parameters.find("boundary_side");
            if (it == op.parameters.end()) {
                continue;
            }
            const bool outside = it->is_string() && it->get<std::string>() == "outside";
            op.parameters.erase(it);
            // A boundary that is not a kind (null in a hand-edited file) bounds nothing, as none.
            const auto boundary = op.parameters.find(std::string(strategies::kBoundaryKey));
            const std::string kind = boundary != op.parameters.end() && boundary->is_string()
                                         ? boundary->get<std::string>()
                                         : std::string("none");
            // Selected faces with none selected, and none, bounded nothing either way.
            if (!outside || kind == "none" || (kind == "faces" && op.geometry.empty())) {
                continue;
            }
            op.parameters[std::string(strategies::kBoundaryToolKey)] = kNoContainment;
            if (notes) {
                notes->push_back(fmt::format(
                    "Operation '{}' (setup '{}') machined outside its machining boundary, which is "
                    "no longer offered. Choose its Containment before generating it.",
                    op.name, s.name));
            }
        }
    }
}

// The front clearing (`zlevel_fronts`) and medial-axis (`zlevel_medial`) roughing types were
// trials beside `zlevel_rough`; the medial-axis method is `zlevel_rough` now (DL-0031). Their
// operations become `zlevel_rough`, and the traced clearing's "clearing" choice (an
// engagement limit, or none) goes: the limit is always kept. The traced passes and medial
// circles gave way to the constant-engagement clearing (DL-0093), so their choices go too:
// "clearing_method", "open_areas" and "link_lift".
void mergeRoughingTypes(Project& p) {
    for (Setup& s : p.setups) {
        for (Operation& op : s.operations) {
            if (op.type == "zlevel_fronts" || op.type == "zlevel_medial") {
                op.type = "zlevel_rough";
            }
            if (op.type == "zlevel_rough" && op.parameters.is_object()) {
                for (const char* gone :
                     {"clearing", "clearing_method", "open_areas", "link_lift"}) {
                    op.parameters.erase(gone);
                }
            }
        }
    }
}

// Older files: plunge feeds were a share of the cutting feed, and ramps and leads ran at the
// cutting feed,
// both following an operation's own cutting speed and feed per tooth. Each becomes the feed rate
// it gave, so every operation keeps the feeds it had. The end of a part-off ran at half the
// operation's own feed per revolution, and turning's leads at it, too. (The presets themselves are
// converted when the tools are read.)
void adoptExplicitFeeds(Project& p, const Json& doc) {
    struct OldPreset {
        std::optional<double> plungeShare; ///< The preset's plunge feed was this share.
        bool rampAtFeed = false;           ///< The preset ramped at the cutting feed.
        bool leadAtFeed = false;           ///< The preset led in and out at the cutting feed.
        bool endAtHalf = false;            ///< A part-off with it ended at half its feed.
        bool leadRevAtFeed = false;        ///< Turning with it led at the feed per revolution.
    };
    std::map<Uuid, OldPreset> old;
    for (const Json& t : doc.at("tools").value("tools", Json::array())) {
        for (const Json& pj : t.value("presets", Json::array())) {
            OldPreset o;
            if (!pj.contains("plunge_feed") && pj.contains("plunge_feed_factor")) {
                o.plungeShare = pj.at("plunge_feed_factor").get<double>();
            }
            o.rampAtFeed = !pj.contains("ramp_feed");
            o.leadAtFeed = !pj.contains("lead_feed");
            o.endAtHalf = !pj.contains("part_off_end_feed");
            o.leadRevAtFeed = !pj.contains("lead_feed_per_rev");
            if (o.plungeShare || o.rampAtFeed || o.leadAtFeed || o.endAtHalf || o.leadRevAtFeed) {
                old[uuidFrom(pj.at("id"))] = o;
            }
        }
    }
    const Json& setups = doc.at("setups");
    for (std::size_t s = 0; s < p.setups.size() && s < setups.size(); ++s) {
        // Each operation with its own JSON, by id: reading may have put them in another order
        // (normalizeFolders, #194).
        std::map<Uuid, const Json*> jsonOf;
        const Json ops = setups[s].value("operations", Json::array());
        for (const Json& oj : ops) {
            if (oj.contains("id")) {
                jsonOf.emplace(uuidFrom(oj.at("id")), &oj);
            }
        }
        for (Operation& op : p.setups[s].operations) {
            const auto own = jsonOf.find(op.id);
            if (own == jsonOf.end()) {
                continue;
            }
            const Json& opJson = *own->second;
            const tooling::Tool* tool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
            const tooling::CuttingPreset* preset =
                tool && op.presetId ? tool->findPreset(*op.presetId) : nullptr;
            if (!preset) {
                continue;
            }
            PresetOverrides& po = op.presetOverrides;
            const auto was = old.find(preset->id);
            if (tooling::isTurningTool(tool->type)) {
                if (op.type == "turn_partoff" && was != old.end() && was->second.endAtHalf &&
                    po.feedPerTooth && !po.partOffEndFeed) {
                    po.partOffEndFeed = 0.5 * *po.feedPerTooth;
                }
                if (tool->type == tooling::ToolType::TurningInsert && was != old.end() &&
                    was->second.leadRevAtFeed && po.feedPerTooth && !po.leadFeedPerRev) {
                    po.leadFeedPerRev = *po.feedPerTooth;
                }
                continue;
            }
            const double vf =
                po.appliedTo(*preset).feedRate(tool->mill.diameter, tool->mill.flutes);
            const bool ownFeed = po.surfaceSpeed || po.feedPerTooth;
            const auto it = opJson.find("preset_overrides");
            if (it != opJson.end() && it->contains("plunge_feed_factor") &&
                !it->contains("plunge_feed")) {
                po.plungeFeed = it->at("plunge_feed_factor").get<double>() * vf;
            } else if (was != old.end() && was->second.plungeShare && ownFeed && !po.plungeFeed) {
                po.plungeFeed = *was->second.plungeShare * vf;
            }
            if (was != old.end() && was->second.rampAtFeed && ownFeed && !po.rampFeed) {
                po.rampFeed = vf;
            }
            if (was != old.end() && was->second.leadAtFeed && ownFeed && !po.leadFeed) {
                po.leadFeed = vf;
            }
        }
    }
}

} // namespace

const FormatSpec& projectFormat() {
    static const FormatSpec spec = [] {
        FormatSpec s{"oxcam.project", kProjectVersion, {}, {"opencam.project"}};
        s.migrations[1] = [](Json& doc) {
            migrateHoleDepths(doc);
            migrateStockPositions(doc);
        };
        // Version 3 keeps a contour's edges together (ShapeRef::contour, DL-0109). Version 2
        // edges have no contour of their own: they make closed loops with the others, as before.
        s.migrations[2] = [](Json&) {
        };
        // Version 4 is version 3 under a new number (issue #344): 0.4.0 wrote version 3, and
        // the fields added since then make a newer file fail its schema. Raising the version
        // makes 0.4.0 refuse it as made by a newer OxCAM instead.
        s.migrations[3] = [](Json&) {
        };
        s.migrations[4] = [](Json& doc) {
            migrateHoleTops(doc);
        };
        s.migrations[5] = [](Json& doc) {
            migrateHoleBreakthrough(doc);
        };
        s.migrations[6] = [](Json& doc) {
            migrateDrillCycles(doc);
        };
        // Version 8: 3D parallel finishing stops at vertical walls (DL-0138). Nothing in the file
        // changes: Document::open tells by the version which files to say it of.
        s.migrations[7] = [](Json&) {
        };
        s.migrations[8] = [](Json& doc) {
            migrateCompensatedLeads(doc);
        };
        // No version wrote 10: the setups' stored stock, planned for it, is in 12.
        s.migrations[9] = [](Json&) {
        };
        // Version 11 adds a setup's parallels (DL-0144): a setup without them keeps its grip depth.
        s.migrations[10] = [](Json&) {
        };
        // Version 12 stores each setup's worked-out stock (DL-0143). Document::open gives an
        // earlier file the one it had: that takes the models.
        s.migrations[11] = [](Json&) {
        };
        // Version 13 adds soft jaws (DL-0145): a project without them says the same.
        s.migrations[12] = [](Json&) {
        };
        // Version 14 adds soft jaws' stops and flat moving jaw (#578): jaws of version 13 have
        // neither.
        s.migrations[13] = [](Json&) {
        };
        // Version 15 has two values for turning's Stock to leave, on the diameter and along Z
        // (DL-0149): adoptTurningStockToLeave gives an earlier project's. It also has soft jaws'
        // reliefs, wall reliefs and faces kept solid (#578): jaws without them say the same.
        s.migrations[14] = [](Json&) {
        };
        s.migrations[15] = [](Json& doc) {
            migratePockets(doc);
        };
        return s;
    }();
    return spec;
}

const SchemaValidator& projectSchema() {
    static const SchemaValidator validator(
        parseJson(embedded::projectSchemaV16, "project.v16.schema.json"));
    return validator;
}

Json projectSchemaDefinition(std::string_view name) {
    static const Json schema = parseJson(embedded::projectSchemaV16, "project.v16.schema.json");
    const Json& definitions = schema.at("definitions");
    if (!definitions.contains(std::string(name))) {
        throw Error(ErrorCode::Internal, fmt::format("the project schema has no '{}'", name));
    }
    return Json{{"$ref", "#/definitions/" + std::string(name)}, {"definitions", definitions}};
}

Json setupToJson(const Setup& setup) {
    return setupJson(setup);
}

Setup setupFromJson(const Json& json) {
    return setupFrom(json);
}

Json operationToJson(const Operation& op) {
    return operationJson(op);
}

Json sketchToJson(const Sketch& sketch) {
    const auto v2 = [](const Vec2& p) {
        return Json::array({p.x(), p.y()});
    };
    Json entities = Json::array();
    for (const SketchEntity& e : sketch.entities) {
        Json j{{"id", e.id}, {"shape", std::string(shapeKey(e.shape))}};
        switch (e.shape) {
        case SketchShape::Point:
            j["at"] = v2(e.at);
            break;
        case SketchShape::Line:
            j["points"] = Json::array({e.points[0], e.points[1]});
            break;
        case SketchShape::Circle:
            j["points"] = Json::array({e.points[0]});
            j["radius"] = e.radius;
            break;
        case SketchShape::Arc:
            j["points"] = Json::array({e.points[0], e.points[1], e.points[2]});
            break;
        }
        if (e.construction) {
            j["construction"] = true;
        }
        entities.push_back(std::move(j));
    }
    Json constraints = Json::array();
    for (const SketchConstraint& c : sketch.constraints) {
        Json refs = Json::array();
        for (const int r : c.refs) {
            if (r != 0) {
                refs.push_back(r);
            }
        }
        Json j{{"id", c.id}, {"kind", std::string(constraintKey(c.kind))}, {"refs", refs}};
        if (isDimension(c.kind)) {
            j["value"] = c.value;
        }
        if (c.kind == sketch::ConstraintKind::Fix) {
            j["at"] = v2(c.at);
        }
        constraints.push_back(std::move(j));
    }
    Json j{{"id", sketch.id.toString()},
           {"name", sketch.name},
           {"plane", frameJson(Frame{sketch.origin, sketch.xAxis, sketch.normal})},
           {"entities", std::move(entities)},
           {"constraints", std::move(constraints)}};
    if (sketch.faceModel) {
        j["face"] = {{"model", sketch.faceModel->toString()},
                     {"index", sketch.faceIndex},
                     {"signature",
                      {{"centroid", vec(sketch.faceSignature.centroid)},
                       {"direction", vec(sketch.faceSignature.direction)},
                       {"measure", sketch.faceSignature.measure}}}};
    }
    return j;
}

Sketch sketchFromJson(const Json& j) {
    const auto v2 = [](const Json& a) {
        return Vec2(a.at(0).get<double>(), a.at(1).get<double>());
    };
    Sketch sk;
    sk.id = uuidFrom(j.at("id"));
    sk.name = j.value("name", "");
    const Json& plane = j.at("plane");
    sk.origin = vecFrom(plane.at("origin"));
    sk.xAxis = vecFrom(plane.at("x_axis"));
    sk.normal = vecFrom(plane.at("z_axis"));
    if (j.contains("face")) {
        const Json& f = j.at("face");
        sk.faceModel = uuidFrom(f.at("model"));
        sk.faceIndex = f.at("index").get<int>();
        const Json& sig = f.at("signature");
        sk.faceSignature.centroid = vecFrom(sig.at("centroid"));
        sk.faceSignature.direction = vecFrom(sig.at("direction"));
        sk.faceSignature.measure = sig.at("measure").get<double>();
    }
    for (const Json& je : j.value("entities", Json::array())) {
        SketchEntity e;
        e.id = je.at("id").get<int>();
        const std::string shape = je.at("shape").get<std::string>();
        e.shape = shapeFromKey(shape).value();
        if (je.contains("at")) {
            e.at = v2(je.at("at"));
        }
        const Json points = je.value("points", Json::array());
        for (std::size_t k = 0; k < points.size() && k < 3; ++k) {
            e.points[k] = points.at(k).get<int>();
        }
        e.radius = je.value("radius", 0.0);
        e.construction = je.value("construction", false);
        sk.entities.push_back(e);
    }
    for (const Json& jc : j.value("constraints", Json::array())) {
        SketchConstraint c;
        c.id = jc.at("id").get<int>();
        c.kind = constraintFromKey(jc.at("kind").get<std::string>()).value();
        const Json& refs = jc.at("refs");
        for (std::size_t k = 0; k < refs.size() && k < 3; ++k) {
            c.refs[k] = refs.at(k).get<int>();
        }
        c.value = jc.value("value", 0.0);
        if (jc.contains("at")) {
            c.at = v2(jc.at("at"));
        } else if (const SketchEntity* p = sk.find(c.refs[0]);
                   c.kind == sketch::ConstraintKind::Fix && p) {
            c.at = p->at; // fixed where it is
        }
        sk.constraints.push_back(c);
    }
    return sk;
}

Operation operationFromJson(const Json& json) {
    return operationFrom(json);
}

Json toJson(const Project& project) {
    Json models = Json::array();
    for (const auto& m : project.models) {
        Json model{{"id", m.id.toString()},
                   {"name", m.name},
                   {"source_path", m.sourcePath},
                   {"sha256", m.sha256},
                   {"placement", frameJson(m.placement)}};
        if (!m.variableName.empty()) {
            model["variable_name"] = m.variableName; // DL-0126
        }
        if (!m.formulas.empty()) {
            model["formulas"] = m.formulas; // #345
        }
        if (m.blank) {
            // Generated from these values (DL-0113); the file above is what they give.
            const DovetailTenon& t = m.blank->tenon;
            Json blank{
                {"size", Json::array({m.blank->size.x(), m.blank->size.y(), m.blank->size.z()})},
                {"tenon_width", t.width},
                {"tenon_depth", t.depth},
                {"angle_a_deg", radToDeg(t.angleA)},
                {"angle_b_deg", radToDeg(t.angleB)}};
            // The slots' width is kept without slots too: it is there when one is added again.
            if (t.slotWidth != 0.0) {
                blank["slot_width"] = t.slotWidth;
            }
            if (!t.slotOffsets.empty()) {
                blank["slot_offsets"] = t.slotOffsets;
                if (std::any_of(t.slotAcross.begin(), t.slotAcross.end(),
                                [](double v) { return v != 0.0; })) {
                    blank["slot_across"] = t.slotAcross;
                }
            }
            model["dovetail_blank"] = std::move(blank);
        }
        if (const auto& soft = m.softJaws) {
            Json blanks = Json::array();
            for (const SoftJawsSpec::Blank& b : soft->blanks) {
                blanks.push_back({{"sha256", b.sha256}, {"at", frameJson(b.at)}});
                if (b.solid > 0) {
                    blanks.back()["solid"] = b.solid;
                }
            }
            Json jaws{{"part", soft->part},
                      {"part_at", frameJson(soft->partAt)},
                      {"blanks", std::move(blanks)},
                      {"gap", soft->gap},
                      {"clearance", soft->clearance},
                      {"corner_relief", soft->relief},
                      {"setup_wcs", frameJson(soft->setupWcs)}};
            if (!soft->stops.empty()) {
                jaws["stops"] = soft->stops;
            }
            if (!soft->solidStops.empty()) {
                jaws["solid_stops"] = soft->solidStops;
            }
            for (const SoftJawsSpec::Relief& r : soft->reliefs) {
                Json relief{{"type", r.type == cad::SubShapeType::Edge ? "edge" : "face"},
                            {"index", r.index},
                            {"size", r.size}};
                if (r.into > 0) {
                    relief["into"] = r.into;
                }
                jaws["reliefs"].push_back(std::move(relief));
            }
            for (const SoftJawsSpec::Wall& w : soft->walls) {
                jaws["walls"].push_back({{"face", w.face},
                                         {"depth", w.depth},
                                         {"from", w.from},
                                         {"start", vec(w.start)}});
                if (w.to) {
                    jaws["walls"].back()["to"] = *w.to;
                }
            }
            if (soft->flat) {
                jaws["moving_jaw"] = "flat";
            }
            if (soft->fixed != 0) {
                jaws["fixed_jaw"] = soft->fixed;
            }
            if (soft->blanksModel) {
                jaws["blanks_model"] = soft->blanksModel->toString();
            }
            model["soft_jaws"] = std::move(jaws);
        }
        models.push_back(std::move(model));
    }
    Json setups = Json::array();
    for (const auto& s : project.setups) {
        setups.push_back(setupJson(s));
    }
    Json doc = {{"format", projectFormat().format},
                {"version", kProjectVersion},
                {"units", "mm"},
                {"id", project.id.toString()},
                {"name", project.name},
                {"display_unit", std::string(toString(project.displayUnit))},
                {"notes", project.notes},
                {"models", std::move(models)},
                {"tools", tooling::toJson(project.tools)},
                {"setups", std::move(setups)}};
    if (!project.machines.empty()) {
        Json machines = Json::array();
        for (const auto& m : project.machines) {
            machines.push_back(machine::toJson(m));
        }
        doc["machines"] = std::move(machines);
    }
    if (!project.fittings.empty()) {
        Json fittings = Json::array();
        for (const LatheFitting& f : project.fittings) {
            fittings.push_back(toJson(f));
        }
        doc["fittings"] = std::move(fittings);
    }
    if (!project.workholdings.empty()) {
        Json workholdings = Json::array();
        for (const auto& w : project.workholdings) {
            workholdings.push_back(toJson(w));
        }
        doc["workholdings"] = std::move(workholdings);
    }
    if (!project.posts.empty()) {
        Json posts = Json::array();
        for (const auto& post : project.posts) {
            posts.push_back({{"file", post.file}, {"source", post.source}});
        }
        doc["posts"] = std::move(posts);
    }
    if (!project.snippets.empty()) {
        Json snippets = Json::array();
        for (const Snippet& snippet : project.snippets) {
            snippets.push_back(toJson(snippet));
        }
        doc["snippets"] = std::move(snippets);
    }
    if (!project.inspection.empty()) {
        doc["inspection"] = toJson(project.inspection);
    }
    if (!project.sketches.empty()) {
        Json sketches = Json::array();
        for (const Sketch& s : project.sketches) {
            sketches.push_back(sketchToJson(s));
        }
        doc["sketches"] = std::move(sketches);
    }
    for (const auto& [key, text] :
         {std::pair{"part", &project.part}, std::pair{"material", &project.material},
          std::pair{"programmer", &project.programmer}}) {
        if (!text->empty()) {
            doc[key] = *text; // setup sheets show them (ADR-0012)
        }
    }
    if (!project.variables.empty()) {
        Json variables = Json::array();
        for (const ProjectVariable& v : project.variables) {
            Json vj{{"name", v.name}, {"value", v.value}};
            if (!v.formula.empty()) {
                vj["formula"] = v.formula;
            }
            variables.push_back(std::move(vj));
        }
        doc["variables"] = std::move(variables);
    }
    return doc;
}

Project projectFromJson(Json doc, std::string_view sourceName, std::vector<std::string>* notes,
                        std::vector<Uuid>* earlierZRanges) {
    // Saved before presets had a Link feed (tool library version 7, #331): noteZeroLinkFeeds.
    // (A version that is not a number is left to the upgrade and the schema to refuse.)
    bool beforeLinkFeed = false;
    if (doc.is_object() && doc.contains("tools") && doc.at("tools").is_object()) {
        const Json& tools = doc.at("tools");
        const auto version = tools.find("version");
        beforeLinkFeed =
            version == tools.end() || (version->is_number() && version->get<double>() < 7.0);
    }
    const bool beforeControlLeads = doc.is_object() && doc.contains("version") &&
                                    doc.at("version").is_number() &&
                                    doc.at("version").get<double>() < 9.0;
    const bool beforeTwoStocksToLeave = doc.is_object() && doc.contains("version") &&
                                        doc.at("version").is_number() &&
                                        doc.at("version").get<double>() < 15.0;
    projectFormat().upgrade(doc, sourceName);
    projectSchema().validate(doc, sourceName);
    try {
        Project p;
        p.id = uuidFrom(doc.at("id"));
        p.name = doc.at("name").get<std::string>();
        p.displayUnit =
            parseLengthUnit(doc.value("display_unit", "mm")).value_or(LengthUnit::Millimeter);
        p.notes = doc.value("notes", "");
        p.part = doc.value("part", "");
        p.material = doc.value("material", "");
        p.programmer = doc.value("programmer", "");
        for (const Json& m : doc.at("models")) {
            ModelEntry e;
            e.id = uuidFrom(m.at("id"));
            e.name = m.value("name", "");
            e.sourcePath = m.value("source_path", "");
            e.sha256 = m.at("sha256").get<std::string>();
            e.variableName = m.value("variable_name", "");
            if (m.contains("formulas")) {
                e.formulas = m.at("formulas").get<std::map<std::string, std::string>>();
            }
            if (m.contains("placement")) {
                e.placement = frameFrom(m.at("placement"));
            }
            if (m.contains("dovetail_blank")) {
                const Json& b = m.at("dovetail_blank");
                DovetailBlankSpec spec;
                for (int k = 0; k < 3; ++k) {
                    spec.size[k] = b.at("size").at(static_cast<std::size_t>(k)).get<double>();
                }
                spec.tenon.width = b.at("tenon_width").get<double>();
                spec.tenon.depth = b.at("tenon_depth").get<double>();
                spec.tenon.angleA = degToRad(b.at("angle_a_deg").get<double>());
                spec.tenon.angleB = degToRad(b.at("angle_b_deg").get<double>());
                spec.tenon.slotWidth = b.value("slot_width", 0.0);
                // "slot_depth" of earlier files is not used: a slot is as deep as the tenon.
                spec.tenon.slotOffsets = b.value("slot_offsets", std::vector<double>{});
                spec.tenon.slotAcross = b.value("slot_across", std::vector<double>{});
                e.blank = std::move(spec);
            }
            if (m.contains("soft_jaws")) {
                const Json& j = m.at("soft_jaws");
                SoftJawsSpec spec;
                spec.part = j.at("part").get<std::string>();
                spec.partAt = frameFrom(j.at("part_at"));
                for (std::size_t k = 0; k < spec.blanks.size(); ++k) {
                    spec.blanks[k].sha256 = j.at("blanks").at(k).at("sha256").get<std::string>();
                    spec.blanks[k].solid = j.at("blanks").at(k).value("solid", 0);
                    spec.blanks[k].at = frameFrom(j.at("blanks").at(k).at("at"));
                }
                spec.gap = j.at("gap").get<double>();
                spec.clearance = j.value("clearance", 0.0);
                spec.relief = j.value("corner_relief", 0.0);
                spec.stops = j.value("stops", spec.stops);
                spec.solidStops = j.value("solid_stops", spec.solidStops);
                for (const Json& r : j.value("reliefs", Json::array())) {
                    spec.reliefs.push_back(
                        {r.at("type") == "edge" ? cad::SubShapeType::Edge : cad::SubShapeType::Face,
                         r.at("index").get<int>(), r.at("size").get<double>(), r.value("into", 0)});
                }
                for (const Json& r : j.value("walls", Json::array())) {
                    SoftJawsSpec::Wall wall{r.at("face").get<int>(),
                                            r.at("depth").get<double>(),
                                            r.value("from", 0.0),
                                            {},
                                            vecFrom(r.at("start"))};
                    if (r.contains("to")) {
                        wall.to = r.at("to").get<double>();
                    }
                    spec.walls.push_back(std::move(wall));
                }
                spec.flat = j.value("moving_jaw", "part_shape") == "flat";
                spec.fixed = j.value("fixed_jaw", 0);
                if (j.contains("blanks_model")) {
                    spec.blanksModel = uuidFrom(j.at("blanks_model"));
                }
                if (j.contains("setup_wcs")) {
                    spec.setupWcs = frameFrom(j.at("setup_wcs"));
                }
                e.softJaws = std::move(spec);
            }
            p.models.push_back(std::move(e));
        }
        p.tools =
            tooling::toolLibraryFromJson(doc.at("tools"), fmt::format("{} (tools)", sourceName));
        for (const Json& m : doc.value("machines", Json::array())) {
            p.machines.push_back(
                machine::machineFromJson(m, fmt::format("{} (machine)", sourceName)));
        }
        for (const Json& f : doc.value("fittings", Json::array())) {
            p.fittings.push_back(fittingFromJson(f, fmt::format("{} (fitting)", sourceName)));
        }
        for (const Json& w : doc.value("workholdings", Json::array())) {
            p.workholdings.push_back(
                workholdingFromJson(w, fmt::format("{} (workholding)", sourceName)));
            straightenJawTravel(p.workholdings.back());
        }
        for (const Json& post : doc.value("posts", Json::array())) {
            p.posts.push_back(
                {post.value("file", std::string()), post.at("source").get<std::string>()});
        }
        for (const Json& s : doc.value("snippets", Json::array())) {
            p.snippets.push_back(snippetFromJson(s, fmt::format("{} (snippet)", sourceName)));
        }
        for (const Json& s : doc.at("setups")) {
            p.setups.push_back(setupFrom(s));
        }
        for (const Json& s : doc.value("sketches", Json::array())) {
            p.sketches.push_back(sketchFromJson(s));
        }
        if (doc.contains("inspection")) {
            try {
                p.inspection = inspectionFromJson(doc.at("inspection"));
            } catch (const Error& e) {
                throw Error(ErrorCode::Parse,
                            fmt::format("{} (inspection): {}", sourceName, e.what()));
            }
        }
        for (const Json& v : doc.value("variables", Json::array())) {
            std::string name = v.at("name").get<std::string>();
            std::transform(name.begin(), name.end(), name.begin(), [](char c) {
                return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
            });
            // One of each name, as formulas read it. A name a later version made built-in is
            // kept (the file still opens; the built-in is what formulas read).
            const bool taken =
                std::any_of(p.variables.begin(), p.variables.end(),
                            [&](const ProjectVariable& e) { return e.name == name; });
            if (!isVariableName(name) || taken) {
                throw Error(ErrorCode::Parse,
                            fmt::format("{}: variable '{}' is not a name or is there twice",
                                        sourceName, name));
            }
            p.variables.push_back(
                {name, v.at("value").get<std::string>(), v.value("formula", std::string())});
        }
        adoptStepParameters(p);
        adoptStepDowns(p);
        adoptFaceBoundaries(p);
        mergeRoughingTypes(p);
        adoptLoadLimits(p); // after the older roughing types become 3D roughing
        adoptExplicitFeeds(p, doc);
        adoptToolLengths(p);
        if (beforeControlLeads) {
            adoptControlLeadRadius(p);
        }
        adoptOutlineSides(p);
        adoptTurningHeights(p, earlierZRanges);
        adoptTurningStockToLeave(p, beforeTwoStocksToLeave);
        adoptBackBoreMethods(p);
        adoptLiveTool(p, notes);
        if (beforeLinkFeed && notes) {
            noteZeroLinkFeeds(p, notes);
        }
        adoptBoundarySides(p, notes);
        keepLinkedWorkholdings(p);
        return p;
    } catch (const Json::exception& e) {
        throw Error(ErrorCode::Parse, fmt::format("{}: {}", sourceName, e.what()));
    } catch (const std::bad_optional_access&) {
        throw Error(ErrorCode::Parse, fmt::format("{}: unknown enumeration value", sourceName));
    }
}

std::string writeArchive(const ArchiveContents& contents) {
    ZipWriter w;
    if (!mz_zip_writer_init_heap(&w.zip, 0, 64 * 1024)) {
        throw Error(ErrorCode::Internal, "cannot initialize zip writer");
    }
    auto add = [&](const std::string& name, const std::string& data) {
        if (!mz_zip_writer_add_mem(&w.zip, name.c_str(), data.data(), data.size(),
                                   MZ_DEFAULT_LEVEL)) {
            throw Error(ErrorCode::Internal, "cannot add zip entry " + name);
        }
    };
    add("project.json", contents.projectJson);
    for (const auto& [sha, bytes] : contents.models) {
        add("models/" + sha + ".step", bytes);
    }
    for (const auto& [file, bytes] : contents.machineFiles) {
        add("machines/" + file, bytes);
    }
    if (!contents.toolpathCache.empty()) {
        add("cache/toolpaths.json", contents.toolpathCache);
    }
    void* buffer = nullptr;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&w.zip, &buffer, &size)) {
        throw Error(ErrorCode::Internal, "cannot finalize zip archive");
    }
    std::unique_ptr<void, decltype(&mz_free)> owned(buffer, &mz_free);
    return {static_cast<const char*>(buffer), size};
}

ArchiveContents readArchive(std::string_view bytes, std::string_view sourceName) {
    ZipReader r;
    if (!mz_zip_reader_init_mem(&r.zip, bytes.data(), bytes.size(), 0)) {
        throw Error(ErrorCode::Parse, fmt::format("{}: not an OxCAM project archive", sourceName));
    }
    static const std::regex modelName("^models/([0-9a-f]{64})\\.step$");
    static const std::regex machineName("^machines/(([0-9a-f]{64})\\.(stl|step))$");

    ArchiveContents out;
    bool haveProject = false;
    const mz_uint count = mz_zip_reader_get_num_files(&r.zip);
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&r.zip, i, &stat) || stat.m_is_directory) {
            continue;
        }
        const std::string name = stat.m_filename;
        std::smatch m;
        const bool isProject = name == "project.json";
        const bool isModel = std::regex_match(name, m, modelName);
        const bool isMesh = !isModel && std::regex_match(name, m, machineName);
        const bool isCache = name == "cache/toolpaths.json";
        if (!isProject && !isModel && !isMesh && !isCache) {
            continue;
        }
        if (stat.m_uncomp_size > kMaxEntryBytes) {
            throw Error(ErrorCode::Parse,
                        fmt::format("{}: entry {} is too large", sourceName, name));
        }
        size_t size = 0;
        void* data = mz_zip_reader_extract_to_heap(&r.zip, i, &size, 0);
        if (!data) {
            throw Error(ErrorCode::Parse, fmt::format("{}: cannot extract {}", sourceName, name));
        }
        std::unique_ptr<void, decltype(&mz_free)> owned(data, &mz_free);
        std::string content(static_cast<const char*>(data), size);
        if (isProject) {
            out.projectJson = std::move(content);
            haveProject = true;
        } else if (isCache) {
            out.toolpathCache = std::move(content);
        } else {
            const std::string sha = m[isMesh ? 2 : 1].str();
            if (sha256Hex(content) != sha) {
                throw Error(ErrorCode::Parse,
                            fmt::format("{}: embedded {} {} is corrupt (hash mismatch)", sourceName,
                                        isMesh ? "machine part file" : "model", name));
            }
            if (isMesh) {
                out.machineFiles.emplace(m[1].str(), std::move(content));
            } else {
                out.models.emplace(sha, std::move(content));
            }
        }
    }
    if (!haveProject) {
        throw Error(ErrorCode::Parse, fmt::format("{}: archive has no project.json", sourceName));
    }
    return out;
}

Json shapeRefToJson(const ShapeRef& ref) {
    return shapeRefJson(ref);
}

ShapeRef shapeRefFromJson(const Json& json) {
    return shapeRefFrom(json);
}

} // namespace ocam::document
