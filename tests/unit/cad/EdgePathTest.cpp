// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/cad/EdgePath.hpp>
#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Section.hpp>
#include <ocam/cad/SubShape.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <vector>

using namespace ocam;
using Result = cad::OpenChainJoin::Result;

namespace {

// An L outline, 10 mm high: its top edges, counter-clockwise from the origin, are
//   e1 (0,0)-(40,0) 40 mm, e2 (40,0)-(40,10) 10, e3 (40,10)-(10,10) 30,
//   e4 (10,10)-(10,40) 30, e5 (10,40)-(0,40) 10, e6 (0,40)-(0,0) 40.
const std::array<Vec3, 6> kOutline{Vec3(0, 0, 0),   Vec3(40, 0, 0),  Vec3(40, 10, 0),
                                   Vec3(10, 10, 0), Vec3(10, 40, 0), Vec3(0, 40, 0)};

struct LBlock {
    cad::Model model;
    std::array<int, 6> top{};    ///< e1..e6 at z = 10 (edge indices).
    std::array<int, 6> bottom{}; ///< The same at z = 0.

    explicit LBlock(const Vec3& along = Vec3(0, 0, 10)) : model(cad::prismSolid(kOutline, along)) {
        for (std::size_t k = 0; k < kOutline.size(); ++k) {
            const Vec3 mid = 0.5 * (kOutline[k] + kOutline[(k + 1) % kOutline.size()]);
            top[k] = edgeAt(mid + along);
            bottom[k] = edgeAt(mid);
        }
    }

    int edgeAt(const Vec3& centroid) const {
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
            if ((cad::signatureOf(model, cad::SubShapeType::Edge, i).centroid - centroid).norm() <
                1e-6) {
                return i;
            }
        }
        FAIL("no edge there");
        return 0;
    }

    /// e1..e6 of the top, by number.
    int e(int k) const { return top[static_cast<std::size_t>(k - 1)]; }
};

/// The edges make one open chain, in space.
bool open(const cad::Model& model, const std::vector<int>& edges) {
    const auto chains = cad::edgeChains(model, edges, Transform3::Identity());
    return chains.size() == 1 && !chains.front().path.isClosed();
}

std::vector<int> reversed(std::vector<int> v) {
    std::reverse(v.begin(), v.end());
    return v;
}

} // namespace

TEST_CASE("an edge away from the open chain brings the shortest run of edges to it (#212)",
          "[cad][edgepath]") {
    const LBlock l;
    const Vec3 z = Vec3::UnitZ();

    SECTION("the shorter way round, in order") {
        // From e1: e2 + e3 (40 mm) to e4, rather than e6 + e5 (50 mm).
        const auto join = cad::openChainJoin(l.model, {l.e(1)}, l.e(4), {}, z);
        REQUIRE(join.result == Result::Joined);
        const std::vector<int> want{l.e(1), l.e(2), l.e(3), l.e(4)};
        CHECK((join.chain == want || join.chain == reversed(want)));
        CHECK(join.added == 3);
        CHECK(open(l.model, join.chain));
    }
    SECTION("an edge at an end joins it alone") {
        const auto join = cad::openChainJoin(l.model, {l.e(1)}, l.e(2), {}, z);
        REQUIRE(join.result == Result::Joined);
        CHECK(join.added == 1);
        CHECK(join.chain.size() == 2);
    }
    SECTION("at either end of the chain, which keeps its order") {
        // e3, e4 run from (40,10) to (10,40).
        const std::vector<int> chain{l.e(3), l.e(4)};
        // e1 is nearer the first end (by e2), e6 the last (by e5).
        const auto first = cad::openChainJoin(l.model, chain, l.e(1), {}, z);
        REQUIRE(first.result == Result::Joined);
        CHECK(first.chain == std::vector<int>{l.e(1), l.e(2), l.e(3), l.e(4)});
        const auto last = cad::openChainJoin(l.model, chain, l.e(6), {}, z);
        REQUIRE(last.result == Result::Joined);
        CHECK(last.chain == std::vector<int>{l.e(3), l.e(4), l.e(5), l.e(6)});
        // The chain given in the other order comes back in that order.
        const auto back = cad::openChainJoin(l.model, reversed(chain), l.e(6), {}, z);
        REQUIRE(back.result == Result::Joined);
        CHECK(back.chain == std::vector<int>{l.e(6), l.e(5), l.e(4), l.e(3)});
    }
    SECTION("never through an edge of the operation's geometry") {
        // e5 taken already: e6 is reached from the other end, by e2 and e1.
        const auto join = cad::openChainJoin(l.model, {l.e(3), l.e(4)}, l.e(6), {l.e(5)}, z);
        REQUIRE(join.result == Result::Joined);
        CHECK(join.chain == std::vector<int>{l.e(6), l.e(1), l.e(2), l.e(3), l.e(4)});
    }
    SECTION("an edge in the chain is not joined again") {
        CHECK(cad::openChainJoin(l.model, {l.e(3), l.e(4)}, l.e(4), {}, z).result ==
              Result::Invalid);
    }
    SECTION("a first edge starts the chain") {
        const auto join = cad::openChainJoin(l.model, {}, l.e(5), {}, z);
        REQUIRE(join.result == Result::Joined);
        CHECK(join.chain == std::vector<int>{l.e(5)});
    }
}

TEST_CASE("an open chain is never closed (#212)", "[cad][edgepath]") {
    const LBlock l;
    const Vec3 z = Vec3::UnitZ();

    SECTION("an edge joining both ends is refused") {
        const std::vector<int> chain{l.e(1), l.e(2), l.e(3), l.e(4), l.e(5)};
        const auto join = cad::openChainJoin(l.model, chain, l.e(6), {}, z);
        CHECK(join.result == Result::Closes);
        CHECK(join.chain.empty());
    }
    SECTION("a whole circle closes by itself") {
        const cad::Model cylinder = cad::cylinderSolid(Vec3::Zero(), z, 10.0, 20.0);
        int circle = 0;
        for (int i = 1; i <= cad::subShapeCount(cylinder, cad::SubShapeType::Edge); ++i) {
            const auto g = cad::subShapeGeometry(cylinder, cad::SubShapeType::Edge, i);
            if (g.kind == cad::SubShapeGeometry::Kind::Circle) {
                circle = i;
            }
        }
        REQUIRE(circle > 0);
        CHECK(cad::openChainJoin(cylinder, {}, circle, {}, z).result == Result::Closes);
    }
    SECTION("no run through the chain's other end") {
        // From e2..e4, e6 is reached by e1 from (40,0) or by e5 from (10,40); never round
        // through the chain.
        const std::vector<int> chain{l.e(2), l.e(3), l.e(4)};
        const auto join = cad::openChainJoin(l.model, chain, l.e(6), {}, z);
        REQUIRE(join.result == Result::Joined);
        CHECK(join.added == 2);
        CHECK(open(l.model, join.chain));
    }
    SECTION("whatever edge of the top is clicked from whatever start") {
        for (int start = 1; start <= 6; ++start) {
            for (int clicked = 1; clicked <= 6; ++clicked) {
                if (clicked == start) {
                    continue;
                }
                const auto join = cad::openChainJoin(l.model, {l.e(start)}, l.e(clicked), {}, z);
                CAPTURE(start, clicked);
                REQUIRE(join.result == Result::Joined);
                CHECK(open(l.model, join.chain));
                CHECK(join.chain.size() < 6);
            }
        }
    }
}

TEST_CASE("no run of edges joins the chain (#212)", "[cad][edgepath]") {
    const Vec3 z = Vec3::UnitZ();

    SECTION("edges along the tool axis are not walked") {
        // The top and the bottom meet only by vertical edges.
        const LBlock l;
        const auto join = cad::openChainJoin(l.model, {l.e(1)}, l.bottom[3], {}, z);
        CHECK(join.result == Result::NoPath);
        CHECK(join.chain.empty());
    }
    SECTION("leaning sides are, off the chain's plane when they must be") {
        const LBlock l(Vec3(5, 0, 10));
        const auto join = cad::openChainJoin(l.model, {l.e(1)}, l.bottom[3], {}, z);
        REQUIRE(join.result == Result::Joined);
        CHECK(open(l.model, join.chain));
    }
    SECTION("the only way is past the excluded edges") {
        const LBlock l;
        const auto join =
            cad::openChainJoin(l.model, {l.e(3), l.e(4)}, l.e(6), {l.e(5), l.e(2)}, z);
        CHECK(join.result == Result::NoPath);
    }
}

TEST_CASE("edge ends meet as contour chains' do (#212)", "[cad][edgepath]") {
    // Two blocks 0.005 mm apart: their front top edges chain (edgeChains joins ends within
    // chainJoinTolerance(1e-3), 0.01 mm), so the second joins the first.
    const cad::Model model = cad::compound({cad::boxSolid(Vec3(0, 0, 0), Vec3(10, 10, 10)),
                                            cad::boxSolid(Vec3(10.005, 0, 0), Vec3(10, 10, 10))});
    const auto edgeAt = [&](const Vec3& centroid) {
        for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
            if ((cad::signatureOf(model, cad::SubShapeType::Edge, i).centroid - centroid).norm() <
                1e-6) {
                return i;
            }
        }
        FAIL("no edge there");
        return 0;
    };
    const int first = edgeAt(Vec3(5, 0, 10));
    const int second = edgeAt(Vec3(15.005, 0, 10));
    const auto join = cad::openChainJoin(model, {first}, second, {}, Vec3::UnitZ());
    REQUIRE(join.result == Result::Joined);
    CHECK(join.added == 1);
    CHECK(open(model, join.chain));
}

TEST_CASE("an end near two others joins neither to the other (#212)", "[cad][edgepath]") {
    // The chain's tip at x = 0, an end of an excluded block at x = 0.0075 and the clicked edge's
    // near end at x = 0.015, at a tolerance of 0.01 mm: the tip and the clicked end are 0.015 mm
    // apart and do not meet, whatever is between them (edgeChains would not chain them).
    const cad::Model model = cad::compound({cad::boxSolid(Vec3(-10, 0, 0), Vec3(10, 10, 10)),
                                            cad::boxSolid(Vec3(0.0075, -10, 10), Vec3(5, 10, 5)),
                                            cad::boxSolid(Vec3(0.015, 0, 0), Vec3(10, 10, 10))});
    int chainEdge = 0;
    int clicked = 0;
    std::vector<int> between; // every edge of the middle block
    for (int i = 1; i <= cad::subShapeCount(model, cad::SubShapeType::Edge); ++i) {
        const Vec3 c = cad::signatureOf(model, cad::SubShapeType::Edge, i).centroid;
        if ((c - Vec3(-5, 0, 10)).norm() < 1e-6) {
            chainEdge = i;
        } else if ((c - Vec3(5.015, 0, 10)).norm() < 1e-6) {
            clicked = i;
        } else if (c.y() < -1e-9 || c.z() > 10 + 1e-9 || (c - Vec3(2.5075, 0, 10)).norm() < 1e-6) {
            between.push_back(i);
        }
    }
    REQUIRE(chainEdge > 0);
    REQUIRE(clicked > 0);
    REQUIRE(between.size() == 12);
    const auto join = cad::openChainJoin(model, {chainEdge}, clicked, between, Vec3::UnitZ(), 0.01);
    CHECK(join.result == Result::NoPath);
    CHECK(join.chain.empty());
}
