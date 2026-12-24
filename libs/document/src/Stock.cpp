// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Stock.hpp"

#include "ocam/document/PostSetup.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>

#include <algorithm>
#include <cmath>

namespace ocam::document {

Transform3 PreparedStock::toProject() const {
    Transform3 t = Transform3::Identity();
    t.linear() = frame;
    t.translation() = origin;
    return t;
}

Transform3 StockShape::boxToProject() const {
    Transform3 t = Transform3::Identity();
    t.linear() = axes;
    return t;
}

std::array<Vec3, 8> StockShape::corners() const {
    std::array<Vec3, 8> out;
    for (int i = 0; i < 8; ++i) {
        out[static_cast<std::size_t>(i)] =
            axes * Vec3((i & 1) ? box.max.x() : box.min.x(), (i & 2) ? box.max.y() : box.min.y(),
                        (i & 4) ? box.max.z() : box.min.z());
    }
    return out;
}

double StockShape::outerRadius() const {
    return kind == Kind::Hex ? diameter / std::sqrt(3.0) : diameter / 2.0;
}

std::array<Vec3, 12> StockShape::hexCorners() const {
    const Vec3 a = axis.normalized();
    // The flat's normal across the axis; its corners are 30° either side of it.
    const Vec3 n = (flatNormal - a * a.dot(flatNormal)).normalized();
    const Vec3 m = a.cross(n);
    const double r = outerRadius();
    std::array<Vec3, 12> out;
    for (int i = 0; i < 6; ++i) {
        const double t = kPi / 6.0 + kPi / 3.0 * i;
        const Vec3 corner = base + r * (std::cos(t) * n + std::sin(t) * m);
        out[static_cast<std::size_t>(i)] = corner;
        out[static_cast<std::size_t>(i + 6)] = corner + a * length;
    }
    return out;
}

geom3d::Aabb3 StockShape::bounds() const {
    if (kind == Kind::Box || kind == Kind::Model) {
        geom3d::Aabb3 b;
        for (const Vec3& c : corners()) {
            b.extend(c);
        }
        return b;
    }
    if (kind == Kind::Hex) {
        geom3d::Aabb3 b;
        for (const Vec3& c : hexCorners()) {
            b.extend(c);
        }
        return b;
    }
    // Bounds of a disc of radius r perpendicular to a: extent along each world axis i is
    // r * sqrt(1 - a_i^2).
    const Vec3 a = axis.normalized();
    const double r = diameter / 2.0;
    const Vec3 extent(r * std::sqrt(std::max(0.0, 1.0 - a.x() * a.x())),
                      r * std::sqrt(std::max(0.0, 1.0 - a.y() * a.y())),
                      r * std::sqrt(std::max(0.0, 1.0 - a.z() * a.z())));
    geom3d::Aabb3 b;
    for (const Vec3& c : {base, Vec3(base + a * length)}) {
        b.extend(c - extent);
        b.extend(c + extent);
    }
    return b;
}

namespace {

/// `size` rounded up to a multiple of `step` (sizes already on one, to rounding noise, stay).
double roundUp(double size, double step) {
    return std::max(size, std::ceil(size / step - 1e-9) * step);
}

/// Half the size across flats of the smallest hex bar along WCS axis `k` (a pair of flats facing
/// WCS axis `f`) whose axis runs through `centre` (WCS coordinates) and that holds the part: the
/// part's largest distance from the axis along each flat's normal, measured on the part
/// (`modelReach`) or else from its bounds along axes that have that normal (`axes`: the WCS axes
/// in the project frame).
std::optional<double> hexHalfFlats(const Uuid& model, const Mat3& axes, const Vec3& centre, int k,
                                   int f, const ModelBoundsFn& modelBounds,
                                   const ModelReachFn& modelReach) {
    const Vec3 a = axes.col(k);
    const Vec3 n0 = axes.col(f);
    const Vec3 m0 = a.cross(n0);
    const Vec3 c = axes * centre; // project frame
    double half = 0.0;
    for (int i = 0; i < 3; ++i) {
        const double t = kPi / 3.0 * i;
        const Vec3 n = std::cos(t) * n0 + std::sin(t) * m0;
        if (modelReach) {
            const auto out = modelReach(model, c, n);
            const auto in = modelReach(model, c, -n);
            if (!out || !in) {
                return std::nullopt;
            }
            half = std::max({half, *out, *in});
            continue;
        }
        Mat3 along;
        along.col(0) = n;
        along.col(1) = a.cross(n);
        along.col(2) = a;
        const auto box = modelBounds(model, along);
        if (!box || box->isEmpty()) {
            return std::nullopt;
        }
        const double mid = n.dot(c);
        half = std::max({half, box->max.x() - mid, mid - box->min.x()});
    }
    return half;
}

/// Box stock prepared for the setup's dovetail holding (DL-0113): the holding's tenon, with its
/// slots where this setup's shift puts the pins, in the frame the workholding is posed in
/// (poseWorkholding: the stock's bottom middle along the workholding's up, the stock's axes turned
/// by the setup's rotation onto the holding's). What stops it is kept as the problem.
PreparedStock preparedFor(const Project& project, const Setup& setup, const StockShape& box) {
    PreparedStock out;
    try {
        const auto refuse = [](const char* why) {
            return Error(ErrorCode::InvalidArgument, why);
        };
        if (!setup.workholding) {
            throw refuse("the setup has no workholding: choose a dovetail fixture");
        }
        const SetupWorkholding& sw = *setup.workholding;
        const WorkholdingTemplate* w = project.findWorkholding(sw.templateId);
        if (!w) {
            throw refuse("the setup's workholding is no longer in the project");
        }
        const StockHolding* holding = sw.holding.empty()
                                          ? (w->holdings.empty() ? nullptr : &w->holdings.front())
                                          : w->findHolding(sw.holding);
        if (!holding) {
            throw refuse("the setup's workholding has no such stock holding");
        }
        // The width the pose closes the flanks on: the setup's typed one, else the holding's,
        // else the one centred on the fixture's centre from its fixed flank, else between the
        // flanks with the members where the setup has them (DL-0127).
        out.tenon = dovetailTenon(*w, *holding,
                                  sw.jaws == JawSetting::Opening ? std::optional<double>(sw.opening)
                                                                 : std::nullopt,
                                  sw.travel, onRotaryMount(project, setup));
        for (double& at : out.tenon.slotOffsets) {
            at -= sw.shift; // the stock moved along the dovetail, the pins stay
        }
        // The stock's X in the holding frame, as poseWorkholding turns it.
        Vec3 across;
        switch (sw.rotation) {
        case 0:
            across = Vec3::UnitX();
            break;
        case 90:
            across = Vec3::UnitY();
            break;
        case 180:
            across = -Vec3::UnitX();
            break;
        case 270:
            across = -Vec3::UnitY();
            break;
        default:
            throw refuse("the workholding turns by 0, 90, 180 or 270 degrees");
        }
        const Mat3 holding3 = holdingFrame(sw.up); // holding frame -> the stock's axes
        Mat3 inStock;
        inStock.col(0) = holding3 * across;
        inStock.col(1) = holding3 * Vec3::UnitZ().cross(across);
        inStock.col(2) = holding3 * Vec3::UnitZ();
        const Vec3 boxSize = box.box.size();
        for (int k = 0; k < 3; ++k) {
            out.size[k] = inStock.col(k).cwiseAbs().dot(boxSize); // each lies along a box axis
        }
        out.frame = box.axes * inStock;
        out.origin = box.axes * (box.box.center() - inStock.col(2) * (0.5 * out.size.z()));
        checkDovetailBlank(out.tenon, out.size);
    } catch (const Error& e) {
        out.problem = e.what();
    }
    return out;
}

/// Whether `direction` (unit, in a model's frame) runs along one of the model's axes, either way:
/// as near as STEP files write directions.
bool isModelAxis(const Vec3& direction) {
    return (direction.cwiseAbs().array() > 1e-6).count() == 1;
}

} // namespace

bool alongModelAxes(const Mat3& inModel) {
    return isModelAxis(inModel.col(0)) && isModelAxis(inModel.col(1)) &&
           isModelAxis(inModel.col(2));
}

bool isMeasuredTurned(const Project& project, const Setup& setup) {
    for (const std::optional<Uuid>& id : {setup.modelId, setup.stock.model}) {
        const ModelEntry* entry = id ? project.findModel(*id) : nullptr;
        if (!entry) {
            continue;
        }
        try {
            const Mat3 toModel = entry->placement.toParent().linear().transpose();
            if (!alongModelAxes(toModel * stockAxesOf(setup)) ||
                !alongModelAxes(toModel * setup.wcs.toParent().linear())) {
                return true;
            }
        } catch (const Error&) {
            // a degenerate frame: Project::validate says so
        }
    }
    return false;
}

const geom3d::Aabb3* earlierBox(const Setup& setup, const Uuid& model, const Mat3& axes) {
    if (setup.workedOut) {
        for (const EarlierBox& e : setup.workedOut->earlier) {
            if (e.model == model && e.axes.isApprox(axes, 1e-12)) {
                return &e.box;
            }
        }
    }
    return nullptr;
}

std::optional<Vec3> middleTurnedAboutSpindle(const Project& project, const Setup& setup,
                                             const ModelBoundsFn& modelBounds, const Mat3& axes) {
    const machine::Machine* m = findMachineFor(project, setup);
    const ModelEntry* entry = setup.modelId ? project.findModel(*setup.modelId) : nullptr;
    if (!m || !m->isLathe() || !entry) {
        return std::nullopt;
    }
    try {
        const Mat3 model = entry->placement.toParent().linear();
        const Mat3 inModel = model.transpose() * axes;
        if (alongModelAxes(inModel) ||
            !isModelAxis(model.transpose() * setup.wcs.toParent().linear().col(2))) {
            return std::nullopt;
        }
        const auto own = modelBounds(entry->id, model);
        if (!own || own->isEmpty()) {
            return std::nullopt;
        }
        return Vec3(inModel.transpose() * own->center());
    } catch (const Error&) {
        return std::nullopt; // a degenerate frame
    }
}

std::optional<geom3d::Aabb3> stockPartBox(const Project& project, const Setup& setup,
                                          const ModelBoundsFn& modelBounds, const Mat3& axes) {
    auto part = setup.modelId ? modelBounds(*setup.modelId, axes) : std::nullopt;
    if (!part || part->isEmpty()) {
        return std::nullopt;
    }
    const auto middle = middleTurnedAboutSpindle(project, setup, modelBounds, axes);
    if (middle && (part->center() - *middle).cwiseAbs().maxCoeff() > 1e-9) {
        const Vec3 half = (part->max - *middle).cwiseMax(*middle - part->min);
        part->min = *middle - half;
        part->max = *middle + half;
    }
    return part;
}

int hexFlatsAxis(const Stock& stock) noexcept {
    const int k = std::clamp(stock.axis, 0, 2);
    const int f = std::clamp(stock.flats, 0, 2);
    return f == k ? (k + 1) % 3 : f;
}

StockPositionUse stockPositionUse(const Stock& stock, int axis) noexcept {
    if (axis < 0 || axis > 2 || stock.kind == StockKind::FromSetup ||
        stock.kind == StockKind::Model || stock.boxCorners || stock.cylinderPlacement) {
        return StockPositionUse::None;
    }
    const StockPosition& at = stock.position[static_cast<std::size_t>(axis)];
    if (stock.size == StockSize::Fixed && (stock.kind == StockKind::Box || axis == stock.axis)) {
        return StockPositionUse::Side;
    }
    return at.side == StockSide::Centre && at.offset != 0.0 ? StockPositionUse::Shift
                                                            : StockPositionUse::None;
}

std::array<double, 2> stockExtent(const StockPosition& at, double size, const geom3d::Aabb3& part,
                                  int axis) {
    switch (at.side) {
    case StockSide::Min: {
        const double lo = part.min[axis] - at.offset;
        return {lo, lo + size};
    }
    case StockSide::Max: {
        const double hi = part.max[axis] + at.offset;
        return {hi - size, hi};
    }
    case StockSide::Centre:
        break;
    }
    // As stock was centred and then shifted, to the last bit.
    const double centre = part.center()[axis];
    return {centre - 0.5 * size + at.offset, centre + 0.5 * size + at.offset};
}

StockPosition stockPositionFrom(StockSide side, double lo, double hi, const geom3d::Aabb3& part,
                                int axis) {
    switch (side) {
    case StockSide::Min:
        return {side, part.min[axis] - lo};
    case StockSide::Max:
        return {side, hi - part.max[axis]};
    case StockSide::Centre:
        break;
    }
    return {side, 0.5 * (lo + hi) - part.center()[axis]};
}

std::optional<std::array<std::array<double, 2>, 3>>
stockAroundPart(const Project& project, const Setup& setup, const ModelBoundsFn& modelBounds,
                const ModelRadiusFn& modelRadius, const ModelReachFn& modelReach) {
    if (!setup.modelId || setup.stock.kind == StockKind::FromSetup) {
        return std::nullopt;
    }
    const auto shape = resolveStock(project, setup, modelBounds, modelRadius, modelReach);
    Mat3 axes;
    try {
        axes = stockAxesOf(setup);
    } catch (const Error&) {
        return std::nullopt;
    }
    const auto part = modelBounds(*setup.modelId, axes);
    if (!shape || !part || part->isEmpty()) {
        return std::nullopt;
    }
    // The stock's bounds along the WCS axes.
    geom3d::Aabb3 stock;
    if (shape->kind == StockShape::Kind::Box || shape->kind == StockShape::Kind::Model) {
        for (const Vec3& c : shape->corners()) {
            stock.extend(axes.transpose() * c);
        }
    } else if (shape->kind == StockShape::Kind::Hex) {
        for (const Vec3& c : shape->hexCorners()) {
            stock.extend(axes.transpose() * c);
        }
    } else {
        StockShape inWcs = *shape;
        inWcs.base = axes.transpose() * shape->base;
        inWcs.axis = axes.transpose() * shape->axis;
        stock = inWcs.bounds();
    }
    std::array<std::array<double, 2>, 3> out{};
    for (int a = 0; a < 3; ++a) {
        out[static_cast<std::size_t>(a)] = {part->min[a] - stock.min[a],
                                            stock.max[a] - part->max[a]};
    }
    return out;
}

std::optional<StockShape> workOutStock(const Project& project, const Setup& setup,
                                       const ModelBoundsFn& modelBounds,
                                       const ModelRadiusFn& modelRadius,
                                       const ModelReachFn& modelReach) {
    const Stock& s = setup.stock;
    StockShape shape;
    if (s.kind == StockKind::FromSetup) {
        // Only earlier setups are valid sources, which also prevents infinite recursion.
        for (const auto& other : project.setups) {
            if (other.id == setup.id) {
                return std::nullopt;
            }
            if (s.sourceSetup && other.id == *s.sourceSetup) {
                return resolveStock(project, other, modelBounds, modelRadius, modelReach);
            }
        }
        return std::nullopt;
    }
    if (s.kind == StockKind::Model) {
        // Not the setup's part: that is what is machined out of it.
        if (!s.model || setup.modelId == s.model || !project.findModel(*s.model)) {
            return std::nullopt;
        }
        const auto box = modelBounds(*s.model, Mat3::Identity());
        if (!box || box->isEmpty()) {
            return std::nullopt;
        }
        shape.kind = StockShape::Kind::Model;
        shape.model = s.model;
        shape.box = *box;
        return shape;
    }
    const bool fixed = s.size == StockSize::Fixed;
    if (fixed && s.kind == StockKind::Box && s.boxCorners) {
        shape.box.extend((*s.boxCorners)[0]); // project frame (files of earlier versions)
        shape.box.extend((*s.boxCorners)[1]);
        return shape;
    }
    if (fixed && (s.kind == StockKind::Cylinder || s.kind == StockKind::Tube) &&
        s.cylinderPlacement) {
        // Project frame (files of earlier versions).
        if ((*s.cylinderPlacement)[1].isZero()) {
            return std::nullopt;
        }
        shape.kind = StockShape::Kind::Cylinder;
        shape.base = (*s.cylinderPlacement)[0];
        shape.axis = (*s.cylinderPlacement)[1].normalized();
        shape.diameter = s.diameter;
        shape.length = s.length;
    } else {
        // Along the stock's axes (DL-0103; the WCS axes without them), so sizes, offsets and the
        // shift are in the stock's directions and stay when the WCS turns.
        Mat3 axes;
        try {
            axes = stockAxesOf(setup);
        } catch (const Error&) {
            return std::nullopt;
        }
        // The part's box in WCS directions; fixed stock without a model is on the origin.
        std::optional<geom3d::Aabb3> part;
        if (setup.modelId) {
            part = stockPartBox(project, setup, modelBounds, axes);
            if (!part) {
                return std::nullopt;
            }
        } else if (!fixed) {
            return std::nullopt;
        }
        if (!part) {
            part.emplace();
            part->extend(Vec3::Zero());
        }
        const Vec3 centre = part->center();
        // Moved from where it is placed along the axes the position does not place it on.
        Vec3 shift = Vec3::Zero();
        for (int a = 0; a < 3; ++a) {
            if (stockPositionUse(s, a) == StockPositionUse::Shift) {
                shift[a] = s.position[static_cast<std::size_t>(a)].offset;
            }
        }
        const bool offset = s.size == StockSize::OffsetFromPart;
        const double side = offset ? s.offsetSide : 0.0;
        const double top = offset ? s.offsetTop : 0.0;
        const double bottom = offset ? s.offsetBottom : 0.0;
        const double step = offset ? s.roundTo : 0.0;
        if (s.kind == StockKind::Box) {
            shape.axes = axes;
            Vec3 lo, hi;
            if (fixed) {
                for (int a = 0; a < 3; ++a) {
                    const auto [l, h] = stockExtent(s.position[static_cast<std::size_t>(a)],
                                                    s.boxSize[a], *part, a);
                    lo[a] = l;
                    hi[a] = h;
                }
            } else {
                lo = Vec3(part->min.x() - side, part->min.y() - side, part->min.z() - bottom);
                hi = Vec3(part->max.x() + side, part->max.y() + side, part->max.z() + top);
                for (int a = 0; a < 3 && step > 0.0; ++a) {
                    const double extra = roundUp(hi[a] - lo[a], step) - (hi[a] - lo[a]);
                    if (a < 2) {
                        lo[a] -= extra / 2.0;
                        hi[a] += extra / 2.0;
                    } else {
                        hi[a] += extra; // the bottom stays on the model
                    }
                }
            }
            shape.box.extend(lo + shift);
            shape.box.extend(hi + shift);
            return shape;
        }
        if (s.axis < 0 || s.axis > 2) {
            return std::nullopt;
        }
        const int k = s.axis;
        const bool hex = s.kind == StockKind::Hex;
        shape.kind = hex ? StockShape::Kind::Hex : StockShape::Kind::Cylinder;
        if (hex) {
            shape.flatNormal = axes.col(hexFlatsAxis(s));
        }
        double a0 = 0.0, a1 = 0.0; // the ends along the axis, WCS coordinates
        Vec3 base = centre;
        if (fixed) {
            shape.diameter = s.diameter;
            const StockPosition& at = s.position[static_cast<std::size_t>(k)];
            if (at.side == StockSide::Centre) {
                // As a bar was centred and then shifted, to the last bit.
                a0 = centre[k] - 0.5 * s.length;
                a1 = a0 + s.length;
                base[k] = a0 + at.offset;
            } else {
                a0 = stockExtent(at, s.length, *part, k)[0];
                a1 = a0 + s.length;
                base[k] = a0;
            }
        } else {
            // The axis through the centre of the part's box; the part's largest radius about it,
            // or for a hex the part's largest distance from it towards any flat.
            const auto radius = hex ? hexHalfFlats(*setup.modelId, axes, centre, k, hexFlatsAxis(s),
                                                   modelBounds, modelReach)
                                : modelRadius
                                    ? modelRadius(*setup.modelId, axes * centre, axes.col(k))
                                    : std::nullopt;
            if (!radius) {
                return std::nullopt;
            }
            shape.diameter = 2.0 * (*radius + side);
            a0 = part->min[k] - bottom;
            a1 = part->max[k] + top;
            if (step > 0.0) {
                shape.diameter = roundUp(shape.diameter, step);
                const double extra = roundUp(a1 - a0, step) - (a1 - a0);
                if (k == 2) {
                    a1 += extra; // the bottom stays on the model
                } else {
                    a0 -= extra / 2.0;
                    a1 += extra / 2.0;
                }
            }
            base[k] = a0;
        }
        shape.base = axes * (base + shift);
        shape.axis = axes.col(k);
        shape.length = a1 - a0;
    }
    if (s.kind == StockKind::Tube) {
        if (!(s.innerDiameter > 0.0 && s.innerDiameter < shape.diameter)) {
            return std::nullopt; // a bore must be inside the stock
        }
        shape.innerDiameter = s.innerDiameter;
    }
    return shape;
}

std::optional<StockShape> resolveStock(const Project& project, const Setup& setup,
                                       const ModelBoundsFn& modelBounds,
                                       const ModelRadiusFn& modelRadius,
                                       const ModelReachFn& modelReach) {
    std::optional<StockShape> shape =
        setup.workedOut && setup.workedOut->shape
            ? setup.workedOut->shape
            : workOutStock(project, setup, modelBounds, modelRadius, modelReach);
    // As the workholding now is: it is not what the stock is worked out from. (Fixed corners of an
    // earlier version's file were never prepared.)
    if (shape && shape->kind == StockShape::Kind::Box && setup.stock.kind == StockKind::Box &&
        setup.stock.prepared && !(setup.stock.size == StockSize::Fixed && setup.stock.boxCorners)) {
        shape->prepared = preparedFor(project, setup, *shape);
    }
    return shape;
}

} // namespace ocam::document
