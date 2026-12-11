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
#include <utility>

namespace ocam::cad {
namespace {

/// Added to a run's length for each of its edges: of two runs as long, the one with fewer edges
/// is the shorter.
constexpr double kPerEdge = 1e-6;

struct EdgeInfo {
    std::array<Vec3, 2> end{Vec3::Zero(), Vec3::Zero()}; ///< Its first and last vertex.
    double length = 0.0;
    double low = 0.0; ///< How far it reaches along the axis.
    double high = 0.0;
    bool valid = false;     ///< Not degenerate, with two vertices.
    bool closed = false;    ///< Its ends meet: closed on itself (a whole circle).
    bool alongAxis = false; ///< A straight line along the axis.
};

/// The ends of every edge (end k: edge k / 2 + 1, its first end for an even k), to find those
/// within the tolerance of a point. Each is measured from the point itself: two ends meet only
/// when they are that near each other, never through a third.
class Ends {
public:
    Ends(const std::vector<EdgeInfo>& infos, double tolerance)
        : infos_(infos), tol_(std::max(tolerance, 1e-9)) {
        for (std::size_t e = 0; e < infos.size(); ++e) {
            if (infos[e].valid) {
                for (std::size_t side = 0; side < 2; ++side) {
                    grid_[cellOf(infos[e].end[side])].push_back(static_cast<int>(2 * e + side));
                }
            }
        }
    }

    const Vec3& at(int k) const {
        return infos_[static_cast<std::size_t>(k / 2)].end[static_cast<std::size_t>(k % 2)];
    }

    bool meet(const Vec3& p, const Vec3& q) const { return (p - q).norm() <= tol_; }

    /// The ends within the tolerance of `p`.
    std::vector<int> around(const Vec3& p) const {
        std::vector<int> out;
        const std::array<long long, 3> cell = cellOf(p);
        for (long long dx = -1; dx <= 1; ++dx) {
            for (long long dy = -1; dy <= 1; ++dy) {
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = grid_.find({cell[0] + dx, cell[1] + dy, cell[2] + dz});
                    if (it == grid_.end()) {
                        continue;
                    }
                    for (const int k : it->second) {
                        if (meet(at(k), p)) {
                            out.push_back(k);
                        }
                    }
                }
            }
        }
        return out;
    }

private:
    std::array<long long, 3> cellOf(const Vec3& p) const {
        return {static_cast<long long>(std::floor(p.x() / tol_)),
                static_cast<long long>(std::floor(p.y() / tol_)),
                static_cast<long long>(std::floor(p.z() / tol_))};
    }

    const std::vector<EdgeInfo>& infos_;
    double tol_;
    std::map<std::array<long long, 3>, std::vector<int>> grid_;
};

Vec3 vec(const gp_Pnt& p) {
    return {p.X(), p.Y(), p.Z()};
}

/// Every edge of the model (index 0 for edge 1).
std::vector<EdgeInfo> edgeInfos(const Model& model, const Vec3& axis, double tolerance) {
    ShapeIndexMap edges;
    TopExp::MapShapes(model.impl().shape, TopAbs_EDGE, edges);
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
        info.valid = true;
        info.end = {vec(BRep_Tool::Pnt(first)), vec(BRep_Tool::Pnt(last))};
        info.closed = (info.end[0] - info.end[1]).norm() <= tolerance;
        const BRepAdaptor_Curve curve(edge);
        info.length = GCPnts_AbscissaPoint::Length(curve);
        info.low = std::min(axis.dot(info.end[0]), axis.dot(info.end[1]));
        info.high = std::max(axis.dot(info.end[0]), axis.dot(info.end[1]));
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
    return out;
}

struct Run {
    bool fromBack = true;   ///< Starts from the chain's last end (else its first).
    std::vector<int> edges; ///< 1-based, from that end on.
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
    const std::vector<EdgeInfo> infos = edgeInfos(model, axis, tolerance);
    const int count = static_cast<int>(infos.size());
    const auto info = [&](int e) -> const EdgeInfo& {
        return infos[static_cast<std::size_t>(e - 1)];
    };
    const auto inRange = [&](int e) {
        return e >= 1 && e <= count;
    };
    if (!inRange(edge) || std::find(chain.begin(), chain.end(), edge) != chain.end() ||
        !info(edge).valid) {
        return out;
    }
    if (info(edge).closed) {
        out.result = OpenChainJoin::Result::Closes; // a whole circle: closed by itself
        return out;
    }
    if (chain.empty()) {
        out.result = OpenChainJoin::Result::Joined;
        out.chain = {edge};
        out.added = 1;
        return out;
    }
    const Ends ends(infos, tolerance);

    // The chain end to end. Each end of its edges meets the end of at most one other of them;
    // two ends meet none: the chain's ends.
    const std::size_t n = chain.size();
    for (const int e : chain) {
        if (!inRange(e) || !info(e).valid || info(e).closed) {
            return out;
        }
    }
    const auto chainEnd = [&](std::size_t i, std::size_t side) -> const Vec3& {
        return info(chain[i]).end[side];
    };
    // For end (i, side): the (edge, side) of the chain it meets, or none.
    std::vector<std::array<std::optional<std::pair<std::size_t, std::size_t>>, 2>> next(n);
    std::vector<std::pair<std::size_t, std::size_t>> loose;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t side = 0; side < 2; ++side) {
            for (std::size_t j = 0; j < n; ++j) {
                for (std::size_t other = 0; other < 2 && j != i; ++other) {
                    if (ends.meet(chainEnd(i, side), chainEnd(j, other))) {
                        if (next[i][side]) {
                            return out; // branched
                        }
                        next[i][side] = std::pair{j, other};
                    }
                }
            }
            if (!next[i][side]) {
                loose.emplace_back(i, side);
            }
        }
    }
    if (loose.size() != 2) {
        return out; // closed, or more than one run
    }
    // Walked from an end of its first edge, so a chain already in order keeps its order.
    std::pair<std::size_t, std::size_t> at =
        loose.front().first == 0 ? loose.front() : loose.back();
    std::vector<int> ordered;
    std::vector<bool> taken(n, false);
    const Vec3 front = chainEnd(at.first, at.second);
    Vec3 back = front;
    while (true) {
        const auto [i, side] = at;
        if (taken[i]) {
            return out;
        }
        taken[i] = true;
        ordered.push_back(chain[i]);
        back = chainEnd(i, 1 - side);
        if (!next[i][1 - side]) {
            break;
        }
        at = *next[i][1 - side];
    }
    if (ordered.size() != n) {
        return out; // more than one run
    }
    // A point of the chain: an end of one of its edges.
    const auto onChain = [&](const Vec3& p) {
        for (std::size_t i = 0; i < n; ++i) {
            if (ends.meet(p, chainEnd(i, 0)) || ends.meet(p, chainEnd(i, 1))) {
                return true;
            }
        }
        return false;
    };

    std::vector<bool> walkable(infos.size(), false);
    for (int e = 1; e <= count; ++e) {
        walkable[static_cast<std::size_t>(e - 1)] =
            info(e).valid && !info(e).closed && !info(e).alongAxis;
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

    // The shortest run from `from` to `to` on the edges `allowed` takes: each edge starts at an
    // end that meets where the last one ended (the first at `from`), and none ends where
    // `blocked` says, until one ends at `to`. nullopt when there is none.
    const auto shortest =
        [&](const Vec3& from, const Vec3& to, const std::function<bool(const Vec3&)>& blocked,
            const std::function<bool(int)>& allowed) -> std::optional<std::vector<int>> {
        if (ends.meet(from, to)) {
            return std::vector<int>{};
        }
        const std::size_t size = 2 * infos.size();
        std::vector<double> dist(size, std::numeric_limits<double>::infinity());
        std::vector<int> prev(size, -1); // the end the edge into each end started from; -1: `from`
        using Item = std::pair<double, int>; // (cost, the end reached)
        std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
        std::optional<int> reached;
        double best = std::numeric_limits<double>::infinity();
        // From the point `p` (reached at cost `d` by end `via`, -1 at the start): every edge
        // with an end there, to its other end.
        const auto step = [&](const Vec3& p, double d, int via) {
            for (const int k : ends.around(p)) {
                const int e = k / 2 + 1;
                if (!walkable[static_cast<std::size_t>(e - 1)] || !allowed(e)) {
                    continue;
                }
                const int arrive = k ^ 1;
                const double nd = d + info(e).length + kPerEdge;
                if (nd >= dist[static_cast<std::size_t>(arrive)]) {
                    continue;
                }
                const Vec3& q = ends.at(arrive);
                if (ends.meet(q, to)) {
                    dist[static_cast<std::size_t>(arrive)] = nd;
                    prev[static_cast<std::size_t>(arrive)] = via;
                    if (nd < best) {
                        best = nd;
                        reached = arrive;
                    }
                    continue;
                }
                if (blocked(q)) {
                    continue;
                }
                dist[static_cast<std::size_t>(arrive)] = nd;
                prev[static_cast<std::size_t>(arrive)] = via;
                queue.emplace(nd, arrive);
            }
        };
        step(from, 0.0, -1);
        while (!queue.empty()) {
            const auto [d, k] = queue.top();
            queue.pop();
            if (d > dist[static_cast<std::size_t>(k)] || d >= best) {
                continue;
            }
            step(ends.at(k), d, k);
        }
        if (!reached) {
            return std::nullopt;
        }
        std::vector<int> run;
        for (int k = *reached; k >= 0; k = prev[static_cast<std::size_t>(k)]) {
            run.push_back(k / 2 + 1);
        }
        std::reverse(run.begin(), run.end());
        return run;
    };

    // From either end of the chain to either end of the edge, never ending an edge on the chain
    // or (`mayClose` false) at the edge's far end, whose far end is no point of the chain: the
    // shortest.
    const auto best = [&](const std::function<bool(int)>& allowed, bool mayClose) {
        std::optional<Run> found;
        for (const bool fromBack : {true, false}) {
            const Vec3& start = fromBack ? back : front;
            const Vec3& other = fromBack ? front : back;
            for (const std::size_t nearSide : {std::size_t{0}, std::size_t{1}}) {
                const Vec3& nearEnd = info(edge).end[nearSide];
                const Vec3& farEnd = info(edge).end[1 - nearSide];
                if (!mayClose && onChain(farEnd)) {
                    continue;
                }
                if (!ends.meet(nearEnd, start) && onChain(nearEnd)) {
                    continue;
                }
                const auto blocked = [&](const Vec3& p) {
                    if (mayClose) {
                        return onChain(p) && !ends.meet(p, other);
                    }
                    return onChain(p) || ends.meet(p, farEnd);
                };
                const std::optional<std::vector<int>> run =
                    shortest(start, nearEnd, blocked, allowed);
                if (!run) {
                    continue;
                }
                double cost = 0.0;
                for (const int e : *run) {
                    cost += info(e).length + kPerEdge;
                }
                if (!found || cost < found->cost) {
                    found = Run{fromBack, *run, cost};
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
    if (run->fromBack) {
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
