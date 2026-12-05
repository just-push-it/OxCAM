// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Wcs.hpp"

#include "ocam/document/Document.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Stock.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Datum.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Units.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace ocam::document {
namespace {

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

Vec3 pickedDirection(const AxisPick& pick) {
    return pick.flip ? Vec3(-pick.direction) : pick.direction;
}

/// `v` made square to the unit `z`; nullopt when (nearly) parallel to it.
std::optional<Vec3> squareTo(const Vec3& v, const Vec3& z) {
    const Vec3 s = v - v.dot(z) * z;
    if (s.norm() < 1e-6) {
        return std::nullopt;
    }
    return Vec3(s.normalized());
}

/// The setup's WCS axes as the columns of a matrix (x, y, z), orthonormal.
Mat3 axesOf(const Setup& setup) {
    const Frame f = setup.wcs.normalized();
    Mat3 m;
    m << f.xAxis, f.yAxis(), f.zAxis;
    return m;
}

/// The face, edge or vertex a reference names, found again on its model by its signature.
std::pair<const cad::Model*, int> resolve(const Document& doc, const ShapeRef& shape) {
    const cad::Model* model = doc.model(shape.modelId);
    if (!model) {
        throw userError("the picked model is not loaded");
    }
    const auto index = cad::matchSubShape(*model, shape.type, shape.signature, shape.index);
    if (!index) {
        throw userError("the picked face, edge or vertex is no longer on the model: pick it again");
    }
    return {model, *index};
}

} // namespace

Frame orientedAxes(const WcsOrientation& o, const Frame& current) {
    Frame f = current.normalized();
    if (o.mode == OrientationMode::Default) {
        f.xAxis = Vec3::UnitX();
        f.zAxis = Vec3::UnitZ();
        return f;
    }
    const Vec3 z = o.z ? Vec3(pickedDirection(*o.z).normalized()) : f.zAxis;
    const bool alongY = o.mode == OrientationMode::YZ;
    // The other axis: the pick's, else the current one, made square to Z.
    const Vec3 wanted = o.first ? pickedDirection(*o.first) : alongY ? f.yAxis() : f.xAxis;
    std::optional<Vec3> other = squareTo(wanted, z);
    if (!other) {
        if (o.first && o.z) {
            throw userError(fmt::format("the {} and Z picks are parallel: pick a face or edge "
                                        "across Z",
                                        alongY ? "Y" : "X"));
        }
        // A new Z along the old axis: any axis square to it.
        other = squareTo(alongY ? Vec3(-f.zAxis) : f.zAxis, z);
        if (!other) {
            other = Vec3(z.unitOrthogonal());
        }
    }
    f.zAxis = z;
    f.xAxis = alongY ? Vec3(other->cross(z)) : *other;
    return f.normalized();
}

void setOrientation(Setup& setup, const WcsOrientation& orientation) {
    const Frame after = orientedAxes(orientation, setup.wcs);
    setup.wcs.xAxis = after.xAxis;
    setup.wcs.zAxis = after.zAxis;
    setup.orientation = orientation;
}

Vec3 axisOfShape(const Document& doc, const ShapeRef& shape) {
    const auto [model, index] = resolve(doc, shape);
    const ModelEntry* entry = doc.project().findModel(shape.modelId);
    const cad::DatumGeometry g = cad::datumGeometry(*model, shape.type, index);
    if (g.shape == cad::DatumGeometry::Shape::Point || g.direction.norm() < 1e-9) {
        throw userError("pick a flat or round face, or a straight or circular edge");
    }
    return (entry->placement.toParent().linear() * g.direction).normalized();
}

Vec3 pointOfShape(const Document& doc, const ShapeRef& shape) {
    const auto [model, index] = resolve(doc, shape);
    const ModelEntry* entry = doc.project().findModel(shape.modelId);
    return entry->placement.toParent() * cad::datumGeometry(*model, shape.type, index).point;
}

geom3d::Aabb3 originBox(const Document& doc, const Setup& setup, OriginFrom from) {
    const Mat3 axes = axesOf(setup);
    geom3d::Aabb3 box;
    auto add = [&](const Vec3& projectPoint) {
        box.extend(axes.transpose() * projectPoint);
    };
    switch (from) {
    case OriginFrom::StockBox: {
        const auto stock = doc.stockShape(setup.id);
        if (!stock) {
            throw userError("the setup's stock cannot be resolved");
        }
        if (stock->kind == StockShape::Kind::Model) {
            // A stock model: its box along these axes, as the part's.
            const auto b = stock->model ? doc.modelBounds(*stock->model, axes) : std::nullopt;
            if (!b) {
                throw userError("the setup's stock cannot be resolved");
            }
            box.extend(b->min);
            box.extend(b->max);
        } else if (stock->kind == StockShape::Kind::Box) {
            for (const Vec3& c : stock->corners()) {
                add(c);
            }
        } else if (stock->kind == StockShape::Kind::Hex) {
            for (const Vec3& c : stock->hexCorners()) {
                add(c);
            }
        } else {
            // A cylinder's exact extent along each axis.
            const Vec3 a = stock->axis.normalized();
            Vec3 lo, hi;
            for (int k = 0; k < 3; ++k) {
                const Vec3 u = axes.col(k);
                const double c = a.dot(u);
                const double r = 0.5 * stock->diameter * std::sqrt(std::max(0.0, 1.0 - c * c));
                const double s0 = stock->base.dot(u);
                const double s1 = s0 + stock->length * c;
                lo[k] = std::min(s0, s1) - r;
                hi[k] = std::max(s0, s1) + r;
            }
            box.extend(lo);
            box.extend(hi);
        }
        break;
    }
    case OriginFrom::PartBox: {
        const auto b = setup.modelId ? doc.modelBounds(*setup.modelId, axes) : std::nullopt;
        if (!b || b->isEmpty()) {
            throw userError("the setup has no part model");
        }
        box = *b;
        break;
    }
    case OriginFrom::FixtureBox: {
        for (const Uuid& id : setup.fixtures) {
            if (const auto b = doc.modelBounds(id, axes); b && !b->isEmpty()) {
                box.extend(*b);
            }
        }
        if (const auto pose = setupWorkholdingPose(doc, setup)) {
            const Transform3 wcsToProject = setup.wcs.toParent();
            for (const PosedPart& part : pose->parts) {
                const cad::Model* m = posedPartModel(doc, part);
                if (!m) {
                    continue;
                }
                const geom3d::Aabb3 local = m->info().bounds;
                if (local.isEmpty()) {
                    continue;
                }
                for (int c = 0; c < 8; ++c) {
                    add(wcsToProject * part.toWcs *
                        Vec3((c & 1) ? local.max.x() : local.min.x(),
                             (c & 2) ? local.max.y() : local.min.y(),
                             (c & 4) ? local.max.z() : local.min.z()));
                }
            }
        }
        if (box.isEmpty()) {
            throw userError("the setup has no fixtures or workholding to measure from");
        }
        break;
    }
    case OriginFrom::Point:
        throw userError("a picked point has no box");
    }
    return box;
}

Vec3 originReference(const Document& doc, const Setup& setup, const WcsOrigin& origin) {
    if (origin.from == OriginFrom::Point) {
        if (origin.point) {
            return pointOfShape(doc, *origin.point);
        }
        if (origin.workholdingPoint) {
            return workholdingPoint(doc, setup, *origin.workholdingPoint).point;
        }
        throw userError("pick the point the WCS origin is at");
    }
    const geom3d::Aabb3 box = originBox(doc, setup, origin.from);
    const Mat3 axes = axesOf(setup);
    Vec3 along;
    for (int k = 0; k < 3; ++k) {
        const int at = origin.box[static_cast<std::size_t>(k)];
        along[k] = at <= 0 ? box.min[k] : at >= 2 ? box.max[k] : 0.5 * (box.min[k] + box.max[k]);
    }
    return axes * along;
}

std::optional<Vec3> resolveWcsOrigin(const Document& doc, const Setup& setup) {
    if (!setup.originFrom) {
        return std::nullopt;
    }
    return originReference(doc, setup, *setup.originFrom) +
           axesOf(setup) * setup.originFrom->offset;
}

// -- A change of the WCS keeps the work where it is (DL-0103) --------------------------------

namespace {

/// A setup's WCS axes as the columns of a matrix, or nullopt for axes that are not usable.
std::optional<Mat3> wcsAxes(const Setup& setup) {
    try {
        return axesOf(setup);
    } catch (const Error&) {
        return std::nullopt;
    }
}

/// How the old WCS axes lie along the new ones when the new axes are the old ones in another
/// order or sense: old axis j is new axis `to[j]`, the same way (`sign` +1) or the other way.
struct AxisMap {
    std::array<int, 3> to{0, 1, 2};
    std::array<int, 3> sign{1, 1, 1};

    /// The new axis and sense of old axis `oldAxis`.
    std::pair<int, int> of(int oldAxis) const {
        return {to[static_cast<std::size_t>(oldAxis)], sign[static_cast<std::size_t>(oldAxis)]};
    }
};

/// The map from the axes `before` to `after` (columns, project frame); nullopt when they are not
/// square to each other.
std::optional<AxisMap> squareMap(const Mat3& before, const Mat3& after) {
    const Mat3 m = after.transpose() * before; // old WCS coordinates to new
    AxisMap map;
    for (int j = 0; j < 3; ++j) {
        int found = -1;
        for (int i = 0; i < 3; ++i) {
            const double c = m(i, j);
            if (std::abs(std::abs(c) - 1.0) < 1e-9) {
                found = i;
                map.sign[static_cast<std::size_t>(j)] = c > 0.0 ? 1 : -1;
            } else if (std::abs(c) > 1e-9) {
                return std::nullopt;
            }
        }
        if (found < 0) {
            return std::nullopt;
        }
        map.to[static_cast<std::size_t>(j)] = found;
    }
    return map;
}

bool isLathe(const Project& project, const Setup& setup) {
    return machineFor(project, setup).isLathe();
}

/// The direction the stock's X takes in the workholding (DL-0100), WCS: the holding frame of
/// `up` turned by `rotation` about it.
Vec3 holdingX(const Vec3& up, int rotation) {
    const Mat3 frame = holdingFrame(up);
    const double a = degToRad(static_cast<double>(rotation));
    return frame * Vec3(std::round(std::cos(a)), std::round(std::sin(a)), 0.0);
}

/// The workholding re-expressed in the new axes: the same up and stock X in the project.
SetupWorkholding reexpressed(const SetupWorkholding& sw, bool lathe, const Mat3& before,
                             const Mat3& after) {
    const Mat3 toNew = after.transpose() * before;
    // A lathe's workholding stands on its spindle axis, WCS Z, whatever the setup says.
    const Vec3 upBefore = lathe ? Vec3(Vec3::UnitZ()) : Vec3(sw.up.normalized());
    const Vec3 upAfter = toNew * upBefore;
    const Vec3 x = toNew * holdingX(upBefore, sw.rotation);
    SetupWorkholding out = sw;
    if (!lathe) {
        out.up = Vec3(std::round(upAfter.x()), std::round(upAfter.y()), std::round(upAfter.z()));
    }
    for (int rotation = 0; rotation < 360; rotation += 90) {
        if ((holdingX(lathe ? Vec3(Vec3::UnitZ()) : out.up, rotation) - x).norm() < 1e-6) {
            out.rotation = rotation;
            return out;
        }
    }
    throw userError("the workholding cannot be turned onto the new WCS axes");
}

/// Box, cylinder, tube and hex stock given along the WCS axes (not in the project frame, as
/// earlier files kept fixed stock until it was edited).
bool alongWcsAxes(const Stock& s) {
    const bool kind = s.kind == StockKind::Box || s.kind == StockKind::Cylinder ||
                      s.kind == StockKind::Tube || s.kind == StockKind::Hex;
    return kind && !(s.size == StockSize::Fixed && (s.boxCorners || s.cylinderPlacement));
}

/// The stock's values re-expressed along the new axes, as near as they go: the sizes, positions
/// and shifts on the axes they are now on, a side's offsets on the side it now is.
Stock reexpressed(const Stock& s, const AxisMap& map) {
    Stock out = s;
    for (int j = 0; j < 3; ++j) {
        const auto [i, sign] = map.of(j);
        out.boxSize[i] = s.boxSize[j];
        StockPosition at = s.position[static_cast<std::size_t>(j)];
        if (sign < 0) {
            if (at.side == StockSide::Min) {
                at.side = StockSide::Max;
            } else if (at.side == StockSide::Max) {
                at.side = StockSide::Min;
            } else {
                at.offset = -at.offset;
            }
        }
        out.position[static_cast<std::size_t>(i)] = at;
    }
    if (s.kind == StockKind::Box) {
        // Top and bottom are along Z; the sides across it.
        const auto [z, sign] = map.of(2);
        if (z == 2 && sign < 0) {
            std::swap(out.offsetTop, out.offsetBottom);
        } else if (z != 2) {
            // Z now across: as near as one offset at the sides goes (checked after).
            out.offsetTop = s.offsetSide;
            out.offsetBottom = s.offsetSide;
        }
    } else if (s.axis >= 0 && s.axis <= 2) {
        // A bar's top and bottom are its + and - ends along its axis.
        const auto [k, sign] = map.of(s.axis);
        out.axis = k;
        out.flats = map.of(hexFlatsAxis(s)).first;
        if (sign < 0) {
            std::swap(out.offsetTop, out.offsetBottom);
        }
    }
    return out;
}

/// Whether two resolved stocks are the same solid in the project (to 1e-6 mm).
bool samePlace(const StockShape& a, const StockShape& b) {
    constexpr double kTol = 1e-6;
    auto within = [&](const auto& p, const auto& q) {
        return std::all_of(p.begin(), p.end(), [&](const Vec3& v) {
            return std::any_of(q.begin(), q.end(),
                               [&](const Vec3& w) { return (v - w).norm() < kTol; });
        });
    };
    auto sameSet = [&](const auto& p, const auto& q) {
        return within(p, q) && within(q, p);
    };
    if (a.kind != b.kind || std::abs(a.innerDiameter - b.innerDiameter) > kTol) {
        return false;
    }
    switch (a.kind) {
    case StockShape::Kind::Box:
        return sameSet(a.corners(), b.corners());
    case StockShape::Kind::Hex:
        return sameSet(a.hexCorners(), b.hexCorners());
    case StockShape::Kind::Cylinder: {
        const std::array<Vec3, 2> ea{a.base, Vec3(a.base + a.axis * a.length)};
        const std::array<Vec3, 2> eb{b.base, Vec3(b.base + b.axis * b.length)};
        return std::abs(a.diameter - b.diameter) < kTol && sameSet(ea, eb);
    }
    case StockShape::Kind::Model:
        return a.model == b.model;
    }
    return false;
}

/// `s` made fixed stock that is the solid `shape` along the new axes `after` (a box along them,
/// or a bar along its axis, centred across it on the part's box `part` as bars are).
Stock fixedAt(const Stock& s, const StockShape& shape, const Mat3& after,
              const geom3d::Aabb3& part) {
    Stock out = s;
    out.size = StockSize::Fixed;
    if (shape.kind == StockShape::Kind::Box) {
        geom3d::Aabb3 box;
        for (const Vec3& c : shape.corners()) {
            box.extend(after.transpose() * c);
        }
        for (int a = 0; a < 3; ++a) {
            out.boxSize[a] = box.max[a] - box.min[a];
            out.position[static_cast<std::size_t>(a)] =
                stockPositionFrom(StockSide::Centre, box.min[a], box.max[a], part, a);
        }
        return out;
    }
    const int k = out.axis;
    const double a0 = after.col(k).dot(shape.base);
    const double a1 = after.col(k).dot(Vec3(shape.base + shape.axis * shape.length));
    out.diameter = shape.diameter;
    out.length = shape.length;
    out.position = {};
    out.position[static_cast<std::size_t>(k)] =
        stockPositionFrom(StockSide::Centre, std::min(a0, a1), std::max(a0, a1), part, k);
    return out;
}

std::string setupName(const Setup& setup) {
    return setup.name.empty() ? std::string("the setup") : fmt::format("setup '{}'", setup.name);
}

} // namespace

void keepWorkInPlace(const Document& doc, const Project& before, Project& next) {
    const bool sameModels = before.models == next.models;
    const ModelBoundsFn bounds = [&doc](const Uuid& id, const Mat3& axes) {
        return doc.modelBounds(id, axes);
    };
    const ModelRadiusFn radius = [&doc](const Uuid& id, const Vec3& p, const Vec3& d) {
        return doc.modelRadius(id, p, d);
    };
    const ModelReachFn reach = [&doc](const Uuid& id, const Vec3& p, const Vec3& d) {
        return doc.modelReach(id, p, d);
    };
    for (Setup& s : next.setups) {
        const Setup* was = before.findSetup(s.id);
        if (!was) {
            continue;
        }
        const auto axesBefore = wcsAxes(*was);
        const auto axesAfter = wcsAxes(s);
        if (!axesBefore || !axesAfter || (*axesBefore - *axesAfter).norm() < 1e-12) {
            continue; // the origin alone: nothing is placed from it
        }
        const bool lathe = isLathe(next, s);
        if (lathe && (axesBefore->col(2) - axesAfter->col(2)).norm() > 1e-9) {
            continue; // a new spindle axis: the part is chucked again
        }
        // What the change did not set itself, and that is given along the WCS axes.
        const bool holding = s.workholding && s.workholding == was->workholding &&
                             !linksWorkholding(s) && !linksWorkholding(*was);
        const bool stock = s.stock == was->stock && alongWcsAxes(s.stock);
        const std::optional<AxisMap> map = squareMap(*axesBefore, *axesAfter);
        if (!map) {
            if (holding) {
                throw userError(fmt::format(
                    "The new WCS of {} is not square to the current one, so its workholding, "
                    "which stands along a WCS axis, would move around the part. Pick axes along "
                    "or across the current ones, or take the workholding off, change the WCS and "
                    "set the workholding up again.",
                    setupName(s)));
            }
            if (stock && s.stock.size == StockSize::Fixed) {
                throw userError(fmt::format(
                    "The new WCS of {} is not square to the current one, so its fixed stock, "
                    "which lies along the WCS axes, would turn around the part. Pick axes along "
                    "or across the current ones, or size the stock from the part first.",
                    setupName(s)));
            }
            continue; // stock sized from the part is fitted along the new axes
        }
        if (holding) {
            s.workholding = reexpressed(*s.workholding, lathe, *axesBefore, *axesAfter);
        }
        if (!stock) {
            continue;
        }
        s.stock = reexpressed(s.stock, *map);
        if (!sameModels) {
            continue; // measured on the models as they were
        }
        const auto then = resolveStock(before, *was, bounds, radius, reach);
        if (!then) {
            continue; // nothing to keep in place
        }
        const auto now = resolveStock(next, s, bounds, radius, reach);
        if (now && samePlace(*then, *now)) {
            continue;
        }
        // Sized from the part with offsets or rounding that the new axes put on other sides:
        // fixed where it is.
        geom3d::Aabb3 part;
        if (s.modelId) {
            const auto b = doc.modelBounds(*s.modelId, *axesAfter);
            if (!b || b->isEmpty()) {
                continue;
            }
            part = *b;
        } else {
            part.extend(Vec3::Zero());
        }
        s.stock = fixedAt(s.stock, *then, *axesAfter, part);
    }
}

void keepPlacementsInPlace(const Document& doc, const Project& before, Project& next) {
    for (Setup& s : next.setups) {
        const Setup* was = before.findSetup(s.id);
        if (!was || !s.placement || s.placement != was->placement || isLathe(next, s)) {
            continue;
        }
        const auto axesBefore = wcsAxes(*was);
        const auto axesAfter = wcsAxes(s);
        if (!axesBefore || !axesAfter) {
            continue;
        }
        const bool turned = (*axesBefore - *axesAfter).norm() > 1e-12;
        const bool changed = turned || was->orientation != s.orientation ||
                             was->originFrom != s.originFrom ||
                             (!s.originFrom && (was->wcs.origin - s.wcs.origin).norm() > 1e-12);
        if (!changed) {
            continue; // the origin followed the stock or the workholding: the work goes with it
        }
        SetupPlacement& p = *s.placement;
        if (!p.resolvedFromWork()) {
            if (!p.workPoint && (was->wcs.origin - s.wcs.origin).norm() > 1e-9) {
                p.mountPoint = MountPoint::Picked;
                p.workPoint = was->wcs.origin;
                p.workPointOn = "where the WCS origin was";
            }
            continue;
        }
        if (p.mountPoint == MountPoint::WorkholdingDatum || !turned) {
            continue; // on the workholding, or a box that has not turned
        }
        if (const auto map = squareMap(*axesBefore, *axesAfter)) {
            std::array<int, 3> box = p.mountBox;
            for (int j = 0; j < 3; ++j) {
                const auto [i, sign] = map->of(j);
                const int at = p.mountBox[static_cast<std::size_t>(j)];
                box[static_cast<std::size_t>(i)] = sign > 0 ? at : 2 - at;
            }
            p.mountBox = box;
            continue;
        }
        // A box along other axes: the point it was at.
        try {
            const Setup placed = withPlacedWorkholding(doc, *was);
            p.mountPoint = MountPoint::Picked;
            p.workPoint = placed.placement->workPoint;
            p.workPointOn = "where the mounting point was";
        } catch (const Error&) {
            // left as it is; the placement page says why it cannot be found
        }
    }
}

} // namespace ocam::document
