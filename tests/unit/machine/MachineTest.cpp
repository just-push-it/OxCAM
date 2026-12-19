// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/machine/Model.hpp>
#include <ocam/tooling/Tool.hpp>
#include <ocam/toolpath/PathBuilder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <filesystem>
#include <string>

using namespace ocam;
using namespace ocam::machine;
using Catch::Matchers::WithinRel;

namespace {

toolpath::Toolpath simplePath(double spanX, double feed, double rpm) {
    toolpath::Toolpath tp;
    tp.start = Vec3(0, 0, 10);
    tp.spindleSpeed = rpm / 60.0;
    toolpath::PathBuilder b(tp);
    b.rapid(Vec3(0, 0, 1));
    b.feed(Vec3(spanX, 0, 1), toolpath::FeedClass::Cut, feed / 60.0);
    return tp;
}

} // namespace

TEST_CASE("built-in generic 3-axis machine", "[machine]") {
    const Machine& m = genericMill3();
    CHECK(m.id == "generic-3axis-vmc");
    CHECK(m.validate().empty());
    REQUIRE(m.axis("X") != nullptr);
    CHECK(m.axis("X")->travel() == 800.0);
    CHECK_THAT(m.maxSpindle * 60.0, WithinRel(12000.0, 1e-12));
    CHECK_THAT(m.maxFeed * 60.0, WithinRel(10000.0, 1e-12));
    CHECK(builtinMachine("generic-3axis") == &m);
    CHECK(builtinMachine("") == &m);
    CHECK(builtinMachine("unknown") == nullptr);
    CHECK(machineFromJson(toJson(m)) == m);
    CHECK(loadMachine(OCAM_SOURCE_DIR "/data/machines/generic-3axis-vmc.json") == m);
}

TEST_CASE("what a lathe's turret can do", "[machine]") {
    const Machine& plain = genericLathe2();
    CHECK_FALSE(plain.liveTooling);
    CHECK_FALSE(plain.hasYAxis());
    const Machine& live = genericLatheLive();
    CHECK(live.isLathe());
    CHECK(live.liveTooling);
    CHECK(live.liveMaxSpindle == Catch::Approx(100.0)); // 6000 rpm
    CHECK_FALSE(live.hasYAxis());
    CHECK(live.validate().empty());
    const Machine& y = genericLatheLiveY();
    CHECK(y.liveTooling);
    CHECK(y.hasYAxis());
    CHECK(y.validate().empty());
    // A file keeps them, and one without says the machine has none.
    const Machine back = machineFromJson(toJson(y), "test");
    CHECK(back.liveTooling);
    CHECK(back.liveMaxSpindle == Catch::Approx(y.liveMaxSpindle));
    CHECK(back.hasYAxis());
    Json older = toJson(plain);
    older["version"] = 6;
    const Machine six = machineFromJson(older, "test");
    CHECK_FALSE(six.liveTooling);
    // Nonsense is said.
    Machine bad = plain;
    bad.liveTooling = true;
    CHECK_FALSE(bad.validate().empty());
    Machine mill = genericMill3();
    mill.liveTooling = true;
    mill.liveMaxSpindle = 100.0;
    CHECK_FALSE(mill.validate().empty());
}

TEST_CASE("invalid machine documents are rejected", "[machine]") {
    Json doc = toJson(genericMill3());
    doc["kinematics"] = "hexapod";
    CHECK_THROWS_AS(machineFromJson(doc), Error);
    Json noZ = toJson(genericMill3());
    noZ["axes"].erase(2);
    noZ["axes"].push_back({{"name", "A"}, {"min", -360}, {"max", 360}});
    CHECK_THROWS_AS(machineFromJson(noZ), Error);
}

TEST_CASE("solve accepts valid paths and refuses speeds and feeds beyond the limits", "[machine]") {
    const Machine& m = genericMill3();
    const SolveResult ok = solve(m, simplePath(100, 1000, 8000));
    CHECK(ok.ok());
    CHECK(ok.warnings.empty());

    // ADR-0004: nothing is clamped. Each value beyond a limit is an error naming the value, the
    // limit and where to change them; the toolpath keeps the operation's values.
    const auto mentions = [](const std::string& text, std::string_view part) {
        return text.find(part) != std::string::npos;
    };
    const SolveResult fast = solve(m, simplePath(100, 20000, 20000));
    CHECK_FALSE(fast.ok());
    CHECK(fast.warnings.empty());
    REQUIRE(fast.errors.size() == 2);
    CHECK(mentions(fast.errors[0], "spindle speed 20000 rpm"));
    CHECK(mentions(fast.errors[0], "spindle max 12000 rpm"));
    CHECK(mentions(fast.errors[0], "cutting preset"));
    CHECK(mentions(fast.errors[1], "cutting feed 20000 mm/min"));
    CHECK(mentions(fast.errors[1], "max feed 10000 mm/min"));
    CHECK(mentions(fast.errors[1], "machine library"));
    CHECK_THAT(fast.path.spindleSpeed * 60.0, WithinRel(20000.0, 1e-12));
    CHECK_THAT(fast.path.moves.back().feedRate * 60.0, WithinRel(20000.0, 1e-12));

    const SolveResult slow = solve(m, simplePath(100, 1000, 50));
    REQUIRE(slow.errors.size() == 1);
    CHECK(mentions(slow.errors[0], "spindle speed 50 rpm is below the machine's spindle min 100"));
    CHECK_THAT(slow.path.spindleSpeed * 60.0, WithinRel(50.0, 1e-12));
    // A stopped spindle is not below the minimum.
    CHECK(solve(m, simplePath(100, 1000, 0)).ok());

    // Plunge and cycle feeds are named; the limit itself is allowed.
    toolpath::Toolpath plunge = simplePath(100, 10000, 8000);
    toolpath::PathBuilder(plunge).feed(Vec3(100, 0, -5), toolpath::FeedClass::Plunge,
                                       12000.0 / 60.0);
    const SolveResult plunged = solve(m, plunge);
    REQUIRE(plunged.errors.size() == 1);
    CHECK(mentions(plunged.errors[0], "plunge feed 12000 mm/min"));
    CHECK_THAT(plunged.path.moves.back().feedRate * 60.0, WithinRel(12000.0, 1e-12));
    CHECK(solve(m, simplePath(100, 10000, 12000)).ok());
    toolpath::Toolpath drilled = simplePath(10, 1000, 8000);
    toolpath::DrillCycle drill;
    drill.bottomZ = -10.0;
    drill.retractZ = 2.0;
    drill.feedRate = 15000.0 / 60.0;
    toolpath::PathBuilder(drilled).cycle(Vec2(5, 0), drill);
    const SolveResult cycled = solve(m, drilled);
    REQUIRE(cycled.errors.size() == 1);
    CHECK(mentions(cycled.errors[0], "cycle feed 15000 mm/min"));
    CHECK_THAT(cycled.path.cycles.back().feedRate * 60.0, WithinRel(15000.0, 1e-12));

    const SolveResult tooWide = solve(m, simplePath(900, 1000, 8000));
    CHECK_FALSE(tooWide.ok());

    toolpath::Toolpath tilted = simplePath(10, 1000, 8000);
    tilted.moves.back().axis = Vec3(0, 1, 1).normalized();
    CHECK_FALSE(solve(m, tilted).ok());
}

TEST_CASE("a speed set to a machine limit is at the limit (#267)", "[machine][solve]") {
    // The limits as the machine library reads them: rpm / 60.
    Machine m = genericMill3();
    m.minSpindle = 100.0 / 60.0;
    m.maxSpindle = 3000.0 / 60.0;
    m.liveTooling = true;
    m.liveMaxSpindle = 3000.0 / 60.0;
    // A preset's speed typed in rpm is stored as a surface speed and divided by the diameter
    // again (the cutting preset editor and feedsFor): for these diameters it comes back a few
    // ulps off the rpm, above the max and below the min.
    const auto fromPreset = [](double rpm, double diameter) {
        tooling::CuttingPreset preset;
        preset.surfaceSpeed = rpm / 60.0 * kPi * diameter;
        return preset.spindleSpeed(diameter);
    };
    const double aboveMax = fromPreset(3000.0, 10.0);
    const double belowMin = fromPreset(100.0, 13.0);
    INFO(fmt::format("3000 rpm on Ø10: {:.17g} rev/s against {:.17g}", aboveMax, m.maxSpindle));
    INFO(fmt::format("100 rpm on Ø13: {:.17g} rev/s against {:.17g}", belowMin, m.minSpindle));
    REQUIRE(aboveMax > m.maxSpindle);
    REQUIRE(belowMin < m.minSpindle);

    const auto solveAt = [&](double revPerSec, bool live) {
        toolpath::Toolpath path = simplePath(100, 1000, revPerSec * 60.0);
        path.spindleSpeed = revPerSec;
        path.live = live;
        return solve(m, path);
    };
    const auto refusal = [](const SolveResult& r) {
        return r.errors.empty() ? std::string() : r.errors.front();
    };
    SECTION("at the limit, derived from the preset or a fixed rpm, it passes") {
        for (const bool live : {false, true}) {
            INFO((live ? "live tool" : "spindle"));
            for (const double speed : {aboveMax, 3000.0 / 60.0}) {
                const SolveResult r = solveAt(speed, live);
                INFO(refusal(r));
                CHECK(r.ok());
                // Nothing is clamped: the speed is the operation's, bit for bit.
                CHECK(r.path.spindleSpeed == speed);
            }
        }
        for (const double speed : {belowMin, 100.0 / 60.0}) {
            const SolveResult r = solveAt(speed, false);
            INFO(refusal(r));
            CHECK(r.ok());
            CHECK(r.path.spindleSpeed == speed);
        }
    }
    SECTION("1 rpm beyond the limit is refused, and the message tells them apart") {
        const SolveResult live = solveAt(3001.0 / 60.0, true);
        REQUIRE(live.errors.size() == 1);
        CHECK_THAT(live.errors[0], Catch::Matchers::ContainsSubstring(
                                       "live tool speed 3001 rpm is above the machine's live tool "
                                       "max 3000 rpm"));
        const SolveResult fast = solveAt(3001.0 / 60.0, false);
        REQUIRE(fast.errors.size() == 1);
        CHECK_THAT(fast.errors[0], Catch::Matchers::ContainsSubstring(
                                       "spindle speed 3001 rpm is above the machine's spindle max "
                                       "3000 rpm"));
        const SolveResult slow = solveAt(99.0 / 60.0, false);
        REQUIRE(slow.errors.size() == 1);
        CHECK_THAT(slow.errors[0], Catch::Matchers::ContainsSubstring(
                                       "spindle speed 99 rpm is below the machine's spindle min "
                                       "100 rpm"));
        // Just beyond the tolerance, more digits show the difference.
        const SolveResult hair = solveAt(3000.01 / 60.0, false);
        REQUIRE(hair.errors.size() == 1);
        CHECK_THAT(hair.errors[0], Catch::Matchers::ContainsSubstring(
                                       "spindle speed 3000.01 rpm is above the machine's spindle "
                                       "max 3000 rpm"));
        const SolveResult closer = solveAt(3000.004 / 60.0, false);
        REQUIRE(closer.errors.size() == 1);
        CHECK_THAT(closer.errors[0], Catch::Matchers::ContainsSubstring(
                                         "spindle speed 3000.004 rpm is above the machine's "
                                         "spindle max 3000 rpm"));
    }
    SECTION("a feed at the max feed, derived from the preset, passes; 1 mm/min more does not") {
        tooling::CuttingPreset preset;
        preset.surfaceSpeed = 3000.0 / 60.0 * kPi * 10.0;
        preset.feedPerTooth = 10000.0 / 3000.0 / 2.0;
        const double feed = preset.feedRate(10.0, 2);
        INFO(fmt::format("{:.17g} mm/s against {:.17g}", feed, m.maxFeed));
        toolpath::Toolpath at = simplePath(100, feed * 60.0, 3000);
        at.moves.back().feedRate = feed;
        CHECK(solve(m, at).ok());
        CHECK(solve(m, simplePath(100, 10000, 3000)).ok());
        const SolveResult over = solve(m, simplePath(100, 10001, 3000));
        REQUIRE(over.errors.size() == 1);
        CHECK_THAT(over.errors[0], Catch::Matchers::ContainsSubstring(
                                       "cutting feed 10001 mm/min is above the machine's max "
                                       "feed 10000 mm/min"));
    }
}

TEST_CASE("3+2 index angles on a trunnion machine", "[machine][index]") {
    const Machine& m = genericMill5TableAC();
    CHECK(m.canIndex());
    CHECK(m.validate().empty());
    CHECK(builtinMachine("generic-5axis-trunnion-ac") == &m);
    // Straight up: no rotation.
    auto up = indexAngles(m, Vec3::UnitZ());
    REQUIRE(up);
    CHECK(*up == IndexAngles{});
    // Every reachable direction is turned onto the spindle axis.
    for (const Vec3& d :
         {Vec3(0, -1, 0), Vec3(1, 0, 0), Vec3(0, 1, 1), Vec3(-1, 2, 0.5), Vec3(0.3, -0.2, -0.1)}) {
        const auto angles = indexAngles(m, d);
        INFO("direction " << d.transpose());
        REQUIRE(angles);
        CHECK((tableRotation(m, *angles) * d.normalized() - Vec3::UnitZ()).norm() < 1e-9);
        CHECK(std::abs(angles->a) <= 120.0 * kPi / 180.0 + 1e-9);
    }
    // The front face (WCS Z = -Y) needs a 90 degree tilt.
    const auto front = indexAngles(m, -Vec3::UnitY());
    REQUIRE(front);
    CHECK_THAT(std::abs(front->a), WithinRel(kPi / 2.0, 1e-9));
    // Straight down is beyond the A limits.
    CHECK_FALSE(indexAngles(m, -Vec3::UnitZ()));
    // A 3-axis machine cannot index.
    CHECK_FALSE(indexAngles(genericMill3(), Vec3::UnitX()));
}

TEST_CASE("solve rotates indexed programs onto the machine axes", "[machine][index]") {
    toolpath::Toolpath tp;
    tp.start = {0, 0, 20};
    toolpath::PathBuilder b(tp);
    b.rapid({10, 0, 20});
    b.feed({10, 0, -2}, toolpath::FeedClass::Plunge, 5.0);
    b.feed({30, 0, -2}, toolpath::FeedClass::Cut, 10.0);
    // WCS whose X axis is the table's Y and whose Z is the table's -X (the left face).
    Mat3 wcs;
    wcs.col(0) = Vec3::UnitY();
    wcs.col(2) = -Vec3::UnitX();
    wcs.col(1) = wcs.col(2).cross(wcs.col(0));
    const SolveResult r = solve(genericMill5TableAC(), tp, wcs);
    REQUIRE(r.ok());
    REQUIRE(r.index);
    // Distances and heights are preserved; only the XY orientation turns.
    for (std::size_t k = 0; k < tp.moves.size(); ++k) {
        CHECK_THAT(r.path.moves[k].end.z(), WithinRel(tp.moves[k].end.z(), 1e-12));
        CHECK(std::abs(r.path.moves[k].end.head<2>().norm() - tp.moves[k].end.head<2>().norm()) <
              1e-9);
    }
    // The program's X axis is where the table rotation puts the WCS X axis.
    const Vec3 x = tableRotation(genericMill5TableAC(), *r.index) * wcs.col(0);
    const Vec3 p = r.path.moves.back().end;
    CHECK((Vec3(p.x(), p.y(), 0).normalized() - x).norm() < 1e-9);
    // On a 3-axis machine the same setup is posted as it is (separate fixturing).
    const SolveResult r3 = solve(genericMill3(), tp, wcs);
    CHECK_FALSE(r3.index);
    CHECK((r3.path.moves.back().end - tp.moves.back().end).norm() < 1e-12);
}

TEST_CASE("a machine's unit: mm or inch, its values in mm", "[machine][unit]") {
    // The built-in machines are generic, in mm.
    for (const Machine* m : builtinMachines()) {
        CAPTURE(m->id);
        CHECK(m->unit == LengthUnit::Millimeter);
    }
    // An inch machine writes its unit, and its lengths and rates stay in mm.
    Machine inch = genericMill3();
    inch.unit = LengthUnit::Inch;
    const Json doc = toJson(inch);
    CHECK(doc.at("version") == kMachineVersion);
    CHECK(doc.at("unit") == "in");
    CHECK(doc.at("axes").at(0).at("max").get<double>() == genericMill3().axes.at(0).max);
    CHECK(doc.at("feed").at("rapid").get<double>() == genericMill3().rapidRate * 60.0);
    const Machine read = machineFromJson(doc);
    CHECK(read == inch);
    CHECK(read.unit == LengthUnit::Inch);
    // The unit is the one thing that differs from the same machine in mm.
    Machine back = read;
    back.unit = LengthUnit::Millimeter;
    CHECK(back == genericMill3());
    CHECK(toJson(genericMill3()).at("unit") == "mm");

    // Saved to a file and read back.
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / "oxcam-machine-unit-test.json";
    saveMachine(inch, path);
    CHECK(loadMachine(path) == inch);
    std::filesystem::remove(path);

    // A file from before version 18 has no unit: mm.
    Json old = toJson(genericMill3());
    old.erase("unit");
    old["version"] = 17;
    const Machine fromOld = machineFromJson(old);
    CHECK(fromOld.unit == LengthUnit::Millimeter);
    CHECK(fromOld == genericMill3());

    // Only mm and in.
    Json wrong = doc;
    wrong["unit"] = "cm";
    CHECK_THROWS_AS(machineFromJson(wrong), Error);
}

TEST_CASE("a machine's coolants: basic coolants and custom groups", "[machine][coolant]") {
    using tooling::Coolant;
    using tooling::CoolantSet;
    // Machines that do not say have the coolants the posts had codes for, and no groups.
    for (const Machine* m : builtinMachines()) {
        CAPTURE(m->id);
        CHECK(m->coolants == legacyMachineCoolants());
        CHECK(m->coolantGroups.empty());
    }
    Json old = toJson(genericMill3());
    old.erase("coolant");
    old["version"] = 18;
    const Machine fromOld = machineFromJson(old);
    CHECK(fromOld.coolants ==
          CoolantSet{Coolant::Flood, Coolant::Mist, Coolant::Air, Coolant::ThroughTool});
    CHECK(fromOld == genericMill3());

    Machine m = genericMill3();
    m.coolants = {Coolant::Flood, Coolant::ThroughTool, Coolant::Air, Coolant::Vacuum};
    m.coolantGroups = {{"Flood + TSC", {Coolant::Flood, Coolant::ThroughTool}},
                       {"Air + vacuum", {Coolant::Air, Coolant::Vacuum}}};
    const Json doc = toJson(m);
    CHECK(doc.at("version") == kMachineVersion);
    CHECK(doc.at("coolant").at("basic") == Json::array({"flood", "air", "through_tool", "vacuum"}));
    CHECK(doc.at("coolant").at("groups").at(0).at("coolants") ==
          Json::array({"flood", "through_tool"}));
    CHECK(machineFromJson(doc) == m);

    // Its options: off, each basic coolant, each group.
    CHECK(m.coolantOptions().size() == 7);
    CHECK(m.hasCoolant(CoolantSet()));
    CHECK(m.hasCoolant(Coolant::Vacuum));
    CHECK_FALSE(m.hasCoolant(Coolant::Mist));
    CHECK(m.hasCoolant(CoolantSet{Coolant::ThroughTool, Coolant::Flood}));
    // A combination only as a group, though it has both.
    CHECK_FALSE(m.hasCoolant(CoolantSet{Coolant::Flood, Coolant::Air}));
    CHECK(m.coolantName(CoolantSet{Coolant::Flood, Coolant::ThroughTool}) == "Flood + TSC");
    CHECK(m.coolantName(CoolantSet{Coolant::Flood, Coolant::Air}) == "Flood + Air blast");
    CHECK(m.coolantName(Coolant::ThroughTool) == "Through spindle");

    // A group of coolants the machine does not have, or without a name, is refused.
    Machine bad = m;
    bad.coolantGroups.push_back({"Mist + air", {Coolant::Mist, Coolant::Air}});
    CHECK_THAT(bad.validate().front(), Catch::Matchers::ContainsSubstring("has Mist"));
    CHECK_THROWS_AS(machineFromJson(toJson(bad)), Error);
    bad = m;
    bad.coolantGroups.push_back({"", {Coolant::Air}});
    CHECK_FALSE(bad.validate().empty());
    Json wrong = doc;
    wrong["coolant"]["basic"] = Json::array({"off"});
    CHECK_THROWS_AS(machineFromJson(wrong), Error);
}

TEST_CASE("a continuous rotary axis, and limits of +-9999 read as one (#328)",
          "[machine][rotary]") {
    // The built-in machines say it.
    const Axis* a = genericMill4A().axis("A");
    REQUIRE(a);
    CHECK(a->continuous);
    CHECK(genericMill4A().validate().empty());
    const Json doc = toJson(genericMill4A());
    CHECK(doc.at("version") == kMachineVersion);
    CHECK(doc.at("axes").at(3) == Json{{"name", "A"}, {"continuous", true}, {"max_rate", 18000.0}});
    CHECK(machineFromJson(doc) == genericMill4A());

    // Version 19 files (frozen): +-9999 becomes continuous, other limits stay.
    const auto frozen = [](const char* name) {
        return std::filesystem::path(OCAM_SOURCE_DIR) / "tests/unit/machine/data" / name;
    };
    const Machine endless = loadMachine(frozen("machine-v19-four-axis-continuous.json"));
    REQUIRE(endless.axis("A"));
    CHECK(endless.axis("A")->continuous);
    CHECK_FALSE(endless.axis("X")->continuous);
    CHECK(endless.axis("X")->min == -400.0);
    CHECK(endless.validate().empty());
    const Machine limited = loadMachine(frozen("machine-v19-four-axis-limited.json"));
    REQUIRE(limited.axis("A"));
    CHECK_FALSE(limited.axis("A")->continuous);
    CHECK(limited.axis("A")->min == -180.0);
    CHECK(limited.axis("A")->max == 180.0);
    CHECK(toJson(limited).at("axes").at(3) ==
          Json{{"name", "A"}, {"min", -180.0}, {"max", 180.0}, {"max_rate", 18000.0}});

    // Limits with it, or without it, are refused; a linear axis does not turn.
    Json both = doc;
    both["axes"][3]["min"] = -180;
    CHECK_THROWS_AS(machineFromJson(both), Error);
    Json neither = doc;
    neither["axes"][3].erase("continuous");
    CHECK_THROWS_AS(machineFromJson(neither), Error);
    Json linearDoc = doc;
    linearDoc["axes"][0] = Json{{"name", "X"}, {"continuous", true}};
    CHECK_THROWS_AS(machineFromJson(linearDoc), Error);
    // An axis that is not an object, in an older file, is the schema's to refuse.
    Json broken = doc;
    broken["version"] = 19;
    broken["axes"][1] = nullptr;
    CHECK_THROWS_AS(machineFromJson(broken), Error);
    broken["axes"][1] = Json{{"name", 42}, {"min", -9999}, {"max", 9999}};
    CHECK_THROWS_AS(machineFromJson(broken), Error);
    Machine linear = genericMill4A();
    linear.axes.front().continuous = true;
    CHECK_THAT(linear.validate().front(),
               Catch::Matchers::ContainsSubstring("X axis cannot be continuous"));

    // Within: anything for a continuous axis, the limits otherwise.
    CHECK(a->within(1e6));
    CHECK(limited.axis("A")->within(180.0));
    CHECK_FALSE(limited.axis("A")->within(180.1));
}
