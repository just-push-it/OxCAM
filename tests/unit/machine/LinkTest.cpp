// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The moves between two operations, shared by the post and the simulation (DL-0099).

#include <ocam/foundation/Units.hpp>
#include <ocam/machine/Kinematics.hpp>
#include <ocam/machine/Link.hpp>
#include <ocam/machine/Turret.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace ocam;
using namespace ocam::machine;
using Catch::Approx;
using Kind = LinkStep::Kind;

namespace {

std::vector<Kind> kinds(const std::vector<LinkStep>& link) {
    std::vector<Kind> out;
    for (const LinkStep& s : link) {
        out.push_back(s.kind);
    }
    return out;
}

std::vector<Kind> kinds(const MillMotion& motion) {
    std::vector<Kind> out;
    for (const MillStep& s : motion.steps) {
        out.push_back(s.kind);
    }
    return out;
}

bool unset(double v) {
    return std::isnan(v);
}

LinkFrom after(int tool, const Vec3& end, std::optional<IndexAngles> index = std::nullopt) {
    LinkFrom from;
    from.tool = tool;
    from.end = end;
    from.positioned = true;
    from.index = index;
    return from;
}

LinkTo next(int tool, const Vec3& start, std::optional<IndexAngles> index = std::nullopt) {
    LinkTo to;
    to.tool = tool;
    to.start = start;
    to.index = index;
    return to;
}

} // namespace

TEST_CASE("the first operation starts with its tool change", "[machine][link]") {
    const auto link = operationLink({}, next(3, Vec3(10, 20, 15)), {});
    CHECK(kinds(link) ==
          std::vector{Kind::ToolChange, Kind::WorkOffset, Kind::Rapid, Kind::ToolLength});
    // Over the start in X and Y, then down with the tool length.
    CHECK(link[2].target.x() == 10.0);
    CHECK(link[2].target.y() == 20.0);
    CHECK(unset(link[2].target.z()));
    CHECK(link[3].target == Vec3(10, 20, 15));
    CHECK(changesTool(link));
}

TEST_CASE("the same tool goes over from where the last toolpath ended", "[machine][link]") {
    SECTION("the next start lower: across at the last end's height, then down") {
        const auto link = operationLink(after(1, Vec3(0, 0, 15)), next(1, Vec3(50, 0, 10)), {});
        CHECK(kinds(link) == std::vector{Kind::Rapid, Kind::Rapid});
        CHECK(unset(link[0].target.z()));
        CHECK(link[1].target == Vec3(50, 0, 10));
        CHECK_FALSE(changesTool(link));
    }
    SECTION("the next start higher: up to it first, never across lower than either") {
        const auto link = operationLink(after(1, Vec3(0, 0, 5)), next(1, Vec3(50, 0, 25)), {});
        CHECK(kinds(link) == std::vector{Kind::Rapid, Kind::Rapid, Kind::Rapid});
        CHECK(unset(link[0].target.x()));
        CHECK(link[0].target.z() == 25.0);
        CHECK(unset(link[1].target.z()));
        CHECK(link[2].target == Vec3(50, 0, 25));
    }
    SECTION("tool centre point control applies the tool length again") {
        LinkTo to = next(1, Vec3(50, 0, 10));
        to.toolLength = true;
        const auto link = operationLink(after(1, Vec3(0, 0, 15)), to, {});
        CHECK(kinds(link) == std::vector{Kind::Rapid, Kind::ToolLength});
    }
}

TEST_CASE("a tool change and a new index", "[machine][link]") {
    const IndexAngles flat{};
    const IndexAngles turned{degToRad(90.0), 0.0, 0.0};
    SECTION("another tool: the tool change, the offset, over and down") {
        const auto link = operationLink(after(1, Vec3(0, 0, 5)), next(2, Vec3(50, 0, 25)), {});
        CHECK(kinds(link) ==
              std::vector{Kind::ToolChange, Kind::WorkOffset, Kind::Rapid, Kind::ToolLength});
    }
    SECTION("a new index with the same tool: Z home, then the table turns") {
        const auto link =
            operationLink(after(1, Vec3(0, 0, 15), flat), next(1, Vec3(0, 0, 15), turned), {});
        CHECK(kinds(link) == std::vector{Kind::HomeZ, Kind::Index, Kind::Rapid, Kind::Rapid});
    }
    SECTION("a new index with another tool: the tool change takes Z home") {
        const auto link =
            operationLink(after(1, Vec3(0, 0, 15), flat), next(2, Vec3(0, 0, 15), turned), {});
        CHECK(kinds(link) == std::vector{Kind::ToolChange, Kind::WorkOffset, Kind::Index,
                                         Kind::Rapid, Kind::ToolLength});
    }
    SECTION("the same index: no turn") {
        const auto link =
            operationLink(after(1, Vec3(0, 0, 15), turned), next(1, Vec3(5, 0, 15), turned), {});
        CHECK(kinds(link) == std::vector{Kind::Rapid, Kind::Rapid});
    }
}

TEST_CASE("a lathe's link: turret home and along Z first", "[machine][link]") {
    LinkRules rules;
    rules.indexAtHome = true;
    rules.latheApproach = true;
    // Another tool on a turret indexing at home: home first, then along Z and in on X.
    auto link = operationLink(after(1, Vec3(20, 0, 2)), next(2, Vec3(10, 0, -5)), rules);
    CHECK(kinds(link) == std::vector{Kind::HomeZ, Kind::ToolChange, Kind::WorkOffset,
                                     Kind::ToolLength, Kind::Rapid});
    CHECK(unset(link[3].target.x()));
    CHECK(link[3].target.z() == -5.0);
    // Out on X first where along Z would go through the part (approachOutFirst).
    link = operationLink(after(1, Vec3(2, 0, -5)), next(1, Vec3(30, 0, -20)), rules);
    CHECK(kinds(link) == std::vector{Kind::Rapid, Kind::Rapid});
    CHECK(unset(link[0].target.z()));
    CHECK(link[1].target == Vec3(30, 0, -20));
}

TEST_CASE("a mill's motion between operations", "[machine][link]") {
    const Machine& vmc = genericMill3();
    const double home = homeZ(vmc);
    CHECK(home == 0.0);
    AxisPosition end;
    end.linear = Vec3(-100, 50, -300);
    AxisPosition start;
    start.linear = Vec3(100, 0, -350);

    SECTION("a tool change: Z home, the change, over the start and down") {
        MillLinkInput in;
        in.from = end;
        in.start = start;
        in.toolBefore = 1;
        in.toolAfter = 2;
        in.gaugeBefore = 80.0;
        in.gaugeAfter = 60.0;
        const MillMotion motion = millMotion(vmc, in);
        CHECK(kinds(motion) ==
              std::vector{Kind::ToolChange, Kind::ToolChange, Kind::Rapid, Kind::ToolLength});
        CHECK(motion.start == end);
        CHECK(motion.steps[0].to.linear == Vec3(-100, 50, home));
        // Up 300 mm at Z's rate.
        CHECK(motion.steps[0].duration == Approx(300.0 / vmc.axis("Z")->maxRate));
        // The tools swap there at once, standing still: the machine's tool change time is for
        // estimates, not a wait (#172).
        REQUIRE(vmc.toolChangeTime > 0.0);
        CHECK(motion.steps[1].to == motion.steps[0].to);
        CHECK(motion.steps[1].duration == 0.0);
        CHECK(motion.toolFrom == 2);
        // Only the rapids take time.
        double rapids = 0.0;
        for (std::size_t k = 0; k < motion.steps.size(); ++k) {
            rapids += rapidDuration(vmc, k > 0 ? motion.steps[k - 1].to : motion.start,
                                    motion.steps[k].to);
        }
        CHECK(motion.duration() == Approx(rapids));
        // The old tool up to Z home, the new one from then on.
        std::size_t at = 99;
        motion.at(motion.steps[0].duration - 1e-6, &at);
        CHECK(at < motion.toolFrom);
        motion.at(motion.steps[0].duration + 1e-6, &at);
        CHECK(at >= motion.toolFrom);
        CHECK(motion.steps[2].to.linear == Vec3(100, 0, home));
        CHECK(motion.steps[3].to.linear == start.linear);
        CHECK(motion.gaugeBefore == 80.0);
        CHECK(motion.gaugeAfter == 60.0);
        // Halfway up, and after it all.
        std::size_t step = 99;
        const AxisPosition up = motion.at(0.5 * motion.steps[0].duration, &step);
        CHECK(step == 0);
        CHECK(up.linear.z() == Approx(-150.0));
        CHECK(motion.at(motion.duration() + 1.0, &step) == motion.steps.back().to);
        CHECK(step == motion.steps.size());
    }
    SECTION("the same tool: across from the last end, then down") {
        MillLinkInput in;
        in.from = end;
        in.start = start;
        in.toolBefore = 1;
        in.toolAfter = 1;
        const MillMotion motion = millMotion(vmc, in);
        CHECK(kinds(motion) == std::vector{Kind::Rapid, Kind::Rapid});
        CHECK(motion.toolFrom == 0);
        CHECK(motion.steps[0].to.linear == Vec3(100, 0, -300));
        CHECK(motion.steps[1].to.linear == start.linear);
    }
    SECTION("the first operation comes from the tool change position") {
        MillLinkInput in;
        in.start = start;
        in.toolAfter = 1;
        in.gaugeAfter = 60.0;
        const MillMotion motion = millMotion(vmc, in);
        CHECK(motion.start.linear == Vec3(100, 0, home));
        CHECK(motion.steps.back().to.linear == start.linear);
        CHECK(motion.gaugeBefore == 60.0);
    }
}

TEST_CASE("a 4th axis turns after Z home", "[machine][link]") {
    const Machine& m4 = genericMill4A();
    AxisPosition end;
    end.linear = Vec3(0, 0, -300);
    AxisPosition start;
    start.linear = Vec3(10, 0, -320);
    start.rotary.a = degToRad(90.0);
    MillLinkInput in;
    in.from = end;
    in.start = start;
    in.toolBefore = 1;
    in.toolAfter = 1;
    in.indexed = true;
    const MillMotion motion = millMotion(m4, in);
    CHECK(kinds(motion) == std::vector{Kind::HomeZ, Kind::Index, Kind::Rapid, Kind::Rapid});
    CHECK(motion.steps[0].to.linear.z() == homeZ(m4));
    CHECK(motion.steps[0].to.rotary.a == 0.0);
    CHECK(motion.steps[1].to.rotary.a == Approx(degToRad(90.0)));
    CHECK(motion.steps[1].to.linear == motion.steps[0].to.linear);
    CHECK(motion.steps[1].duration == Approx(90.0 / m4.axis("A")->maxRate));
}

TEST_CASE("the tool pose of machine axes inverts positionFor", "[machine][link]") {
    const Machine& m5 = genericMill5TableAC();
    const MachineModel model = effectiveModel(m5);
    const WorkMount work = tableMount(model, Transform3::Identity());
    const IndexAngles q{degToRad(30.0), 0.0, degToRad(45.0)};
    const Vec3 tip(12, -7, 25);
    const auto position = positionFor(model, q, work.carrier, work.wcs * tip, 70.0);
    REQUIRE(position);
    const ToolPose pose = toolPoseAt(model, *position, work.carrier, work.wcs, 70.0);
    CHECK((pose.tip - tip).norm() < 1e-9);
    CHECK((pose.axis - toolAxis(m5, q)).norm() < 1e-9);
}
