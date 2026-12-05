// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/sketch/Solver.hpp"

#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>

#include <Eigen/Dense>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <tuple>

namespace ocam::sketch {

namespace {

// -- Forward-mode automatic differentiation -----------------------------------------------------
//
// Each constraint's equations are written once, over a number type T: double to evaluate them,
// Dual to evaluate them with their exact derivatives by the (at most kLocal) unknowns they read.

constexpr int kLocal = 8;

struct Dual {
    double v = 0.0;
    std::array<double, kLocal> d{};

    Dual() = default;
    Dual(double value) : v(value) {} // NOLINT(google-explicit-constructor): constants
};

Dual operator+(const Dual& a, const Dual& b) {
    Dual r(a.v + b.v);
    for (int k = 0; k < kLocal; ++k) {
        r.d[k] = a.d[k] + b.d[k];
    }
    return r;
}
Dual operator-(const Dual& a, const Dual& b) {
    Dual r(a.v - b.v);
    for (int k = 0; k < kLocal; ++k) {
        r.d[k] = a.d[k] - b.d[k];
    }
    return r;
}
Dual operator-(const Dual& a) {
    Dual r(-a.v);
    for (int k = 0; k < kLocal; ++k) {
        r.d[k] = -a.d[k];
    }
    return r;
}
Dual operator*(const Dual& a, const Dual& b) {
    Dual r(a.v * b.v);
    for (int k = 0; k < kLocal; ++k) {
        r.d[k] = a.d[k] * b.v + a.v * b.d[k];
    }
    return r;
}
Dual operator/(const Dual& a, const Dual& b) {
    Dual r(a.v / b.v);
    for (int k = 0; k < kLocal; ++k) {
        r.d[k] = (a.d[k] * b.v - a.v * b.d[k]) / (b.v * b.v);
    }
    return r;
}
// A unary function f with derivative df at a.v.
Dual chain(const Dual& a, double f, double df) {
    Dual r(f);
    for (int k = 0; k < kLocal; ++k) {
        r.d[k] = df * a.d[k];
    }
    return r;
}
Dual sqrt(const Dual& a) {
    const double s = std::sqrt(a.v);
    return chain(a, s, s > 0.0 ? 0.5 / s : 0.0);
}
Dual atan2(const Dual& y, const Dual& x) {
    const double q = x.v * x.v + y.v * y.v;
    Dual r(std::atan2(y.v, x.v));
    for (int k = 0; k < kLocal; ++k) {
        r.d[k] = q > 0.0 ? (x.v * y.d[k] - y.v * x.d[k]) / q : 0.0;
    }
    return r;
}
using std::atan2;
using std::sqrt;

template <typename T> struct V2 {
    T x, y;
};
template <typename T> V2<T> operator-(const V2<T>& a, const V2<T>& b) {
    return {a.x - b.x, a.y - b.y};
}
template <typename T> V2<T> operator+(const V2<T>& a, const V2<T>& b) {
    return {a.x + b.x, a.y + b.y};
}
template <typename T> T dot(const V2<T>& a, const V2<T>& b) {
    return a.x * b.x + a.y * b.y;
}
template <typename T> T cross(const V2<T>& a, const V2<T>& b) {
    return a.x * b.y - a.y * b.x;
}
template <typename T> T norm(const V2<T>& a) {
    // Never exactly zero: a line shrunk to a point keeps a direction for the derivatives.
    return sqrt(a.x * a.x + a.y * a.y + T(1e-24));
}

} // namespace

std::string_view constraintName(ConstraintKind kind) {
    switch (kind) {
    case ConstraintKind::Coincident:
        return "coincident";
    case ConstraintKind::Midpoint:
        return "midpoint";
    case ConstraintKind::PointOnLine:
        return "point on line";
    case ConstraintKind::PointOnCircle:
        return "point on circle";
    case ConstraintKind::Horizontal:
        return "horizontal";
    case ConstraintKind::Vertical:
        return "vertical";
    case ConstraintKind::Parallel:
        return "parallel";
    case ConstraintKind::Perpendicular:
        return "perpendicular";
    case ConstraintKind::Equal:
        return "equal";
    case ConstraintKind::Tangent:
        return "tangent";
    case ConstraintKind::Concentric:
        return "concentric";
    case ConstraintKind::Symmetric:
        return "symmetric";
    case ConstraintKind::Fix:
        return "fix";
    case ConstraintKind::Distance:
        return "distance";
    case ConstraintKind::HorizontalDistance:
        return "horizontal distance";
    case ConstraintKind::VerticalDistance:
        return "vertical distance";
    case ConstraintKind::Length:
        return "length";
    case ConstraintKind::Radius:
        return "radius";
    case ConstraintKind::Diameter:
        return "diameter";
    case ConstraintKind::Angle:
        return "angle";
    }
    return "constraint";
}

// The equations of a constraint over the unknowns it reads: their global indices (`vars`) and,
// for each equation, its value and derivatives by those unknowns.
struct System::Rows {
    std::array<int, kLocal> vars{};
    int nVars = 0;
    std::array<Dual, 2> f{};
    int nRows = 0;
};

namespace {

// Gathers the unknowns a constraint reads and seeds their derivatives.
class Reader {
public:
    Reader(const Eigen::VectorXd& x, std::array<int, kLocal>& vars, int& n)
        : x_(x), vars_(vars), n_(n) {}

    Dual var(int index) {
        for (int k = 0; k < n_; ++k) {
            if (vars_[k] == index) {
                return seeded(index, k);
            }
        }
        if (n_ >= kLocal) {
            throw Error(ErrorCode::Internal, "a sketch constraint reads too many unknowns");
        }
        vars_[n_] = index;
        return seeded(index, n_++);
    }
    V2<Dual> point(int param) { return {var(param), var(param + 1)}; }

private:
    Dual seeded(int index, int k) const {
        Dual d(x_[index]);
        d.d[k] = 1.0;
        return d;
    }
    const Eigen::VectorXd& x_;
    std::array<int, kLocal>& vars_;
    int& n_;
};

double sgn(double v) {
    return v < 0.0 ? -1.0 : 1.0;
}

} // namespace

int System::addParam(double v) {
    params_.push_back(v);
    return static_cast<int>(params_.size()) - 1;
}

const System::Entity& System::entity(Id id, std::string_view what) const {
    if (id < 0 || static_cast<std::size_t>(id) >= entities_.size()) {
        throw Error(ErrorCode::InvalidArgument, fmt::format("{}: no entity {}", what, id));
    }
    return entities_[static_cast<std::size_t>(id)];
}

Id System::addPoint(const Vec2& p) {
    Entity e{EntityKind::Point};
    e.param = addParam(p.x());
    addParam(p.y());
    entities_.push_back(e);
    entityFree_.push_back(true);
    return static_cast<Id>(entities_.size()) - 1;
}

Id System::addLine(Id start, Id end) {
    if (entity(start, "line").kind != EntityKind::Point ||
        entity(end, "line").kind != EntityKind::Point) {
        throw Error(ErrorCode::InvalidArgument, "a line joins two points");
    }
    Entity e{EntityKind::Line, start, end};
    entities_.push_back(e);
    entityFree_.push_back(true);
    return static_cast<Id>(entities_.size()) - 1;
}

Id System::addCircle(Id centre, double radius) {
    if (entity(centre, "circle").kind != EntityKind::Point) {
        throw Error(ErrorCode::InvalidArgument, "a circle's centre is a point");
    }
    Entity e{EntityKind::Circle, centre};
    e.param = addParam(radius);
    entities_.push_back(e);
    entityFree_.push_back(true);
    return static_cast<Id>(entities_.size()) - 1;
}

Id System::addArc(Id centre, Id start, Id end) {
    for (const Id p : {centre, start, end}) {
        if (entity(p, "arc").kind != EntityKind::Point) {
            throw Error(ErrorCode::InvalidArgument, "an arc has a centre and two end points");
        }
    }
    Entity e{EntityKind::Arc, centre, start, end};
    entities_.push_back(e);
    entityFree_.push_back(true);
    const Id id = static_cast<Id>(entities_.size()) - 1;
    Constraint radii{ConstraintKind::Equal, id};
    radii.internal = true;
    constraints_.push_back(radii);
    return id;
}

EntityKind System::kind(Id id) const {
    return entity(id, "kind").kind;
}

ConstraintKind System::constraintKind(Id constraint) const {
    return constraints_.at(static_cast<std::size_t>(constraint)).kind;
}

std::vector<Id> System::points(Id id) const {
    const Entity& e = entity(id, "points");
    switch (e.kind) {
    case EntityKind::Point:
        return {id};
    case EntityKind::Line:
        return {e.p0, e.p1};
    case EntityKind::Circle:
        return {e.p0};
    case EntityKind::Arc:
        return {e.p0, e.p1, e.p2};
    }
    return {};
}

Vec2 System::point(Id id) const {
    const Entity& e = entity(id, "point");
    if (e.kind != EntityKind::Point) {
        throw Error(ErrorCode::InvalidArgument, "not a point");
    }
    return {params_[static_cast<std::size_t>(e.param)],
            params_[static_cast<std::size_t>(e.param) + 1]};
}

void System::setPoint(Id id, const Vec2& p) {
    const Entity& e = entity(id, "point");
    if (e.kind != EntityKind::Point) {
        throw Error(ErrorCode::InvalidArgument, "not a point");
    }
    params_[static_cast<std::size_t>(e.param)] = p.x();
    params_[static_cast<std::size_t>(e.param) + 1] = p.y();
}

double System::radius(Id id) const {
    const Entity& e = entity(id, "radius");
    if (e.kind == EntityKind::Circle) {
        return params_[static_cast<std::size_t>(e.param)];
    }
    if (e.kind == EntityKind::Arc) {
        return (point(e.p1) - point(e.p0)).norm();
    }
    throw Error(ErrorCode::InvalidArgument, "only circles and arcs have a radius");
}

void System::setRadius(Id id, double radius) {
    const Entity& e = entity(id, "radius");
    if (e.kind != EntityKind::Circle) {
        throw Error(ErrorCode::InvalidArgument, "not a circle");
    }
    params_[static_cast<std::size_t>(e.param)] = radius;
}

Id System::addConstraint(ConstraintKind kind, Id a, Id b, Id c, double value) {
    Constraint con{kind, a, b, c, value};
    prepare(con);
    // The arcs' own equations stay last; a user's constraint goes before them, so the ids the
    // caller gets count only theirs (in the order added).
    const auto firstInternal = std::find_if(constraints_.begin(), constraints_.end(),
                                            [](const Constraint& k) { return k.internal; });
    const Id id = static_cast<Id>(firstInternal - constraints_.begin());
    constraints_.insert(firstInternal, con);
    return id;
}

void System::setValue(Id constraint, double value) {
    constraints_.at(static_cast<std::size_t>(constraint)).value = value;
}

// Checks a constraint's entities and takes its signs and form from the geometry as it is.
void System::prepare(Constraint& c) const {
    const std::string name(constraintName(c.kind));
    const auto is = [&](Id id, std::initializer_list<EntityKind> kinds) {
        if (id < 0) {
            return false;
        }
        const EntityKind k = entity(id, name).kind;
        return std::find(kinds.begin(), kinds.end(), k) != kinds.end();
    };
    const auto require = [&](bool ok, std::string_view what) {
        if (!ok) {
            throw Error(ErrorCode::InvalidArgument, fmt::format("{} needs {}", name, what));
        }
    };
    constexpr auto P = EntityKind::Point;
    constexpr auto L = EntityKind::Line;
    constexpr auto C = EntityKind::Circle;
    constexpr auto A = EntityKind::Arc;
    const auto dir = [&](Id line) {
        const Entity& e = entity(line, name);
        return Vec2(point(e.p1) - point(e.p0));
    };
    switch (c.kind) {
    case ConstraintKind::Coincident:
        require(is(c.a, {P}) && is(c.b, {P}), "two points");
        break;
    case ConstraintKind::Midpoint:
    case ConstraintKind::PointOnLine:
        require(is(c.a, {P}) && is(c.b, {L}), "a point and a line");
        break;
    case ConstraintKind::PointOnCircle:
        require(is(c.a, {P}) && is(c.b, {C, A}), "a point and a circle or an arc");
        break;
    case ConstraintKind::Horizontal:
    case ConstraintKind::Vertical:
        if (c.b < 0) {
            require(is(c.a, {L}), "a line or two points");
        } else {
            require(is(c.a, {P}) && is(c.b, {P}), "a line or two points");
        }
        break;
    case ConstraintKind::Parallel:
    case ConstraintKind::Perpendicular:
    case ConstraintKind::Angle:
        require(is(c.a, {L}) && is(c.b, {L}), "two lines");
        if (c.kind == ConstraintKind::Angle) {
            // The sense of the angle from a to b, as drawn.
            const Vec2 u = dir(c.a);
            const Vec2 v = dir(c.b);
            c.sign = sgn(u.x() * v.y() - u.y() * v.x());
        }
        break;
    case ConstraintKind::Equal:
        require((is(c.a, {L}) && is(c.b, {L})) || (is(c.a, {C, A}) && is(c.b, {C, A})),
                "two lines or two circles or arcs");
        break;
    case ConstraintKind::Tangent:
        if (is(c.a, {L})) {
            require(is(c.b, {C, A}), "a line and a circle or an arc, or two circles or arcs");
            // The side of the line the centre stays on.
            const Entity& l = entity(c.a, name);
            const Vec2 u = dir(c.a);
            const Vec2 w = point(entity(c.b, name).p0) - point(l.p0);
            c.sign = sgn(u.x() * w.y() - u.y() * w.x());
        } else {
            require(is(c.a, {C, A}) && is(c.b, {C, A}),
                    "a line and a circle or an arc, or two circles or arcs");
            // Outside each other (variant 0) or one inside the other (1), as drawn: whichever
            // the centres' distance is nearer to.
            const double d = (point(entity(c.b, name).p0) - point(entity(c.a, name).p0)).norm();
            const double ra = radius(c.a);
            const double rb = radius(c.b);
            c.variant = std::abs(d - (ra + rb)) <= std::abs(d - std::abs(ra - rb)) ? 0 : 1;
            c.sign = sgn(ra - rb);
        }
        break;
    case ConstraintKind::Concentric:
        require(is(c.a, {C, A}) && is(c.b, {C, A}), "two circles or arcs");
        break;
    case ConstraintKind::Symmetric:
        require(is(c.a, {P}) && is(c.b, {P}) && is(c.c, {L}), "two points and a line");
        break;
    case ConstraintKind::Fix:
        require(is(c.a, {P}), "a point");
        c.fixed = point(c.a);
        break;
    case ConstraintKind::Distance:
        if (is(c.a, {P}) && is(c.b, {P})) {
            c.variant = 0;
        } else if (is(c.a, {P}) && is(c.b, {L})) {
            c.variant = 1;
            const Entity& l = entity(c.b, name);
            const Vec2 u = dir(c.b);
            const Vec2 w = point(c.a) - point(l.p0);
            c.sign = sgn(u.x() * w.y() - u.y() * w.x());
        } else if (is(c.a, {L}) && is(c.b, {L})) {
            c.variant = 2;
            const Entity& lb = entity(c.b, name);
            const Vec2 u = dir(c.a);
            const Vec2 w = point(lb.p0) - point(entity(c.a, name).p0);
            c.sign = sgn(u.x() * w.y() - u.y() * w.x());
        } else {
            require(false, "two points, a point and a line, or two lines");
        }
        require(c.value >= 0.0, "a distance of at least 0");
        break;
    case ConstraintKind::HorizontalDistance:
    case ConstraintKind::VerticalDistance: {
        require(is(c.a, {P}) && is(c.b, {P}), "two points");
        const Vec2 d = point(c.b) - point(c.a);
        c.sign = sgn(c.kind == ConstraintKind::HorizontalDistance ? d.x() : d.y());
        require(c.value >= 0.0, "a distance of at least 0");
        break;
    }
    case ConstraintKind::Length:
        require(is(c.a, {L}), "a line");
        require(c.value >= 0.0, "a length of at least 0");
        break;
    case ConstraintKind::Radius:
    case ConstraintKind::Diameter:
        require(is(c.a, {C, A}), "a circle or an arc");
        require(c.value > 0.0, "a size above 0");
        break;
    }
}

System::Rows System::rows(const Constraint& c, const Eigen::VectorXd& x) const {
    Rows out;
    Reader in(x, out.vars, out.nVars);
    const auto pt = [&](Id id) {
        return in.point(entities_[static_cast<std::size_t>(id)].param);
    };
    const auto ends = [&](Id line) {
        const Entity& e = entities_[static_cast<std::size_t>(line)];
        return std::pair{pt(e.p0), pt(e.p1)};
    };
    const auto centre = [&](Id circle) {
        return pt(entities_[static_cast<std::size_t>(circle)].p0);
    };
    const auto rad = [&](Id circle) -> Dual {
        const Entity& e = entities_[static_cast<std::size_t>(circle)];
        if (e.kind == EntityKind::Circle) {
            return in.var(e.param);
        }
        return norm(pt(e.p1) - pt(e.p0));
    };
    const auto row = [&](const Dual& v) {
        out.f[static_cast<std::size_t>(out.nRows++)] = v;
    };
    switch (c.kind) {
    case ConstraintKind::Coincident:
    case ConstraintKind::Concentric: {
        const V2<Dual> d =
            c.kind == ConstraintKind::Coincident ? pt(c.b) - pt(c.a) : centre(c.b) - centre(c.a);
        row(d.x);
        row(d.y);
        break;
    }
    case ConstraintKind::Midpoint: {
        const auto [a, b] = ends(c.b);
        const V2<Dual> p = pt(c.a);
        row(p.x * 2.0 - a.x - b.x);
        row(p.y * 2.0 - a.y - b.y);
        break;
    }
    case ConstraintKind::PointOnLine: {
        const auto [a, b] = ends(c.b);
        const V2<Dual> u = b - a;
        row(cross(u, pt(c.a) - a) / norm(u));
        break;
    }
    case ConstraintKind::PointOnCircle:
        row(norm(pt(c.a) - centre(c.b)) - rad(c.b));
        break;
    case ConstraintKind::Horizontal:
    case ConstraintKind::Vertical: {
        V2<Dual> a{}, b{};
        if (c.b < 0) {
            std::tie(a, b) = ends(c.a);
        } else {
            a = pt(c.a);
            b = pt(c.b);
        }
        row(c.kind == ConstraintKind::Horizontal ? b.y - a.y : b.x - a.x);
        break;
    }
    case ConstraintKind::Parallel:
    case ConstraintKind::Perpendicular: {
        const auto [a0, a1] = ends(c.a);
        const auto [b0, b1] = ends(c.b);
        const V2<Dual> u = a1 - a0;
        const V2<Dual> v = b1 - b0;
        const Dual n = norm(u) * norm(v);
        row((c.kind == ConstraintKind::Parallel ? cross(u, v) : dot(u, v)) / n);
        break;
    }
    case ConstraintKind::Angle: {
        // The angle from a to b, less the dimension in the sense drawn, wrapped to (-pi, pi]:
        // atan2 of the angle's sine and cosine turned back by the dimension.
        const auto [a0, a1] = ends(c.a);
        const auto [b0, b1] = ends(c.b);
        const V2<Dual> u = a1 - a0;
        const V2<Dual> v = b1 - b0;
        const double t = c.sign * c.value;
        const Dual s = cross(u, v);
        const Dual k = dot(u, v);
        row(atan2(s * std::cos(t) - k * std::sin(t), k * std::cos(t) + s * std::sin(t)));
        break;
    }
    case ConstraintKind::Equal:
        if (c.internal) {
            // An arc's ends at one radius.
            const Entity& e = entities_[static_cast<std::size_t>(c.a)];
            row(norm(pt(e.p2) - pt(e.p0)) - norm(pt(e.p1) - pt(e.p0)));
        } else if (entities_[static_cast<std::size_t>(c.a)].kind == EntityKind::Line) {
            const auto [a0, a1] = ends(c.a);
            const auto [b0, b1] = ends(c.b);
            row(norm(b1 - b0) - norm(a1 - a0));
        } else {
            row(rad(c.b) - rad(c.a));
        }
        break;
    case ConstraintKind::Tangent:
        if (entities_[static_cast<std::size_t>(c.a)].kind == EntityKind::Line) {
            const auto [a, b] = ends(c.a);
            const V2<Dual> u = b - a;
            row(cross(u, centre(c.b) - a) / norm(u) - rad(c.b) * c.sign);
        } else {
            const Dual d = norm(centre(c.b) - centre(c.a));
            row(c.variant == 0 ? d - (rad(c.a) + rad(c.b)) : d - (rad(c.a) - rad(c.b)) * c.sign);
        }
        break;
    case ConstraintKind::Symmetric: {
        const auto [a, b] = ends(c.c);
        const V2<Dual> u = b - a;
        const V2<Dual> p = pt(c.a);
        const V2<Dual> q = pt(c.b);
        const V2<Dual> mid{(p.x + q.x) * 0.5, (p.y + q.y) * 0.5};
        // The middle on the line, the two across it.
        row(cross(u, mid - a) / norm(u));
        row(dot(u, q - p) / norm(u));
        break;
    }
    case ConstraintKind::Fix: {
        const V2<Dual> p = pt(c.a);
        row(p.x - c.fixed.x());
        row(p.y - c.fixed.y());
        break;
    }
    case ConstraintKind::Distance:
        if (c.variant == 0) {
            row(norm(pt(c.b) - pt(c.a)) - c.value);
        } else {
            // From a point, or a line's start, to the line it keeps its side of.
            const Id line = c.variant == 1 ? c.b : c.a;
            const V2<Dual> p = c.variant == 1 ? pt(c.a) : ends(c.b).first;
            const auto [a, b] = ends(line);
            const V2<Dual> u = b - a;
            row(cross(u, p - a) / norm(u) - c.sign * c.value);
        }
        break;
    case ConstraintKind::HorizontalDistance:
    case ConstraintKind::VerticalDistance: {
        const V2<Dual> d = pt(c.b) - pt(c.a);
        row((c.kind == ConstraintKind::HorizontalDistance ? d.x : d.y) - c.sign * c.value);
        break;
    }
    case ConstraintKind::Length: {
        const auto [a, b] = ends(c.a);
        row(norm(b - a) - c.value);
        break;
    }
    case ConstraintKind::Radius:
        row(rad(c.a) - c.value);
        break;
    case ConstraintKind::Diameter:
        row(rad(c.a) * 2.0 - c.value);
        break;
    }
    return out;
}

void System::evaluate(const Eigen::VectorXd& x, Eigen::VectorXd* f, Eigen::MatrixXd* jacobian,
                      std::vector<int>* rowOwner) const {
    std::vector<Rows> all;
    all.reserve(constraints_.size());
    int m = 0;
    for (const Constraint& c : constraints_) {
        all.push_back(rows(c, x));
        m += all.back().nRows;
    }
    if (f) {
        f->resize(m);
    }
    if (jacobian) {
        jacobian->setZero(m, x.size());
    }
    if (rowOwner) {
        rowOwner->clear();
    }
    int r = 0;
    for (std::size_t ci = 0; ci < all.size(); ++ci) {
        const Rows& rs = all[ci];
        for (int k = 0; k < rs.nRows; ++k, ++r) {
            const Dual& v = rs.f[static_cast<std::size_t>(k)];
            if (f) {
                (*f)[r] = v.v;
            }
            if (jacobian) {
                for (int j = 0; j < rs.nVars; ++j) {
                    (*jacobian)(r, rs.vars[static_cast<std::size_t>(j)]) +=
                        v.d[static_cast<std::size_t>(j)];
                }
            }
            if (rowOwner) {
                rowOwner->push_back(static_cast<int>(ci));
            }
        }
    }
}

double System::residual(Id constraint) const {
    const Eigen::VectorXd x = Eigen::Map<const Eigen::VectorXd>(
        params_.data(), static_cast<Eigen::Index>(params_.size()));
    const Rows rs = rows(constraints_.at(static_cast<std::size_t>(constraint)), x);
    double worst = 0.0;
    for (int k = 0; k < rs.nRows; ++k) {
        worst = std::max(worst, std::abs(rs.f[static_cast<std::size_t>(k)].v));
    }
    return worst;
}

namespace {

// The largest magnitude in `v`; 0 when it is empty.
double maxAbs(const Eigen::VectorXd& v) {
    return v.size() ? v.cwiseAbs().maxCoeff() : 0.0;
}

// The rows of `j` independent of the rows before them, in order (Gram-Schmidt in the metric
// `scale`, the unknowns' weights: a row is dependent when what is left of it after taking out
// the earlier ones is under `tol` of its own length).
std::vector<int> independentRows(const Eigen::MatrixXd& j, const Eigen::VectorXd& scale,
                                 double tol) {
    std::vector<int> keep;
    std::vector<Eigen::VectorXd> basis;
    for (Eigen::Index r = 0; r < j.rows(); ++r) {
        Eigen::VectorXd v = j.row(r).transpose().cwiseProduct(scale);
        const double length = v.norm();
        if (length < 1e-14) {
            continue; // reads nothing that can move (a fixed point's own equation at rest)
        }
        for (const Eigen::VectorXd& b : basis) {
            v -= b.dot(v) * b;
        }
        if (v.norm() > tol * length) {
            basis.push_back(v.normalized());
            keep.push_back(static_cast<int>(r));
        }
    }
    return keep;
}

} // namespace

SolveResult System::solve(const SolveOptions& options) {
    const auto n = static_cast<Eigen::Index>(params_.size());
    Eigen::VectorXd x = Eigen::Map<Eigen::VectorXd>(params_.data(), n);
    // The least-norm step measures each unknown's move by its weight: held entities weigh more.
    Eigen::VectorXd weight = Eigen::VectorXd::Ones(n);
    for (const Id held : options.hold) {
        const Entity& e = entity(held, "hold");
        std::vector<int> ps;
        if (e.kind == EntityKind::Point) {
            ps = {held};
        } else {
            ps = {e.p0, e.p1, e.p2};
        }
        for (const int p : ps) {
            if (p >= 0) {
                const int at = entities_[static_cast<std::size_t>(p)].param;
                weight[at] = weight[at + 1] = options.holdWeight;
            }
        }
        if (e.kind == EntityKind::Circle) {
            weight[e.param] = options.holdWeight;
        }
    }
    const Eigen::VectorXd scale = weight.cwiseInverse(); // W^-1, diagonal

    SolveResult result;
    Eigen::VectorXd f;
    Eigen::MatrixXd jac;
    std::vector<int> owner;
    evaluate(x, &f, &jac, &owner);
    const auto m = f.size();
    // Equations that repeat earlier ones are left out of the solve, and judged after it.
    constexpr double kRankTol = 1e-9;
    const std::vector<int> keep = independentRows(jac, scale.cwiseSqrt(), kRankTol);
    std::vector<bool> kept(static_cast<std::size_t>(m), false);
    for (const int r : keep) {
        kept[static_cast<std::size_t>(r)] = true;
    }
    const auto reduce = [&](const Eigen::VectorXd& full, Eigen::VectorXd& part) {
        part.resize(static_cast<Eigen::Index>(keep.size()));
        for (std::size_t k = 0; k < keep.size(); ++k) {
            part[static_cast<Eigen::Index>(k)] = full[keep[k]];
        }
    };
    const auto reduceJ = [&](const Eigen::MatrixXd& full, Eigen::MatrixXd& part) {
        part.resize(static_cast<Eigen::Index>(keep.size()), n);
        for (std::size_t k = 0; k < keep.size(); ++k) {
            part.row(static_cast<Eigen::Index>(k)) = full.row(keep[k]);
        }
    };
    Eigen::VectorXd fr;
    Eigen::MatrixXd jr;
    reduce(f, fr);
    reduceJ(jac, jr);
    double cost = fr.squaredNorm();
    double lambda = 1e-3;
    int it = 0;
    for (; it < options.maxIterations && maxAbs(fr) > options.tolerance; ++it) {
        if (fr.size() == 0) {
            break;
        }
        // Least-norm damped step: dx = W^-1 J^T (J W^-1 J^T + lambda I)^-1 (-F).
        const Eigen::MatrixXd js = jr * scale.asDiagonal();
        Eigen::MatrixXd a = js * jr.transpose();
        const double diag = std::max(1e-12, a.diagonal().cwiseAbs().maxCoeff());
        bool improved = false;
        for (int tries = 0; tries < 30 && !improved; ++tries) {
            Eigen::MatrixXd damped = a;
            damped.diagonal().array() += lambda * diag;
            const Eigen::VectorXd y = damped.ldlt().solve(-fr);
            const Eigen::VectorXd dx = js.transpose() * y;
            const Eigen::VectorXd trial = x + dx;
            Eigen::VectorXd ft;
            evaluate(trial, &ft, nullptr, nullptr);
            Eigen::VectorXd ftr;
            reduce(ft, ftr);
            const double trialCost = ftr.squaredNorm();
            if (std::isfinite(trialCost) && trialCost < cost) {
                x = trial;
                cost = trialCost;
                lambda = std::max(lambda / 4.0, 1e-15);
                improved = true;
            } else {
                lambda *= 8.0;
            }
        }
        if (!improved) {
            break; // at a minimum that is not a solution
        }
        evaluate(x, &f, &jac, nullptr);
        reduce(f, fr);
        reduceJ(jac, jr);
    }
    for (Eigen::Index k = 0; k < n; ++k) {
        params_[static_cast<std::size_t>(k)] = x[k];
    }
    result.iterations = it;

    // Judged at the solution: the equations left out that hold are redundant, those that do not
    // conflict; when the independent ones could not all be met, those left unmet conflict.
    evaluate(x, &f, &jac, &owner);
    result.residual = maxAbs(f);
    const double tol = std::max(options.tolerance * 1e3, 1e-8);
    const bool reducedSolved = maxAbs(fr) <= tol;
    std::vector<int> redundant;
    std::vector<int> conflicting;
    for (Eigen::Index r = 0; r < f.size(); ++r) {
        const int c = owner[static_cast<std::size_t>(r)];
        const bool bad = std::abs(f[r]) > tol;
        if (!kept[static_cast<std::size_t>(r)]) {
            (bad ? conflicting : redundant).push_back(c);
        } else if (!reducedSolved && bad) {
            conflicting.push_back(c);
        }
    }
    const auto userIds = [&](std::vector<int> ids) {
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        std::vector<Id> out;
        for (const int c : ids) {
            if (!constraints_[static_cast<std::size_t>(c)].internal) {
                out.push_back(c);
            }
        }
        return out;
    };
    result.conflicting = userIds(conflicting);
    result.redundant = userIds(redundant);
    std::erase_if(result.redundant, [&](Id id) {
        return std::find(result.conflicting.begin(), result.conflicting.end(), id) !=
               result.conflicting.end();
    });
    result.solved = result.residual <= tol;

    // Freedom at the solution: the rank of the Jacobian, and the unknowns its null space moves.
    const Eigen::Index rank =
        static_cast<Eigen::Index>(independentRows(jac, Eigen::VectorXd::Ones(n), kRankTol).size());
    result.dof = static_cast<int>(n - rank);
    std::vector<bool> paramFree(static_cast<std::size_t>(n), false);
    if (result.dof > 0) {
        if (jac.rows() == 0) {
            std::fill(paramFree.begin(), paramFree.end(), true);
        } else {
            const Eigen::JacobiSVD<Eigen::MatrixXd, Eigen::ComputeFullV> svd(jac);
            const Eigen::VectorXd& sv = svd.singularValues();
            const double cut = std::max(1e-9, kRankTol * (sv.size() ? sv[0] : 0.0));
            Eigen::Index nonzero = 0;
            for (Eigen::Index k = 0; k < sv.size(); ++k) {
                nonzero += sv[k] > cut ? 1 : 0;
            }
            const Eigen::MatrixXd null = svd.matrixV().rightCols(n - nonzero);
            for (Eigen::Index k = 0; k < n; ++k) {
                paramFree[static_cast<std::size_t>(k)] = null.row(k).norm() > 1e-6;
            }
        }
    }
    const auto pointFree = [&](Id p) {
        const int at = entities_[static_cast<std::size_t>(p)].param;
        return paramFree[static_cast<std::size_t>(at)] ||
               paramFree[static_cast<std::size_t>(at) + 1];
    };
    for (std::size_t k = 0; k < entities_.size(); ++k) {
        const Entity& e = entities_[k];
        bool free = false;
        switch (e.kind) {
        case EntityKind::Point:
            free = pointFree(static_cast<Id>(k));
            break;
        case EntityKind::Line:
            free = pointFree(e.p0) || pointFree(e.p1);
            break;
        case EntityKind::Circle:
            free = pointFree(e.p0) || paramFree[static_cast<std::size_t>(e.param)];
            break;
        case EntityKind::Arc:
            free = pointFree(e.p0) || pointFree(e.p1) || pointFree(e.p2);
            break;
        }
        entityFree_[k] = free;
    }
    result.freedom = !result.conflicting.empty() || !result.redundant.empty() ? Freedom::Over
                     : result.dof > 0                                         ? Freedom::Under
                                                                              : Freedom::Fully;
    return result;
}

} // namespace ocam::sketch
