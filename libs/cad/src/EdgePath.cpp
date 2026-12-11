// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/cad/EdgePath.hpp"

#include "ModelImpl.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <utility>

namespace ocam::cad {
namespace {

/// Added to a run's length for each of its edges: of two runs as long, the one with fewer edges
/// is the shorter.
constexpr double kPerEdge = 1e-6;

struct EdgeInfo {
    int a = -1; ///< The points its ends are at (indices into the points met).
    int b = -1;
    double length = 0.0;
    double low = 0.0; ///< How far it reaches along the axis.
    double high = 0.0;
    bool alongAxis = false; ///< A straight line along the axis.
    bool walkable = false;  ///< Neither degenerate nor closed on itself.
};

/// Points that meet: any two within `tolerance` of one another are one point, and so are the
/// points joined to it that way (each pair measured, the grid only finding the near ones).
class Points {
public:
    explicit Points(double tolerance) : tol_(std::max(tolerance, 1e-9)) {}

    /// Adds a point; its index.
    int add(const Vec3& p) {
        const int k = static_cast<int>(points_.size());
        points_.push_back(p);
        parent_.push_back(k);
        const std::array<long long, 3> cell = cellOf(p);
        for (long long dx = -1; dx <= 1; ++dx) {
            for (long long dy = -1; dy <= 1; ++dy) {
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = grid_.find({cell[0] + dx, cell[1] + dy, cell[2] + dz});
                    if (it == grid_.end()) {
                        continue;
                    }
                    for (const int j : it->second) {
                        if ((points_[static_cast<std::size_t>(j)] - p).norm() <= tol_) {
                            parent_[static_cast<std::size_t>(root(j))] = root(k);
                        }
                    }
                }
            }
        }
        grid_[cell].push_back(k);
        return k;
    }

    /// The meeting points, numbered 0, 1, ...: `place` of each point added, and how many there are.
    std::size_t places(std::vector<int>& place) {
        place.assign(points_.size(), -1);
        std::vector<int> number(points_.size(), -1);
        int count = 0;
        for (std::size_t k = 0; k < points_.size(); ++k) {
            const auto r = static_cast<std::size_t>(root(static_cast<int>(k)));
            if (number[r] < 0) {
                number[r] = count++;
            }
            place[k] = number[r];
        }
        return static_cast<std::size_t>(count);
    }

private:
    int root(int k) {
        while (parent_[static_cast<std::size_t>(k)] != k) {
            auto& up = parent_[static_cast<std::size_t>(k)];
            up = parent_[static_cast<std::size_t>(up)];
            k = up;
        }
        return k;
    }

    std::array<long long, 3> cellOf(const Vec3& p) const {
        return {static_cast<long long>(std::floor(p.x() / tol_)),
                static_cast<long long>(std::floor(p.y() / tol_)),
                static_cast<long long>(std::floor(p.z() / tol_))};
    }

    double tol_;
    std::vector<Vec3> points_;
    std::vector<int> parent_;
    std::map<std::array<long long, 3>, std::vector<int>> grid_;
};

Vec3 vec(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}

/// Every edge of the model (index 0 for edge 1), its ends joined where they meet.
std::vector<EdgeInfo> edgeInfos(const Model& model, const Vec3& axis, double tolerance,
                                std::size_t& pointCount) {
    ShapeIndexMap edges;
    TopExp::MapShapes(model.impl().shape, TopAbs_EDGE, edges);
    Points points(tolerance);
    std::vector<EdgeInfo> out(static_cast<std::size_t>(edges.Extent()));
    for (int i = 1; i <= edges.Extent(); ++i) {
        EdgeInfo& info = out[static_cast<std::size_t>(i - 1)];
        const TopoDS_Edge& edge = TopoDS::Edge(edges(i));
        TopoDS_Vertex first;
        TopoDS_Vertex last;
        TopExp::Vertices(edge, first, last);
        if (BRep_Tool::Degenerated(edge) || first.IsNull() || last.IsNull()) {
            continue;
        }
        const Vec3 p0 = vec(BRep_Tool::Pnt(first));
        const Vec3 p1 = vec(BRep_Tool::Pnt(last));
        info.a = points.add(p0); // the points added for now; their meeting points below
        info.b = points.add(p1);
        const BRepAdaptor_Curve curve(edge);
        info.length = GCPnts_AbscissaPoint::Length(curve);
        info.low = std::min(axis.dot(p0), axis.dot(p1));
        info.high = std::max(axis.dot(p0), axis.dot(p1));
        if (curve.GetType() == GeomAbs_Line) {
            const gp_Dir d = curve.Line().Direction();
            info.alongAxis = std::abs(axis.dot(Vec3(d.X(), d.Y(), d.Z()))) > 1.0 - 1e-9;
        } else {
            constexpr int kSamples = 16;
            const double t0 = curve.FirstParameter();
            const double t1 = curve.LastParameter();
            for (int k = 1; k < kSamples; ++k) {
                const double h = axis.dot(vec(curve.Value(t0 + (t1 - t0) * k / kSamples)));
                info.low = std::min(info.low, h);
                info.high = std::max(info.high, h);
            }
        }
    }
    std::vector<int> place;
    pointCount = points.places(place);
    for (EdgeInfo& info : out) {
        if (info.a >= 0) {
            info.a = place[static_cast<std::size_t>(info.a)];
            info.b = place[static_cast<std::size_t>(info.b)];
            info.walkable = info.a != info.b;
        }
    }
    return out;
}

struct Run {
    int start = -1;         ///< The chain's end it starts from.
    std::vector<int> edges; ///< 1-based, from `start` on.
    double cost = std::numeric_limits<double>::infinity();
};

} // namespace

OpenChainJoin openChainJoin(const Model& model, const std::vector<int>& chain, int edge,
                            const std::vector<int>& excluded, const Vec3& axisIn,
                            double tolerance) {
    OpenChainJoin out;
    if (model.isNull() || axisIn.isZero()) {
        return out;
    }
    const Vec3 axis = axisIn.normalized();
    std::size_t pointCount = 0;
    const std::vector<EdgeInfo> infos = edgeInfos(model, axis, tolerance, pointCount);
    const int count = static_cast<int>(infos.size());
    const auto info = [&](int e) -> const EdgeInfo& {
        return infos[static_cast<std::size_t>(e - 1)];
    };
    const auto inRange = [&](int e) {
        return e >= 1 && e <= count;
    };
    if (!inRange(edge) || std::find(chain.begin(), chain.end(), edge) != chain.end()) {
        return out;
    }
    if (!info(edge).walkable) {
        if (info(edge).a >= 0 && info(edge).a == info(edge).b) {
            out.result = OpenChainJoin::Result::Closes; // a whole circle: closed by itself
        }
        return out;
    }
    if (chain.empty()) {
        out.result = OpenChainJoin::Result::Joined;
        out.chain = {edge};
        out.added = 1;
        return out;
    }

    // The chain end to end: each point it passes through once, two ends.
    std::map<int, std::vector<int>> around; // point -> the chain's edges there
    for (const int e : chain) {
        if (!inRange(e) || !info(e).walkable) {
            return out;
        }
        around[info(e).a].push_back(e);
        around[info(e).b].push_back(e);
    }
    std::vector<int> ends;
    for (const auto& [point, at] : around) {
        if (at.size() > 2) {
            return out; // branched
        }
        if (at.size() == 1) {
            ends.push_back(point);
        }
    }
    if (ends.size() != 2) {
        return out; // closed, or more than one run
    }
    // Walked from an end of its first edge, so a chain already in order keeps its order.
    int at = ends.front();
    for (const int p : {info(chain.front()).a, info(chain.front()).b}) {
        if (std::find(ends.begin(), ends.end(), p) != ends.end()) {
            at = p;
            break;
        }
    }
    std::vector<int> ordered;
    std::vector<int> through{at};
    std::set<int> taken;
    while (ordered.size() < chain.size()) {
        int next = 0;
        for (const int e : around[at]) {
            if (!taken.contains(e)) {
                next = e;
                break;
            }
        }
        if (next == 0) {
            return out; // more than one run
        }
        taken.insert(next);
        ordered.push_back(next);
        at = info(next).a == at ? info(next).b : info(next).a;
        through.push_back(at);
    }
    const int front = through.front();
    const int back = through.back();
    const std::set<int> chainPoints(through.begin(), through.end());

    std::vector<bool> walkable(infos.size(), false);
    for (int e = 1; e <= count; ++e) {
        walkable[static_cast<std::size_t>(e - 1)] = info(e).walkable && !info(e).alongAxis;
    }
    for (const int e : chain) {
        walkable[static_cast<std::size_t>(e - 1)] = false;
    }
    for (const int e : excluded) {
        if (inRange(e)) {
            walkable[static_cast<std::size_t>(e - 1)] = false;
        }
    }
    walkable[static_cast<std::size_t>(edge - 1)] = false;
    std::vector<std::vector<int>> graph(pointCount); // point -> edges walkable from it
    for (int e = 1; e <= count; ++e) {
        if (walkable[static_cast<std::size_t>(e - 1)]) {
            graph[static_cast<std::size_t>(info(e).a)].push_back(e);
            graph[static_cast<std::size_t>(info(e).b)].push_back(e);
        }
    }

    // The shortest run from `from` to `to` on edges `allowed` takes, through no point of
    // `blocked`; nullopt when there is none.
    const auto shortest = [&](int from, int to, const std::set<int>& blocked,
                              const std::function<bool(int)>& allowed) -> std::optional<Run> {
        Run run;
        run.start = from;
        if (from == to) {
            run.cost = 0.0;
            return run;
        }
        std::vector<double> dist(pointCount, std::numeric_limits<double>::infinity());
        std::vector<int> via(pointCount, 0); // the edge each point was reached by
        using Item = std::pair<double, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
        dist[static_cast<std::size_t>(from)] = 0.0;
        queue.emplace(0.0, from);
        while (!queue.empty()) {
            const auto [d, p] = queue.top();
            queue.pop();
            if (d > dist[static_cast<std::size_t>(p)]) {
                continue;
            }
            if (p == to) {
                break;
            }
            for (const int e : graph[static_cast<std::size_t>(p)]) {
                if (!allowed(e)) {
                    continue;
                }
                const int q = info(e).a == p ? info(e).b : info(e).a;
                if (q != to && blocked.contains(q)) {
                    continue;
                }
                const double nd = d + info(e).length + kPerEdge;
                if (nd < dist[static_cast<std::size_t>(q)]) {
                    dist[static_cast<std::size_t>(q)] = nd;
                    via[static_cast<std::size_t>(q)] = e;
                    queue.emplace(nd, q);
                }
            }
        }
        if (!std::isfinite(dist[static_cast<std::size_t>(to)])) {
            return std::nullopt;
        }
        run.cost = dist[static_cast<std::size_t>(to)];
        for (int p = to; p != from;) {
            const int e = via[static_cast<std::size_t>(p)];
            run.edges.push_back(e);
            p = info(e).a == p ? info(e).b : info(e).a;
        }
        std::reverse(run.edges.begin(), run.edges.end());
        return run;
    };

    // From either end of the chain to either end of the edge, its far end and every point of
    // the chain but the end left out: the shortest.
    const auto best = [&](const std::function<bool(int)>& allowed, bool mayClose) {
        std::optional<Run> found;
        for (const int start : {back, front}) {
            const int other = start == back ? front : back;
            for (const auto& [near, far] :
                 {std::pair{info(edge).a, info(edge).b}, std::pair{info(edge).b, info(edge).a}}) {
                if (!mayClose && chainPoints.contains(far)) {
                    continue;
                }
                if (near != start && chainPoints.contains(near)) {
                    continue;
                }
                std::set<int> blocked = chainPoints;
                blocked.erase(start);
                if (mayClose) {
                    blocked.erase(other);
                } else {
                    blocked.insert(far);
                }
                const std::optional<Run> run = shortest(start, near, blocked, allowed);
                if (run && (!found || run->cost < found->cost)) {
                    found = run;
                }
            }
        }
        return found;
    };

    // All at one height across the axis: in that plane first.
    const auto flatAt = [&](int e, double h) {
        return std::abs(info(e).low - h) <= tolerance && std::abs(info(e).high - h) <= tolerance;
    };
    const double height = info(edge).low;
    const bool flat = flatAt(edge, height) && std::all_of(chain.begin(), chain.end(),
                                                          [&](int e) { return flatAt(e, height); });
    std::optional<Run> run;
    if (flat) {
        run = best([&](int e) { return flatAt(e, height); }, false);
    }
    if (!run) {
        run = best([](int) { return true; }, false);
    }
    if (!run) {
        out.result = best([](int) { return true; }, true) ? OpenChainJoin::Result::Closes
                                                          : OpenChainJoin::Result::NoPath;
        return out;
    }
    std::vector<int> joined = run->edges;
    joined.push_back(edge);
    if (run->start == back) {
        out.chain = ordered;
        out.chain.insert(out.chain.end(), joined.begin(), joined.end());
    } else {
        out.chain.assign(joined.rbegin(), joined.rend());
        out.chain.insert(out.chain.end(), ordered.begin(), ordered.end());
    }
    out.result = OpenChainJoin::Result::Joined;
    out.added = static_cast<int>(joined.size());
    return out;
}

} // namespace ocam::cad
