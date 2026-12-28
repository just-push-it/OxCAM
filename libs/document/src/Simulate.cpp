// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Simulate.hpp"

#include "InputKeys.hpp"
#include "ocam/document/Generate.hpp"
#include "ocam/document/LatheMachine.hpp"
#include "ocam/document/Patterns.hpp"
#include "ocam/document/PostSetup.hpp"
#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/ToolpathCache.hpp"
#include "ocam/document/Workholding.hpp"

#include <ocam/cad/Tessellation.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Sha256.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/sim/Surface.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <fmt/format.h>
#include <tbb/parallel_for.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace ocam::document {
namespace {

/// The operation's toolpath: the caller's cached one, or generated.
toolpath::Toolpath toolpathOf(const Document& doc, const Setup& setup, const Operation& op,
                              const SimulationOptions& options, CancelToken& cancel,
                              ProgressSink& progress) {
    if (options.toolpathFor) {
        if (std::optional<toolpath::Toolpath> cached = options.toolpathFor(op)) {
            return std::move(*cached);
        }
    }
    return *cachedToolpath(doc, setup, op, cancel, progress);
}

/// The setup's enabled operations as they are machined, every pattern copy a step of its own
/// (DL-0121); with options.lastOperation, up to its last step.
std::vector<MachiningStep> simulatedSteps(const Document& doc, const Setup& setup,
                                          const SimulationOptions& options) {
    std::vector<MachiningStep> steps = machiningSteps(doc, setup);
    if (options.lastOperation) {
        std::size_t end = steps.size();
        for (std::size_t k = 0; k < steps.size(); ++k) {
            if (setup.operations[steps[k].operation].id == *options.lastOperation) {
                end = k + 1;
            }
        }
        steps.resize(end);
    }
    std::erase_if(steps,
                  [&](const MachiningStep& s) { return !setup.operations[s.operation].enabled; });
    return steps;
}

/// Whether an operation runs at a fixed tool orientation of its own (3+2): every move of its
/// toolpath (WCS) along the orientation's Z axis.
bool positional(const Operation& op, const MachiningStep& step, const toolpath::Toolpath& wcsPath) {
    const Mat3 turn = step.transform.linear();
    const bool tilted = (turn.col(2) - Vec3::UnitZ()).norm() > 1e-9;
    if (!op.orientation && !tilted) {
        return false;
    }
    const Vec3 z = turn * operationFrame(op).linear().col(2);
    return std::all_of(wcsPath.moves.begin(), wcsPath.moves.end(),
                       [&](const toolpath::Move& m) { return (m.axis - z).norm() < 1e-9; });
}

/// Sorts per-ray intervals and merges those that overlap.
void tidy(sim::IntervalList& list) {
    std::sort(list.begin(), list.end(),
              [](const sim::Interval& a, const sim::Interval& b) { return a.lo < b.lo; });
    list = sim::unite(list, {});
}

/// The material chamfered in an earlier setup (`source`, on its grid) on the grid of `target`:
/// points along its rays a third of a spacing apart, moved by `sourceToTarget`, mark the target
/// rays within a spacing of them, a spacing above and below.
std::vector<sim::IntervalList> moveChamfered(const SetupSimulation& source,
                                             const Transform3& sourceToTarget,
                                             const sim::DexelGrid& target) {
    std::vector<sim::IntervalList> out;
    const sim::DexelGrid& from = source.finalStock().grid(2);
    const std::size_t count =
        static_cast<std::size_t>(target.nu()) * static_cast<std::size_t>(target.nv());
    if (source.chamfered.size() !=
        static_cast<std::size_t>(from.nu()) * static_cast<std::size_t>(from.nv())) {
        return out;
    }
    const double hs = from.spacing();
    const double h = target.spacing();
    const double step = std::min(hs, h) / 3.0;
    for (std::size_t idx = 0; idx < source.chamfered.size(); ++idx) {
        const sim::IntervalList& list = source.chamfered[idx];
        if (list.empty()) {
            continue;
        }
        if (out.empty()) {
            out.resize(count);
        }
        const int i = static_cast<int>(idx % static_cast<std::size_t>(from.nu()));
        const int j = static_cast<int>(idx / static_cast<std::size_t>(from.nu()));
        const double x = from.u0() + (i + 0.5) * hs;
        const double y = from.v0() + (j + 0.5) * hs;
        for (const sim::Interval& in : list) {
            const int n =
                std::max(1, static_cast<int>(std::ceil(
                                (static_cast<double>(in.hi) - static_cast<double>(in.lo)) / step)));
            for (int k = 0; k <= n; ++k) {
                const Vec3 p =
                    sourceToTarget *
                    Vec3(x, y,
                         static_cast<double>(in.lo) +
                             (static_cast<double>(in.hi) - static_cast<double>(in.lo)) * k / n);
                const double fu = (p.x() - target.u0()) / h - 0.5;
                const double fv = (p.y() - target.v0()) / h - 0.5;
                for (int tj = static_cast<int>(std::ceil(fv - 1.0));
                     tj <= static_cast<int>(std::floor(fv + 1.0)); ++tj) {
                    for (int ti = static_cast<int>(std::ceil(fu - 1.0));
                         ti <= static_cast<int>(std::floor(fu + 1.0)); ++ti) {
                        if (ti < 0 || tj < 0 || ti >= target.nu() || tj >= target.nv()) {
                            continue;
                        }
                        out[static_cast<std::size_t>(tj) * static_cast<std::size_t>(target.nu()) +
                            static_cast<std::size_t>(ti)]
                            .push_back(
                                {static_cast<float>(p.z() - h), static_cast<float>(p.z() + h)});
                    }
                }
            }
        }
    }
    for (sim::IntervalList& list : out) {
        tidy(list);
    }
    return out;
}

/// An area of the lathe plane (u = Z, v = radius) revolved about the setup's Z axis: its Z spans
/// at a radius, from its outlines tessellated once.
class RevolvedBand {
public:
    explicit RevolvedBand(const geom2d::Regions& area) {
        for (const geom2d::Region& r : area) {
            add(r.outer);
            for (const geom2d::Polyline& hole : r.holes) {
                add(hole);
            }
        }
    }
    bool empty() const noexcept { return edges_.empty(); }
    /// Where the area is at `radius` (even-odd: its regions do not overlap).
    sim::IntervalList at(double radius) const {
        sim::IntervalList out;
        if (edges_.empty() || radius < rMin_ || radius > rMax_) {
            return out;
        }
        std::vector<double> zs;
        for (const auto& [a, b] : edges_) {
            // Half open in v, as Polyline::contains counts crossings.
            if ((a.y() <= radius) != (b.y() <= radius)) {
                zs.push_back(a.x() + (radius - a.y()) * (b.x() - a.x()) / (b.y() - a.y()));
            }
        }
        std::sort(zs.begin(), zs.end());
        for (std::size_t k = 0; k + 1 < zs.size(); k += 2) {
            out.push_back({static_cast<float>(zs[k]), static_cast<float>(zs[k + 1])});
        }
        return out;
    }

private:
    void add(const geom2d::Polyline& loop) {
        const std::vector<Vec2> pts = loop.discretize(1e-4); // Region::contains's tolerance
        for (std::size_t k = 0; k < pts.size(); ++k) {
            const Vec2& a = pts[k];
            const Vec2& b = pts[(k + 1) % pts.size()];
            rMin_ = std::min(rMin_, a.y());
            rMax_ = std::max(rMax_, a.y());
            if (a.y() != b.y()) {
                edges_.emplace_back(a, b);
            }
        }
    }
    std::vector<std::pair<Vec2, Vec2>> edges_;
    double rMin_ = std::numeric_limits<double>::infinity();
    double rMax_ = -std::numeric_limits<double>::infinity();
};

/// The setup's chamfered material (SetupSimulation::chamfered): the stock's from earlier setups
/// and what each chamfer operation removed near its edges (within its width, a ray spacing
/// and the tolerance, down to its depth), each thread mill in its thread's cylinder (#243), and
/// on a lathe each threading pass in the area its insert sweeps, revolved (#292): the part has
/// no thread, and a turned thread's grooves are not gouges. What a chamfer or a thread cuts
/// anywhere else is not in it.
std::vector<sim::IntervalList> chamferedMaterial(const Document& doc, const Setup& setup,
                                                 const SimulationOptions& options,
                                                 const SetupSimulation& sim) {
    std::vector<sim::IntervalList> out = sim.initialChamfered;
    const sim::DexelGrid& grid = sim.finalStock().grid(2);
    const std::size_t count =
        static_cast<std::size_t>(grid.nu()) * static_cast<std::size_t>(grid.nv());
    const double margin = grid.spacing() + options.tolerance;
    for (std::size_t k = 0; k < sim.operations.size(); ++k) {
        const OperationSimulation& os = sim.operations[k];
        const auto op = std::find_if(setup.operations.begin(), setup.operations.end(),
                                     [&](const Operation& o) { return o.id == os.operationId; });
        if (op == setup.operations.end() || !os.error.empty()) {
            continue;
        }
        std::vector<ChamferZone> zones = chamferZones(doc, setup, *op);
        for (ChamferZone& z : zones) {
            // A pattern's copy (DL-0121): the zones where the copy is.
            z.frame = os.instance * z.frame;
        }
        // A threading operation on a lathe: the area each of its passes swept in the lathe plane
        // (u = Z, v = radius; the insert from the pass's start to as far as it got).
        geom2d::Regions threaded;
        if (const auto latheBefore = sim.latheBefore(k); latheBefore && os.latheAfter) {
            for (const sim::LatheThreadCut& c : os.latheAfter->threads()) {
                const auto& had = latheBefore->threads();
                if (std::find(had.begin(), had.end(), c) != had.end()) {
                    continue;
                }
                std::vector<Vec2> pts;
                for (const Vec2& q : c.insert.discretize(1e-3)) {
                    pts.push_back(q + c.from);
                    pts.push_back(q + c.from + c.done * (c.to - c.from));
                }
                threaded = geom2d::unite(
                    threaded,
                    {{geom2d::Polyline::fromPoints(sim::convexHull(std::move(pts)), true), {}}});
            }
            if (!threaded.empty()) {
                // Only on the diameter the thread is cut on: past it, it cuts the part (#390).
                threaded = geom2d::subtract(geom2d::offset(threaded, margin), os.threadOverrun);
            }
        }
        if (zones.empty() && threaded.empty()) {
            continue;
        }
        const sim::DexelGrid& before = sim.stockBefore(k).grid(2);
        const sim::DexelGrid& after = os.stockAfter.grid(2);
        if (before.nu() != grid.nu() || before.nv() != grid.nv() || after.nu() != grid.nu() ||
            after.nv() != grid.nv()) {
            continue;
        }
        // Each zone in its frame (the operation's, #234): `toZone` takes the setup's WCS there.
        struct Band {
            geom2d::Regions area;
            double lo, hi;
            Transform3 toZone;
            bool upright; ///< The zone's Z is the setup's: a ray's Z only shifts in it.
            /// A 3D edge break's edges (in the zone) and how far from them it reaches.
            std::vector<std::vector<Vec3>> lines;
            double reach = 0.0;
            geom3d::Aabb3 near; ///< The lines' box grown by the reach.
            bool contains(const Vec3& p) const {
                const Vec3 q = toZone * p;
                if (!lines.empty()) {
                    return near.contains(q) &&
                           std::any_of(lines.begin(), lines.end(),
                                       [&](const auto& line) { return withinOf(line, q); });
                }
                return q.z() >= lo && q.z() <= hi &&
                       std::any_of(area.begin(), area.end(), [&](const geom2d::Region& r) {
                           return r.contains(q.head<2>());
                       });
            }
            bool withinOf(const std::vector<Vec3>& line, const Vec3& q) const {
                if (line.size() == 1) {
                    return (q - line.front()).norm() <= reach;
                }
                for (std::size_t k = 0; k + 1 < line.size(); ++k) {
                    const Vec3 d = line[k + 1] - line[k];
                    const double len2 = d.squaredNorm();
                    const double t =
                        len2 > 0.0 ? std::clamp((q - line[k]).dot(d) / len2, 0.0, 1.0) : 0.0;
                    if ((q - (line[k] + t * d)).norm() <= reach) {
                        return true;
                    }
                }
                return false;
            }
        };
        std::vector<Band> bands;
        for (const ChamferZone& z : zones) {
            Band b{{},
                   z.z - z.depth - margin,
                   z.z + margin,
                   z.frame.inverse(),
                   (z.frame.linear().col(2) - Vec3::UnitZ()).norm() < 1e-9};
            if (!z.lines.empty()) {
                b.upright = false; // sampled along the rays
                b.lines = z.lines;
                b.reach = z.width + margin;
                for (const auto& line : z.lines) {
                    for (const Vec3& v : line) {
                        b.near.extend(v);
                    }
                }
                b.near.min -= Vec3::Constant(b.reach);
                b.near.max += Vec3::Constant(b.reach);
            } else if (!z.band.empty()) {
                b.area = geom2d::offset(z.band, margin);
            } else {
                const double reach = z.width + margin;
                b.area = geom2d::subtract(geom2d::offset(z.outline, reach),
                                          geom2d::offset(z.outline, -reach));
            }
            bands.push_back(std::move(b));
        }
        const RevolvedBand turned(threaded);
        // Along a ray across a turned zone: samples a fraction of a spacing apart.
        const double step = grid.spacing() / 4.0;
        if (out.size() != count) {
            out.assign(count, {});
        }
        constexpr int T = sim::DexelGrid::kTile;
        // Only the tiles the operation changed: few for a chamfer, a thread's whole length for a
        // lathe's threading. Each ray's list is its own: the tile rows go in parallel.
        tbb::parallel_for(0, after.tileRows(), [&](int tj) {
            for (int ti = 0; ti < after.tileColumns(); ++ti) {
                if (after.tileId(ti, tj) == before.tileId(ti, tj)) {
                    continue;
                }
                for (int j = tj * T; j < std::min((tj + 1) * T, grid.nv()); ++j) {
                    for (int i = ti * T; i < std::min((ti + 1) * T, grid.nu()); ++i) {
                        const sim::IntervalList& now = after.ray(i, j);
                        sim::IntervalList removed = before.ray(i, j);
                        if (removed == now) {
                            continue;
                        }
                        for (const sim::Interval& in : now) {
                            sim::subtract(removed, static_cast<double>(in.lo),
                                          static_cast<double>(in.hi));
                        }
                        const Vec2 p(grid.u0() + (i + 0.5) * grid.spacing(),
                                     grid.v0() + (j + 0.5) * grid.spacing());
                        sim::IntervalList& list =
                            out[static_cast<std::size_t>(j) * static_cast<std::size_t>(grid.nu()) +
                                static_cast<std::size_t>(i)];
                        if (!turned.empty()) {
                            // A Z ray keeps its radius: the band's Z spans there, exactly.
                            sim::IntervalList span = turned.at(p.norm());
                            if (!span.empty()) {
                                list = sim::unite(list, sim::intersect(removed, span));
                            }
                        }
                        for (const Band& b : bands) {
                            sim::IntervalList span;
                            if (b.upright) {
                                // The zone's heights on this ray, if it lies in the zone's area.
                                const Vec3 q = b.toZone * Vec3(p.x(), p.y(), 0.0);
                                if (std::none_of(b.area.begin(), b.area.end(),
                                                 [&](const geom2d::Region& r) {
                                                     return r.contains(q.head<2>());
                                                 })) {
                                    continue;
                                }
                                span = {{static_cast<float>(b.lo - q.z()),
                                         static_cast<float>(b.hi - q.z())}};
                            } else {
                                // The removed material's samples in the zone.
                                for (const sim::Interval& in : removed) {
                                    const double lo = static_cast<double>(in.lo);
                                    const double hi = static_cast<double>(in.hi);
                                    const int n =
                                        std::max(1, static_cast<int>(std::ceil((hi - lo) / step)));
                                    const double d = (hi - lo) / n;
                                    for (int m = 0; m <= n; ++m) {
                                        const double z = lo + m * d;
                                        if (b.contains(Vec3(p.x(), p.y(), z))) {
                                            span.push_back({static_cast<float>(z - d),
                                                            static_cast<float>(z + d)});
                                        }
                                    }
                                }
                                if (span.empty()) {
                                    continue;
                                }
                                tidy(span);
                            }
                            list = sim::unite(list, sim::intersect(removed, span));
                        }
                    }
                }
            }
        });
    }
    return out;
}

/// The final comparison, with the part prepared once for the playback frames as well. The
/// chamfered material is not required of the stock: chamfers are seldom modelled. On a lathe
/// (`stockFrom`), the stock below `stockFrom` along Z is left out (the bar behind the part, #391),
/// and the deepest gouge and the thickest stock left are measured from the part's surface: the Z
/// rays run along the spindle (#431).
void compareFinal(const SimulationOptions& options, SetupSimulation& out,
                  std::optional<double> stockFrom = std::nullopt) {
    auto prepared = std::make_shared<sim::PartReference>(
        sim::preparePart(out.finalStock(), out.part, {options.tolerance}));
    if (stockFrom) {
        sim::ignoreStockBelow(*prepared, *stockFrom);
        prepared->surface =
            out.partBvh ? out.partBvh : std::make_shared<const geom3d::TriangleBvh>(out.part);
    }
    if (out.chamfered.size() == prepared->eroded.size()) {
        for (std::size_t idx = 0; idx < out.chamfered.size(); ++idx) {
            for (const sim::Interval& in : out.chamfered[idx]) {
                sim::subtract(prepared->eroded[idx], static_cast<double>(in.lo),
                              static_cast<double>(in.hi));
            }
        }
    }
    std::shared_ptr<const sim::PartReference> reference = std::move(prepared);
    out.comparison = sim::compareToPart(out.finalStock(), *reference);
    out.partReference = std::move(reference);
}

/// Closed cylinder mesh (outward triangles); with an inner diameter, a tube (the bore's
/// triangles face the axis).
geom3d::Mesh cylinderMesh(const Vec3& base, const Vec3& axisIn, double diameter, double length,
                          double innerDiameter = 0.0) {
    const Vec3 axis = axisIn.normalized();
    const Vec3 u =
        (std::abs(axis.x()) < 0.9 ? Vec3::UnitX() : Vec3::UnitY()).cross(axis).normalized();
    const Vec3 v = axis.cross(u);
    const double r = diameter / 2.0;
    const double ri = innerDiameter / 2.0;
    const double tol = std::min(0.01, r * 0.01);
    const int n = std::clamp(static_cast<int>(std::ceil(kPi / std::acos(1.0 - tol / r))), 64, 720);
    geom3d::Mesh m;
    for (int k = 0; k < n; ++k) {
        const double a = 2.0 * kPi * k / n;
        const Vec3 p = base + r * (std::cos(a) * u + std::sin(a) * v);
        m.vertices.push_back(p);
        m.vertices.push_back(p + axis * length);
    }
    if (ri > 0.0) {
        // Bore vertices 2n.., at the same angles, so the end rings pair up.
        for (int k = 0; k < n; ++k) {
            const double a = 2.0 * kPi * k / n;
            const Vec3 p = base + ri * (std::cos(a) * u + std::sin(a) * v);
            m.vertices.push_back(p);
            m.vertices.push_back(p + axis * length);
        }
        const auto o = static_cast<std::uint32_t>(2 * n);
        for (int k = 0; k < n; ++k) {
            const auto b0 = static_cast<std::uint32_t>(2 * k);
            const auto b1 = static_cast<std::uint32_t>(2 * ((k + 1) % n));
            m.triangles.push_back({b0, b1, b1 + 1});
            m.triangles.push_back({b0, b1 + 1, b0 + 1});
            m.triangles.push_back({o + b0, o + b1 + 1, o + b1}); // bore, facing the axis
            m.triangles.push_back({o + b0, o + b0 + 1, o + b1 + 1});
            m.triangles.push_back({b0, o + b1, b1}); // bottom ring, facing -axis
            m.triangles.push_back({b0, o + b0, o + b1});
            m.triangles.push_back({b0 + 1, b1 + 1, o + b1 + 1}); // top ring, facing +axis
            m.triangles.push_back({b0 + 1, o + b1 + 1, o + b0 + 1});
        }
        return m;
    }
    const auto c = static_cast<std::uint32_t>(m.vertices.size());
    m.vertices.push_back(base);
    m.vertices.push_back(base + axis * length);
    for (int k = 0; k < n; ++k) {
        const auto b0 = static_cast<std::uint32_t>(2 * k);
        const auto b1 = static_cast<std::uint32_t>(2 * ((k + 1) % n));
        m.triangles.push_back({b0, b1, b1 + 1});
        m.triangles.push_back({b0, b1 + 1, b0 + 1});
        m.triangles.push_back({c, b1, b0});
        m.triangles.push_back({c + 1, b0 + 1, b1 + 1});
    }
    return m;
}

/// Closed hexagonal prism mesh (outward triangles) of a hex stock shape.
geom3d::Mesh hexMesh(const StockShape& shape) {
    const std::array<Vec3, 12> corners = shape.hexCorners();
    geom3d::Mesh m;
    m.vertices.assign(corners.begin(), corners.end()); // bottom 0..5, top 6..11
    for (std::uint32_t k = 0; k < 6; ++k) {
        const std::uint32_t k1 = (k + 1) % 6;
        m.triangles.push_back({k, k1, k1 + 6}); // the corners go counter-clockwise about the axis
        m.triangles.push_back({k, k1 + 6, k + 6});
    }
    for (std::uint32_t k = 1; k + 1 < 6; ++k) {
        m.triangles.push_back({0, k + 1, k});         // bottom, facing -axis
        m.triangles.push_back({6, k + 6, k + 1 + 6}); // top, facing +axis
    }
    return m;
}

} // namespace

namespace {

/// What of the part a hole took: its volume, and how far in from the hole's wall it goes.
struct HoleInPart {
    double volume = 0.0;
    double deepest = 0.0;
};

/// Rays along +X through the part: inside it when they cross it an odd number of times.
bool insideMesh(const geom3d::TriangleBvh& mesh, const Vec3& p) {
    Vec3 origin = p;
    int crossings = 0;
    for (int k = 0; k < 64; ++k) {
        const auto hit = mesh.raycast(origin, Vec3::UnitX());
        if (!hit) {
            break;
        }
        ++crossings;
        origin = hit->point + Vec3(1e-5, 0.0, 0.0);
    }
    return crossings % 2 == 1;
}

/// Each of the stock's holes against the part, sampled a tolerance inside its wall.
std::vector<HoleInPart> holesInPart(const SetupSimulation& sim, const sim::LatheStock& stock,
                                    double tolerance) {
    std::vector<HoleInPart> out(stock.holes().size());
    if (!sim.partBvh || sim.partBvh->isEmpty()) {
        return out;
    }
    const geom3d::TriangleBvh& part = *sim.partBvh;
    for (std::size_t k = 0; k < stock.holes().size(); ++k) {
        const sim::LatheHoleCut& h = stock.holes()[k];
        constexpr int kAlong = 14, kRings = 4, kAround = 10;
        const Vec3 ref = std::abs(h.axis.z()) < 0.9 ? Vec3::UnitZ() : Vec3::UnitX();
        const Vec3 ex = h.axis.cross(ref).normalized();
        const Vec3 ey = h.axis.cross(ex).normalized();
        double radius = 0.0;
        for (const Vec2& q : h.profile) {
            radius = std::max(radius, q.y());
        }
        const double inner = radius - 2.0 * tolerance;
        if (inner <= 0.0) {
            continue;
        }
        // A hole's tip end: the cone is narrower than the sample rings, so start past it.
        double from = 0.0;
        for (const Vec2& q : h.profile) {
            if (q.y() >= radius - 1e-9) {
                from = q.x();
                break;
            }
        }
        const double span = std::max(h.length - from, 0.0);
        for (int i = 0; i < kAlong; ++i) {
            const double a = from + (i + 0.5) * span / kAlong;
            for (int ring = 0; ring < kRings; ++ring) {
                const double rho = inner * (ring + 1.0) / kRings;
                for (int j = 0; j < kAround; ++j) {
                    const double angle = 2.0 * kPi * (j + 0.5) / kAround;
                    const Vec3 x =
                        h.tip + a * h.axis + rho * (std::cos(angle) * ex + std::sin(angle) * ey);
                    if (insideMesh(part, x)) {
                        out[k].volume +=
                            kPi * radius * radius * (span / kAlong) / (kRings * kAround);
                        out[k].deepest = std::max(out[k].deepest, radius - rho);
                    }
                }
            }
        }
    }
    return out;
}

/// Where a lathe's stock is compared with the part, along Z (#391): the bar behind the part, held
/// in the chuck or left there by a part-off, is not excess on the part. From the part's back end,
/// or once a part-off has cut the part free, from the front of the bar it left.
double latheStockFrom(const geom2d::Regions& part, const sim::LatheStock& stock) {
    double from = std::numeric_limits<double>::infinity();
    for (const geom2d::Region& r : part) {
        from = std::min(from, r.bounds().min.x());
    }
    const geom2d::Regions held = stock.heldBar();
    if (!held.empty() && held.size() < stock.profile().size()) {
        double front = -std::numeric_limits<double>::infinity();
        for (const geom2d::Region& r : held) {
            front = std::max(front, r.bounds().max.x());
        }
        from = std::min(from, front);
    }
    return from;
}

/// A lathe profile from `z` on along Z.
geom2d::Regions profileFrom(const geom2d::Regions& profile, double z) {
    geom2d::Aabb2 box;
    for (const geom2d::Region& r : profile) {
        box.extend(r.bounds());
    }
    if (profile.empty() || !std::isfinite(z) || box.min.x() >= z) {
        return profile;
    }
    const geom2d::Region keep{
        geom2d::Polyline::rectangle(Vec2(z, box.min.y() - 1.0),
                                    Vec2(box.max.x() + 1.0, box.max.y() + 1.0)),
        {}};
    return geom2d::intersect(profile, {keep}, {1e-4});
}

/// The comparison of the profile, with what the cuts add. A hole through material the part has is
/// a gouge. A part hollower than its revolved profile (a modelled hole, or a modelled thread)
/// that the cuts have not taken yet is excess, in total only: nothing says where it lies.
void addCutsToComparison(const SetupSimulation& sim, const sim::LatheStock& stock,
                         sim::Comparison& c) {
    if (!stock.holes().empty()) {
        for (const HoleInPart& h : holesInPart(sim, stock, c.tolerance)) {
            if (h.volume > 0.0) {
                ++c.gougeRays;
                c.gougeVolume += h.volume;
                c.maxGouge = std::max(c.maxGouge, h.deepest);
            }
        }
    }
    // A threading pass past the diameter its thread is cut on (#390): what it took of the part
    // there, the part shrunk by the tolerance. Material two operations take counts once.
    std::vector<sim::ThreadBiteArea> overruns;
    for (std::size_t k = 0; k < sim.operations.size(); ++k) {
        const OperationSimulation& os = sim.operations[k];
        const auto before = sim.latheBefore(k);
        if (os.threadOverrun.empty() || !os.latheAfter || !before) {
            continue;
        }
        // Its passes, as far as `stock` has them.
        const auto same = [](const sim::LatheThreadCut& a, const sim::LatheThreadCut& b) {
            return a.from == b.from && a.to == b.to && a.lead == b.lead && a.turn == b.turn &&
                   a.insert == b.insert;
        };
        std::vector<sim::LatheThreadCut> passes;
        for (const sim::LatheThreadCut& cut : stock.threads()) {
            const auto in = [&](const std::vector<sim::LatheThreadCut>& list) {
                return std::any_of(list.begin(), list.end(),
                                   [&](const sim::LatheThreadCut& d) { return same(cut, d); });
            };
            if (in(os.latheAfter->threads()) && !in(before->threads())) {
                passes.push_back(cut);
            }
        }
        overruns.push_back({std::move(passes), geom2d::offset(os.threadOverrun, -c.tolerance)});
    }
    if (!overruns.empty()) {
        const sim::ThreadBite bite = sim::threadBite(overruns, [&](const Vec2& p) {
            return sim.partProfile.isEmpty() ? 0.0 : sim.partProfile(p);
        });
        if (bite.volume > 0.0) {
            ++c.gougeRays;
            c.gougeVolume += bite.volume;
            c.maxGouge = std::max(c.maxGouge, bite.deepest);
        }
    }
    if (sim.partBvh && !sim.part.isEmpty()) {
        const double round = sim::revolvedVolume(sim.partRegions);
        const double hollow = round - sim.part.signedVolume();
        // Tessellation leaves about this much between the mesh and the profile.
        if (hollow > 1e-3 * round) {
            const double cut = sim::revolvedVolume(stock.profile()) - stock.volume();
            if (hollow - cut > 0.1 * hollow) {
                ++c.excessRays;
                c.excessVolume += hollow - cut;
            }
        }
    }
}

} // namespace

const sim::Stock& SetupSimulation::finalStock() const noexcept {
    return operations.empty() ? initialStock : operations.back().stockAfter;
}

sim::Stock SetupSimulation::lastStock(bool triDexel) const {
    if (!latheInitial || milledFrom) {
        return finalStock();
    }
    const auto last = latheBefore(operations.size());
    return sim::latheStockDexels(last ? *last : *latheInitial, resolution, triDexel);
}

const sim::Stock& SetupSimulation::stockBefore(std::size_t index) const noexcept {
    return index == 0 || operations.empty()
               ? initialStock
               : operations[std::min(index, operations.size()) - 1].stockAfter;
}

std::shared_ptr<const sim::LatheStock>
SetupSimulation::latheBefore(std::size_t index) const noexcept {
    return index == 0 || operations.empty()
               ? latheInitial
               : operations[std::min(index, operations.size()) - 1].latheAfter;
}

std::size_t SetupSimulation::collisionCount() const noexcept {
    std::size_t n = 0;
    for (const auto& op : operations) {
        n += op.collisions.size();
    }
    return n;
}

std::size_t SetupSimulation::fixtureCollisionCount() const noexcept {
    std::size_t n = 0;
    for (const auto& op : operations) {
        n += op.fixtureCollisions.size();
    }
    return n;
}

std::size_t SetupSimulation::machineCollisionCount() const noexcept {
    std::size_t n = 0;
    for (const auto& op : operations) {
        n += op.machineCollisions.size();
    }
    return n;
}

bool SetupSimulation::hasErrors() const noexcept {
    return std::any_of(operations.begin(), operations.end(),
                       [](const auto& op) { return !op.error.empty(); });
}

double automaticResolution(const geom3d::Aabb3& stockBounds) {
    const Vec3 size = stockBounds.size();
    const double side = std::max({size.x(), size.y(), 1.0});
    const double raw = side / 800.0;
    const double decade = std::pow(10.0, std::floor(std::log10(raw)));
    double nice = decade;
    for (const double m : {1.0, 2.0, 2.5, 5.0}) {
        if (m * decade <= raw * (1.0 + 1e-9)) {
            nice = m * decade;
        }
    }
    return std::clamp(nice, 0.05, 2.0);
}

namespace {

/// Why a setup's stock has no mesh.
std::string unresolvedStock(const Document& doc, const Setup& setup) {
    const std::optional<StockShape> shape = doc.stockShape(setup.id);
    if (shape && shape->prepared && !shape->prepared->problem.empty()) {
        return fmt::format(
            "the stock of setup '{}' cannot be prepared for its dovetail holding: {}", setup.name,
            shape->prepared->problem);
    }
    return fmt::format("the stock of setup '{}' cannot be resolved", setup.name);
}

} // namespace

std::optional<geom3d::Mesh> stockMeshInWcs(const Document& doc, const Setup& setup, bool prepared) {
    const std::optional<StockShape> shape = doc.stockShape(setup.id);
    if (!shape) {
        return std::nullopt;
    }
    geom3d::Mesh mesh;
    if (shape->kind == StockShape::Kind::Model) {
        // The stock model's B-rep, finely meshed (its vertices lie on the surfaces), where its
        // placement puts it.
        const ModelEntry* entry = shape->model ? doc.project().findModel(*shape->model) : nullptr;
        const cad::Model* model = entry ? doc.model(entry->id) : nullptr;
        if (!model) {
            return std::nullopt;
        }
        try {
            mesh = cad::tessellate(*model, {0.01, 0.35});
        } catch (const Error&) {
            return std::nullopt;
        }
        if (mesh.isEmpty()) {
            return std::nullopt;
        }
        mesh.transform(modelToWcs(*entry, setup));
        return mesh;
    }
    if (shape->kind == StockShape::Kind::Box && shape->prepared && prepared) {
        // Prepared for a dovetail holding (DL-0113): the box with the tenon and slots.
        const PreparedStock& blank = *shape->prepared;
        if (!blank.problem.empty()) {
            return std::nullopt;
        }
        try {
            mesh = cad::tessellate(dovetailBlank(blank.tenon, blank.size), {0.01, 0.35});
        } catch (const Error&) {
            return std::nullopt;
        }
        mesh.transform(blank.toProject());
    } else if (shape->kind == StockShape::Kind::Box) {
        mesh = sim::boxMesh(shape->box);
        mesh.transform(shape->boxToProject());
    } else if (shape->kind == StockShape::Kind::Hex) {
        mesh = hexMesh(*shape);
    } else {
        mesh = cylinderMesh(shape->base, shape->axis, shape->diameter, shape->length,
                            shape->innerDiameter);
    }
    mesh.transform(setup.wcs.toParent().inverse());
    return mesh;
}

namespace {

/// Part mesh in the WCS and the comparison against the final stock.
void comparePart(const Document& doc, const Setup& setup, const SimulationOptions& options,
                 SetupSimulation& out, CancelToken& cancel, ProgressSink& progress, double share) {
    const Project& project = doc.project();
    if (setup.modelId) {
        const ModelEntry* entry = project.findModel(*setup.modelId);
        const cad::Model* model = doc.model(*setup.modelId);
        if (entry && model) {
            try {
                out.part = cad::tessellate(*model, {options.tessellationDeflection, 0.35});
                out.part.transform(modelToWcs(*entry, setup));
            } catch (const Error& e) {
                out.warnings.push_back(
                    fmt::format("the part could not be meshed for comparison: {}", e.what()));
                out.part = {};
            }
        }
    }
    if (options.compare && !out.part.isEmpty()) {
        cancel.throwIfCancelled();
        progress.report(share, "Comparing with the part");
        compareFinal(options, out);
    }
    progress.report(1.0, "Simulated");
}

/// An operation's share of the progress, under its name whatever its generation calls its own
/// stages: the panel says which operation is being simulated (#281).
class OperationProgress final : public ProgressSink {
public:
    OperationProgress(ProgressSink& parent, double begin, double end, const std::string& name)
        : range_(parent, begin, end), stage_(fmt::format("Simulating '{}'", name)) {}
    void report(double fraction, std::string_view /*stage*/) override {
        range_.report(fraction, stage_);
    }

private:
    ProgressRange range_;
    std::string stage_;
};

/// Lathe setups: turning on the axisymmetric stock.
SetupSimulation simulateLatheSetup(const Document& doc, const Setup& setup,
                                   const SimulationOptions& options, CancelToken& cancel,
                                   ProgressSink& allProgress) {
    const Project& project = doc.project();
    // The machine's motion is checked last: its share of the progress, so it does not sit at the
    // end (simulateLatheMachine).
    const machine::Machine& onMachine = machineFor(project, setup);
    const double machineShare = onMachine.lathe ? 0.1 : 0.0;
    ProgressRange progress(allProgress, 0.0, 1.0 - machineShare);
    SetupSimulation out;
    out.setupId = setup.id;
    const std::vector<std::string> keys = stockInputKeys(doc, setup, options);
    out.initialKey = keys.front();
    const LatheGeometry geometry = latheGeometry(doc, setup, cancel);
    sim::LatheStock current(geometry.stock);
    current.takeCuts(geometry.carriedCuts, Transform3::Identity());
    geom2d::Aabb2 sb;
    for (const auto& r : geometry.stock) {
        sb.extend(r.bounds());
    }
    geom3d::Aabb3 bounds;
    bounds.extend(Vec3(-sb.max.y(), -sb.max.y(), sb.min.x()));
    bounds.extend(Vec3(sb.max.y(), sb.max.y(), sb.max.x()));
    out.resolution = options.resolution > 0.0 ? options.resolution : automaticResolution(bounds);
    out.latheInitial = std::make_shared<const sim::LatheStock>(current);
    out.warnings.insert(out.warnings.end(), geometry.warnings.begin(), geometry.warnings.end());
    // The chuck (fixtures and workholding), as the areas they sweep turning with the spindle.
    std::vector<sim::LatheBody> bodies;
    if (hasFixtures(setup)) {
        try {
            bodies = latheBodies(doc, setup, 0.0);
        } catch (const Error& e) {
            out.warnings.push_back(
                fmt::format("the chuck is not checked for collisions: {}", e.what()));
        }
    }

    std::vector<const Operation*> ops;
    for (const Operation& op : setup.operations) {
        if (op.enabled) {
            ops.push_back(&op);
        }
        if (options.lastOperation && op.id == *options.lastOperation) {
            break;
        }
    }
    const double opShare = options.compare ? 0.9 : 1.0;
    // A stock an earlier lathe setup milled: that setup's simulation has what it left. Without
    // milling, the profile and its cuts carried over are all there is to know.
    std::shared_ptr<const SetupSimulation> source;
    const std::vector<const Setup*> sources = stockSources(project, setup);
    if (stockIsMilled(project, setup)) {
        ProgressRange sourceProgress(progress, 0.0, 0.0);
        source =
            options.sourceSimulation
                ? options.sourceSimulation(*sources.back(), cancel, sourceProgress)
                : std::make_shared<const SetupSimulation>(simulateSetup(
                      doc, sources.back()->id, sourceOptions(options), cancel, sourceProgress));
    }
    // A live tool milling: from then on the stock is dexels, as nothing else holds what it leaves.
    const bool mills = source || std::any_of(ops.begin(), ops.end(), [&](const Operation* op) {
                           return liveMills(project, *op);
                       });
    if (mills) {
        out.initialStock =
            sim::latheStockDexels(current, out.resolution, options.triDexel, &cancel);
    }
    // An earlier simulation of the setup with the same initial stock, milled or not as this one
    // is: it goes on from the last of its leading operations whose stock is still the same.
    const SetupSimulation* resume =
        options.resumeFrom && options.resumeFrom->setupId == setup.id &&
                options.resumeFrom->initialKey == out.initialKey &&
                options.resumeFrom->latheInitial &&
                (options.resumeFrom->initialStock.grid(2).nu() > 0) == mills
            ? options.resumeFrom.get()
            : nullptr;
    std::optional<sim::Stock> milled;
    if (source) {
        const Setup& from = *sources.back();
        const Transform3 fromToHere = setup.wcs.toParent().inverse() * from.wcs.toParent();
        out.initialStock =
            sim::resampleStock(source->lastStock(options.triDexel), fromToHere, out.initialStock);
        // What is left of the milled stock inside the profile: not what was parted off.
        sim::clipToLathe(out.initialStock, current, &cancel);
        out.initialChamfered = moveChamfered(*source, fromToHere, out.initialStock.grid(2));
        milled = out.initialStock;
        out.milledFrom = 0;
        for (const OperationSimulation& op : source->operations) {
            if (!op.error.empty()) {
                out.warnings.push_back(
                    fmt::format("the stock from setup '{}' leaves out '{}', which failed: {}",
                                from.name, op.name, op.error));
            }
        }
    }
    const auto dexelsNow = [&] {
        sim::Stock now = out.initialStock;
        sim::clipToLathe(now, current, &cancel);
        return now;
    };
    ProgressSink* opProgress = nullptr; // the operation being simulated's
    const auto finished = [&](OperationSimulation&& os) {
        if (mills) {
            if (opProgress) {
                opProgress->report(0.8, {});
            }
            os.stockAfter = milled ? *milled : dexelsNow();
        }
        if (opProgress) {
            opProgress->report(1.0, {});
        }
        out.operations.push_back(std::move(os));
        if (options.operationDone) {
            options.operationDone(out);
        }
    };
    // The part as it comes off: before the bar pulls that end the setup (DL-0091).
    const std::optional<Uuid> lastPull = trailingBarPull(setup);
    std::optional<sim::LatheStock> offBefore;
    for (std::size_t i = 0; i < ops.size(); ++i) {
        const Operation& op = *ops[i];
        opProgress = nullptr;
        cancel.throwIfCancelled();
        if (lastPull && op.id == *lastPull) {
            offBefore = current;
        }
        const double f0 = opShare * static_cast<double>(i) / static_cast<double>(ops.size());
        const double f1 = opShare * static_cast<double>(i + 1) / static_cast<double>(ops.size());
        // Unchanged since the earlier simulation (and so is everything before it): taken as it is.
        if (resume && i == out.operations.size() && i < resume->operations.size() &&
            resume->operations[i].inputKey == keys[i + 1] && resume->operations[i].latheAfter) {
            OperationSimulation os = resume->operations[i];
            os.name = op.name;
            current = *os.latheAfter;
            if (resume->milledFrom && *resume->milledFrom <= i) {
                milled = os.stockAfter;
                out.milledFrom = resume->milledFrom;
            }
            if (op.type == "turn_soft_jaws") {
                out.warnings.push_back(fmt::format(
                    "'{}' bores the soft jaws: it is not simulated against the work or the jaws",
                    op.name));
            }
            out.operations.push_back(std::move(os));
            out.resumedOperations = out.operations.size();
            if (options.operationDone) {
                options.operationDone(out);
            }
            progress.report(f1, "Simulating");
            continue;
        }
        OperationProgress thisOp(progress, f0, f1, op.name);
        opProgress = &thisOp;
        thisOp.report(0.0, {});
        ProgressRange genRange(thisOp, 0.0, 0.5);
        OperationSimulation os;
        os.operationId = op.id;
        os.name = op.name;
        os.inputKey = keys[i + 1];
        os.latheAfter = std::make_shared<const sim::LatheStock>(current);
        try {
            os.toolpath = toolpathOf(doc, setup, op, options, cancel, genRange);
            thisOp.report(0.5, {});
            if (isNcInsert(op.type)) {
                // An NC insert (DL-0122): nothing moves or cuts, and raw G-code is not
                // simulated. A dwell's time is in its toolpath, for the timeline.
                finished(std::move(os));
                continue;
            }
            if (op.type == "spindle_transfer") {
                // The sub-spindle takes hold (ADR-0007): nothing is cut. Z2's moves are checked
                // in the sub-spindle setup's simulation, where they lead.
                finished(std::move(os));
                continue;
            }
            if (op.type == "bar_pull") {
                // The bar comes out of the chuck (DL-0091): it moves, and the puller cuts nothing.
                if (mills) {
                    throw Error(ErrorCode::Unsupported,
                                "a bar pull is not simulated in a setup that mills with a live "
                                "tool: the milled stock does not move with the bar");
                }
                current = current.pulled(sim::barPulledBy(os.toolpath, os.toolpath.moves.size()));
                os.latheAfter = std::make_shared<const sim::LatheStock>(current);
                finished(std::move(os));
                continue;
            }
            const tooling::Tool* tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
            const bool turning = tool && tooling::isTurningTool(tool->type);
            const bool around = tool && liveGoesAround(op, *tool);
            if (!tool || (!turning && !isHoleOperation(op.type) && !around)) {
                throw Error(ErrorCode::Unsupported,
                            "only turning operations, holes and live tools can be simulated on a "
                            "lathe");
            }
            if (op.type == "turn_soft_jaws") {
                // It bores the jaws before the work goes in (DL-0069): it cuts nothing of the work,
                // and its contact with the jaws is the cut.
                os.toolpath = latheMoves(os.toolpath, *tool);
                out.warnings.push_back(fmt::format(
                    "'{}' bores the soft jaws: it is not simulated against the work or the jaws",
                    op.name));
                finished(std::move(os));
                continue;
            }
            if (around) {
                const tooling::Holder* holder =
                    tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
                os.toolpath = toolpath::expandCycles(os.toolpath);
                os.tool =
                    std::make_shared<const sim::ToolShape>(sim::ToolShape::fromTool(*tool, holder));
                if (hasFixtures(setup)) {
                    os.fixtureCollisions = sim::checkFixtures(
                        os.toolpath, fixtureBodiesInWcs(doc, setup), *os.tool, {}, &cancel);
                }
                if (!milled) {
                    milled = dexelsNow();
                    out.milledFrom = out.operations.size();
                }
                const double before = milled->volume();
                os.collisions =
                    sim::simulateToolpath(*milled, *os.tool, os.toolpath, {}, &cancel).collisions;
                os.removedVolume = before - milled->volume();
                finished(std::move(os));
                continue;
            }
            // A live tool off the axis stands where the holes are, the part still.
            if (os.toolpath.live && sim::offTheAxis(os.toolpath)) {
                const tooling::Holder* holder =
                    tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
                os.toolpath = latheMoves(os.toolpath, *tool);
                os.tool =
                    std::make_shared<const sim::ToolShape>(sim::ToolShape::fromTool(*tool, holder));
                // A tap cuts its thread into a bore already there: it adds nothing to the stock.
                if (tool->type != tooling::ToolType::Tap) {
                    os.holeProfile = tooling::holeToolSide(*tool);
                }
                if (hasFixtures(setup)) {
                    os.fixtureCollisions = sim::checkFixtures(
                        os.toolpath, fixtureBodiesInWcs(doc, setup), *os.tool, {}, &cancel);
                }
                // Its rapids, shank and holder against the stock: a copy as dexels, threads and
                // holes included, as a tool that does not sweep the lathe plane reaches any of it.
                sim::Stock dexels = milled ? *milled
                                           : sim::latheStockDexels(current, out.resolution,
                                                                   options.triDexel, &cancel);
                // A tap has to find a hole, however it came: generating looks only where it can
                // tell from the profile (DL-0072).
                std::vector<sim::Collision> noHole;
                if (tool->type == tooling::ToolType::Tap) {
                    noHole = sim::tapsWithoutAHole(dexels, os.toolpath,
                                                   tooling::tapCoreRadius(tool->mill), &cancel);
                }
                os.collisions =
                    sim::simulateToolpath(dexels, *os.tool, os.toolpath, {}, &cancel).collisions;
                os.collisions.insert(os.collisions.end(), noHole.begin(), noHole.end());
                if (milled && !os.holeProfile.empty()) {
                    milled = std::move(dexels);
                }
                sim::LatheStock next = current;
                sim::cutHoles(next, os.holeProfile, os.toolpath);
                os.removedVolume = current.volume() - next.volume();
                current = std::move(next);
                os.latheAfter = std::make_shared<const sim::LatheStock>(current);
                finished(std::move(os));
                continue;
            }
            os.toolpath =
                latheMoves(latheCutPath(doc, setup, op, os.toolpath, cancel, genRange), *tool);
            os.insert = latheCutter(*tool, os.toolpath);
            os.insertThickness = turning ? tool->insert.thickness : tool->mill.diameter;
            if (op.type == "turn_thread" && !geometry.part.empty()) {
                try {
                    os.threadOverrun = strategies::threadOverrun(
                        geometry.part, strategies::turnThreadParams(op.parameters, nullptr),
                        tool->insert.threadPitch);
                } catch (const Error&) {
                    // generating it refused the same
                }
            }
            os.fixtureCollisions =
                sim::checkTurningFixtures(os.toolpath, os.insert, bodies, 200, &cancel);
            if (turning) {
                const tooling::Holder* holder =
                    tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
                const auto side = tooling::turningSideOf(os.toolpath.tipQuadrant);
                const bool away = tooling::turningAwayFromChuck(os.toolpath.tipQuadrant);
                os.toolParts = tooling::turningToolParts(*tool, holder, side, away);
                const auto body = tooling::turningBody(*tool, holder, side, away);
                if (!body.empty()) {
                    os.collisions =
                        sim::checkTurningBody(os.toolpath, os.insert, body, current, 200, &cancel);
                    for (const auto& piece : body) {
                        const auto hits = sim::checkTurningFixtures(os.toolpath, piece, bodies, 200,
                                                                    &cancel, true);
                        os.fixtureCollisions.insert(os.fixtureCollisions.end(), hits.begin(),
                                                    hits.end());
                    }
                }
            }
            sim::LatheStock next = current;
            sim::simulateTurning(next, os.insert, os.toolpath, 0,
                                 std::numeric_limits<std::size_t>::max(), &cancel, &os.collisions);
            os.removedVolume = current.volume() - next.volume();
            const std::shared_ptr<const sim::LatheStock> before = os.latheAfter;
            current = std::move(next);
            os.latheAfter = std::make_shared<const sim::LatheStock>(current);
            if (milled) {
                sim::clipTurned(*milled, *before, current, &cancel);
            }
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error& e) {
            os.error = e.what();
        }
        finished(std::move(os));
    }
    // The next cycle: the bar as the pull leaves it, against where this setup's stock starts.
    if (offBefore && !current.heldBar().empty() && !out.latheInitial->heldBar().empty()) {
        const auto front = [](const geom2d::Regions& bar) {
            double z = -std::numeric_limits<double>::infinity();
            for (const geom2d::Region& r : bar) {
                z = std::max(z, r.bounds().max.x());
            }
            return z;
        };
        const double pulledTo = front(current.heldBar());
        const double startsAt = front(out.latheInitial->heldBar());
        if (std::abs(pulledTo - startsAt) > 1e-3) {
            out.warnings.push_back(fmt::format(
                "after the bar pull the bar's front is at Z {:.3f}, and this setup's stock starts "
                "at Z {:.3f}: the next part starts with the bar {:.3f} mm {} than this one did. "
                "Check the pull length against the setup's stock",
                pulledTo, startsAt, std::abs(pulledTo - startsAt),
                pulledTo > startsAt ? "further out" : "shorter"));
        }
    }
    const sim::LatheStock& comesOff = offBefore ? *offBefore : current;
    SimulationOptions partOptions;
    partOptions.compare = false; // in the lathe plane, below
    partOptions.tolerance = options.tolerance;
    partOptions.tessellationDeflection = options.tessellationDeflection;
    comparePart(doc, setup, partOptions, out, cancel, progress, opShare);
    if (!out.part.isEmpty()) {
        // A part with cross holes or flats: its section through the axis says nothing of the rest.
        out.partProfile = geometry.partIsRound ? sim::ProfileDistance::section(out.part)
                                               : sim::ProfileDistance(geometry.part);
        out.partRegions = geometry.part;
        if (comesOff.hasCuts() || !geometry.partIsRound) {
            out.partBvh = std::make_shared<const geom3d::TriangleBvh>(out.part);
        }
        const double stockFrom = latheStockFrom(out.partRegions, comesOff);
        if (options.compare && milled) {
            out.chamfered = chamferedMaterial(doc, setup, options, out);
            compareFinal(options, out, stockFrom);
        } else if (options.compare) {
            out.comparison = sim::compareProfile(profileFrom(comesOff.profile(), stockFrom),
                                                 out.partRegions, options.tolerance);
            addCutsToComparison(out, comesOff, *out.comparison);
        }
    }
    if (onMachine.lathe) {
        ProgressRange machineProgress(allProgress, 1.0 - machineShare, 1.0);
        try {
            simulateLatheMachine(doc, setup, onMachine, out, cancel, machineProgress);
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error& e) {
            out.warnings.push_back(fmt::format("the machine is not simulated: {}", e.what()));
        }
        allProgress.report(1.0, "Simulated");
    }
    return out;
}

} // namespace

std::vector<const Setup*> stockSources(const Project& project, const Setup& setup) {
    std::vector<const Setup*> sources;
    const Setup* current = &setup;
    while (current->stock.kind == StockKind::FromSetup && current->stock.sourceSetup) {
        // Only earlier setups are sources (as resolveStock), so the chain ends.
        const Setup* source = nullptr;
        for (const Setup& other : project.setups) {
            if (other.id == current->id) {
                break;
            }
            if (other.id == *current->stock.sourceSetup) {
                source = &other;
            }
        }
        if (!source) {
            break;
        }
        sources.push_back(source);
        current = source;
    }
    std::reverse(sources.begin(), sources.end());
    return sources;
}

void carryEarlierSetups(const Document& doc, const Setup& setup, sim::Stock& stock,
                        CancelToken& cancel, std::vector<std::string>& warnings,
                        const Transform3& frame) {
    const Project& project = doc.project();
    const std::vector<const Setup*> sources = stockSources(project, setup);
    if (sources.empty()) {
        return;
    }
    sim::SimulateOptions options;
    options.checkCollisions = false;
    // Arcs out of an arc plane after the move become lines well within a cell.
    const double chord = std::max(1e-3, 0.1 * stock.resolution());
    const Transform3 toFrame = frame.inverse() * setup.wcs.toParent().inverse();
    NullProgress quiet;
    for (const Setup* source : sources) {
        const Transform3 move = toFrame * source->wcs.toParent();
        // Every copy of its pattern folders too (DL-0121).
        for (const MachiningStep& step : machiningSteps(doc, *source)) {
            const Operation& op = source->operations[step.operation];
            if (!op.enabled || isNcInsert(op.type)) {
                continue; // an NC insert cuts nothing (DL-0122)
            }
            cancel.throwIfCancelled();
            try {
                const tooling::Tool* tool =
                    op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
                if (!tool) {
                    throw Error(ErrorCode::InvalidArgument, "the operation has no tool");
                }
                const tooling::Holder* holder =
                    tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
                const auto tp = cachedToolpath(doc, *source, op, cancel, quiet);
                sim::simulateToolpath(
                    stock, sim::ToolShape::fromTool(*tool, holder),
                    toolpath::transformed(millCutPath(*tp, *tool), move * step.transform, chord),
                    options, &cancel);
            } catch (const OperationCancelled&) {
                throw;
            } catch (const Error& e) {
                if (step.copy > 0) {
                    continue; // said once, for the operation
                }
                warnings.push_back(fmt::format("the stock from setup '{}' leaves out '{}', which "
                                               "failed: {}",
                                               source->name, op.name, e.what()));
            }
        }
    }
}

namespace {

/// The text every key of a setup's simulation starts with: the program version, the setup
/// without its operations (its stock, WCS and placement) with the models and workholding it
/// uses, the simulation of the setup its stock comes from, the machine, where the work sits on
/// it and the options (all but lastOperation).
std::string keyBase(const Document& doc, const Setup& setup, const SimulationOptions& options) {
    const Project& p = doc.project();
    Project subset;
    subset.id = p.id;
    subset.tools.id = p.tools.id; // value types generate fresh ids by default: keep the key stable
    subset.models = p.models;
    subset.setups = {setup};
    subset.setups.front().operations.clear();
    if (setup.workholding) {
        if (const WorkholdingTemplate* w = p.findWorkholding(setup.workholding->templateId)) {
            subset.workholdings = {*w};
        }
        if (const auto& jaws = setup.workholding->jawSet) {
            if (const WorkholdingTemplate* j = p.findWorkholding(*jaws)) {
                subset.workholdings.push_back(*j);
            }
        }
    }
    subset.fittings = p.fittings;
    leaveOutOfKey(subset); // names, comments and folders (#239)
    std::string text = fmt::format("opencam {} simulation|", kVersionString);
    text += keyText(subset);
    // Stock from an earlier setup: that setup's simulation (and so on up the chain).
    const std::vector<const Setup*> sources = stockSources(p, setup);
    if (!sources.empty()) {
        text += "|from " + simulationInputKey(doc, *sources.back(), sourceOptions(options));
    }
    text += '|';
    // Asked for what is shown as well: without a machine, simulating is what refuses.
    const machine::Machine* machine = findMachineFor(p, setup);
    if (!machine) {
        return text + "no machine " + setup.machine;
    }
    text += keyText(*machine);
    if (machine->lathe) {
        text += turretKey(doc, setup);
    }
    // Where the work sits on the machine (toolpath keys leave the placement out).
    machine::WorkMount mount;
    try {
        // On the machine by a vise that closes on what earlier setups left: that depends on what is
        // in the key already, and is not worked out for it.
        const bool byVise = setup.placement &&
                            (setup.placement->mountPoint == MountPoint::WorkholdingDatum ||
                             setup.placement->mountPoint == MountPoint::WorkholdingBox) &&
                            closesOnCarriedStock(p, setup);
        mount = workMount(byVise ? setup : withPlacedWorkholding(doc, setup), *machine);
    } catch (const Error& e) {
        text += e.what();
    }
    text += "|on " + mount.carrier;
    for (int k = 0; k < 12; ++k) {
        text += fmt::format(" {:.9g}", mount.wcs.matrix().data()[k]);
    }
    text += fmt::format("|{}|{}|{}|{}|{}", options.resolution, options.triDexel, options.compare,
                        options.tolerance, options.tessellationDeflection);
    return text;
}

std::string hashed(const std::string& text) {
    return Sha256::toHex(Sha256::hash(text));
}

/// A step's part of a simulation key: its operation's toolpath key, and which copy it is.
std::string stepKey(const Document& doc, const Setup& setup, const MachiningStep& step,
                    const Operation& op) {
    std::string key = toolpathInputKey(doc, setup, op);
    if (!step.at.empty()) {
        key += fmt::format(" copy {}", step.copy);
    }
    return key;
}

} // namespace

std::string simulationInputKey(const Document& doc, const Setup& setup,
                               const SimulationOptions& options) {
    std::string text = keyBase(doc, setup, options);
    const std::vector<MachiningStep> steps = simulatedSteps(doc, setup, options);
    for (const MachiningStep& step : steps) {
        const Operation& op = setup.operations[step.operation];
        text += '|';
        text += stepKey(doc, setup, step, op);
    }
    if (options.lastOperation) {
        text += "|up to " + options.lastOperation->toString();
    }
    return hashed(text);
}

std::vector<std::string> stockInputKeys(const Document& doc, const Setup& setup,
                                        const SimulationOptions& options) {
    std::string text = keyBase(doc, setup, options);
    std::vector<std::string> keys{hashed(text + "|initial")};
    for (const MachiningStep& step : simulatedSteps(doc, setup, options)) {
        text += '|';
        text += stepKey(doc, setup, step, setup.operations[step.operation]);
        keys.push_back(hashed(text));
    }
    return keys;
}

std::shared_ptr<const SetupSimulation>
withCurrentNames(const Document& doc, std::shared_ptr<const SetupSimulation> simulation) {
    const Setup* setup = simulation ? doc.project().findSetup(simulation->setupId) : nullptr;
    if (!setup) {
        return simulation;
    }
    // The names a simulation of the setup now gives its operations: as simulateSetup does, each
    // step's (a pattern copy's with its instance), else the operation's.
    const std::vector<MachiningStep> steps = simulatedSteps(doc, *setup, {});
    std::vector<std::string> names;
    names.reserve(simulation->operations.size());
    for (std::size_t i = 0; i < simulation->operations.size(); ++i) {
        const Uuid& id = simulation->operations[i].operationId;
        std::string name = simulation->operations[i].name;
        if (i < steps.size() && setup->operations[steps[i].operation].id == id) {
            const std::string label = instanceLabel(*setup, steps[i]);
            const std::string& own = setup->operations[steps[i].operation].name;
            name = label.empty() ? own : fmt::format("{}, {}", own, label);
        } else if (const Operation* op = doc.project().findOperation(id)) {
            name = op->name;
        }
        names.push_back(std::move(name));
    }
    // A lathe's turret: its tools by station, named as turretTools names them.
    std::vector<std::string> turret;
    if (simulation->machine && !simulation->turretTools.empty()) {
        try {
            const TurretLoad load = turretLoad(doc, *setup, *simulation->machine);
            for (const sim::TurretTool& t : simulation->turretTools) {
                std::string name = t.name;
                for (const TurretStation& s : load.stations) {
                    const tooling::Tool* tool = doc.project().tools.findTool(s.tool);
                    if (s.station == t.station && tool) {
                        name = fmt::format("T{:02d} {}", s.station, tool->name);
                    }
                }
                turret.push_back(std::move(name));
            }
        } catch (const Error&) {
            turret.clear(); // keeps the names it has
        }
    }
    bool same = true;
    for (std::size_t i = 0; i < names.size(); ++i) {
        same = same && names[i] == simulation->operations[i].name;
    }
    for (std::size_t i = 0; i < turret.size(); ++i) {
        same = same && turret[i] == simulation->turretTools[i].name;
    }
    if (same) {
        return simulation;
    }
    auto renamed = std::make_shared<SetupSimulation>(*simulation);
    for (std::size_t i = 0; i < names.size(); ++i) {
        renamed->operations[i].name = std::move(names[i]);
    }
    for (std::size_t i = 0; i < turret.size(); ++i) {
        renamed->turretTools[i].name = std::move(turret[i]);
    }
    return renamed;
}

std::shared_ptr<const SetupSimulation>
bestResumeFrom(const Document& doc, const Setup& setup, const SimulationOptions& options,
               const std::vector<std::shared_ptr<const SetupSimulation>>& candidates) {
    std::shared_ptr<const SetupSimulation> best;
    std::size_t bestCount = 0;
    std::vector<std::string> keys;
    for (const auto& c : candidates) {
        if (!c || c->setupId != setup.id) {
            continue;
        }
        if (keys.empty()) {
            keys = stockInputKeys(doc, setup, options);
        }
        if (c->initialKey != keys.front()) {
            continue;
        }
        std::size_t count = 0;
        while (count < c->operations.size() && count + 1 < keys.size() &&
               c->operations[count].inputKey == keys[count + 1]) {
            ++count;
        }
        if (!best || count > bestCount) {
            best = c;
            bestCount = count;
        }
    }
    return best;
}

SimulationOptions sourceOptions(const SimulationOptions& options) {
    SimulationOptions out = options;
    out.lastOperation.reset();
    out.resumeFrom.reset();
    out.operationDone = nullptr; // the source's operations are not this setup's
    return out;
}

namespace {

/// The tool number of a setup's operation; -1 without a tool.
int toolNumberOf(const Project& project, const Setup& setup, const Uuid& operationId) {
    for (const Operation& op : setup.operations) {
        if (op.id == operationId && op.toolId) {
            if (const tooling::Tool* tool = project.tools.findTool(*op.toolId)) {
                return tool->number;
            }
        }
    }
    return -1;
}

/// Where a simulated mill operation's tool tip `tip` puts the machine's axes, at rotary `q`.
std::optional<machine::AxisPosition> millAxes(const machine::MachineModel& model,
                                              const OperationSimulation& os,
                                              const machine::IndexAngles& q, const Vec3& tip) {
    if (!os.mount || !os.tool) {
        return std::nullopt;
    }
    return machine::positionFor(model, q, os.mount->carrier, os.mount->wcs * tip,
                                sim::gaugeLength(*os.tool));
}

/// Where a simulated mill operation leaves the machine: at its toolpath's last position.
std::optional<machine::AxisPosition> millEnd(const machine::MachineModel& model,
                                             const OperationSimulation& os) {
    if (!os.error.empty() || os.toolpath.moves.empty() ||
        os.rotary.angles.size() != os.toolpath.moves.size()) {
        return std::nullopt;
    }
    Vec3 end = os.toolpath.start;
    for (const toolpath::Move& m : os.toolpath.moves) {
        if (m.kind != toolpath::MoveKind::Dwell) {
            end = m.end;
        }
    }
    return millAxes(model, os, os.rotary.angles.back(), end);
}

/// The tool tips of `motion`'s steps [from, to) as rapids (WCS, with their tool axes), for
/// checking the tool against the stock and the fixtures; `kinds` gets each move's step.
toolpath::Toolpath millLinkPath(const machine::MachineModel& model,
                                const machine::MillMotion& motion, const machine::WorkMount& work,
                                std::size_t from, std::size_t to, double gauge,
                                std::vector<machine::LinkStep::Kind>& kinds) {
    constexpr double kStep = 1.0;   // [mm]
    constexpr double kAngle = 0.01; // [rad]
    toolpath::Toolpath path;
    machine::AxisPosition at = from == 0 ? motion.start : motion.steps[from - 1].to;
    path.start = machine::toolPoseAt(model, at, work.carrier, work.wcs, gauge).tip;
    for (std::size_t k = from; k < to; ++k) {
        const machine::MillStep& s = motion.steps[k];
        const double travel = (s.to.linear - at.linear).norm();
        const double turn =
            std::max({std::abs(s.to.rotary.a - at.rotary.a), std::abs(s.to.rotary.b - at.rotary.b),
                      std::abs(s.to.rotary.c - at.rotary.c)});
        if (travel < 1e-9 && turn < 1e-12) {
            continue; // standing still: the tool change itself
        }
        const int n =
            std::max(1, static_cast<int>(std::min(
                            1e5, std::max(std::ceil(travel / kStep), std::ceil(turn / kAngle)))));
        for (int i = 1; i <= n; ++i) {
            const machine::ToolPose pose =
                machine::toolPoseAt(model, machine::lerpAxes(at, s.to, static_cast<double>(i) / n),
                                    work.carrier, work.wcs, gauge);
            toolpath::Move m;
            m.kind = toolpath::MoveKind::Rapid;
            m.feedClass = toolpath::FeedClass::Rapid;
            m.end = pose.tip;
            m.axis = pose.axis;
            path.moves.push_back(m);
            kinds.push_back(s.kind);
        }
        at = s.to;
    }
    return path;
}

/// The moves of a mill from where operation `before` (null: the program's start) left the
/// machine to `os`'s start (DL-0099), and their collisions against the machine, the fixtures and
/// `stock` (the stock before `os`).
void simulateMillLink(const machine::Machine& machine, const machine::MachineModel& model,
                      OperationSimulation& os, const OperationSimulation* before, int toolBefore,
                      int toolAfter, const sim::Stock& stock, const geom3d::Mesh& part,
                      const geom3d::Aabb3& stockBounds,
                      const std::vector<sim::FixtureBody>& fixtures, CancelToken& cancel) {
    if (!os.mount || !os.tool || os.toolpath.moves.empty()) {
        return;
    }
    machine::MillLinkInput input;
    const auto start = millAxes(model, os, os.rotary.start, os.toolpath.start);
    if (!start) {
        return;
    }
    input.start = *start;
    if (before && before->tool) {
        input.from = millEnd(model, *before);
        input.gaugeBefore = sim::gaugeLength(*before->tool);
    }
    input.toolBefore = toolBefore;
    input.toolAfter = toolAfter;
    input.gaugeAfter = sim::gaugeLength(*os.tool);
    input.indexed = machine.hasRotary();
    machine::MillMotion motion = machine::millMotion(machine, input);
    const sim::ToolShape* old = input.from ? before->tool.get() : nullptr;

    std::vector<sim::MachineCollision> hits = sim::checkMachineMotion(
        machine, motion, *os.mount, part, stockBounds, fixtures, old, *os.tool, {}, &cancel);
    os.machineCollisions.insert(os.machineCollisions.begin(), hits.begin(), hits.end());

    // The tool against the stock and the fixtures, each tool for its steps.
    const std::size_t split = std::min(motion.toolFrom, motion.steps.size());
    std::vector<sim::Collision> touches;
    std::vector<sim::FixtureCollision> fixtureTouches;
    auto check = [&](const sim::ToolShape& tool, double gauge, std::size_t from, std::size_t to) {
        std::vector<machine::LinkStep::Kind> kinds;
        const toolpath::Toolpath path =
            millLinkPath(model, motion, *os.mount, from, to, gauge, kinds);
        if (path.moves.empty()) {
            return;
        }
        auto during = [&](std::size_t move) {
            return std::string(machine::toString(kinds[std::min(move, kinds.size() - 1)]));
        };
        sim::Stock copy = stock;
        for (sim::Collision c : sim::simulateToolpath(copy, tool, path, {}, &cancel).collisions) {
            c.during = during(c.firstMove);
            c.firstMove = 0;
            c.lastMove = 0;
            touches.push_back(std::move(c));
        }
        if (!fixtures.empty()) {
            for (sim::FixtureCollision c : sim::checkFixtures(path, fixtures, tool, {}, &cancel)) {
                c.during = during(c.firstMove);
                c.firstMove = 0;
                c.lastMove = 0;
                fixtureTouches.push_back(std::move(c));
            }
        }
    };
    if (old && split > 0) {
        check(*old, motion.gaugeBefore, 0, split);
    }
    check(*os.tool, motion.gaugeAfter, split, motion.steps.size());
    os.collisions.insert(os.collisions.begin(), touches.begin(), touches.end());
    os.fixtureCollisions.insert(os.fixtureCollisions.begin(), fixtureTouches.begin(),
                                fixtureTouches.end());
    os.millMotion = std::move(motion);
}

} // namespace

SetupSimulation simulateSetup(const Document& doc, const Uuid& setupId,
                              const SimulationOptions& options, CancelToken& cancel,
                              ProgressSink& allProgress) {
    const Project& project = doc.project();
    const Setup* setup = project.findSetup(setupId);
    if (!setup) {
        throw Error(ErrorCode::InvalidArgument, "unknown setup");
    }
    if (machineFor(project, *setup).isLathe()) {
        return simulateLatheSetup(doc, *setup, options, cancel, allProgress);
    }
    workOutCarriedStock(doc, *setup, cancel); // kept, for its vise
    // An earlier simulation of the setup with the same initial stock: it goes on from the last
    // of its leading operations whose stock is still the same.
    const std::vector<std::string> keys = stockInputKeys(doc, *setup, options);
    const SetupSimulation* resume = options.resumeFrom && options.resumeFrom->setupId == setupId &&
                                            options.resumeFrom->initialKey == keys.front()
                                        ? options.resumeFrom.get()
                                        : nullptr;
    // A stock from an earlier setup: that setup's simulation first, its share of the progress
    // by operation count along the chain.
    const std::vector<const Setup*> sources =
        resume ? std::vector<const Setup*>{} : stockSources(project, *setup);
    std::size_t sourceOps = 0;
    for (const Setup* s : sources) {
        sourceOps +=
            static_cast<std::size_t>(std::count_if(s->operations.begin(), s->operations.end(),
                                                   [](const Operation& op) { return op.enabled; }));
    }
    const std::size_t ownOps =
        static_cast<std::size_t>(std::count_if(setup->operations.begin(), setup->operations.end(),
                                               [](const Operation& op) { return op.enabled; }));
    const double sourceShare =
        sources.empty() ? 0.0
                        : static_cast<double>(sourceOps) /
                              static_cast<double>(std::max<std::size_t>(1, sourceOps + ownOps));
    std::shared_ptr<const SetupSimulation> source;
    if (!sources.empty()) {
        ProgressRange sourceProgress(allProgress, 0.0, sourceShare);
        source =
            options.sourceSimulation
                ? options.sourceSimulation(*sources.back(), cancel, sourceProgress)
                : std::make_shared<const SetupSimulation>(simulateSetup(
                      doc, sources.back()->id, sourceOptions(options), cancel, sourceProgress));
    }
    ProgressRange progress(allProgress, sourceShare, 1.0);
    const std::optional<geom3d::Mesh> stockMesh = stockMeshInWcs(doc, *setup);
    if (!stockMesh) {
        throw Error(ErrorCode::InvalidArgument, unresolvedStock(doc, *setup));
    }

    SetupSimulation out;
    out.setupId = setupId;
    out.initialKey = keys.front();
    const geom3d::Aabb3 bounds = stockMesh->bounds();
    if (resume) {
        out.resolution = resume->resolution;
        out.initialStock = resume->initialStock;
        out.initialChamfered = resume->initialChamfered;
        out.stockWarnings = resume->stockWarnings;
    } else {
        out.resolution =
            options.resolution > 0.0 ? options.resolution : automaticResolution(bounds);
        out.initialStock =
            sim::Stock::fromMesh(*stockMesh, bounds, out.resolution, options.triDexel);
    }
    // Stock from an earlier setup starts as that setup left it: its final stock, moved into
    // this setup's WCS and sampled again on this grid.
    if (source) {
        cancel.throwIfCancelled();
        const Setup& from = *sources.back();
        const Transform3 fromToHere = setup->wcs.toParent().inverse() * from.wcs.toParent();
        out.initialStock =
            sim::resampleStock(source->lastStock(options.triDexel), fromToHere, out.initialStock);
        if (source->latheInitial) {
            const auto last = source->latheBefore(source->operations.size());
            if (last && last->hasCuts()) {
                out.stockWarnings.push_back(
                    fmt::format("the stock from setup '{}' has threads or holes off the axis, "
                                "which this setup's stock does not show",
                                from.name));
            }
        }
        out.initialChamfered = moveChamfered(*source, fromToHere, out.initialStock.grid(2));
        for (const OperationSimulation& op : source->operations) {
            if (!op.error.empty()) {
                out.stockWarnings.push_back(
                    fmt::format("the stock from setup '{}' leaves out '{}', which failed: {}",
                                from.name, op.name, op.error));
            }
        }
    }
    out.warnings = out.stockWarnings;
    sim::Stock current = out.initialStock;

    if (setup->modelId) {
        const ModelEntry* entry = project.findModel(*setup->modelId);
        const cad::Model* model = doc.model(*setup->modelId);
        if (entry && model) {
            try {
                out.part = cad::tessellate(*model, {options.tessellationDeflection, 0.35});
                out.part.transform(modelToWcs(*entry, *setup));
            } catch (const Error& e) {
                out.warnings.push_back(
                    fmt::format("the part could not be meshed for comparison: {}", e.what()));
                out.part = {};
            }
        }
    }
    const machine::Machine& machine = machineFor(project, *setup);
    out.machine = std::make_shared<const machine::Machine>(machine);
    // Where the work sits on the machine; a placement that cannot be used stops the machine.
    const machine::MachineModel model = machine::effectiveModel(machine);
    const std::string placementIssue = placementProblem(*setup, machine);
    if (!placementIssue.empty()) {
        out.warnings.push_back(placementIssue + "; the machine is not simulated");
    }
    // A placement on the workholding: its mount datum where the stock puts the workholding.
    Setup placed = *setup;
    try {
        placed = withPlacedWorkholding(doc, *setup);
    } catch (const Error& e) {
        out.warnings.push_back(std::string(e.what()) + "; it is simulated at its work point");
    }
    const machine::WorkMount mount = workMount(placed, machine);
    const Transform3 wcsInTable = machine::wcsInTable(model, mount);
    const std::vector<std::string> still =
        machine::rotariesNotCarrying(model, placementOf(*setup, machine).carrier);
    // The fixtures and the workholding, checked against the tool assembly and the machine.
    std::vector<sim::FixtureBody> fixtures;
    if (hasFixtures(*setup)) {
        try {
            fixtures = fixtureBodiesInWcs(doc, *setup);
        } catch (const Error& e) {
            out.warnings.push_back(
                fmt::format("the fixtures are not checked for collisions: {}", e.what()));
        }
    }

    // Every operation at every instance of its pattern folders (DL-0121).
    const std::vector<MachiningStep> steps = simulatedSteps(doc, *setup, options);
    // Table rotary axes that do not carry the work must stay at 0: the first one the operation
    // turns, or empty.
    auto turnedAxis = [&](const machine::RotaryTrack& rotary) {
        for (const std::string& axis : still) {
            auto value = [&](const machine::IndexAngles& q) {
                return axis == "A" ? q.a : axis == "B" ? q.b : q.c;
            };
            bool moves = std::abs(value(rotary.start)) > 1e-9;
            for (const auto& q : rotary.angles) {
                moves = moves || std::abs(value(q)) > 1e-9;
            }
            if (moves) {
                return axis;
            }
        }
        return std::string();
    };
    auto turnedWarning = [](const Operation& op, const std::string& axis) {
        return fmt::format("{}: it turns the {} axis, which does not carry the setup's work; the "
                           "machine is not simulated for it",
                           op.name, axis);
    };
    const double opShare = options.compare ? 0.9 : 1.0;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const MachiningStep& step = steps[i];
        const Operation& op = setup->operations[step.operation];
        const std::string label = instanceLabel(*setup, step);
        const std::string name = label.empty() ? op.name : fmt::format("{}, {}", op.name, label);
        cancel.throwIfCancelled();
        const double f0 = opShare * static_cast<double>(i) / static_cast<double>(steps.size());
        const double f1 = opShare * static_cast<double>(i + 1) / static_cast<double>(steps.size());
        // Unchanged since the earlier simulation (and so is everything before it): taken as it is.
        if (resume && i == out.operations.size() && i < resume->operations.size() &&
            resume->operations[i].inputKey == keys[i + 1]) {
            OperationSimulation os = resume->operations[i];
            os.name = name;
            if (const std::string axis = turnedAxis(os.rotary); !axis.empty()) {
                out.warnings.push_back(turnedWarning(op, axis));
            }
            current = os.stockAfter;
            out.operations.push_back(std::move(os));
            out.resumedOperations = out.operations.size();
            if (options.operationDone) {
                options.operationDone(out);
            }
            progress.report(f1, "Simulating");
            continue;
        }
        ProgressRange genRange(progress, f0, f0 + 0.3 * (f1 - f0));
        ProgressRange simRange(progress, f0 + 0.3 * (f1 - f0), f1);

        OperationSimulation os;
        os.operationId = op.id;
        os.name = name;
        os.instance = step.transform;
        os.inputKey = keys[i + 1];
        os.stockAfter = current;
        if (isNcInsert(op.type)) {
            // An NC insert (DL-0122): nothing moves or cuts, and raw G-code is not simulated
            // (nor checked for collisions). A dwell's time is in its toolpath, for the timeline.
            try {
                os.toolpath = toolpathOf(doc, *setup, op, options, cancel, genRange);
            } catch (const OperationCancelled&) {
                throw;
            } catch (const Error& e) {
                os.error = e.what();
            }
            out.operations.push_back(std::move(os));
            if (options.operationDone) {
                options.operationDone(out);
            }
            continue;
        }
        try {
            os.toolpath = toolpath::expandCycles(
                stepToolpath(toolpathOf(doc, *setup, op, options, cancel, genRange), step));
            const tooling::Tool* tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
            if (!tool) {
                throw Error(ErrorCode::InvalidArgument, "the operation has no tool");
            }
            os.toolpath = millCutPath(os.toolpath, *tool);
            const tooling::Holder* holder =
                tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
            os.tool =
                std::make_shared<const sim::ToolShape>(sim::ToolShape::fromTool(*tool, holder));
            const sim::Stock stockBefore = current;
            sim::Stock stock = current;
            sim::SimulateOptions simOptions;
            if (tool->type == tooling::ToolType::Probe) {
                // A touch runs the stylus into the surface by its trigger travel (DL-0090).
                simOptions.probeAllowance += tool->mill.triggerOffset;
            }
            sim::SimulateResult result =
                sim::simulateToolpath(stock, *os.tool, os.toolpath, simOptions, &cancel, &simRange);
            os.collisions = std::move(result.collisions);
            os.removedVolume = current.volume() - stock.volume();
            os.stockAfter = stock;
            current = std::move(stock);
            sim::MachineCheckOptions checkOptions;
            if (positional(op, step, os.toolpath)) {
                // Positional (3+2): the rotary axes stay at the operation's index (a copy's, as
                // its pattern turns it, DL-0121).
                checkOptions.index = operationIndex(placed, op, machine, step.transform).angles;
            }
            os.rotary = machine::rotaryTrack(machine, os.toolpath, wcsInTable,
                                             checkOptions.index ? &*checkOptions.index : nullptr);
            if (const std::string turned = turnedAxis(os.rotary); !turned.empty()) {
                out.warnings.push_back(turnedWarning(op, turned));
            } else if (placementIssue.empty()) {
                os.mount = machine::WorkMount{
                    mount.carrier,
                    Eigen::Translation3d(machine::tableCentre(model, mount.wcs.translation())) *
                        machine::mountedWcs(machine, os.toolpath, wcsInTable)};
                os.machineCollisions =
                    sim::checkMachine(machine, os.toolpath, mount, out.part, bounds, fixtures,
                                      *os.tool, checkOptions, &cancel);
            }
            if (!fixtures.empty()) {
                os.fixtureCollisions =
                    sim::checkFixtures(os.toolpath, fixtures, *os.tool, {}, &cancel);
            }
            // How the machine got here from the operation before (DL-0099).
            const OperationSimulation* before = nullptr;
            int toolBefore = -1;
            for (std::size_t k = out.operations.size(); k-- > 0;) {
                const OperationSimulation& prev = out.operations[k];
                if (prev.error.empty() && prev.tool && !prev.toolpath.moves.empty()) {
                    before = &prev;
                    toolBefore = toolNumberOf(project, *setup, prev.operationId);
                    break;
                }
            }
            simulateMillLink(machine, model, os, before, toolBefore, tool->number, stockBefore,
                             out.part, bounds, fixtures, cancel);
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error& e) {
            os.error = e.what();
        }
        out.operations.push_back(std::move(os));
        if (options.operationDone) {
            options.operationDone(out);
        }
    }

    out.chamfered = chamferedMaterial(doc, *setup, options, out);
    if (options.compare && !out.part.isEmpty()) {
        cancel.throwIfCancelled();
        progress.report(opShare, "Comparing with the part");
        compareFinal(options, out);
    }
    progress.report(1.0, "Simulated");
    return out;
}

StockBefore stockBeforeOperation(const Document& doc, const Setup& setup, const Uuid& operationId,
                                 double resolution, CancelToken& cancel, ProgressSink& progress,
                                 const Transform3& frame) {
    const Transform3 toFrame = frame.inverse();
    const bool inWcs = frame.isApprox(Transform3::Identity(), 1e-12);
    // The steps before the operation's first (its instance 1): with pattern folders, the
    // copies machined before it too (DL-0121).
    std::vector<MachiningStep> earlier;
    for (const MachiningStep& step : machiningSteps(doc, setup)) {
        const Operation& op = setup.operations[step.operation];
        if (op.id == operationId) {
            break;
        }
        if (op.enabled) {
            earlier.push_back(step);
        }
    }
    // The stock before each earlier operation and after the last is kept under its simulation's
    // key (stockInputKeys) in this frame and at this ray spacing: the stock goes on from the
    // last one whose inputs did not change (#198), and comes out as it would from the start.
    SimulationOptions keyOptions;
    keyOptions.lastOperation = operationId;
    const std::vector<std::string> keys = stockInputKeys(doc, setup, keyOptions);
    std::string within = fmt::format("rest stock|{:.17g}|", resolution);
    for (int k = 0; k < 12; ++k) {
        within += fmt::format("{:.17g} ", frame.matrix().data()[k]);
    }
    const auto checkpointKey = [&](std::size_t k) {
        return hashed(within + keys[k]);
    };
    ToolpathCache& cache = doc.toolpathCache();
    // Before anything is read from the cache: a Regenerate Toolpaths meanwhile (forget) drops
    // the toolpaths this stock may come from, and it is not kept.
    const std::uint64_t epoch = cache.stockEpoch();
    const auto keep = [&](std::size_t k, const StockBefore& stock) {
        cache.storeStock(
            checkpointKey(k),
            std::make_shared<const StockCheckpoint>(StockCheckpoint{stock.stock, stock.warnings}),
            epoch);
    };

    StockBefore out;
    std::size_t from = earlier.size() + 1;
    while (from-- > 0) {
        if (const ToolpathCache::Checkpoint kept = cache.findStock(checkpointKey(from))) {
            out.stock = kept->stock;
            out.warnings = kept->warnings;
            out.resumed = from;
            break;
        }
    }
    if (from > earlier.size()) {
        from = 0;
        std::optional<geom3d::Mesh> stockMesh = stockMeshInWcs(doc, setup);
        if (!stockMesh) {
            throw Error(ErrorCode::InvalidArgument, unresolvedStock(doc, setup));
        }
        if (!inWcs) {
            stockMesh->transform(toFrame);
        }
        const geom3d::Aabb3 bounds = stockMesh->bounds();
        const double h = resolution > 0.0 ? resolution : automaticResolution(bounds);
        out.stock = sim::Stock::fromMesh(*stockMesh, bounds, h, false);
        // Stock from an earlier setup: what that setup cut first.
        carryEarlierSetups(doc, setup, out.stock, cancel, out.warnings, frame);
        keep(0, out);
    }
    sim::SimulateOptions options;
    options.checkCollisions = false;
    const Project& project = doc.project();
    for (std::size_t i = from; i < earlier.size(); ++i) {
        const Operation& op = setup.operations[earlier[i].operation];
        ProgressRange range(
            progress, static_cast<double>(i - from) / static_cast<double>(earlier.size() - from),
            static_cast<double>(i + 1 - from) / static_cast<double>(earlier.size() - from));
        if (isNcInsert(op.type)) {
            keep(i + 1, out); // an NC insert cuts nothing (DL-0122)
            continue;
        }
        try {
            auto tp = std::make_shared<const toolpath::Toolpath>(
                stepToolpath(*cachedToolpath(doc, setup, op, cancel, range), earlier[i]));
            if (!inWcs) {
                tp =
                    std::make_shared<const toolpath::Toolpath>(toolpath::transformed(*tp, toFrame));
            }
            const tooling::Tool* tool = project.tools.findTool(*op.toolId);
            const tooling::Holder* holder =
                tool->holderId ? project.tools.findHolder(*tool->holderId) : nullptr;
            sim::simulateToolpath(out.stock, sim::ToolShape::fromTool(*tool, holder),
                                  millCutPath(*tp, *tool), options, &cancel);
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error& e) {
            if (earlier[i].copy == 0) {
                out.warnings.push_back(
                    fmt::format("rest stock ignores '{}', which failed: {}", op.name, e.what()));
            }
        }
        keep(i + 1, out);
    }
    return out;
}

std::shared_ptr<const StockCheckpoint> stockLeftByEarlierSetups(const Document& doc,
                                                                const Setup& setup,
                                                                const Transform3& frame,
                                                                CancelToken* cancel) {
    const std::vector<const Setup*> sources = stockSources(doc.project(), setup);
    if (sources.empty()) {
        return nullptr;
    }
    const Setup& source = *sources.back();
    SimulationOptions options;
    options.compare = false;
    std::string text = "stock left|";
    for (int k = 0; k < 16; ++k) { // by columns: the last one is where it is
        text += fmt::format("{:.9g} ", frame.matrix().data()[k]);
    }
    const std::string key = hashed(text + simulationInputKey(doc, source, options));
    ToolpathCache& cache = doc.toolpathCache();
    const std::uint64_t epoch = cache.stockEpoch(); // before anything is read from the cache
    if (auto kept = cache.findStock(key); kept || !cancel) {
        return kept;
    }
    std::optional<geom3d::Mesh> mesh = stockMeshInWcs(doc, setup);
    if (!mesh) {
        return nullptr;
    }
    const Transform3 wcs = setup.wcs.toParent();
    mesh->transform(frame.inverse() * wcs);
    const geom3d::Aabb3 bounds = mesh->bounds();
    const double h = std::clamp(bounds.size().maxCoeff() / 250.0, 0.1, 2.0);
    StockCheckpoint left;
    left.stock = sim::Stock::fromMesh(*mesh, bounds, h, true);
    const bool turned = std::ranges::any_of(sources, [&](const Setup* s) {
        const machine::Machine* m = findMachineFor(doc.project(), *s);
        return m && m->isLathe();
    });
    if (turned) {
        // What a lathe left is a turned profile: as that setup's simulation has it.
        NullProgress quiet;
        options.resolution = h;
        const SetupSimulation before = simulateSetup(doc, source.id, options, *cancel, quiet);
        left.stock = sim::resampleStock(before.lastStock(true),
                                        frame.inverse() * source.wcs.toParent(), left.stock);
    } else {
        carryEarlierSetups(doc, setup, left.stock, *cancel, left.warnings, wcs.inverse() * frame);
    }
    auto out = std::make_shared<const StockCheckpoint>(std::move(left));
    cache.storeStock(key, out, epoch);
    return out;
}

sim::Stock simulatePartial(const SetupSimulation& simulation, std::size_t operationIndex,
                           std::size_t moveIndex, CancelToken* cancel) {
    sim::Stock stock = simulation.stockBefore(operationIndex);
    if (operationIndex >= simulation.operations.size()) {
        return simulation.finalStock();
    }
    const OperationSimulation& os = simulation.operations[operationIndex];
    if (!os.tool || os.toolpath.moves.empty()) {
        return os.stockAfter;
    }
    sim::SimulateOptions options;
    options.checkCollisions = false;
    sim::simulateToolpath(stock, *os.tool, os.toolpath, options, cancel, nullptr, moveIndex);
    return stock;
}

std::optional<sim::LatheStock> simulatePartialLathe(const SetupSimulation& simulation,
                                                    std::size_t operationIndex,
                                                    std::size_t moveIndex, CancelToken* cancel) {
    if (!simulation.latheInitial) {
        return std::nullopt;
    }
    if (operationIndex >= simulation.operations.size()) {
        const auto last = simulation.latheBefore(simulation.operations.size());
        return last ? *last : *simulation.latheInitial;
    }
    const OperationSimulation& os = simulation.operations[operationIndex];
    if (os.toolpath.strategy == "bar_pull" && os.latheAfter &&
        moveIndex < os.toolpath.moves.size()) {
        // The bar as far as it has come (DL-0091).
        const auto before = simulation.latheBefore(operationIndex);
        const sim::LatheStock& start = before ? *before : *simulation.latheInitial;
        return start.pulled(sim::barPulledBy(os.toolpath, moveIndex));
    }
    if (os.latheAfter && (moveIndex >= os.toolpath.moves.size() ||
                          (os.insert.isEmpty() && os.holeProfile.empty()))) {
        return *os.latheAfter;
    }
    const auto before = simulation.latheBefore(operationIndex);
    sim::LatheStock lathe = before ? *before : *simulation.latheInitial;
    if (!os.holeProfile.empty()) {
        sim::cutHoles(lathe, os.holeProfile, os.toolpath, 0, moveIndex);
    } else if (!os.insert.isEmpty()) {
        sim::simulateTurning(lathe, os.insert, os.toolpath, 0, moveIndex, cancel);
    }
    return lathe;
}

std::optional<sim::Comparison> latheComparison(const SetupSimulation& simulation,
                                               const sim::LatheStock& stock) {
    if (!simulation.latheInitial || simulation.partRegions.empty()) {
        return std::nullopt;
    }
    sim::Comparison c = sim::compareProfile(
        profileFrom(stock.profile(), latheStockFrom(simulation.partRegions, stock)),
        simulation.partRegions, simulation.comparison ? simulation.comparison->tolerance : 0.02);
    addCutsToComparison(simulation, stock, c);
    return c;
}

sim::DisplayMesh latheDisplayMesh(const SetupSimulation& simulation, std::size_t operationIndex,
                                  const sim::LatheStock& stock, bool compare,
                                  const sim::Rgb& stockColour) {
    if (!simulation.latheInitial) {
        return {};
    }
    // The profiles each operation started from, up to the one shown.
    std::vector<sim::ProfileDistance> starts;
    for (std::size_t j = 0; j <= operationIndex && j < simulation.operations.size(); ++j) {
        const auto before = simulation.latheBefore(j);
        starts.emplace_back((before ? *before : *simulation.latheInitial).profile());
    }
    const sim::ProfileDistance* part =
        compare && !simulation.partProfile.isEmpty() ? &simulation.partProfile : nullptr;
    const double tol = simulation.comparison ? simulation.comparison->tolerance : 0.02;
    auto colour = [&](const Vec2& p, const Vec2&) -> sim::Rgb {
        if (part) {
            const double d = (*part)(p);
            if (d < -tol) {
                return sim::comparisonColour(0.0, -d, tol, 2.0, stockColour);
            }
            if (d <= tol) {
                return sim::comparisonColour(0.0, 0.0, tol, 2.0, stockColour);
            }
        }
        for (std::size_t j = starts.size(); j-- > 0;) {
            if (std::abs(starts[j](p)) > 1e-3) {
                return sim::cutColour(static_cast<int>(j), static_cast<int>(operationIndex));
            }
        }
        return stockColour;
    };
    // A cut is highlighted when the operation shown made it (the last whose stock lacks it). A hole
    // through material the part has is a gouge.
    const std::vector<HoleInPart> inPart =
        part ? holesInPart(simulation, stock, tol) : std::vector<HoleInPart>{};
    auto cutColour = [&](bool hole, int index) -> sim::Rgb {
        if (hole && static_cast<std::size_t>(index) < inPart.size() &&
            inPart[static_cast<std::size_t>(index)].deepest > 0.0) {
            return sim::comparisonColour(0.0, inPart[static_cast<std::size_t>(index)].deepest, tol,
                                         2.0, stockColour);
        }
        for (std::size_t j = starts.size(); j-- > 0;) {
            const auto before = simulation.latheBefore(j);
            const sim::LatheStock& start = before ? *before : *simulation.latheInitial;
            const auto had = static_cast<int>(hole ? start.holes().size() : start.threads().size());
            if (index >= had) {
                return sim::cutColour(static_cast<int>(j), static_cast<int>(operationIndex));
            }
        }
        return stockColour; // came with the stock
    };
    // A chord tolerance far below the ray spacing: the profile is exact, the circles nearly so.
    return sim::latheStockMesh(stock, std::min(0.005, 0.1 * simulation.resolution), colour,
                               cutColour);
}

} // namespace ocam::document
