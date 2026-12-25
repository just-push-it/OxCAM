// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Wcs.hpp"

#include "ocam/document/Document.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Datum.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Units.hpp>

#include <fmt/format.h>

#include <algorithm>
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

Mat3 axesOf(const Frame& frame) {
    const Frame f = frame.normalized();
    Mat3 m;
    m << f.xAxis, f.yAxis(), f.zAxis;
    return m;
}

/// Keeps the WCS origin's reference where it is when the WCS axes turn from `before` to `after`
/// (columns, project frame): a picked point's offset is taken into the new axes; a box point is
/// named again along them when they are the old ones in another order or reversed (a flip, a
/// quarter turn), where the boxes are the same boxes. Other turns leave the box point as chosen.
void keepOriginPoint(Setup& setup, const Mat3& before, const Mat3& after) {
    if (!setup.originFrom) {
        return;
    }
    WcsOrigin& o = *setup.originFrom;
    const Mat3 turn = before.transpose() * after; // new axes in the old ones
    if (turn.isIdentity(1e-12)) {
        return;
    }
    if (o.from == OriginFrom::Point) {
        o.offset = turn.transpose() * o.offset;
        return;
    }
    std::array<int, 3> from{};
    std::array<double, 3> sign{};
    for (int j = 0; j < 3; ++j) {
        int i = 0;
        turn.col(j).cwiseAbs().maxCoeff(&i);
        if (std::abs(std::abs(turn(i, j)) - 1.0) > 1e-9) {
            return;
        }
        from[static_cast<std::size_t>(j)] = i;
        sign[static_cast<std::size_t>(j)] = turn(i, j) > 0.0 ? 1.0 : -1.0;
    }
    const WcsOrigin was = o;
    for (std::size_t j = 0; j < 3; ++j) {
        const auto i = static_cast<std::size_t>(from[j]);
        o.box[j] = sign[j] > 0.0 ? was.box[i] : 2 - was.box[i];
        o.offset[static_cast<int>(j)] = sign[j] * was.offset[static_cast<int>(i)];
    }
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

WcsOrientation flipAxis(const WcsOrientation& orientation, OrientationAxis axis, bool on,
                        const Frame& current) {
    WcsOrientation o = orientation;
    if (o.mode == OrientationMode::Default) {
        return o;
    }
    std::optional<AxisPick>& pick = axis == OrientationAxis::Z ? o.z : o.first;
    if (pick && pick->current) {
        // Unflipped, it gives the axis it was flipped from once more: setOrientation and
        // setStockOrientation turn the axes back, then drop it (no pick again).
        pick->flip = on;
        return o;
    }
    if (pick) {
        pick->flip = on;
        return o;
    }
    if (!on) {
        return o;
    }
    // The axis as the orientation gives it now, stored once and flipped.
    const Frame f = orientedAxes(orientation, current);
    const bool z = axis == OrientationAxis::Z;
    const bool alongY = o.mode == OrientationMode::YZ;
    const Vec3 direction = z ? f.zAxis : alongY ? f.yAxis() : f.xAxis;
    pick = AxisPick{fmt::format("Current {} (flipped)", z        ? "Z"
                                                        : alongY ? "Y"
                                                                 : "X"),
                    std::nullopt, direction.normalized(), true, true};
    return o;
}

namespace {

/// `o` without an axis flipped with no pick and unflipped again (flipAxis): once the axes are
/// worked out with it, they are back where it was flipped from, and the axis has no pick.
WcsOrientation withoutUnflipped(WcsOrientation o) {
    for (auto* pick : {&o.first, &o.z}) {
        if (*pick && (*pick)->current && !(*pick)->flip) {
            pick->reset();
        }
    }
    return o;
}

} // namespace

void setOrientation(Setup& setup, const WcsOrientation& orientation) {
    const Mat3 before = axesOf(setup.wcs);
    Frame after = orientedAxes(orientation, setup.wcs);
    if (orientation.mode == OrientationMode::Default && setup.stockAxes) {
        // The stock's axes (DL-0103), as keepStockAxes keeps them.
        after.xAxis = setup.stockAxes->matrix().col(0);
        after.zAxis = setup.stockAxes->matrix().col(2);
    }
    setup.wcs.xAxis = after.xAxis;
    setup.wcs.zAxis = after.zAxis;
    setup.orientation = withoutUnflipped(orientation);
    keepOriginPoint(setup, before, axesOf(setup.wcs));
}

void setStockOrientation(Setup& setup, const WcsOrientation& orientation) {
    for (const auto* pick : {&orientation.first, &orientation.z}) {
        if (*pick && !(*pick)->shape && !(*pick)->current) {
            // The workholding stands along the stock's axes: it cannot give them.
            throw userError("pick the stock's axes on the part or a fixture model");
        }
    }
    Frame current;
    const Mat3 now = stockAxesOf(setup);
    current.xAxis = now.col(0);
    current.zAxis = now.col(2);
    const Frame after = orientedAxes(orientation, current);
    setup.stockAxes = StockAxes{after.xAxis, after.zAxis, withoutUnflipped(orientation)};
}

namespace {

bool onLathe(const Project& project, const Setup& setup) {
    const machine::Machine* m = findMachineFor(project, setup);
    return m && m->isLathe();
}

bool isDefaultOrigin(const WcsOrigin& origin, bool lathe) {
    if (origin.from != OriginFrom::StockBox && (!lathe || origin.from != OriginFrom::PartBox)) {
        return false;
    }
    const std::array<int, 3> box =
        lathe ? std::array<int, 3>{1, 1, 2} : std::array<int, 3>{0, 0, 2};
    return origin.box == box && origin.offset == Vec3::Zero() && !origin.point &&
           !origin.workholdingPoint;
}

} // namespace

WcsOrigin defaultWcsOrigin(const Project& project, const Setup& setup) {
    WcsOrigin origin;
    if (onLathe(project, setup)) {
        // Turning needs the origin on the spindle axis: the stock lies along the WCS Z through
        // the part box's middle unless it was moved off it.
        origin.from = setup.modelId ? OriginFrom::PartBox : OriginFrom::StockBox;
        origin.box = {1, 1, 2};
    } else {
        origin.from = OriginFrom::StockBox;
        origin.box = {0, 0, 2};
    }
    return origin;
}

void keepDefaultWcsOrigins(Project& project, const Project& before) {
    for (Setup& s : project.setups) {
        const Setup* was = before.findSetup(s.id);
        if (!was || !s.originFrom || was->originFrom != s.originFrom) {
            continue;
        }
        const bool lathe = onLathe(project, s);
        const bool wasLathe = onLathe(before, *was);
        if (lathe != wasLathe && isDefaultOrigin(*s.originFrom, wasLathe)) {
            s.originFrom = defaultWcsOrigin(project, s);
        }
    }
}

void keepStockAxes(Project& project, const Project* before) {
    for (Setup& s : project.setups) {
        const machine::Machine* machine = findMachineFor(project, s);
        if (machine && machine->isLathe()) {
            s.stockAxes.reset(); // along the spindle axis, the WCS Z
            continue;
        }
        const Setup* was = before ? before->findSetup(s.id) : nullptr;
        try {
            if (!s.stockAxes) {
                // Where the stock lay: along the WCS as it was before this change.
                const Frame f = (was ? was->wcs : s.wcs).normalized();
                StockAxes axes{f.xAxis, f.zAxis, std::nullopt};
                if (axes.matrix().isIdentity(1e-12)) {
                    axes.from = WcsOrientation{};
                }
                s.stockAxes = axes;
            }
            const Mat3 axes = s.stockAxes->matrix();
            const Mat3 old = was ? stockAxesOf(*was) : axes;
            if (old.isApprox(axes, 1e-12)) {
                continue;
            }
            // The stock turned on the part. What hangs on it keeps to it, unless this change set
            // it too.
            if (s.placement && s.placement == was->placement) {
                // The placement turns the project frame (the part): turned back by as much, the
                // stock and what holds it stay as they are on the machine, and the part turns in
                // them.
                s.placement->rotation =
                    turnAngles(turnOf(s.placement->rotation) * old * axes.transpose());
            }
            if (s.orientation && s.orientation->mode == OrientationMode::Default &&
                s.wcs == was->wcs) {
                // A WCS that follows the stock turns with it (along it, when it lay along it).
                const Mat3 wcs = axes * old.transpose() * axesOf(s.wcs);
                s.wcs.xAxis = wcs.col(0);
                s.wcs.zAxis = wcs.col(2);
            }
        } catch (const Error&) {
            // a degenerate frame: Project::validate says so
        }
    }
}

void keepPlacementsInPlace(const Document& doc, const Project& before, Project& next) {
    std::vector<std::pair<Setup*, Vec3>> pins;
    for (Setup& s : next.setups) {
        const Setup* was = before.findSetup(s.id);
        if (!was || !s.placement || s.placement != was->placement) {
            continue; // none, new, or placed by this change
        }
        const SetupPlacement& p = *s.placement;
        if (p.workPoint ||
            (p.mountPoint != MountPoint::WcsOrigin && p.mountPoint != MountPoint::Picked)) {
            continue; // a point of the work: it does not hang on the WCS
        }
        const machine::Machine* machine = findMachineFor(next, s);
        if (machine && machine->isLathe()) {
            continue; // the WCS Z is the spindle axis: a new one chucks the part again
        }
        if (!stockAxesOf(*was).isApprox(stockAxesOf(s), 1e-12)) {
            continue; // the stock turned on the part: keepStockAxes keeps it on the machine
        }
        const bool wcsSet = (axesOf(was->wcs) - axesOf(s.wcs)).norm() > 1e-12 ||
                            was->orientation != s.orientation || was->originFrom != s.originFrom ||
                            (!s.originFrom && (was->wcs.origin - s.wcs.origin).norm() > 1e-12);
        if (!wcsSet) {
            continue; // an origin that moved followed the work, and carries it
        }
        // Where the WCS as it was puts the origin on the project as it now is: the point the work
        // hung on, moved with the part, stock or workholding by the same change.
        Vec3 hung = was->wcs.origin;
        if (was->originFrom) {
            Setup old = s;
            old.wcs = was->wcs;
            old.orientation = was->orientation;
            old.originFrom = was->originFrom;
            try {
                hung = *resolveWcsOrigin(doc, old);
            } catch (const Error&) {
                continue; // cannot be found: the setup's page says why
            }
        }
        if ((hung - s.wcs.origin).cwiseAbs().maxCoeff() <= 1e-9) {
            continue; // the origin did not move
        }
        pins.emplace_back(&s, hung);
    }
    for (auto& [s, point] : pins) {
        SetupPlacement& p = *s->placement;
        p.mountPoint = MountPoint::Picked;
        p.workPoint = point;
        p.workPointOn = "where the WCS origin was";
    }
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
    return workBox(doc, setup, from, axesOf(setup));
}

namespace {

/// The box of the setup's part or stock model along `axes`: the one its stock was worked out on
/// while that is an earlier version's (WorkedOutStock::earlier), else its bounds.
std::optional<geom3d::Aabb3> measuredBox(const Document& doc, const Setup& setup, const Uuid& model,
                                         const Mat3& axes) {
    if (const geom3d::Aabb3* box = earlierBox(setup, model, axes)) {
        return *box;
    }
    return doc.modelBounds(model, axes);
}

} // namespace

geom3d::Aabb3 workBox(const Document& doc, const Setup& setup, OriginFrom from, const Mat3& axes) {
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
            const auto b =
                stock->model ? measuredBox(doc, setup, *stock->model, axes) : std::nullopt;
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
        const auto b = setup.modelId ? measuredBox(doc, setup, *setup.modelId, axes) : std::nullopt;
        if (!b || b->isEmpty()) {
            throw userError("the setup has no part model");
        }
        box = *b;
        break;
    }
    case OriginFrom::FixtureBox: {
        for (const Uuid& id : setup.fixtures) {
            if (const auto b = doc.modelBoxBounds(id, axes); b && !b->isEmpty()) {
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

namespace {

/// The point picked for a setup's WCS origin, project frame: on a finished soft jaw that holds the
/// setup's part, where the vise holds the jaw (DL-0145), which can be off where it was cut.
Vec3 originPoint(const Document& doc, const Setup& setup, const ShapeRef& shape) {
    const auto [model, index] = resolve(doc, shape);
    const Vec3 cut = pointOfShape(doc, shape);
    std::optional<WorkholdingPose> pose;
    try {
        pose = shownWorkholdingPose(doc, setup);
    } catch (const Error&) {
        // not placed: the view shows the model where it was cut
    }
    for (const PosedPart& part : pose ? pose->parts : std::vector<PosedPart>()) {
        const cad::Model* jaw =
            part.jawsModel == shape.modelId ? posedPartModel(doc, part) : nullptr;
        if (jaw && cad::subShapeIn(*model, shape.type, index, *jaw) > 0) {
            const Vec3 held = setup.wcs.toParent() *
                              (part.toWcs * cad::datumGeometry(*model, shape.type, index).point);
            // Where it was cut, to the last digit, when the vise holds it there.
            return (held - cut).norm() > 1e-6 ? held : cut;
        }
    }
    return cut;
}

} // namespace

Vec3 originReference(const Document& doc, const Setup& setup, const WcsOrigin& origin) {
    if (origin.from == OriginFrom::Point) {
        if (origin.point) {
            return originPoint(doc, setup, *origin.point);
        }
        if (origin.workholdingPoint) {
            return workholdingPoint(doc, setup, *origin.workholdingPoint).point;
        }
        throw userError("pick the point the WCS origin is at");
    }
    return workBoxPoint(doc, setup, origin.from, origin.box, axesOf(setup));
}

Vec3 workBoxPoint(const Document& doc, const Setup& setup, OriginFrom from,
                  const std::array<int, 3>& at, const Mat3& axes) {
    const geom3d::Aabb3 box = workBox(doc, setup, from, axes);
    Vec3 along;
    for (int k = 0; k < 3; ++k) {
        const int a = at[static_cast<std::size_t>(k)];
        along[k] = a <= 0 ? box.min[k] : a >= 2 ? box.max[k] : 0.5 * (box.min[k] + box.max[k]);
    }
    if (from == OriginFrom::PartBox) {
        // A lathe's spindle axis stays on the part however the part is turned about it.
        const auto middle = middleTurnedAboutSpindle(
            doc.project(), setup,
            [&](const Uuid& id, const Mat3& a) { return doc.modelBounds(id, a); }, axes);
        for (int k = 0; middle && k < 3; ++k) {
            along[k] = at[static_cast<std::size_t>(k)] == 1 ? (*middle)[k] : along[k];
        }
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

} // namespace ocam::document
