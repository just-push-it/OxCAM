// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/ModelPlacement.hpp"

#include "ocam/document/Document.hpp"

#include <ocam/cad/Datum.hpp>
#include <ocam/foundation/Error.hpp>

#include <algorithm>
#include <cmath>

namespace ocam::document {

namespace {

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

Vec3 unit(const Vec3& v, const char* what) {
    if (v.norm() < 1e-12) {
        throw userError(std::string(what) + " has no direction");
    }
    return v.normalized();
}

/// The smallest turn taking unit `a` onto unit `b`. Half a turn about a project axis square to
/// `a` (made square) when they are opposed.
Mat3 turnOnto(const Vec3& a, const Vec3& b) {
    const Vec3 axis = a.cross(b);
    const double c = a.dot(b);
    if (axis.norm() < 1e-12) {
        if (c > 0.0) {
            return Mat3::Identity();
        }
        int k = 0;
        a.cwiseAbs().minCoeff(&k);
        const Vec3 e = Vec3::Unit(k);
        const Vec3 square = (e - e.dot(a) * a).normalized();
        return Eigen::AngleAxisd(kPi, square).toRotationMatrix();
    }
    return Eigen::AngleAxisd(std::atan2(axis.norm(), c), axis.normalized()).toRotationMatrix();
}

/// The placement turned by `r` about `pivot`.
Frame turned(const Frame& placement, const Mat3& r, const Vec3& pivot) {
    Frame f = placement;
    f.origin = pivot + r * (placement.origin - pivot);
    f.xAxis = r * placement.xAxis;
    f.zAxis = r * placement.zAxis;
    return f;
}

bool linear(AlignFeature::Kind k) {
    return k == AlignFeature::Kind::Line || k == AlignFeature::Kind::Circle;
}

} // namespace

Frame alignedPlacement(const Frame& placement, const AlignFeature& moving,
                       const AlignFeature& target, double offset, bool flip) {
    using Kind = AlignFeature::Kind;
    // The turn, about the moving feature's point.
    Mat3 r = Mat3::Identity();
    if (moving.kind == Kind::Plane && target.kind == Kind::Plane) {
        const Vec3 n = unit(target.direction, "the target face");
        r = turnOnto(unit(moving.direction, "the face to align"), flip ? n : Vec3(-n));
    } else if (linear(moving.kind) && linear(target.kind)) {
        const Vec3 a = unit(moving.direction, "the edge to align");
        Vec3 t = unit(target.direction, "the target edge");
        if ((a.dot(t) < 0.0) != flip) {
            t = -t;
        }
        r = turnOnto(a, t);
    }
    Frame out = turned(placement, r, moving.point);
    const Vec3 p = moving.point;
    const Vec3 turnedDirection = r * moving.direction;
    // The least move that makes them coincide, then the offset.
    Vec3 move = Vec3::Zero();
    Vec3 along = Vec3::Zero();
    switch (target.kind) {
    case Kind::Plane: {
        const Vec3 n = unit(target.direction, "the target face");
        move = (target.point - p).dot(n) * n;
        along = n;
        break;
    }
    case Kind::Line: {
        const Vec3 d = unit(target.direction, "the target edge");
        const Vec3 v = target.point - p;
        move = v - v.dot(d) * d;
        break;
    }
    case Kind::Circle:
        move = target.point - p;
        along = unit(target.direction, "the target circle");
        break;
    case Kind::Point:
        move = target.point - p;
        if (target.direction.norm() > 1e-12) {
            along = target.direction.normalized();
        }
        break;
    }
    if (target.kind != Kind::Plane && target.kind != Kind::Circle && along.norm() < 1e-12 &&
        moving.kind == Kind::Plane) {
        along = -unit(turnedDirection, "the face to align"); // away from where it points
    }
    out.origin += move + offset * along;
    return out;
}

Frame rotatedPlacement(const Frame& placement, const Vec3& axis, double angle, const Vec3& pivot) {
    const Mat3 r = Eigen::AngleAxisd(angle, unit(axis, "the turn's axis")).toRotationMatrix();
    return turned(placement, r, pivot);
}

Frame offsetFromSide(const Frame& placement, const geom3d::Aabb3& moving,
                     const geom3d::Aabb3& target, int axis, BoxSide side, double offset) {
    if (axis < 0 || axis > 2) {
        throw userError("the axis must be X, Y or Z");
    }
    if (moving.isEmpty() || target.isEmpty()) {
        throw userError("the models' sizes are not known");
    }
    double now = 0.0;
    double wanted = 0.0;
    switch (side) {
    case BoxSide::Min:
        now = moving.min[axis];
        wanted = target.min[axis] - offset;
        break;
    case BoxSide::Middle:
        now = moving.center()[axis];
        wanted = target.center()[axis] + offset;
        break;
    case BoxSide::Max:
        now = moving.max[axis];
        wanted = target.max[axis] + offset;
        break;
    }
    Frame out = placement;
    out.origin[axis] += wanted - now;
    return out;
}

Vec3 placementAngles(const Frame& placement) {
    const Frame f = placement.normalized();
    Mat3 r;
    r << f.xAxis, f.yAxis(), f.zAxis;
    // R = Rz(c) Ry(b) Rx(a): R(2,0) = -sin b.
    const double sb = std::clamp(-r(2, 0), -1.0, 1.0);
    const double b = std::asin(sb);
    if (std::abs(sb) > 1.0 - 1e-12) {
        // Gimbal lock: only a - c (b = +90°) or a + c (b = -90°) is known; a = 0.
        return {0.0, b, std::atan2(-r(0, 1), r(1, 1))};
    }
    return {std::atan2(r(2, 1), r(2, 2)), b, std::atan2(r(1, 0), r(0, 0))};
}

Frame withPlacementAngles(const Frame& placement, const Vec3& angles) {
    const Mat3 r = (Eigen::AngleAxisd(angles.z(), Vec3::UnitZ()) *
                    Eigen::AngleAxisd(angles.y(), Vec3::UnitY()) *
                    Eigen::AngleAxisd(angles.x(), Vec3::UnitX()))
                       .toRotationMatrix();
    Frame out = placement;
    out.xAxis = r.col(0);
    out.zAxis = r.col(2);
    return out;
}

AlignFeature alignFeatureOf(const Document& doc, const ShapeRef& shape) {
    const ModelEntry* entry = doc.project().findModel(shape.modelId);
    const cad::Model* model = entry ? doc.model(shape.modelId) : nullptr;
    if (!model) {
        throw userError("the picked model is not loaded");
    }
    const auto index = cad::matchSubShape(*model, shape.type, shape.signature, shape.index);
    if (!index) {
        throw userError("the picked face, edge or vertex is no longer on the model: pick it again");
    }
    const cad::DatumGeometry g = cad::datumGeometry(*model, shape.type, *index);
    const Transform3 toProject = entry->placement.toParent();
    AlignFeature f;
    f.point = toProject * g.point;
    f.direction = toProject.linear() * g.direction;
    switch (g.shape) {
    case cad::DatumGeometry::Shape::Plane:
        f.kind = AlignFeature::Kind::Plane;
        break;
    case cad::DatumGeometry::Shape::Axis:
        // A circular edge keeps its centre; a round face's axis runs on.
        f.kind = shape.type == cad::SubShapeType::Edge ? AlignFeature::Kind::Circle
                                                       : AlignFeature::Kind::Line;
        break;
    case cad::DatumGeometry::Shape::Line:
        f.kind = AlignFeature::Kind::Line;
        break;
    case cad::DatumGeometry::Shape::Point:
        f.kind = AlignFeature::Kind::Point;
        break;
    }
    return f;
}

Frame alignModel(const Document& doc, const ShapeRef& moving, const ShapeRef& target, double offset,
                 bool flip) {
    if (moving.modelId == target.modelId) {
        throw userError("pick the second face, edge or corner on another model");
    }
    const ModelEntry* entry = doc.project().findModel(moving.modelId);
    if (!entry) {
        throw userError("the model to place is no longer in the project");
    }
    return alignedPlacement(entry->placement, alignFeatureOf(doc, moving),
                            alignFeatureOf(doc, target), offset, flip);
}

} // namespace ocam::document
