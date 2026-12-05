// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Sketch.hpp"

#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <utility>

namespace ocam::document {

namespace {

using K = sketch::ConstraintKind;

struct KeyName {
    K kind;
    std::string_view key;
};
constexpr KeyName kKeys[] = {
    {K::Coincident, "coincident"},
    {K::Midpoint, "midpoint"},
    {K::PointOnLine, "point_on_line"},
    {K::PointOnCircle, "point_on_circle"},
    {K::Horizontal, "horizontal"},
    {K::Vertical, "vertical"},
    {K::Parallel, "parallel"},
    {K::Perpendicular, "perpendicular"},
    {K::Equal, "equal"},
    {K::Tangent, "tangent"},
    {K::Concentric, "concentric"},
    {K::Symmetric, "symmetric"},
    {K::Fix, "fix"},
    {K::Distance, "distance"},
    {K::HorizontalDistance, "horizontal_distance"},
    {K::VerticalDistance, "vertical_distance"},
    {K::Length, "length"},
    {K::Radius, "radius"},
    {K::Diameter, "diameter"},
    {K::Angle, "angle"},
};

} // namespace

bool isDimension(sketch::ConstraintKind kind) noexcept {
    switch (kind) {
    case K::Distance:
    case K::HorizontalDistance:
    case K::VerticalDistance:
    case K::Length:
    case K::Radius:
    case K::Diameter:
    case K::Angle:
        return true;
    default:
        return false;
    }
}

std::string_view constraintKey(sketch::ConstraintKind kind) noexcept {
    for (const KeyName& k : kKeys) {
        if (k.kind == kind) {
            return k.key;
        }
    }
    return "coincident";
}

std::optional<sketch::ConstraintKind> constraintFromKey(std::string_view key) noexcept {
    for (const KeyName& k : kKeys) {
        if (k.key == key) {
            return k.kind;
        }
    }
    return std::nullopt;
}

std::string_view shapeKey(SketchShape shape) noexcept {
    switch (shape) {
    case SketchShape::Point:
        return "point";
    case SketchShape::Line:
        return "line";
    case SketchShape::Circle:
        return "circle";
    case SketchShape::Arc:
        return "arc";
    }
    return "point";
}

std::optional<SketchShape> shapeFromKey(std::string_view key) noexcept {
    for (const SketchShape s :
         {SketchShape::Point, SketchShape::Line, SketchShape::Circle, SketchShape::Arc}) {
        if (shapeKey(s) == key) {
            return s;
        }
    }
    return std::nullopt;
}

std::string_view freedomName(sketch::Freedom freedom) noexcept {
    switch (freedom) {
    case sketch::Freedom::Under:
        return "under-constrained";
    case sketch::Freedom::Fully:
        return "fully constrained";
    case sketch::Freedom::Over:
        return "over-constrained";
    }
    return "";
}

const SketchEntity* Sketch::find(int wanted) const {
    const auto it = std::find_if(entities.begin(), entities.end(),
                                 [wanted](const SketchEntity& e) { return e.id == wanted; });
    return it == entities.end() ? nullptr : &*it;
}

SketchEntity* Sketch::find(int wanted) {
    return const_cast<SketchEntity*>(std::as_const(*this).find(wanted));
}

const SketchConstraint* Sketch::findConstraint(int wanted) const {
    const auto it = std::find_if(constraints.begin(), constraints.end(),
                                 [wanted](const SketchConstraint& c) { return c.id == wanted; });
    return it == constraints.end() ? nullptr : &*it;
}

int Sketch::nextId() const {
    int next = 1;
    for (const SketchEntity& e : entities) {
        next = std::max(next, e.id + 1);
    }
    for (const SketchConstraint& c : constraints) {
        next = std::max(next, c.id + 1);
    }
    return next;
}

Vec2 Sketch::point(int pointId) const {
    const SketchEntity* e = find(pointId);
    if (!e || e->shape != SketchShape::Point) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("sketch '{}' has no point {}", name, pointId));
    }
    return e->at;
}

Transform3 Sketch::toProject() const {
    const Vec3 z = normal.normalized();
    Vec3 x = xAxis - xAxis.dot(z) * z;
    if (x.norm() < 1e-12) {
        x = z.unitOrthogonal();
    }
    x.normalize();
    Transform3 t = Transform3::Identity();
    t.linear().col(0) = x;
    t.linear().col(1) = z.cross(x);
    t.linear().col(2) = z;
    t.translation() = origin;
    return t;
}

std::vector<std::string> validateSketch(const Sketch& sketch) {
    std::vector<std::string> problems;
    std::set<int> ids;
    const auto add = [&](std::string text) {
        problems.push_back(fmt::format("sketch '{}': {}", sketch.name, text));
    };
    for (const SketchEntity& e : sketch.entities) {
        if (e.id <= 0 || !ids.insert(e.id).second) {
            add(fmt::format("entity id {} is not unique and above 0", e.id));
        }
    }
    for (const SketchConstraint& c : sketch.constraints) {
        if (c.id <= 0 || !ids.insert(c.id).second) {
            add(fmt::format("constraint id {} is not unique and above 0", c.id));
        }
    }
    const auto isPoint = [&](int id) {
        const SketchEntity* p = sketch.find(id);
        return p && p->shape == SketchShape::Point;
    };
    for (const SketchEntity& e : sketch.entities) {
        const int needs = e.shape == SketchShape::Line     ? 2
                          : e.shape == SketchShape::Circle ? 1
                          : e.shape == SketchShape::Arc    ? 3
                                                           : 0;
        for (int k = 0; k < needs; ++k) {
            if (!isPoint(e.points[static_cast<std::size_t>(k)])) {
                add(fmt::format("{} {} refers to point {}, which is not there", shapeKey(e.shape),
                                e.id, e.points[static_cast<std::size_t>(k)]));
            }
        }
        if (e.shape == SketchShape::Circle && !(e.radius > 0.0)) {
            add(fmt::format("circle {} has no radius", e.id));
        }
    }
    for (const SketchConstraint& c : sketch.constraints) {
        for (const int ref : c.refs) {
            if (ref != 0 && !sketch.find(ref)) {
                add(fmt::format("{} constraint {} refers to entity {}, which is not there",
                                constraintKey(c.kind), c.id, ref));
            }
        }
    }
    if (problems.empty()) {
        // The kinds of the entities each constraint takes: the solver's checks.
        try {
            Sketch copy = sketch;
            (void)solveSketch(copy);
        } catch (const Error& e) {
            add(e.what());
        }
    }
    return problems;
}

SketchStatus solveSketch(Sketch& sk, const std::vector<int>& hold) {
    sketch::System sys;
    std::map<int, sketch::Id> idOf; // sketch entity id -> system id
    // Points first (fixed ones where they are held), then the shapes made of them.
    for (const SketchConstraint& c : sk.constraints) {
        if (c.kind == K::Fix) {
            if (SketchEntity* p = sk.find(c.refs[0]); p && p->shape == SketchShape::Point) {
                p->at = c.at;
            }
        }
    }
    for (const SketchEntity& e : sk.entities) {
        if (e.shape == SketchShape::Point) {
            idOf[e.id] = sys.addPoint(e.at);
        }
    }
    const auto pointOf = [&](const SketchEntity& e, int k) {
        const auto it = idOf.find(e.points[static_cast<std::size_t>(k)]);
        if (it == idOf.end() || sk.find(it->first)->shape != SketchShape::Point) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("sketch '{}': {} {} refers to a point that is not there",
                                    sk.name, shapeKey(e.shape), e.id));
        }
        return it->second;
    };
    for (const SketchEntity& e : sk.entities) {
        switch (e.shape) {
        case SketchShape::Point:
            break;
        case SketchShape::Line:
            idOf[e.id] = sys.addLine(pointOf(e, 0), pointOf(e, 1));
            break;
        case SketchShape::Circle:
            idOf[e.id] = sys.addCircle(pointOf(e, 0), e.radius);
            break;
        case SketchShape::Arc:
            idOf[e.id] = sys.addArc(pointOf(e, 0), pointOf(e, 1), pointOf(e, 2));
            break;
        }
    }
    std::vector<int> constraintOf; // system constraint id -> sketch constraint id
    for (const SketchConstraint& c : sk.constraints) {
        std::array<sketch::Id, 3> refs{-1, -1, -1};
        for (std::size_t k = 0; k < 3; ++k) {
            if (c.refs[k] != 0) {
                const auto it = idOf.find(c.refs[k]);
                if (it == idOf.end()) {
                    throw Error(ErrorCode::InvalidArgument,
                                fmt::format("sketch '{}': {} constraint {} refers to entity {}, "
                                            "which is not there",
                                            sk.name, constraintKey(c.kind), c.id, c.refs[k]));
                }
                refs[k] = it->second;
            }
        }
        try {
            const sketch::Id id = sys.addConstraint(c.kind, refs[0], refs[1], refs[2], c.value);
            if (static_cast<std::size_t>(id) >= constraintOf.size()) {
                constraintOf.resize(static_cast<std::size_t>(id) + 1, 0);
            }
            constraintOf[static_cast<std::size_t>(id)] = c.id;
        } catch (const Error& e) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("sketch '{}', constraint {}: {}", sk.name, c.id, e.what()));
        }
    }
    sketch::SolveOptions options;
    for (const int h : hold) {
        if (const auto it = idOf.find(h); it != idOf.end()) {
            options.hold.push_back(it->second);
        }
    }
    const sketch::SolveResult r = sys.solve(options);
    for (SketchEntity& e : sk.entities) {
        const sketch::Id id = idOf.at(e.id);
        if (e.shape == SketchShape::Point) {
            e.at = sys.point(id);
        } else if (e.shape == SketchShape::Circle) {
            e.radius = sys.radius(id);
        }
    }
    SketchStatus status;
    status.solved = r.solved;
    status.dof = r.dof;
    status.freedom = r.freedom;
    for (const sketch::Id c : r.redundant) {
        status.redundant.push_back(constraintOf.at(static_cast<std::size_t>(c)));
    }
    for (const sketch::Id c : r.conflicting) {
        status.conflicting.push_back(constraintOf.at(static_cast<std::size_t>(c)));
    }
    for (const SketchEntity& e : sk.entities) {
        if (sys.entityFree().at(static_cast<std::size_t>(idOf.at(e.id)))) {
            status.freeEntities.push_back(e.id);
        }
    }
    return status;
}

SketchProfiles sketchProfiles(const Sketch& sk, double tol) {
    SketchProfiles out;
    std::vector<geom2d::Polyline> loops;
    // Ends that meet: point ids joined by where they are (within tol).
    std::map<int, int> node;
    std::vector<Vec2> nodeAt;
    const auto nodeOf = [&](int pointId) {
        if (const auto it = node.find(pointId); it != node.end()) {
            return it->second;
        }
        const Vec2 p = sk.point(pointId);
        for (std::size_t k = 0; k < nodeAt.size(); ++k) {
            if ((nodeAt[k] - p).norm() <= tol) {
                node[pointId] = static_cast<int>(k);
                return static_cast<int>(k);
            }
        }
        nodeAt.push_back(p);
        node[pointId] = static_cast<int>(nodeAt.size()) - 1;
        return node[pointId];
    };
    struct Curve {
        int from = 0;
        int to = 0;
        double bulge = 0.0; ///< From `from` to `to`.
    };
    std::vector<Curve> curves;
    for (const SketchEntity& e : sk.entities) {
        if (e.construction) {
            continue;
        }
        if (e.shape == SketchShape::Circle) {
            loops.push_back(geom2d::Polyline::circle(sk.point(e.points[0]), e.radius));
        } else if (e.shape == SketchShape::Line) {
            const int a = nodeOf(e.points[0]);
            const int b = nodeOf(e.points[1]);
            if (a != b) {
                curves.push_back({a, b, 0.0});
            }
        } else if (e.shape == SketchShape::Arc) {
            const Vec2 c = sk.point(e.points[0]);
            const Vec2 s = sk.point(e.points[1]) - c;
            const Vec2 t = sk.point(e.points[2]) - c;
            double sweep = std::atan2(s.x() * t.y() - s.y() * t.x(), s.dot(t));
            if (sweep <= 0.0) {
                sweep += 2.0 * std::numbers::pi; // counter-clockwise from the start
            }
            const int a = nodeOf(e.points[1]);
            const int b = nodeOf(e.points[2]);
            if (a == b) {
                loops.push_back(geom2d::Polyline::circle(c, s.norm()));
            } else {
                curves.push_back({a, b, geom2d::bulgeFromSweep(sweep)});
            }
        }
    }
    // Walk the curves into chains: from a curve, on through any unused curve at its end.
    std::vector<bool> used(curves.size(), false);
    for (std::size_t first = 0; first < curves.size(); ++first) {
        if (used[first]) {
            continue;
        }
        used[first] = true;
        std::vector<geom2d::Vertex> vertices{{nodeAt[curves[first].from], curves[first].bulge}};
        const int start = curves[first].from;
        int end = curves[first].to;
        bool closed = false;
        while (!closed) {
            if (end == start) {
                closed = true;
                break;
            }
            bool found = false;
            for (std::size_t k = 0; k < curves.size() && !found; ++k) {
                if (used[k]) {
                    continue;
                }
                if (curves[k].from == end) {
                    vertices.push_back({nodeAt[end], curves[k].bulge});
                    end = curves[k].to;
                    found = true;
                } else if (curves[k].to == end) {
                    vertices.push_back({nodeAt[end], -curves[k].bulge});
                    end = curves[k].from;
                    found = true;
                }
                used[k] = used[k] || found;
            }
            if (!found) {
                break;
            }
        }
        if (closed) {
            loops.emplace_back(std::move(vertices), true);
        } else {
            out.openEnds.push_back(nodeAt[start]);
            out.openEnds.push_back(nodeAt[end]);
        }
    }
    out.regions = geom2d::buildRegions(std::move(loops), tol);
    return out;
}

} // namespace ocam::document
