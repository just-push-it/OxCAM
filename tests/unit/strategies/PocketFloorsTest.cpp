// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// One 2D pocket with floors at different heights (#510, DL-0132): each area is cut to its own
// floor and no deeper, nothing outside is cut, and no rapid goes through standing material.

#include "StrategyTestUtil.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/PathOps.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <random>
#include <set>
#include <vector>

using namespace ocam;
using namespace ocam::strategies;
using namespace ocam::strategies::testing;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using geom2d::Regions;

namespace {

constexpr double kWall = 0.01; ///< Walls the tool follows this close are not cut.
/// Clearing leaves films up to 0.04 mm wide between passes (DL-0007's noise): cut away here.
constexpr double kFilm = 0.025;

/// The stock as a height at each point of a grid, cut by a flat end mill along a toolpath.
class HeightMap {
public:
    /// The tool cuts `extra` past its radius (negative: short of it).
    HeightMap(const Vec2& min, const Vec2& max, double top, double extra)
        : min_(min), top_(top), extra_(extra) {
        nx_ = static_cast<int>((max.x() - min.x()) / kStep) + 1;
        ny_ = static_cast<int>((max.y() - min.y()) / kStep) + 1;
        z_.assign(static_cast<std::size_t>(nx_) * static_cast<std::size_t>(ny_), top);
    }

    /// Cuts along `tp`; the deepest a rapid went into standing material comes back.
    double cut(const toolpath::Toolpath& tp, double r) {
        double rapidDepth = 0.0;
        for (const toolpath::PathRun& run : toolpath::sampleRuns(tp, 0.01)) {
            const bool rapid = run.feedClass == toolpath::FeedClass::Rapid;
            for (std::size_t k = 0; k + 1 < run.points.size(); ++k) {
                const Vec3 a = run.points[k];
                const Vec3 b = run.points[k + 1];
                if (std::min(a.z(), b.z()) >= top_) {
                    continue;
                }
                const int steps = std::max(1, static_cast<int>(std::ceil((b - a).norm() / 0.2)));
                for (int t = 0; t <= steps; ++t) {
                    const Vec3 p = a + (b - a) * (static_cast<double>(t) / steps);
                    rapidDepth = std::max(rapidDepth, touch(p, r, rapid));
                }
            }
        }
        return rapidDepth;
    }

    Vec3 rapidAt = Vec3::Zero(); ///< Where a rapid went into material last.

    template <class F> void each(const F& f) const {
        for (int j = 0; j < ny_; ++j) {
            for (int i = 0; i < nx_; ++i) {
                f(Vec2(min_.x() + i * kStep, min_.y() + j * kStep), z_[index(i, j)]);
            }
        }
    }

private:
    static constexpr double kStep = 0.5;

    std::size_t index(int i, int j) const {
        return static_cast<std::size_t>(j) * static_cast<std::size_t>(nx_) +
               static_cast<std::size_t>(i);
    }

    double touch(const Vec3& p, double r, bool rapid) {
        double deepest = 0.0;
        const int i0 = std::max(0, static_cast<int>((p.x() - r - min_.x()) / kStep));
        const int j0 = std::max(0, static_cast<int>((p.y() - r - min_.y()) / kStep));
        const int i1 = std::min(nx_ - 1, static_cast<int>((p.x() + r - min_.x()) / kStep) + 1);
        const int j1 = std::min(ny_ - 1, static_cast<int>((p.y() + r - min_.y()) / kStep) + 1);
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                const Vec2 q(min_.x() + i * kStep, min_.y() + j * kStep);
                double& z = z_[index(i, j)];
                const double off = (q - p.head<2>()).norm();
                if (z > p.z() && off < r + extra_) {
                    if (rapid && off < r - kWall && z - p.z() > deepest) {
                        deepest = z - p.z();
                        rapidAt = p;
                    }
                    z = p.z();
                }
            }
        }
        return deepest;
    }

    Vec2 min_;
    double top_;
    double extra_;
    int nx_ = 0;
    int ny_ = 0;
    std::vector<double> z_;
};

bool within(const Regions& regions, const Vec2& q) {
    return std::any_of(regions.begin(), regions.end(),
                       [&](const geom2d::Region& r) { return r.contains(q); });
}

struct Expected {
    Regions area; ///< An area the tool reaches all of but its corners.
    double z = 0.0;
};

/// Simulates `tp` from stock standing to `top` and checks it against the areas, a later one over
/// the ones before it: each cut to its height wherever a tool of radius `r` can reach (inside the
/// area less `margin`), nothing below it, and nothing outside all of them.
void checkCut(const toolpath::Toolpath& tp, double r, double top,
              const std::vector<Expected>& areas, double margin = 0.05) {
    const geom2d::ClipOptions clip{0.002};
    geom2d::Aabb2 box;
    for (const Expected& e : areas) {
        for (const geom2d::Region& region : e.area) {
            box.extend(region.bounds());
        }
    }
    box.min -= Vec2::Constant(3.0);
    box.max += Vec2::Constant(3.0);
    HeightMap map(box.min, box.max, top, kFilm);     // for what is left standing
    HeightMap strict(box.min, box.max, top, -kWall); // for what is cut
    (void)strict.cut(tp, r);
    const double rapidDepth = map.cut(tp, r);
    INFO("last rapid into material at " << map.rapidAt.transpose());
    CHECK(rapidDepth < 1e-6);

    std::vector<Regions> inner;
    std::vector<Regions> grown;
    for (const Expected& e : areas) {
        inner.push_back(geom2d::offset(geom2d::offset(geom2d::offset(e.area, -r, clip), r, clip),
                                       -margin, clip));
        grown.push_back(geom2d::offset(e.area, 0.05, clip));
    }
    // The lowest a point may be cut to, and the height it must be cut to at least.
    const auto lowest = [&](const Vec2& q) {
        double z = top;
        for (std::size_t k = 0; k < areas.size(); ++k) {
            z = within(grown[k], q) ? std::min(z, areas[k].z) : z;
        }
        return z;
    };
    const auto wanted = [&](const Vec2& q) {
        double z = std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < areas.size(); ++k) {
            z = within(inner[k], q) ? std::min(z, areas[k].z) : z;
        }
        return z;
    };
    int uncut = 0;
    int tooDeep = 0;
    Vec3 wrong = Vec3::Zero();
    map.each([&](const Vec2& q, double z) {
        if (z > wanted(q) + 1e-6) {
            ++uncut;
            wrong = Vec3(q.x(), q.y(), z);
        }
    });
    strict.each([&](const Vec2& q, double z) {
        if (z < lowest(q) - 1e-6) {
            ++tooDeep;
            wrong = Vec3(q.x(), q.y(), z);
        }
    });
    INFO("last wrong height at " << wrong.transpose());
    CHECK(tooDeep == 0);
    CHECK(uncut == 0);
}

/// The heights of the feed moves that stay at one height inside `area`.
std::set<double> levelsOver(const toolpath::Toolpath& tp, const Regions& area) {
    std::set<double> out;
    Vec3 from = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut && std::abs(m.end.z() - from.z()) < 1e-9 &&
            within(area, m.end.head<2>())) {
            out.insert(std::round(m.end.z() * 1e6) / 1e6);
        }
        from = m.end;
    }
    return out;
}

void checkSameMoves(const toolpath::Toolpath& a, const toolpath::Toolpath& b) {
    CHECK((a.start - b.start).norm() < 1e-12);
    REQUIRE(a.moves.size() == b.moves.size());
    bool same = true;
    for (std::size_t k = 0; k < a.moves.size(); ++k) {
        same = same && a.moves[k].kind == b.moves[k].kind &&
               a.moves[k].feedClass == b.moves[k].feedClass &&
               (a.moves[k].end - b.moves[k].end).norm() < 1e-12;
    }
    CHECK(same);
}

geom2d::Region withHole(geom2d::Region region, geom2d::Polyline hole) {
    hole.reverse();
    region.holes.push_back(std::move(hole));
    return region;
}

} // namespace

TEST_CASE("pocket floors: separate pockets each go to their own floor",
          "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    const Regions a{rect(0, 0, 30, 20)};
    const Regions b{rect(40, 0, 70, 20)};
    const Regions c{withHole(rect(0, 30, 40, 60), geom2d::Polyline::circle({20, 45}, 4))};
    const std::vector<PocketFloor> floors{{a, -5.0, {}}, {b, -11.0, {}}, {c, -8.0, {}}};

    SECTION("at once: one pass at each floor's depth, none at another's") {
        const auto tp = pocket(floors, 0.0, {}, h.context());
        CHECK(tp.warnings.empty());
        CHECK(levelsOver(tp, a) == std::set<double>{-5.0});
        CHECK(levelsOver(tp, b) == std::set<double>{-11.0});
        CHECK(levelsOver(tp, c) == std::set<double>{-8.0});
        checkCut(tp, 3.0, 0.0, {{a, -5.0}, {b, -11.0}, {c, -8.0}});
        CHECK(tp.moves.back().end.z() == Approx(h.heights.clearance));
    }
    SECTION("step downs: each pocket's own, and one pocket after another") {
        PocketParams p;
        p.stepDown = 3.0;
        const auto tp = pocket(floors, 0.0, p, h.context());
        CHECK(tp.warnings.empty());
        CHECK(levelsOver(tp, a) == std::set<double>{-5.0, -2.5});
        CHECK(levelsOver(tp, b) == std::set<double>{-11.0, -8.25, -5.5, -2.75});
        CHECK(levelsOver(tp, c).size() == 3);
        checkCut(tp, 3.0, 0.0, {{a, -5.0}, {b, -11.0}, {c, -8.0}});

        // Once left, a pocket is not come back to; between pockets the tool is at the retract
        // height at least.
        std::vector<int> visited;
        Vec3 from = tp.start;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Rapid && (m.end - from).head<2>().norm() > 15.0) {
                CHECK(std::min(from.z(), m.end.z()) >= h.heights.retract - 1e-9);
            }
            from = m.end;
            if (m.end.z() < 0.0) {
                const int at = within(a, m.end.head<2>()) ? 0 : within(b, m.end.head<2>()) ? 1 : 2;
                if (visited.empty() || visited.back() != at) {
                    visited.push_back(at);
                }
            }
        }
        CHECK(visited.size() == 3);
        CHECK(visited.front() == 0); // the first floor picked
    }
    SECTION("stock to leave: on each floor and on every wall") {
        PocketParams p;
        p.stockToLeaveXY = 0.5;
        p.stockToLeaveZ = 0.3;
        const auto tp = pocket(floors, 0.0, p, h.context());
        const geom2d::ClipOptions clip{0.002};
        const auto less = [&](const Regions& area) {
            return geom2d::offset(area, -0.5, clip);
        };
        checkCut(tp, 3.0, 0.0, {{less(a), -4.7}, {less(b), -10.7}, {less(c), -7.7}});
    }
}

TEST_CASE("pocket floors: a deeper pocket inside a shallower floor",
          "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    // The outer floor's area takes in the hole going down from it, as the document gives it.
    const Regions outer{rect(0, 0, 60, 40)};
    const Regions inner{withHole(rect(15, 10, 45, 30), geom2d::Polyline::circle({30, 20}, 3))};
    const Regions second{rect(46, 27, 59, 39)};
    PocketParams p;
    p.stepDown = 4.0;

    SECTION("the opening down to the outer floor, then the deeper ones from there") {
        const std::vector<PocketFloor> floors{
            {inner, -14.0, {}}, {outer, -6.0, {}}, {second, -9.0, {}}};
        const auto tp = pocket(floors, 0.0, p, h.context());
        CHECK(tp.warnings.empty());
        checkCut(tp, 3.0, 0.0, {{outer, -6.0}, {second, -9.0}, {inner, -14.0}});
        CHECK(levelsOver(tp, inner) == std::set<double>{-14.0, -10.0, -6.0, -3.0});
        CHECK(levelsOver(tp, second) == std::set<double>{-9.0, -6.0, -3.0});
        // Each entry comes down from just above the floor over it, not through the air it was.
        const auto starts = highestEntryStarts(tp);
        CHECK(starts.at(-10.0) == Approx(-5.0));
        CHECK(starts.at(-9.0) == Approx(-5.0));
    }
    SECTION("one pass a floor without step downs, stock left on both floors") {
        p.stepDown = 0.0;
        p.stockToLeaveZ = 0.5;
        const std::vector<PocketFloor> floors{{outer, -6.0, {}}, {inner, -14.0, {}}};
        const auto tp = pocket(floors, 0.0, p, h.context());
        CHECK(levelsOver(tp, inner) == std::set<double>{-13.5, -5.5});
        checkCut(tp, 3.0, 0.0, {{outer, -5.5}, {inner, -13.5}});
    }
    SECTION("the top at the outer floor: only the deeper pocket is left to cut") {
        const std::vector<PocketFloor> floors{{outer, -6.0, {}}, {inner, -14.0, {}}};
        const auto tp = pocket(floors, -6.0, p, h.context());
        REQUIRE(tp.warnings.size() == 1);
        CHECK_THAT(tp.warnings.front(), ContainsSubstring("nothing to cut at Z -6"));
        checkCut(tp, 3.0, -6.0, {{inner, -14.0}});
    }
    SECTION("a deeper pocket the tool does not fit: the rest is cut, and it is named") {
        const Regions narrow{rect(48, 30, 53, 38)};
        const std::vector<PocketFloor> floors{
            {outer, -6.0, {}}, {inner, -14.0, {}}, {narrow, -9.0, {}}};
        const auto tp = pocket(floors, 0.0, p, h.context());
        REQUIRE(tp.warnings.size() == 1);
        CHECK_THAT(tp.warnings.front(), ContainsSubstring("does not fit in the pocket at Z -9"));
        checkCut(tp, 3.0, 0.0, {{outer, -6.0}, {inner, -14.0}});
        CHECK(levelsOver(tp, narrow) == std::set<double>{-6.0, -3.0});
    }
    SECTION("the top of an island picked as a floor of its own") {
        const Regions top{{geom2d::Polyline::circle({30, 20}, 8), {}}};
        const Regions around{withHole(rect(0, 0, 60, 40), geom2d::Polyline::circle({30, 20}, 8))};
        const std::vector<PocketFloor> floors{{around, -10.0, {}}, {top, -3.0, {}}};
        const auto tp = pocket(floors, 0.0, p, h.context());
        CHECK(tp.warnings.empty());
        // The deep ring's keep-out is the island itself.
        checkCut(tp, 3.0, 0.0, {{top, -3.0}, {around, -10.0}});
    }
}

TEST_CASE("pocket floors: a step from wall to wall", "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    const Regions shallow{rect(0, 0, 25, 30)};

    SECTION("the floors share the step's edge") {
        const Regions deep{rect(25, 0, 50, 30)};
        const auto tp = pocket({{shallow, -5.0, {}}, {deep, -12.0, {}}}, 0.0, {}, h.context());
        CHECK(tp.warnings.empty());
        // One opening above the step: nothing is left standing along its edge.
        checkCut(tp, 3.0, 0.0, {{Regions{rect(0, 0, 50, 30)}, -5.0}, {deep, -12.0}});
    }
    SECTION("a curved step, traced from either side") {
        // The same arc in chords that do not match: a hairline between the two outlines.
        std::vector<Vec2> left{Vec2(0, 0)};
        std::vector<Vec2> right;
        for (int k = 0; k <= 400; ++k) {
            const double a = kPi * (k / 400.0 - 0.5);
            left.emplace_back(25.0 + 15.0 * std::cos(a), 15.0 + 15.0 * std::sin(a));
        }
        left.emplace_back(0, 30);
        for (int k = 0; k <= 370; ++k) {
            const double a = kPi * (0.5 - k / 370.0);
            right.emplace_back(25.0 + 15.0 * std::cos(a), 15.0 + 15.0 * std::sin(a));
        }
        right.emplace_back(60, 0);
        right.emplace_back(60, 30);
        const Regions a{{geom2d::Polyline::fromPoints(left, true), {}}};
        const Regions b{{geom2d::Polyline::fromPoints(right, true), {}}};
        const auto tp = pocket({{a, -5.0, {}}, {b, -12.0, {}}}, 0.0, {}, h.context());
        CHECK(tp.warnings.empty());
        checkCut(tp, 3.0, 0.0, {{Regions{rect(0, 0, 60, 30)}, -5.0}, {b, -12.0}});
    }
    SECTION("a drafted step: its slope belongs to the opening above it") {
        const Regions deep{rect(28, 0, 50, 30)};
        const PocketFloor low{deep, -12.0, {{-5.0, Regions{rect(25, 0, 28, 30)}}}};
        const auto tp = pocket({{shallow, -5.0, {}}, low}, 0.0, {}, h.context());
        CHECK(tp.warnings.empty());
        checkCut(tp, 3.0, 0.0, {{Regions{rect(0, 0, 50, 30)}, -5.0}, {deep, -12.0}});
        // A wall that goes on up past the step is no way through.
        const PocketFloor walled{deep, -12.0, {{0.0, Regions{rect(25, 0, 28, 30)}}}};
        checkCut(pocket({{shallow, -5.0, {}}, walled}, 0.0, {}, h.context()), 3.0, 0.0,
                 {{shallow, -5.0}, {deep, -12.0}});
    }
    SECTION("the fillet at the foot of a pocket on its own stays its walls'") {
        const Regions deep{rect(40, 3, 70, 27)};
        const PocketFloor low{
            deep,
            -12.0,
            {{-9.0, Regions{withHole(rect(37, 0, 73, 30),
                                     geom2d::Polyline::rectangle({40, 3}, {70, 27}))}}}};
        checkCut(pocket({{shallow, -5.0, {}}, low}, 0.0, {}, h.context()), 3.0, 0.0,
                 {{shallow, -5.0}, {deep, -12.0}});
    }
}

TEST_CASE("pocket floors: material left at the shallow level is not rapided into",
          "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    const Regions outer{rect(0, 0, 60, 40)};
    const Regions inner{rect(15, 10, 45, 30)};
    // An obstacle over the deeper pocket, at the shallow floor only: the shallow level goes
    // round it, so the deeper pocket has to come down from the top.
    PocketParams p;
    p.keepOut.push_back({[](double z) {
        return z > -6.5 ? Regions{rect(12, 7, 48, 33)} : Regions{};
    }});
    const auto tp = pocket({{outer, -6.0, {}}, {inner, -14.0, {}}}, 0.0, p, h.context());
    CHECK(levelsOver(tp, Regions{rect(20, 15, 40, 25)}) == std::set<double>{-14.0});
    HeightMap map({-3, -3}, {63, 43}, 0.0, kFilm);
    CHECK(map.cut(tp, 3.0) < 1e-6);
}

TEST_CASE("pocket floors: rest machining cuts only what is left over each floor",
          "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    const Regions outer{rect(0, 0, 60, 40)};
    const Regions inner{rect(15, 10, 45, 30)};
    PocketParams p;
    p.entry = EntryKind::Plunge;
    p.restOpening = 0.05;
    const std::vector<PocketFloor> floors{{outer, -6.0, {}}, {inner, -14.0, {}}};

    SECTION("the outer floor already cut") {
        p.restMaterial = [&](double z, double zAbove) {
            return zAbove > -14.0 && z < -6.0 ? inner : Regions{};
        };
        const auto tp = pocket(floors, 0.0, p, h.context());
        CHECK(tp.warnings.empty());
        CHECK(levelsOver(tp, outer) == std::set<double>{-14.0});
    }
    SECTION("all of it still there: the deeper pocket from the outer floor down") {
        std::vector<double> above;
        p.restMaterial = [&](double z, double zAbove) {
            above.push_back(zAbove);
            return z < -6.0 && zAbove <= -6.0 ? inner : outer;
        };
        const auto tp = pocket(floors, 0.0, p, h.context());
        CHECK(std::find(above.begin(), above.end(), -6.0) != above.end());
        checkCut(tp, 3.0, 0.0, {{outer, -6.0}, {inner, -14.0}});
    }
    SECTION("nothing left") {
        p.restMaterial = [](double, double) {
            return Regions{};
        };
        const auto tp = pocket(floors, 0.0, p, h.context());
        REQUIRE(tp.warnings.size() == 1);
        CHECK(tp.warnings.front() == "no remaining material to cut");
    }
}

TEST_CASE("pocket floors: floors at one height are cut as one pocket",
          "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    const Regions a{rect(0, 0, 30, 20)};
    const Regions b{rect(40, 0, 70, 20)};
    PocketParams p;
    p.stepDown = 3.0;
    p.order = PocketOrder::ByLevel;
    checkSameMoves(pocket({{a, -5.0, {}}, {b, -5.0, {}}}, 0.0, p, h.context()),
                   pocket(geom2d::unite(a, b, {0.002}), 0.0, -5.0, p, h.context()));
    CHECK_THROWS_AS(pocket(std::vector<PocketFloor>{}, 0.0, p, h.context()), Error);
}

TEST_CASE("pocket floors: a pocket the entry does not fit is named",
          "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 6, 25, 60));
    // 8 wide: the tool centres have a strip 2 wide, too narrow for the helix (2.4 radius).
    const Regions narrow{rect(0, 0, 40, 8)};
    const Regions wide{rect(0, 20, 40, 50)};
    const std::string named = "the entry does not fit in the pocket at Z -7.000 mm";

    SECTION("one floor: the moves are as without the warning") {
        const auto tp = pocket({{narrow, -7.0, {}}}, 0.0, {}, h.context());
        CHECK(tp.warnings == std::vector<std::string>{named});
        checkSameMoves(tp, pocket(narrow, 0.0, -7.0, {}, h.context()));
    }
    SECTION("two pockets at one height, one of them cut") {
        const Regions both = geom2d::unite(narrow, wide, {0.002});
        const auto tp = pocket({{both, -7.0, {}}}, 0.0, {}, h.context());
        CHECK(tp.warnings == std::vector<std::string>{named});
        checkSameMoves(tp, pocket(both, 0.0, -7.0, {}, h.context()));
    }
    SECTION("floors at different heights: only its own is named") {
        const auto tp = pocket({{wide, -5.0, {}}, {narrow, -7.0, {}}}, 0.0, {}, h.context());
        CHECK(tp.warnings == std::vector<std::string>{named});
        CHECK(levelsOver(tp, wide) == std::set<double>{-5.0});
    }
    SECTION("the deeper part of a stepped pocket") {
        const auto tp = pocket({{wide, -5.0, {}}, {Regions{rect(10, 30, 30, 38)}, -7.0, {}}}, 0.0,
                               {}, h.context());
        CHECK(tp.warnings == std::vector<std::string>{named});
    }
    SECTION("an entry that fits: nothing said") {
        PocketParams p;
        p.entry = EntryKind::Ramp;
        CHECK(pocket({{narrow, -7.0, {}}}, 0.0, p, h.context()).warnings.empty());
        CHECK(pocket({{wide, -7.0, {}}}, 0.0, {}, h.context()).warnings.empty());
    }
    SECTION("rest machining with nothing left in it") {
        PocketParams p;
        p.restMaterial = [](double, double) {
            return Regions{};
        };
        CHECK(pocket({{narrow, -7.0, {}}}, 0.0, p, h.context()).warnings ==
              std::vector<std::string>{"no remaining material to cut"});
    }
}

TEST_CASE("pocket floors: none of the floors takes the tool",
          "[strategies][pocket][pocket_floors]") {
    Harness h(tooling::makeFlatEndMill(1, 20, 25, 60));
    h.heights.retract = 5.0;
    const auto tp =
        pocket({{Regions{rect(0, 0, 15, 15)}, -5.0, {}}, {Regions{rect(20, 0, 35, 15)}, -8.0, {}}},
               0.0, {}, h.context());
    CHECK(tp.moves.empty());
    REQUIRE(tp.warnings.size() == 1);
    CHECK_THAT(tp.warnings.front(), ContainsSubstring("Z -5") && ContainsSubstring("-8"));
}

TEST_CASE("pocket floors: random stepped pockets",
          "[strategies][pocket][pocket_floors][property]") {
    std::mt19937 rng(20261222);
    const auto between = [&](double lo, double hi) {
        return std::uniform_real_distribution<double>(lo, hi)(rng);
    };
    const char* env = std::getenv("OCAM_PROPERTY_ITERATIONS");
    const int count = env ? std::max(1, std::atoi(env)) : 40;
    for (int it = 0; it < count; ++it) {
        const double d = std::uniform_int_distribution<int>(0, 1)(rng) ? 6.0 : 4.0;
        Harness h(tooling::makeFlatEndMill(1, d, 25, 60));
        PocketParams p;
        p.stepoverRatio = between(0.25, 0.85);
        p.stepDown = std::uniform_int_distribution<int>(0, 2)(rng) ? between(1.5, 6.0) : 0.0;
        p.entry = static_cast<EntryKind>(std::uniform_int_distribution<int>(0, 2)(rng));
        p.rampAngle = degToRad(between(2.0, 8.0));
        // A floor, a step inside it, one inside that or beside it (sharing its edge), and a
        // pocket of its own.
        const double z1 = -between(1.0, 5.0);
        const double z2 = z1 - between(0.5, 6.0);
        const double z3 = z1 - between(0.5, 9.0);
        const double x = between(16.0, 30.0); // room for the helix in the step
        const Regions outer{rect(0, 0, 60, 40)};
        const Regions step{rect(4, 4, x, 36)};
        const Regions beside{rect(x, 6, x + between(12.0, 25.0), 30)};
        const Regions apart{rect(70, 0, 70 + between(14.0, 30.0), 30)};
        const double z4 = -between(1.0, 12.0);
        std::vector<PocketFloor> floors{
            {outer, z1, {}}, {step, z2, {}}, {beside, z3, {}}, {apart, z4, {}}};
        std::shuffle(floors.begin(), floors.end(), rng);
        INFO("iteration " << it << ", D " << d << ", stepover " << p.stepoverRatio << ", step down "
                          << p.stepDown << ", floors " << z1 << " " << z2 << " " << z3 << " "
                          << z4);
        const auto tp = pocket(floors, 0.0, p, h.context());
        CHECK(tp.warnings.empty());
        checkCut(tp, d / 2.0, 0.0, {{outer, z1}, {step, z2}, {beside, z3}, {apart, z4}});
    }
}
