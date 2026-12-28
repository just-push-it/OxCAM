// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A lathe setup taking its stock from an earlier setup (DL-0044), on flip_project.ocam: a spool
// turned from its front, then flipped and turned from its back.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "SoftJawVise.hpp"

#include <ocam/cad/Primitives.hpp>
#include <ocam/cad/Revolve.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/sim/Compare.hpp>
#include <ocam/tooling/ToolLibrary.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <Eigen/Geometry>
#include <algorithm>
#include <filesystem>
#include <limits>
#include <numbers>
#include <sstream>
#include <utility>

using namespace ocam;
using namespace ocam::document;
using namespace ocam::fixtures::spool;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;

namespace {

struct Flip {
    Flip() : doc(Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "flip_project.ocam")) {}
    const Setup& first() const { return doc.project().setups.front(); }
    const Setup& second() const { return doc.project().setups.back(); }
    SetupSimulation simulate(const Setup& setup) {
        SimulationOptions options;
        return simulateSetup(doc, setup.id, options, cancel, progress);
    }
    Document doc;
    CancelToken cancel;
    NullProgress progress;
};

} // namespace

TEST_CASE("a flipped lathe setup starts from what the first side left", "[document][lathe][flip]") {
    Flip f;
    const SetupSimulation one = f.simulate(f.first());
    REQUIRE_FALSE(one.hasErrors());
    const SetupSimulation two = f.simulate(f.second());
    for (const auto& op : two.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
    }
    REQUIRE(two.latheInitial);
    SECTION("the same stock, mirrored") {
        REQUIRE(one.operations.back().latheAfter);
        CHECK(two.latheInitial->volume() ==
              Approx(one.operations.back().latheAfter->volume()).epsilon(1e-4));
        geom2d::Aabb2 before, after;
        for (const auto& r : one.operations.back().latheAfter->profile()) {
            before.extend(r.bounds());
        }
        for (const auto& r : two.latheInitial->profile()) {
            after.extend(r.bounds());
        }
        // First side: the origin at the part's front, the bar's extra 3 mm behind its back. Now
        // that extra is in front.
        CHECK(before.min.x() == Approx(-kLength - 3.0).margin(1e-3));
        CHECK(after.max.x() == Approx(3.0).margin(1e-3));
        CHECK(after.max.y() == Approx(before.max.y()).margin(1e-3));
    }
    SECTION("the second side finishes the part") {
        REQUIRE(two.comparison);
        CHECK_FALSE(two.comparison->hasGouges());
        CHECK(two.comparison->maxExcess < 0.25); // the nose radius in the corners at most
        CHECK(two.operations.back().latheAfter->volume() == Approx(kVolume).epsilon(0.01));
    }
    SECTION("its passes start at the stock that is left and stop where it ends") {
        const toolpath::Toolpath face =
            generateToolpath(f.doc, f.second(), f.second().operations[0], f.cancel, f.progress);
        // The first pass takes off part of the extra 3 mm.
        double deepest = 0.0, highest = -1e9;
        for (const auto& m : face.moves) {
            if (m.kind == toolpath::MoveKind::Linear) {
                deepest = std::min(deepest, m.end.z());
                highest = std::max(highest, m.end.z());
            }
        }
        CHECK(highest <= 3.0);
        CHECK(deepest == Approx(0.0).margin(0.5));
        const toolpath::Toolpath rough =
            generateToolpath(f.doc, f.second(), f.second().operations[1], f.cancel, f.progress);
        for (const auto& m : rough.moves) {
            if (m.kind == toolpath::MoveKind::Linear) {
                // Up to the flange, not along the first side's finished end.
                INFO("Z" << m.end.z() << " X" << m.end.x());
                CHECK(m.end.z() > -(kEndLength + kFlangeLength) - 2.5);
            }
        }
    }
}

TEST_CASE("what cannot be carried to a lathe setup is refused", "[document][lathe][flip]") {
    Flip f;
    const auto refused = [&](const char* text) {
        CHECK_THROWS_WITH(latheGeometry(f.doc, f.second(), f.cancel), ContainsSubstring(text));
        CHECK_THROWS_WITH(f.simulate(f.second()), ContainsSubstring(text));
        CHECK_THROWS_WITH(
            generateToolpath(f.doc, f.second(), f.second().operations[0], f.cancel, f.progress),
            ContainsSubstring(text));
    };
    SECTION("stock a mill cut") {
        ::ocam::test::edit(f.doc).modify(
            "mill", [&](Project& p) { p.setups.front().machine = "generic-3axis-vmc"; });
        refused("which is not on a lathe");
    }
    SECTION("a mill further up the chain") {
        const Uuid firstId = f.first().id;
        ::ocam::test::edit(f.doc).modify("chain", [&](Project& p) {
            Setup middle = p.setups.back();
            middle.id = Uuid::generate();
            middle.name = "Middle";
            middle.wcs = p.setups.front().wcs;
            middle.operations.clear();
            p.setups.front().machine = "generic-3axis-vmc";
            p.setups.insert(p.setups.begin() + 1, middle);
            p.setups.back().stock.sourceSetup = middle.id;
            CHECK(p.setups[1].stock.sourceSetup == firstId);
        });
        refused("'First side', which is not on a lathe");
    }
    SECTION("another spindle axis") {
        ::ocam::test::edit(f.doc).modify("off axis",
                                         [&](Project& p) { p.setups.back().wcs.origin.x() = 5.0; });
        refused("spindle axis");
    }
    SECTION("no earlier setup") {
        ::ocam::test::edit(f.doc).modify(
            "none", [&](Project& p) { p.setups.back().stock.sourceSetup.reset(); });
        CHECK_THROWS_WITH(latheGeometry(f.doc, f.second(), f.cancel),
                          ContainsSubstring("choose one"));
    }
}

TEST_CASE("the stock carried over a lathe setup", "[document][lathe][flip]") {
    Flip f;
    SECTION("an earlier operation that fails is warned of") {
        ::ocam::test::edit(f.doc).modify(
            "no tool", [&](Project& p) { p.setups.front().operations[1].toolId.reset(); });
        const LatheGeometry g = latheGeometry(f.doc, f.second(), f.cancel);
        REQUIRE(g.warnings.size() == 1);
        CHECK_THAT(g.warnings.front(), ContainsSubstring("leaves out 'turn_rough'"));
        const toolpath::Toolpath tp =
            generateToolpath(f.doc, f.second(), f.second().operations[0], f.cancel, f.progress);
        CHECK_THAT(tp.warnings.front(), ContainsSubstring("leaves out 'turn_rough'"));
        CHECK(f.simulate(f.second()).warnings.front().find("leaves out") != std::string::npos);
    }
    SECTION("a change in the first side reaches the second side's toolpaths") {
        const std::string key = toolpathInputKey(f.doc, f.second(), f.second().operations[1]);
        ::ocam::test::edit(f.doc).modify("stock", [&](Project& p) {
            p.setups.front().operations[1].presetOverrides.axialDepth = 1.0;
        });
        CHECK(toolpathInputKey(f.doc, f.second(), f.second().operations[1]) != key);
    }
    SECTION("the same way round, it is the same stock") {
        const auto left = f.simulate(f.first()).operations.back().latheAfter->volume();
        ::ocam::test::edit(f.doc).modify("same way", [&](Project& p) {
            Setup& two = p.setups.back();
            two.wcs = p.setups.front().wcs;
            two.operations.clear();
        });
        const LatheGeometry g = latheGeometry(f.doc, f.second(), f.cancel);
        CHECK(sim::revolvedVolume(g.stock) == Approx(left).epsilon(1e-4));
    }
    SECTION("what parting off leaves behind stays behind") {
        // Part off in the first side, behind the spool: only the spool's piece goes on.
        tooling::Tool parting = tooling::makeDefaultTool(tooling::ToolType::PartingInsert, 5);
        parting.insert.width = 3.0;
        parting.insert.noseRadius = 0.1;
        parting.presets = {tooling::defaultPreset(parting)};
        ::ocam::test::edit(f.doc).modify("part off", [&](Project& p) {
            p.tools.tools.push_back(parting);
            p.setups.front().stock.offsetBottom = 10.0;
            Operation off;
            off.name = "Part off";
            off.type = "turn_partoff";
            off.toolId = parting.id;
            off.presetId = parting.presets.front().id;
            off.parameters = Json::object();
            p.setups.front().operations.push_back(off);
        });
        const SetupSimulation one = f.simulate(f.first());
        REQUIRE_FALSE(one.hasErrors());
        const auto& left = one.operations.back().latheAfter->profile();
        REQUIRE(left.size() == 2);
        const LatheGeometry g = latheGeometry(f.doc, f.second(), f.cancel);
        REQUIRE(g.stock.size() == 1);
        CHECK(sim::revolvedVolume(g.stock) < one.operations.back().latheAfter->volume());
        CHECK(g.stock.front().bounds().min.x() == Approx(-kLength).margin(0.5));
    }
    SECTION("a chuck closes on the diameter the first side left in its jaws") {
        Document chucked =
            Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "chuck_project.ocam");
        const Setup firstSetup = chucked.project().setups.front();
        ::ocam::test::edit(chucked).modify("second side", [&](Project& p) {
            Setup two = firstSetup;
            two.id = Uuid::generate();
            two.name = "Second side";
            two.operations.clear();
            two.stock.kind = StockKind::FromSetup;
            two.stock.sourceSetup = firstSetup.id;
            p.setups.push_back(two);
        });
        const auto bar = setupWorkholdingPose(chucked, chucked.project().setups.front());
        REQUIRE(bar);
        // The same way round: the bar's back end, still whole, is in the jaws. Flipped, its turned
        // front end is.
        ::ocam::test::edit(chucked).modify("flip", [&](Project& p) {
            Setup& two = p.setups.back();
            const Vec3 back = two.wcs.origin - 80.0 * two.wcs.zAxis;
            two.wcs.origin = back;
            two.wcs.zAxis = -two.wcs.zAxis;
        });
        const auto flipped = setupWorkholdingPose(chucked, chucked.project().setups.back());
        REQUIRE(flipped);
        CHECK(flipped->opening == Approx(fixtures::shaft::kMinorDiameter).margin(0.01));
        CHECK(bar->opening > flipped->opening + 5.0);
    }
}

TEST_CASE("grooves outside, in a bore and in a face", "[document][lathe][groove]") {
    using namespace fixtures::grooved;
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "grooved_project.ocam");
    const Setup& setup = doc.project().setups.front();
    SimulationOptions options;
    const SetupSimulation sim = simulateSetup(doc, setup.id, options, cancel, progress);
    REQUIRE(sim.operations.size() == 6);
    for (const auto& op : sim.operations) {
        INFO(op.name << ": " << op.error);
        CHECK(op.error.empty());
    }
    const auto feeds = [](const toolpath::Toolpath& tp) {
        std::vector<Vec3> ends;
        for (const auto& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Linear) {
                ends.push_back(m.end);
            }
        }
        return ends;
    };
    SECTION("each plunges to its floor, between its walls") {
        const auto outside = feeds(sim.operations[3].toolpath);
        REQUIRE_FALSE(outside.empty());
        for (const Vec3& e : outside) {
            CHECK(e.x() == Approx(kOutsideFloor / 2.0));
            CHECK(e.z() >= kOutsideLow - fixtures::grooved::kLength - 1e-9);
            CHECK(e.z() + 2.0 <= kOutsideHigh - fixtures::grooved::kLength + 1e-9);
        }
        const auto inside = feeds(sim.operations[4].toolpath);
        REQUIRE_FALSE(inside.empty());
        for (const Vec3& e : inside) {
            CHECK(e.x() == Approx(kInsideRoof / 2.0));
            CHECK(e.z() >= kInsideLow - fixtures::grooved::kLength - 1e-9);
            CHECK(e.z() + 2.0 <= kInsideHigh - fixtures::grooved::kLength + 1e-9);
        }
        CHECK(sim.operations[4].toolpath.tipQuadrant == 2);
        const auto face = feeds(sim.operations[5].toolpath);
        REQUIRE_FALSE(face.empty());
        for (const Vec3& e : face) {
            CHECK(e.z() == Approx(-kFaceDepth));
            CHECK(e.x() >= kFaceInner / 2.0 - 1e-9);
            CHECK(e.x() + 2.0 <= kFaceOuter / 2.0 + 1e-9);
        }
        CHECK(sim.operations[5].toolpath.tipQuadrant == 8);
    }
    SECTION("the part comes out to size, with nothing gouged") {
        REQUIRE(sim.comparison);
        CHECK_FALSE(sim.comparison->hasGouges());
        CHECK(sim.comparison->maxExcess < 0.5);
    }
    SECTION("each removes material") {
        for (std::size_t k = 3; k < 6; ++k) {
            CHECK(sim.operations[k].removedVolume > 10.0);
        }
    }
    SECTION("the tip of a face tool stands along Z, across its width") {
        const auto box = sim.operations[5].insert.bounds();
        CHECK(box.min.y() == Approx(0.0).margin(1e-6));
        CHECK(box.max.y() == Approx(2.0));
        CHECK(box.max.x() > 5.0);
    }
}

TEST_CASE("an inside groove needs a bore, and only a grooving insert cuts in a face",
          "[document][lathe][groove]") {
    using namespace fixtures::grooved;
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "grooved_project.ocam");
    // Grooving works on what the earlier operations left: nothing bores the bar first.
    ::ocam::test::edit(doc).modify("solid bar", [&](Project& p) {
        p.setups.front().stock.kind = StockKind::Cylinder;
        p.setups.front().operations[2].enabled = false;
    });
    const Setup& setup = doc.project().setups.front();
    CHECK_THROWS_WITH(generateToolpath(doc, setup, setup.operations[4], cancel, progress),
                      ContainsSubstring("needs a bore"));
    tooling::Tool insert = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
    CHECK_THROWS(tooling::turningShape(insert, tooling::TurningSide::Face));
}

TEST_CASE("roughing across Z and turning a Z range", "[document][lathe][range]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "ranges_project.ocam");
    const Uuid id = doc.project().setups.front().id;
    const auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(id);
    };
    const auto generate = [&](std::size_t k) {
        return generateToolpath(doc, setup(), setup().operations[k], cancel, progress);
    };
    SECTION("across: radial passes stepping back by the depth of cut, to the part and no further") {
        const toolpath::Toolpath tp = generate(1);
        std::vector<double> levels;
        Vec3 pos = tp.start;
        for (const auto& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Linear && m.feedClass == toolpath::FeedClass::Cut &&
                std::abs(m.end.z() - pos.z()) < 1e-9 && m.end.x() < pos.x()) {
                levels.push_back(m.end.z());
                CHECK(m.end.x() >= kEndDiameter / 2.0);
            }
            pos = m.end;
        }
        REQUIRE(levels.size() >= 12);
        for (std::size_t k = 1; k < levels.size(); ++k) {
            CHECK(levels[k] < levels[k - 1]);
            CHECK(levels[k - 1] - levels[k] <= 2.0 + 1e-9);
        }
    }
    SECTION("the moves stay within the range, and what lies behind it is left alone") {
        SimulationOptions options;
        const SetupSimulation sim = simulateSetup(doc, id, options, cancel, progress);
        REQUIRE(sim.operations.size() == 3);
        for (const auto& op : sim.operations) {
            INFO(op.name << ": " << op.error);
            CHECK(op.error.empty());
        }
        for (std::size_t k : {std::size_t{1}, std::size_t{2}}) {
            for (const auto& m : sim.operations[k].toolpath.moves) {
                if (m.kind == toolpath::MoveKind::Linear) {
                    CHECK(m.end.z() > -kEndLength - 1.0);
                }
            }
        }
        // The flange and the far end still stand at the bar's radius, the near end is finished.
        const auto& left = sim.operations.back().latheAfter->profile();
        geom2d::Aabb2 behind;
        for (const auto& r : geom2d::intersect(
                 left,
                 {{geom2d::Polyline::rectangle(Vec2(-kLength, 0.0), Vec2(-kEndLength - 2.0, 100.0)),
                   {}}},
                 {1e-3})) {
            behind.extend(r.bounds());
        }
        CHECK(behind.max.y() == Approx(kFlangeDiameter / 2.0 + 1.0).margin(1e-3));
        REQUIRE(sim.comparison);
        CHECK_FALSE(sim.comparison->hasGouges());
    }
    SECTION("a range behind stock that is still there is refused") {
        ::ocam::test::edit(doc).modify("behind the flange", [&](Project& p) {
            Operation& o = p.setups.front().operations[1];
            o.parameters["pattern"] = "along";
            o.parameters["z_front_offset"] = -kEndLength - kFlangeLength;
            o.parameters["z_back_offset"] = -kLength;
        });
        CHECK_THROWS_WITH(generate(1), ContainsSubstring("where the tool comes in"));
    }
    SECTION("nonsense is refused") {
        ::ocam::test::edit(doc).modify("backwards", [&](Project& p) {
            p.setups.front().operations[1].parameters["z_back_offset"] = 5.0;
        });
        CHECK_THROWS_WITH(generate(1), ContainsSubstring("must be in front of its back"));
    }
    SECTION("a change earlier reaches a ranged operation") {
        const std::string key = toolpathInputKey(doc, setup(), setup().operations[2]);
        ::ocam::test::edit(doc).modify("earlier", [&](Project& p) {
            p.setups.front().operations[1].presetOverrides.axialDepth = 1.0;
        });
        CHECK(toolpathInputKey(doc, setup(), setup().operations[2]) != key);
    }
}

TEST_CASE("back turning with a left-hand tool", "[document][lathe][backturn]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc =
        Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "backturn_project.ocam");
    const Uuid id = doc.project().setups.front().id;
    const auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(id);
    };
    const auto generate = [&](std::size_t k) {
        return generateToolpath(doc, setup(), setup().operations[k], cancel, progress);
    };
    SECTION("its passes run towards the front, from behind what they cut, up to the flange") {
        const toolpath::Toolpath tp = generate(3);
        CHECK(tp.tipQuadrant == 4);
        bool any = false;
        Vec3 pos = tp.start;
        for (const auto& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Linear && m.feedClass == toolpath::FeedClass::Cut &&
                std::abs(m.end.x() - pos.x()) < 1e-9) {
                any = true;
                CHECK(m.end.z() > pos.z());
                CHECK(m.end.z() <= -kEndLength - kFlangeLength + 1e-6);
            }
            pos = m.end;
        }
        CHECK(any);
    }
    SECTION("the part comes out to size on both sides of the flange, nothing gouged") {
        SimulationOptions options;
        const SetupSimulation sim = simulateSetup(doc, id, options, cancel, progress);
        for (const auto& op : sim.operations) {
            INFO(op.name << ": " << op.error);
            CHECK(op.error.empty());
        }
        REQUIRE(sim.comparison);
        CHECK_FALSE(sim.comparison->hasGouges());
        // The left-hand tool cuts with its mirrored outline, its body towards the front.
        CHECK(sim.operations[3].insert.bounds().max.x() <= 1e-9);
        CHECK(sim.operations[1].insert.bounds().min.x() >= -1e-9);
        // Everything but the flange's skin (it has no operation here) is off.
        CHECK(sim.operations.back().latheAfter->volume() ==
              Approx(kVolume + std::numbers::pi * 0.25 *
                                   ((kFlangeDiameter + 2.0) * (kFlangeDiameter + 2.0) -
                                    kFlangeDiameter * kFlangeDiameter) *
                                   kFlangeLength)
                  .epsilon(0.02));
    }
    SECTION("the hand and the direction have to agree") {
        ::ocam::test::edit(doc).modify("right away", [&](Project& p) {
            Operation& o = p.setups.front().operations[3];
            o.toolId = p.tools.tools[0].id;
            o.presetId = p.tools.tools[0].presets.front().id;
        });
        CHECK_THROWS_WITH(generate(3), ContainsSubstring("is right-hand"));
        ::ocam::test::edit(doc).modify("left towards", [&](Project& p) {
            Operation& o = p.setups.front().operations[1];
            o.toolId = p.tools.tools[1].id;
            o.presetId = p.tools.tools[1].presets.front().id;
        });
        CHECK_THROWS_WITH(generate(1), ContainsSubstring("is left-hand"));
    }
    SECTION("an ISO left-hand holder and its insert run the same way") {
        tooling::Holder holder =
            tooling::makeTurningHolder(*tooling::parseDesignation("PCLNL 2525M 12"));
        ::ocam::test::edit(doc).modify("holder", [&](Project& p) {
            tooling::fitToHolder(p.tools.tools[1], holder);
            p.tools.tools[1].holderId = holder.id;
            p.tools.holders = {holder};
        });
        CHECK_NOTHROW(generate(4));
    }
    SECTION("from behind with stock still there, it is refused") {
        ::ocam::test::edit(doc).modify("deeper", [&](Project& p) {
            p.setups.front().operations[3].parameters["z_back_offset"] = -kLength + 10.0;
        });
        CHECK_THROWS_WITH(generate(3), ContainsSubstring("where the tool comes in"));
    }
}

TEST_CASE("nose compensation in the control", "[document][lathe][noseComp]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "ranges_project.ocam");
    const Uuid id = doc.project().setups.front().id;
    const auto finish = [&]() -> const Operation& {
        return doc.project().findSetup(id)->operations[2];
    };
    ::ocam::test::edit(doc).modify("in control", [&](Project& p) {
        p.setups.front().operations[2].parameters["compensation"] = "control";
    });
    const Setup& setup = *doc.project().findSetup(id);
    const toolpath::Toolpath tp = generateToolpath(doc, setup, finish(), cancel, progress);
    SECTION("the program is the profile, on its way in across the radius") {
        CHECK(tp.compensation == toolpath::Compensation::Right);
        // Along the near end it runs on the part's own radius.
        bool along = false;
        Vec3 pos = tp.start;
        for (const auto& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Linear && m.feedClass == toolpath::FeedClass::Cut &&
                std::abs(m.end.x() - pos.x()) < 1e-9 && pos.z() - m.end.z() > 5.0) {
                along = true;
                CHECK(m.end.x() == Approx(kEndDiameter / 2.0).margin(1e-6));
            }
            pos = m.end;
        }
        CHECK(along);
        const auto lead = std::find_if(tp.moves.begin(), tp.moves.end(), [](const auto& m) {
            return m.feedClass == toolpath::FeedClass::LeadIn;
        });
        REQUIRE(lead != tp.moves.end());
        REQUIRE(lead != tp.moves.begin());
        CHECK(std::abs(lead->end.x() - std::prev(lead)->end.x()) > 0.1);
    }
    SECTION("it posts G42 and G40, says what the offset page holds, and verifies") {
        const machine::Machine& machine = machineFor(doc.project(), setup);
        const PostOutput out =
            postSetup(doc, id, machine, defaultPostFor(machine), cancel, progress);
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        INFO(out.gcode);
        CHECK_THAT(out.gcode, ContainsSubstring("G42"));
        CHECK_THAT(out.gcode, ContainsSubstring("G40"));
        CHECK_THAT(out.gcode, ContainsSubstring("TIP 3"));
        post::BackplotOptions options = out.backplot.value();
        options.lathe = true;
        options.machine = &machine;
        const post::BackplotResult plotted = post::backplot(out.gcode, options);
        CHECK(post::compareBackplot(out.toolpaths, plotted.path, 1.5e-3, nullptr, false)
                  .value_or("") == "");
    }
    SECTION("the simulation cuts as the control will, the nose offset") {
        SimulationOptions options;
        const SetupSimulation sim = simulateSetup(doc, id, options, cancel, progress);
        for (const auto& op : sim.operations) {
            INFO(op.name << ": " << op.error);
            CHECK(op.error.empty());
        }
        REQUIRE(sim.comparison);
        CHECK_FALSE(sim.comparison->hasGouges());
    }
    SECTION("a spring pass posts and simulates the same pass twice (#607)") {
        using toolpath::Move;
        const auto cutting = [&](const toolpath::Toolpath& path) {
            std::vector<Vec3> ends;
            for (const Move& m : path.moves) {
                if (m.kind != toolpath::MoveKind::Rapid) {
                    ends.push_back(m.end);
                }
            }
            return ends;
        };
        const auto paths = [&] {
            const Setup& at = *doc.project().findSetup(id);
            const auto program = generateToolpath(doc, at, finish(), cancel, progress);
            return std::pair(cutting(program),
                             cutting(latheCutPath(doc, at, finish(), program, cancel, progress)));
        };
        auto [program, cut] = paths();
        ::ocam::test::edit(doc).modify("spring pass", [&](Project& p) {
            p.setups.front().operations[2].parameters["spring_pass"] = true;
        });
        const auto [program2, cut2] = paths();
        for (std::vector<Vec3>* once : {&program, &cut}) {
            const std::vector<Vec3> pass = *once;
            once->insert(once->end(), pass.begin(), pass.end());
        }
        CHECK(program2 == program);
        CHECK(cut2 == cut);

        const machine::Machine& machine = machineFor(doc.project(), setup);
        const PostOutput out =
            postSetup(doc, id, machine, defaultPostFor(machine), cancel, progress);
        REQUIRE(out.ok());
        INFO(out.gcode);
        // From G42 up to G40, without the line numbers.
        std::vector<std::string> passes;
        std::istringstream lines(out.gcode);
        bool on = false;
        for (std::string line; std::getline(lines, line);) {
            if (line.starts_with("N") && line.find(' ') != std::string::npos) {
                line.erase(0, line.find(' ') + 1);
            }
            if (line.find("G42") != std::string::npos) {
                CHECK_FALSE(on);
                on = true;
                passes.emplace_back();
            }
            if (on) {
                passes.back() += line + "\n";
            }
            on = on && line.find("G40") == std::string::npos;
        }
        CHECK_FALSE(on);
        REQUIRE(passes.size() == 2);
        CHECK(passes[0] == passes[1]);
        const SetupSimulation sim = simulateSetup(doc, id, {}, cancel, progress);
        REQUIRE(sim.comparison);
        CHECK_FALSE(sim.comparison->hasGouges());
    }
    SECTION("from a limited Z too, what refuses its cut is not passed over") {
        ::ocam::test::edit(doc).modify("range", [&](Project& p) {
            p.setups.front().operations[2].parameters.update(
                Json{{"z_front_from", "value"}, {"z_front_offset", 0.0}});
        });
        const toolpath::Toolpath limited =
            generateToolpath(doc, *doc.project().findSetup(id), finish(), cancel, progress);
        CHECK_NOTHROW(
            latheCutPath(doc, *doc.project().findSetup(id), finish(), limited, cancel, progress));
        ::ocam::test::edit(doc).modify("a left-hand tool of its own", [&](Project& p) {
            tooling::Tool left = p.tools.tools[0];
            left.id = Uuid::generate();
            left.number = 9;
            left.insert.hand = "L";
            p.tools.tools.push_back(left);
            p.setups.front().operations[2].toolId = left.id;
        });
        CHECK_THROWS_WITH(
            latheCutPath(doc, *doc.project().findSetup(id), finish(), limited, cancel, progress),
            ContainsSubstring("left-hand"));
    }
    SECTION("the tool's tip orientation has to fit the cut") {
        ::ocam::test::edit(doc).modify(
            "tip", [&](Project& p) { p.tools.tools[0].insert.orientation = 2; });
        CHECK_THROWS_WITH(
            generateToolpath(doc, *doc.project().findSetup(id), finish(), cancel, progress),
            ContainsSubstring("tip orientation 3"));
    }
}

namespace {

/// What the control makes of the posted finish `name`: the nose's centre [Z, radius] at the end of
/// every compensated block, and the block's feed points it goes by. Its own reading of the program:
/// G41/G42 comes on square to the next block, an inside corner stops where both offset lines cross,
/// an outside one is rolled round, and G40 takes the offset off. A last block too short for the
/// nose to come off the lead-out is passed over, as a control looking ahead does.
struct PostedNose {
    Vec2 from = Vec2::Zero(); ///< Programmed, before compensation comes on.
    std::vector<Vec2> centre;
    std::vector<Vec2> blocks;
    std::optional<Vec2> off; ///< The tip at the end of a lead-out along which it goes off.
};
PostedNose postedNose(const std::string& gcode, const std::string& name, double nose) {
    PostedNose out;
    std::istringstream lines(gcode.substr(gcode.find("(" + name + ")")));
    Vec2 at = Vec2::Zero();
    double side = 0.0; // of travel: 1 left, -1 right
    bool goesOff = false;
    for (std::string line; std::getline(lines, line);) {
        if (line.find('(') != std::string::npos) {
            continue;
        }
        std::istringstream words(line);
        Vec2 to = at;
        for (std::string w; words >> w;) {
            if (w == "G41" || w == "G42") {
                side = w == "G41" ? 1.0 : -1.0;
                out.from = at;
            } else if (w == "G40" && side != 0.0) {
                side = 0.0;
                goesOff = line.find("G0 ") == std::string::npos;
                lines.setstate(std::ios::eofbit);
            } else if (w.front() == 'X') {
                to.y() = std::stod(w.substr(1)) / 2.0;
            } else if (w.front() == 'Z') {
                to.x() = std::stod(w.substr(1));
            }
        }
        if (side != 0.0 && (to - at).norm() > 1e-9) {
            out.blocks.push_back(to);
            out.centre.push_back(Vec2(side, 0.0)); // the side, until the next block is known
        }
        at = to;
    }
    if (goesOff) {
        out.off = at;
    }
    REQUIRE(out.blocks.size() >= (out.off ? 2 : 3));
    side = out.centre.front().x();
    out.centre.clear();
    const auto off = [&](std::size_t i) { // square to block i, on the tool's side
        const Vec2 d = (out.blocks[i] - (i ? out.blocks[i - 1] : out.from)).normalized();
        return Vec2(side * nose * Vec2(-d.y(), d.x()));
    };
    const std::size_t n = out.blocks.size();
    if (!out.off && n > 3 && (out.blocks[n - 2] - out.blocks[n - 3]).norm() < nose - 1e-3) {
        // On along the block before it, up to the lead-out.
        const Vec2 p = out.blocks[n - 3];
        const Vec2 d = (p - out.blocks[n - 4]).normalized();
        out.blocks[n - 3] = p + (out.blocks[n - 2].x() - p.x()) / d.x() * d;
        out.blocks.erase(out.blocks.begin() + static_cast<std::ptrdiff_t>(n - 2));
    }
    for (std::size_t i = 0; i < out.blocks.size(); ++i) {
        const Vec2& p = out.blocks[i];
        if (i + 1 == out.blocks.size()) {
            out.centre.push_back(p + off(i));
            break;
        }
        const Vec2 b = off(i + 1);
        if (i == 0) {
            out.centre.push_back(p + b);
            continue;
        }
        const Vec2 a = off(i);
        const double turn = std::atan2(a.x() * b.y() - a.y() * b.x(), a.dot(b));
        if (side * turn > 0.0) {
            out.centre.push_back(p + (a + b) / (1.0 + a.dot(b) / (nose * nose)));
        } else {
            for (int k = 0; k <= 20; ++k) {
                out.centre.push_back(p + Eigen::Rotation2Dd(turn * k / 20.0) * a);
            }
        }
    }
    return out;
}

/// Checks that the last operation, posted as `posted`, starts with its nose's centre at Z
/// `startsAt`, and that the simulation cuts as the posted program does. `after`: the stock it
/// leaves.
PostedNose checkSimulatedAsPosted(const Document& doc, const std::string& posted, double radius,
                                  std::optional<double> startsAt, geom2d::Regions* after = nullptr,
                                  double alike = 3e-4) {
    CancelToken cancel;
    NullProgress progress;
    const Setup& setup = doc.project().setups.front();
    const machine::Machine& machine = machineFor(doc.project(), setup);
    const PostOutput out =
        postSetup(doc, setup.id, machine, defaultPostFor(machine), cancel, progress);
    INFO((out.errors.empty() ? std::string() : out.errors.front()));
    REQUIRE(out.ok());
    INFO(out.gcode);
    const std::string on = out.gcode.substr(out.gcode.find("nose radius") == std::string::npos
                                                ? out.gcode.find("NOSE RADIUS")
                                                : out.gcode.find("nose radius"));
    const std::size_t offAt = on.find("G40");
    REQUIRE(offAt != std::string::npos);
    CHECK(on.find("G40", offAt + 1) == std::string::npos); // once, for each pass
    const PostedNose nose = postedNose(out.gcode, posted, radius);
    if (startsAt) {
        CHECK(nose.centre.front().x() == Approx(*startsAt).margin(1e-3));
    }

    const SetupSimulation sim = simulateSetup(doc, setup.id, {}, cancel, progress);
    REQUIRE_FALSE(sim.operations.empty());
    const auto& op = sim.operations.back();
    INFO(op.error);
    REQUIRE(op.error.empty());
    // The tip a turning toolpath holds, from the nose's centre.
    const int q = op.toolpath.tipQuadrant;
    const Vec2 tip(q == 1 || q == 4 ? -radius : radius, q == 1 || q == 2 ? -radius : radius);
    toolpath::Toolpath byControl = op.toolpath;
    byControl.moves.clear();
    const auto go = [&](const Vec2& to, toolpath::MoveKind kind) {
        toolpath::Move m;
        m.kind = kind;
        m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                        : toolpath::FeedClass::Cut;
        m.end = Vec3(to.y(), 0.0, to.x());
        byControl.moves.push_back(m);
    };
    for (const toolpath::Move& m : op.toolpath.moves) { // in to where it comes on
        if (m.kind != toolpath::MoveKind::Rapid) {
            break;
        }
        go(Vec2(m.end.z(), m.end.x()), m.kind);
    }
    REQUIRE_FALSE(byControl.moves.empty());
    if (startsAt) {
        CHECK(byControl.moves.back().end.z() == Approx(nose.from.x()).margin(1e-3));
        CHECK(byControl.moves.back().end.x() == Approx(nose.from.y()).margin(1e-3));
    } else {
        go(nose.from, toolpath::MoveKind::Rapid); // the program's own, in front of the part
    }
    for (const Vec2& c : nose.centre) {
        go(c - tip, toolpath::MoveKind::Linear);
    }
    if (nose.off) {
        go(*nose.off, toolpath::MoveKind::Linear);
    }
    const auto cut = std::ranges::find_if(op.toolpath.moves, [](const toolpath::Move& m) {
        return m.feedClass == toolpath::FeedClass::Cut;
    });
    REQUIRE(cut != op.toolpath.moves.begin());
    REQUIRE(cut != op.toolpath.moves.end());
    if (startsAt) {
        CHECK(std::prev(cut)->end.z() + tip.x() == Approx(*startsAt).margin(5e-3));
    }

    REQUIRE(op.latheAfter);
    sim::LatheStock expected(latheGeometry(doc, setup, cancel).stock);
    if (sim.operations.size() > 1) {
        REQUIRE(sim.operations[sim.operations.size() - 2].latheAfter);
        expected = *sim.operations[sim.operations.size() - 2].latheAfter;
    }
    sim::simulateTurning(expected, op.insert, byControl, 0, std::numeric_limits<std::size_t>::max(),
                         &cancel);
    // Where the nose does not fit, the simulation has the path in the computer (DL-0051).
    CHECK(op.latheAfter->volume() == Approx(expected.volume()).epsilon(startsAt ? 1e-4 : alike));
    if (after) {
        *after = op.latheAfter->profile();
    }
    return nose;
}

} // namespace

TEST_CASE("a finish compensated in the control leaves the stock its program does (#449)",
          "[document][lathe][noseComp][heights]") {
    struct Case {
        const char* what;
        const char* project;
        std::vector<std::string> before; // left in front of it, down to size
        const char* finish;
        const char* posted; // its name in the program
        double front, back;
        double startsAt; // the nose's centre at the start of the pass
        double endsAt;   // and at its end
    };
    // The nose's centre starts a nose radius (0.4 mm) in front of the Z the pass starts from. At
    // its other end the lead-out is still compensated, an inside corner: the nose stays off that Z.
    const auto [what, project, before, name, posted, front, back, startsAt, endsAt] = GENERATE(
        Case{
            "outside", "shaft_project.ocam", {"Rough"}, "Finish", "FINISH", -40, -60, -39.6, -59.6},
        Case{"outside, close to a shoulder",
             "shaft_project.ocam",
             {"Rough"},
             "Finish",
             "FINISH",
             -29.75,
             -60,
             -29.35,
             -59.6},
        Case{"inside",
             "bored_project.ocam",
             {"Drill", "Rough inside"},
             "Finish inside",
             "FINISH INSIDE",
             -10,
             -30,
             -9.6,
             -29.6},
        Case{"away from the chuck",
             "backturn_project.ocam",
             {"Rough front", "Rough back"},
             "Finish back",
             "FINISH BACK",
             -40,
             -50,
             -50.4,
             -40.4},
        Case{"away from the chuck, close to a shoulder",
             "backturn_project.ocam",
             {"Rough front", "Rough back"},
             "Finish back",
             "FINISH BACK",
             -27,
             -35.25,
             -35.65,
             -27.4});
    INFO(what);
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / project);
    ::ocam::test::edit(doc).modify("in control", [&](Project& p) {
        Setup& s = p.setups.front();
        std::erase_if(s.operations, [&](const Operation& o) {
            return o.name != name && std::ranges::find(before, o.name) == before.end();
        });
        s.stock.offsetTop = 0.0;
        // Finished in the computer first, a hair under size: a pass may start where nothing sticks
        // out in front of it.
        Operation first = s.operations.back();
        first.id = Uuid::generate();
        first.name = "First";
        first.parameters["stock_to_leave_x"] = -0.04;
        first.parameters["stock_to_leave_z"] = -0.02;
        tooling::Tool small = *p.tools.findTool(*first.toolId);
        small.id = Uuid::generate();
        small.number = 9;
        small.insert.noseRadius = 0.2; // closer into a shoulder's foot than the finish gets
        first.toolId = small.id;
        p.tools.tools.push_back(small);
        s.operations.insert(s.operations.end() - 1, first);
        Operation& o = s.operations.back();
        o.parameters.update(Json{{"compensation", "control"},
                                 {"z_front_from", "value"},
                                 {"z_front_offset", front},
                                 {"z_back_from", "value"},
                                 {"z_back_offset", back}});
        p.tools.findTool(*o.toolId)->insert.orientation =
            o.parameters.value("direction", "") == "away_from_chuck" ? 4
            : o.parameters.value("side", "") == "inside"             ? 2
                                                                     : 3;
    });
    constexpr double kNose = 0.4;
    const PostedNose nose = checkSimulatedAsPosted(doc, posted, kNose, startsAt);
    CHECK(nose.centre[nose.centre.size() - 2].x() == Approx(endsAt).margin(1e-3));
}

TEST_CASE("a finish compensated in the control starts a nose radius in front of its Z (#577)",
          "[document][lathe][noseComp][heights]") {
    using Points = std::vector<Vec2>; // (Z, radius)
    struct Case {
        const char* what;
        Points surface; // turned, from the front back
        bool inside, away;
        double from, to; // the Z it starts from, and the other end
        double touches;  // a Z of the surface, by the start, that it has to cut
        Json more = Json::object();
        const char* insert = "C";
    };
    const auto round = [](Points before, const Vec2& centre, double radius, double from, double to,
                          const Points& after) {
        for (int k = 0; k <= 30; ++k) {
            const double a = degToRad(from + (to - from) * k / 30.0);
            before.push_back(centre + radius * Vec2(std::cos(a), std::sin(a)));
        }
        before.insert(before.end(), after.begin(), after.end());
        return before;
    };
    const Points shoulder{{0, 10}, {-20, 10}, {-20, 15}, {-40, 15}};
    const Points step{{0, 12}, {-20, 12}, {-20, 8}, {-40, 8}}; // in a bore
    const Points behind{{0, 15}, {-20, 15}, {-20, 10}, {-40, 10}};
    const Points relief{{0, 8}, {-20, 8}, {-20, 12}, {-40, 12}}; // in a bore
    const Points between{{0, 11}, {-11, 11}, {-11, 10}, {-40, 10}};
    const Points taper{{0, 10}, {-10, 15}, {-40, 15}};
    const Points chamfer{{0, 13}, {-2, 15}, {-40, 15}};
    const Points nose = round({}, {-5, 10}, 5.0, 0.0, 90.0, {{-40, 15}});
    const Points fillet = round({{0, 10}}, {-17, 13}, 3.0, 270.0, 180.0, {{-20, 15}, {-40, 15}});
    const auto [what, surface, inside, away, from, to, touches, more, insert] = GENERATE_REF(
        values<Case>({{"at a shoulder", shoulder, false, false, -20, -30, -19.2},
                      {"0.3 mm from a shoulder", shoulder, false, false, -19.7, -30, -19.1},
                      {"a nose radius from a shoulder", shoulder, false, false, -19.2, -30, -19.1},
                      {"just behind a shoulder's edge", shoulder, false, false, -20.3, -30, -20.3},
                      {"in a bore, at a shoulder", step, true, false, -20, -30, -19.2},
                      {"in a bore, 0.3 mm from it", step, true, false, -19.7, -30, -19.1},
                      {"in a bore, a nose radius from it", step, true, false, -19.2, -30, -19.1},
                      {"away, at a shoulder", behind, false, true, -20, -10, -20.8},
                      {"away, 0.3 mm from it", behind, false, true, -20.3, -10, -20.9},
                      {"away, a nose radius from it", behind, false, true, -20.8, -10, -20.9},
                      {"away in a bore, at a shoulder", relief, true, true, -20, -10, -20.8},
                      {"away in a bore, 0.3 mm from it", relief, true, true, -20.3, -10, -20.9},
                      {"at the front end", shoulder, false, false, 0, -10, 0},
                      {"0.3 mm behind the front end", shoulder, false, false, -0.3, -10, -0.3},
                      {"at the front end, a chamfer", chamfer, false, false, 0, -10, 0},
                      {"0.3 mm along the chamfer", chamfer, false, false, -0.3, -10, -0.3},
                      {"on a taper", taper, false, false, -4, -20, -4},
                      {"just behind a taper", taper, false, false, -10.3, -20, -10.3},
                      {"on a round", nose, false, false, -2, -20, -2},
                      {"on a fillet", fillet, false, false, -18, -30, -18},
                      // Fed in from further off: still in one move, square to the pass.
                      {"at a shoulder, fed from a diameter", shoulder, false, false, -20, -30,
                       -19.2, Json{{"feed_from", "value"}, {"feed_offset", 31.0}}},
                      {"at a shoulder, up to a limit", shoulder, false, false, -20, -30, -19.2,
                       Json{{"outer_from", "value"}, {"outer_offset", 30.1}}},
                      {"at a shoulder, up to a limit, fed from a diameter", shoulder, false, false,
                       -20, -30, -19.2,
                       Json{{"outer_from", "value"},
                            {"outer_offset", 30.1},
                            {"feed_from", "value"},
                            {"feed_offset", 31.0}}},
                      {"a shoulder close in front", between, false, false, -12.3, -20, -12.3,
                       Json::object(), "V"}}));
    INFO(what);
    constexpr double kNose = 0.8;
    constexpr double kUnder = 0.02; // the stock, a hair under size: nothing is in the way
    const auto solid = [&](double under) {
        Points outline = surface;
        const double other = inside ? 20.0 : 0.0;
        for (Vec2& q : outline) {
            q.y() += inside ? under : -under;
        }
        outline.insert(outline.begin(), Vec2(surface.front().x(), other));
        outline.emplace_back(surface.back().x(), other);
        return cad::revolvedAboutZ(outline);
    };
    Document doc;
    const Uuid part = ::ocam::test::edit(doc).addImportedModel(test::imported("part", solid(0.0)));
    const Uuid stock =
        ::ocam::test::edit(doc).addImportedModel(test::imported("stock", solid(kUnder)));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    ::ocam::test::edit(doc).modify("finish", [&](Project& p) {
        Setup& s = *p.findSetup(setupId);
        s.machine = "generic-2axis-lathe";
        s.originFrom.reset();
        s.wcs = Frame{};
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stock;
        tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        turn.insert.noseRadius = kNose;
        turn.insert.shape = insert;
        turn.insert.hand = away ? "L" : "R";
        turn.insert.orientation = away ? (inside ? 1 : 4) : (inside ? 2 : 3);
        Operation o;
        o.name = "Finish";
        o.type = "turn_finish";
        o.toolId = turn.id;
        o.presetId = turn.presets.front().id;
        o.parameters = Json{{"compensation", "control"}, {"side", inside ? "inside" : "outside"},
                            {"z_front_from", "value"},   {"z_front_offset", away ? to : from},
                            {"z_back_from", "value"},    {"z_back_offset", away ? from : to}};
        if (away) {
            o.parameters["direction"] = "away_from_chuck";
        }
        o.parameters.update(more);
        o.heights = defaultHeights(o);
        s.operations = {o};
        p.tools.tools = {turn};
    });
    const PostedNose path =
        checkSimulatedAsPosted(doc, "FINISH", kNose, from + (away ? -kNose : kNose));
    // How far the nose's centre keeps from the surface, and from the point it has to cut.
    const auto distance = [](const Vec2& q, const Vec2& a, const Vec2& b) {
        const double t = std::clamp((q - a).dot(b - a) / (b - a).squaredNorm(), 0.0, 1.0);
        return (q - a - t * (b - a)).norm();
    };
    Vec2 cut(touches, 0.0);
    for (std::size_t k = 0; k + 1 < surface.size(); ++k) {
        const Vec2 &a = surface[k], &b = surface[k + 1];
        if (cut.y() == 0.0 && a.x() > b.x() && touches <= a.x() && touches >= b.x()) {
            cut.y() = a.y() + (b.y() - a.y()) * (touches - a.x()) / (b.x() - a.x());
        }
    }
    double nearest = std::numeric_limits<double>::infinity(), toCut = nearest;
    for (std::size_t i = 0; i + 1 < path.centre.size(); ++i) {
        for (int k = 0; k <= 200; ++k) {
            const Vec2 c = path.centre[i] + k / 200.0 * (path.centre[i + 1] - path.centre[i]);
            toCut = std::min(toCut, (c - cut).norm());
            for (std::size_t n = 0; n + 1 < surface.size(); ++n) {
                nearest = std::min(nearest, distance(c, surface[n], surface[n + 1]));
            }
        }
    }
    CHECK(nearest > kNose - 2e-3);
    CHECK(toCut < kNose + 2e-3);
}

TEST_CASE("a finish compensated in the control leaves a ramp at the back end (#576)",
          "[document][lathe][noseComp]") {
    constexpr double kNose = 0.8;
    constexpr double kOver = 0.5; // the stock, over the part's radius
    const bool inside = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    const double past = GENERATE(0.0, 0.4, 0.8, 1.2);
    const double bar = GENERATE(0.0, 5.0); // left behind the part
    INFO((inside ? "in a bore" : "outside")
         << (away ? ", away" : "") << ", " << past << " past the end, " << bar << " of bar");
    // A plain length: the end the pass runs to is at `end`, `back` further on.
    constexpr double kRadius = 15.0;
    const double end = away ? 0.0 : -40.0;
    const double back = away ? 1.0 : -1.0;
    const auto solid = [&](double radius, double front, double rear) {
        const double other = inside ? 20.0 : 0.0;
        return cad::revolvedAboutZ(
            std::vector<Vec2>{{front, other}, {front, radius}, {rear, radius}, {rear, other}});
    };
    Document doc;
    const Uuid part =
        ::ocam::test::edit(doc).addImportedModel(test::imported("part", solid(kRadius, 0, -40)));
    const Uuid stock = ::ocam::test::edit(doc).addImportedModel(
        test::imported("stock", solid(kRadius + (inside ? -kOver : kOver), away ? bar : 0.0,
                                      away ? -40.0 : -40.0 - bar)));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    ::ocam::test::edit(doc).modify("finish", [&](Project& p) {
        Setup& s = *p.findSetup(setupId);
        s.machine = "generic-2axis-lathe";
        s.originFrom.reset();
        s.wcs = Frame{};
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stock;
        tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        turn.insert.noseRadius = kNose;
        turn.insert.hand = away ? "L" : "R";
        turn.insert.orientation = away ? (inside ? 1 : 4) : (inside ? 2 : 3);
        Operation o;
        o.name = "Finish";
        o.type = "turn_finish";
        o.toolId = turn.id;
        o.presetId = turn.presets.front().id;
        o.parameters = Json{{"compensation", "control"},
                            {"side", inside ? "inside" : "outside"},
                            {"back_limit", past}};
        if (away) {
            o.parameters["direction"] = "away_from_chuck";
        }
        o.heights = defaultHeights(o);
        s.operations = {o};
        p.tools.tools = {turn};
    });
    geom2d::Regions left;
    checkSimulatedAsPosted(doc, "FINISH", kNose, std::nullopt, &left);
    // What stays over the part's radius `before` its end: the nose's shape, from its lowest on.
    const auto over = [&](double before) {
        const double z = end - back * before;
        const geom2d::Regions slice = geom2d::intersect(
            left, {{geom2d::Polyline::rectangle(Vec2(z - 1e-3, 0.0), Vec2(z + 1e-3, 30.0)), {}}},
            {1e-4});
        REQUIRE_FALSE(slice.empty());
        const geom2d::Aabb2 at = slice.front().outer.bounds();
        return inside ? kRadius - at.min.y() : at.max.y() - kRadius;
    };
    for (const double before : {0.01, 0.2, 0.5, 1.0}) {
        INFO(before);
        const double in = std::max(0.0, kNose - past - before); // past the nose's lowest
        const double ramp = kNose - std::sqrt(kNose * kNose - in * in);
        CHECK(over(before) == Approx(std::min(ramp, kOver)).margin(0.02));
    }
}

TEST_CASE("a finish compensated in the control leaves a ramp at a diameter limit (#576)",
          "[document][lathe][noseComp]") {
    constexpr double kNose = 0.8;
    constexpr double kOver = 0.3; // the stock, over the part's radius
    constexpr double kRadius = 15.0;
    const bool inside = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    INFO((inside ? "in a bore" : "outside") << (away ? ", away" : ""));
    // The pass runs along the limit's diameter to Z-20, where the part drops away from the tool.
    const auto solid = [&](double over) {
        const double at = kRadius + (inside ? -over : over);
        const double off = at + (inside ? 5.0 : -5.0);
        const double other = inside ? 25.0 : 0.0;
        const double front = away ? off : at;
        const double rear = away ? at : off;
        return cad::revolvedAboutZ(std::vector<Vec2>{
            {0, other}, {0, front}, {-20, front}, {-20, rear}, {-40, rear}, {-40, other}});
    };
    Document doc;
    const Uuid part = ::ocam::test::edit(doc).addImportedModel(test::imported("part", solid(0.0)));
    const Uuid stock =
        ::ocam::test::edit(doc).addImportedModel(test::imported("stock", solid(kOver)));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    ::ocam::test::edit(doc).modify("finish", [&](Project& p) {
        Setup& s = *p.findSetup(setupId);
        s.machine = "generic-2axis-lathe";
        s.originFrom.reset();
        s.wcs = Frame{};
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stock;
        tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        turn.insert.noseRadius = kNose;
        turn.insert.shape = "V";
        turn.insert.hand = away ? "L" : "R";
        turn.insert.orientation = away ? (inside ? 1 : 4) : (inside ? 2 : 3);
        Operation o;
        o.name = "Finish";
        o.type = "turn_finish";
        o.toolId = turn.id;
        o.presetId = turn.presets.front().id;
        const std::string limit = inside ? "outer" : "inner";
        o.parameters = Json{{"compensation", "control"},
                            {"side", inside ? "inside" : "outside"},
                            {limit + "_from", "value"},
                            {limit + "_offset", 2.0 * kRadius}};
        if (away) {
            o.parameters["direction"] = "away_from_chuck";
        }
        o.heights = defaultHeights(o);
        s.operations = {o};
        p.tools.tools = {turn};
    });
    geom2d::Regions left;
    const PostedNose nose = checkSimulatedAsPosted(doc, "FINISH", kNose, std::nullopt, &left);
    CHECK(nose.centre.back().x() == Approx(-20.0 + (away ? -kNose : kNose)).margin(1e-3));
    // What stays over the part's radius `before` the drop.
    for (const double before : {0.05, 0.2, 0.5, 1.0}) {
        INFO(before);
        const double z = -20.0 + (away ? -before : before);
        const geom2d::Regions slice = geom2d::intersect(
            left, {{geom2d::Polyline::rectangle(Vec2(z - 1e-3, 0.0), Vec2(z + 1e-3, 30.0)), {}}},
            {1e-4});
        REQUIRE_FALSE(slice.empty());
        const geom2d::Aabb2 at = slice.front().outer.bounds();
        const double in = std::max(0.0, kNose - before); // past the nose's lowest
        const double ramp = kNose - std::sqrt(kNose * kNose - in * in);
        CHECK((inside ? kRadius - at.min.y() : at.max.y() - kRadius) ==
              Approx(std::min(ramp, kOver)).margin(0.02));
    }
}

TEST_CASE("a finish compensated in the control follows only what the nose reaches (#585)",
          "[document][lathe][noseComp]") {
    using Points = std::vector<Vec2>; // (along the pass, height over the start's)
    constexpr double kNose = 0.8;
    constexpr double kUnder = 0.02; // the stock, a hair under size: nothing is in the way
    struct Case {
        const char* what;
        Points surface;
        const char* insert = "C";
        bool fits = false;      ///< The program is the surface, point for point.
        std::size_t blocks = 0; ///< Or has so many blocks, the lead-out included.
        bool level = false;     ///< Its steps are too small to follow: the pass is straight.
    };
    const auto fillet = [](double radius) {
        Points out{{0, 0}};
        for (int k = 0; k <= 20; ++k) {
            const double a = degToRad(90.0 * k / 20.0);
            out.emplace_back(15.0 - radius + radius * std::sin(a), radius - radius * std::cos(a));
        }
        out.emplace_back(15.0, 3.0);
        out.emplace_back(30.0, 3.0);
        return out;
    };
    const auto groove = [](double width) {
        return Points{{0, 0}, {12, 0}, {12, -2}, {12 + width, -2}, {12 + width, 0}, {30, 0}};
    };
    const bool inside = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    // In radius and along Z; the second by more than the nose radius.
    const auto [across, leave] = GENERATE(values<std::pair<double, double>>(
        {{0.0, 0.0}, {-0.3, -0.3}, {-0.95, -0.95}, {-0.5, -0.1}, {-0.2, -0.9}, {-0.5, 0.0}}));
    const double next = 13.4 - 2.0 * leave; // the ridge to the second groove, there still
    const auto [what, shape, insert, fits, blocks, level] = GENERATE_REF(values<Case>({
        {"a square shoulder", {{0, 0}, {15, 0}, {15, 3}, {30, 3}}, "C", true},
        {"a shoulder just over the nose", {{0, 0}, {15, 0}, {15, 0.82}, {30, 0.82}}, "C", true},
        {"a taper into a shoulder", {{0, 0}, {5, 0}, {15, 2}, {15, 5}, {30, 5}}, "C", true},
        {"a 4 mm groove, V insert", groove(4), "V", false, 7},
        {"a 0.3 mm fillet", fillet(0.3)},
        {"a 0.75 mm fillet", fillet(0.75)},
        {"a 0.82 mm fillet, just reached", fillet(0.82)},
        {"a 1 mm groove", groove(1)},
        {"a 1.55 mm groove", groove(1.55)},
        {"a 3 mm groove", groove(3)},
        {"a 1 mm groove, V insert", groove(1), "V"},
        {"a 3 mm groove, V insert", groove(3), "V"},
        {"two 1 mm grooves close together",
         {{0, 0},
          {12, 0},
          {12, -2},
          {13, -2},
          {13, 0},
          {next, 0},
          {next, -2},
          {next + 1, -2},
          {next + 1, 0},
          {30, 0}},
         "V"},
        {"a jog of 2 um in a wall", {{0, 0}, {15, 0}, {15, 2}, {15.002, 2}, {15.002, 4}, {30, 4}}},
        {"a small step up", {{0, 0}, {15, 0}, {15, 0.2}, {30, 0.2}}},
        // As a section through a modelled bore has them, next to short slanted facets.
        {"steps of 2 um along a wall",
         {{0, 0},
          {14, 0},
          {14, 0.002},
          {14.03, 0},
          {14.03, 0.002},
          {14.06, 0},
          {14.06, 0.002},
          {14.09, 0},
          {30, 0}},
         "C",
         false,
         0,
         true},
    }));
    INFO(what << (inside ? ", in a bore" : "") << (away ? ", away" : "") << ", leave " << across
              << ", " << leave);
    const auto placed = [&](const Points& points) { // (Z, radius), from the front back
        Points out;
        for (const Vec2& q : points) {
            out.emplace_back(away ? q.x() - 30.0 : -q.x(), 15.0 + (inside ? -q.y() : q.y()));
        }
        if (away) {
            std::reverse(out.begin(), out.end());
        }
        return out;
    };
    const Points partSurface = placed(shape);
    // What the pass is to cut: that surface, or so much under it from its own front face on.
    const Points even = level ? Points{shape.front(), shape.back()} : shape;
    Points asked = even;
    for (std::size_t n = 0; n < even.size(); ++n) {
        const double in = n > 0 ? even[n].y() - even[n - 1].y() : 0.0;
        const double on = n + 1 < even.size() ? even[n + 1].y() - even[n].y() : 0.0;
        const double way = in + on > 0.0 ? 1.0 : in + on < 0.0 ? -1.0 : 0.0;
        asked[n] += Vec2(-way * leave, across); // up towards the back end, or down
    }
    asked.front().x() -= leave;
    const Points surface = placed(asked);
    const auto solid = [&](double under) {
        Points outline = partSurface;
        const double other = inside ? 25.0 : 0.0;
        for (Vec2& q : outline) {
            q.y() += inside ? under : -under;
        }
        if (under > 0.0) { // the face the pass starts at is cut back already
            (away ? outline.back() : outline.front()).x() += away ? -leave : leave;
        }
        outline.insert(outline.begin(), Vec2(outline.front().x(), other));
        outline.emplace_back(outline.back().x(), other);
        return cad::revolvedAboutZ(outline);
    };
    Document doc;
    const Uuid part = ::ocam::test::edit(doc).addImportedModel(test::imported("part", solid(0.0)));
    const Uuid stock =
        ::ocam::test::edit(doc).addImportedModel(test::imported("stock", solid(kUnder)));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    ::ocam::test::edit(doc).modify("finish", [&](Project& p) {
        Setup& s = *p.findSetup(setupId);
        s.machine = "generic-2axis-lathe";
        s.originFrom.reset();
        s.wcs = Frame{};
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stock;
        tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        turn.insert.noseRadius = kNose;
        turn.insert.shape = insert;
        turn.insert.hand = away ? "L" : "R";
        turn.insert.orientation = away ? (inside ? 1 : 4) : (inside ? 2 : 3);
        Operation o;
        o.name = "Finish";
        o.type = "turn_finish";
        o.toolId = turn.id;
        o.presetId = turn.presets.front().id;
        o.parameters = Json{{"compensation", "control"},
                            {"side", inside ? "inside" : "outside"},
                            {"stock_to_leave_x", 2.0 * across},
                            {"stock_to_leave_z", leave}};
        if (away) {
            o.parameters["direction"] = "away_from_chuck";
        }
        o.heights = defaultHeights(o);
        s.operations = {o};
        p.tools.tools = {turn};
    });
    const auto distance = [](const Vec2& q, const Vec2& a, const Vec2& b) {
        const double t = std::clamp((q - a).dot(b - a) / (b - a).squaredNorm(), 0.0, 1.0);
        return (q - a - t * (b - a)).norm();
    };
    // Between the walls of a groove the program leaves a little that the simulation does not show
    // (DL-0051): more of it in one widened by the value along Z.
    const PostedNose path = checkSimulatedAsPosted(doc, "FINISH", kNose, std::nullopt, nullptr,
                                                   across == leave ? 3e-4 : 1e-3);
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i + 1 < path.centre.size(); ++i) {
        for (int k = 0; k <= 200; ++k) {
            const Vec2 c = path.centre[i] + k / 200.0 * (path.centre[i + 1] - path.centre[i]);
            for (std::size_t n = 0; n + 1 < surface.size(); ++n) {
                nearest = std::min(nearest, distance(c, surface[n], surface[n + 1]));
            }
        }
    }
    CHECK(nearest > kNose - 6e-3);
    if (blocks > 0) {
        CHECK(path.blocks.size() == blocks);
    }
    if (fits) {
        REQUIRE(path.blocks.size() == surface.size() + 1); // and the lead-out
        for (std::size_t n = 0; n < surface.size(); ++n) {
            const Vec2& q = surface[away ? surface.size() - 1 - n : n];
            CHECK((path.blocks[n] - q).norm() < 1.5e-3);
        }
    }
    // Every move keeps its direction once it is offset: a control has no reason to stop there.
    Vec2 from = path.from;
    for (std::size_t i = 0; i < path.blocks.size(); ++i) {
        INFO(i << ": Z" << path.blocks[i].x() << " R" << path.blocks[i].y());
        CHECK((path.blocks[i] - from).norm() > 1e-3);
        // Nor does the program itself enter the part, whatever nose the control has set.
        double open = inside ? std::numeric_limits<double>::infinity() : 0.0;
        for (std::size_t n = 0; n + 1 < surface.size(); ++n) {
            const Vec2 a = surface[n];
            const Vec2 b = surface[n + 1];
            const double z = path.blocks[i].x();
            if (z < std::min(a.x(), b.x()) - 1e-3 || z > std::max(a.x(), b.x()) + 1e-3) {
                continue;
            }
            const double along = std::abs(b.x() - a.x());
            const double t = along > 1e-6 ? std::clamp(std::abs(z - a.x()) / along, 0.0, 1.0) : 0.0;
            const double low = along > 1e-6
                                   ? a.y() + t * (b.y() - a.y())
                                   : (inside ? std::max(a.y(), b.y()) : std::min(a.y(), b.y()));
            open = open == 0.0 || std::isinf(open)
                       ? low
                       : (inside ? std::max(open, low) : std::min(open, low));
        }
        CHECK((inside ? open - path.blocks[i].y() : path.blocks[i].y() - open) > -6e-3);
        from = path.blocks[i];
    }
    // In the computer the nose runs along the same surface, on every straight stretch it reaches.
    ::ocam::test::edit(doc).modify("computer", [&](Project& p) {
        p.setups.back().operations[0].parameters["compensation"] = "computer";
    });
    CancelToken cancel;
    NullProgress progress;
    const Setup& s = doc.project().setups.back();
    const toolpath::Toolpath tp = generateToolpath(doc, s, s.operations[0], cancel, progress);
    double closest = std::numeric_limits<double>::infinity();
    std::vector<std::pair<Vec2, Vec2>> runs; // of the nose's centre, as `asked`
    const auto centreAt = [&](const Vec3& tip) {
        const Vec2 c(tip.z() + (away ? -kNose : kNose), tip.x() + (inside ? -kNose : kNose));
        return Vec2(away ? c.x() + 30.0 : -c.x(), inside ? 15.0 - c.y() : c.y() - 15.0);
    };
    Vec3 at = tp.start;
    for (const toolpath::Move& m : tp.moves) {
        if (m.feedClass == toolpath::FeedClass::Cut) {
            runs.emplace_back(centreAt(at), centreAt(m.end));
            for (int k = 0; k <= 200; ++k) {
                const Vec2 c =
                    runs.back().first + k / 200.0 * (runs.back().second - runs.back().first);
                for (std::size_t n = 0; n + 1 < asked.size(); ++n) {
                    closest = std::min(closest, distance(c, asked[n], asked[n + 1]));
                }
            }
        }
        at = m.end;
    }
    CHECK(closest > kNose - 6e-3);
    // How steeply the insert's end edge lets it down behind a corner.
    const double edge = tooling::turningShape(doc.project().tools.tools.front()).trailingAngle;
    const auto offPath = [&](const Vec2& centre) {
        double off = std::numeric_limits<double>::infinity();
        for (const auto& [a, b] : runs) {
            off =
                std::min(off, (b - a).norm() > 1e-9 ? distance(centre, a, b) : (centre - a).norm());
        }
        return off;
    };
    std::size_t stretches = 0;
    for (std::size_t n = 0; n + 1 < asked.size(); ++n) {
        const Vec2 along = (asked[n + 1] - asked[n]).normalized();
        const auto rises = [&](std::size_t k) { // an inside corner there
            const Vec2 a = asked[k] - asked[k - 1];
            const Vec2 b = asked[k + 1] - asked[k];
            return a.x() * b.y() - a.y() * b.x() > 0.0;
        };
        if (along.y() < 0.0) {
            continue; // down a groove's front wall
        }
        double begin = n > 0 && rises(n) ? kNose : 0.0;
        // In a groove, from where the edge is clear of its front corner.
        if (n > 0 && asked[n - 1].y() > asked[n].y() + 0.1) { // along its floor
            const double down = asked[n - 1].y() - asked[n].y() - kNose;
            begin = std::max(begin, (down * std::cos(edge) + kNose) / std::sin(edge));
        } else if (n > 1 && asked[n - 2].y() > asked[n].y() + 0.1) { // up its back wall
            const Vec2 corner = asked[n - 2];
            const double over = asked[n].x() - corner.x() - kNose;
            const double down = (over * std::sin(edge) - kNose) / std::cos(edge);
            begin = std::max(begin, corner.y() - down - asked[n].y());
        }
        const double finish = (asked[n + 1] - asked[n]).norm() -
                              (n + 2 == asked.size() || rises(n + 1) ? kNose : 0.0);
        if (finish - begin < 1e-3) {
            continue;
        }
        ++stretches;
        for (int k = 0; k <= 20; ++k) {
            const Vec2 on = asked[n] + (begin + k / 20.0 * (finish - begin)) * along;
            const Vec2 centre = on + kNose * Vec2(-along.y(), along.x());
            INFO("at " << on.x() << " along the pass, height " << on.y());
            CHECK(offPath(centre) < 6e-3);
        }
    }
    CHECK(stretches >= (level ? 1 : 2));
    // And down that slope, from the corner to the floor or the back wall.
    for (std::size_t n = 1; n + 1 < asked.size(); ++n) {
        const double drop = asked[n - 1].y() - asked[n].y();
        if (drop < 0.1) {
            continue;
        }
        const double width = asked[n + 1].x() - asked[n].x();
        const Vec2 off = kNose * Vec2(std::sin(edge), std::cos(edge));
        const Vec2 down(std::cos(edge), -std::sin(edge));
        const double finish =
            std::min((drop - kNose + off.y()) / -down.y(), (width - kNose - off.x()) / down.x());
        for (int k = 0; k <= 20 && finish > 0.0; ++k) {
            const Vec2 centre = asked[n - 1] + off + k / 20.0 * finish * down;
            INFO("down behind the corner at " << asked[n - 1].x() << ", nose at " << centre.x()
                                              << ", height " << centre.y());
            CHECK(offPath(centre) < 6e-3);
        }
    }
}

TEST_CASE("compensation goes off along a lead-out the nose does not fit in front of (#586)",
          "[document][lathe][noseComp]") {
    using Points = std::vector<Vec2>; // (along the pass, height over the start's)
    constexpr double kUnder = 0.02;   // the stock, a hair under size: nothing is in the way
    struct Case {
        const char* what;
        Points surface;
        double nose;
        double lead;
        bool goesOff = true;
        std::optional<double> stop = std::nullopt;  ///< The pass stops there along it.
        std::optional<double> limit = std::nullopt; ///< On the height.
        double past = 0.0;                          ///< The Past back end.
        double tipEnd = 30.0;                       ///< The tip's place along it at the end.
        double leave = 0.0;                         ///< The Stock to leave.
    };
    const Points plain{{0, 0}, {30, 0}};
    const Points drop{{0, 0}, {20, 0}, {20, -5}, {30, -5}};
    const auto [what, shape, nose, lead, goesOff, stop, limit, past, tipEnd,
                leave] = GENERATE_REF(values<Case>({
        {"a 1 mm lead-out, 1.6 mm nose", plain, 1.6, 1.0},
        {"a 0.5 mm lead-out, 0.8 mm nose", plain, 0.8, 0.5},
        {"a lead-out as long as the nose radius", plain, 0.8, 0.8, false},
        {"a 1 mm lead-out, 0.8 mm nose", plain, 0.8, 1.0, false},
        {"up to a Z before the end", plain, 1.6, 1.0, true, 20.0},
        {"up to a Z just past a shoulder",
         {{0, 0}, {19.5, 0}, {19.5, 3}, {30, 3}},
         0.8,
         0.5,
         true,
         20.0},
        {"up to a Z part of the way up a rise", {{0, 0}, {15, 0}, {30, 5}}, 1.6, 1.0, true, 20.0},
        {"a limit below a step", drop, 0.8, 1.0, true, std::nullopt, -0.5},
        {"a limit further below a step", drop, 1.6, 2.0, true, std::nullopt, -2.0},
        {"a limit at a step's own height", drop, 1.6, 1.0, true, std::nullopt, 0.0},
        {"a limit on the way up a wall",
         {{0, 0}, {20, 0}, {20, 5}, {30, 5}},
         0.8,
         1.0,
         true,
         std::nullopt,
         0.3},
        // The stock ends with the part: the pass goes on until the nose has finished its end.
        {"past the back end, with room for the nose", plain, 1.6, 1.0, true, std::nullopt,
         std::nullopt, 2.5, 31.6},
        {"past the back end, with less room than the nose needs", plain, 1.6, 1.0, true,
         std::nullopt, std::nullopt, 1.0, 31.0},
        {"past a chamfer at the back end",
         {{0, 0}, {29, 0}, {30, -1}},
         0.8,
         0.5,
         true,
         std::nullopt,
         std::nullopt,
         2.5,
         30.8 + 0.8 * std::sqrt(0.5)},
        // Under size by more than the nose radius (#600), the lead-out from there.
        {"under size, a 0.5 mm lead-out", plain, 0.8, 0.5, true, std::nullopt, std::nullopt, 0.0,
         30.0, -0.95},
        {"under size, a 1 mm lead-out", plain, 0.8, 1.0, false, std::nullopt, std::nullopt, 0.0,
         30.0, -0.95},
        {"under size, up to a Z before the end", plain, 0.8, 0.5, true, 20.0, std::nullopt, 0.0,
         30.0, -0.95},
    }));
    const bool inside = GENERATE(false, true);
    const bool away = GENERATE(false, true);
    INFO(what << (inside ? ", in a bore" : "") << (away ? ", away" : ""));
    Points surface; // (Z, radius), from the front back
    for (const Vec2& q : shape) {
        surface.emplace_back(away ? q.x() - 30.0 : -q.x(), 15.0 + (inside ? -q.y() : q.y()));
    }
    if (away) {
        std::reverse(surface.begin(), surface.end());
    }
    const auto solid = [&](double under) {
        Points outline = surface;
        const double other = inside ? 25.0 : 0.0;
        for (Vec2& q : outline) {
            q.y() += inside ? under : -under;
        }
        if (under > 0.0) { // the face the pass starts at is cut back already
            (away ? outline.back() : outline.front()).x() += away ? -leave : leave;
        }
        outline.insert(outline.begin(), Vec2(outline.front().x(), other));
        outline.emplace_back(outline.back().x(), other);
        return cad::revolvedAboutZ(outline);
    };
    Document doc;
    const Uuid part = ::ocam::test::edit(doc).addImportedModel(test::imported("part", solid(0.0)));
    const Uuid stock =
        // Past the back end there is some to cut, up to the part's end: the pass stops with it.
        ::ocam::test::edit(doc).addImportedModel(
            test::imported("stock", solid(past > 0.0 ? -0.1 : kUnder - leave)));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    ::ocam::test::edit(doc).modify("finish", [&](Project& p) {
        Setup& s = *p.findSetup(setupId);
        s.machine = "generic-2axis-lathe";
        s.originFrom.reset();
        s.wcs = Frame{};
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stock;
        tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        turn.insert.noseRadius = nose;
        turn.insert.shape = "V";
        turn.insert.hand = away ? "L" : "R";
        turn.insert.orientation = away ? (inside ? 1 : 4) : (inside ? 2 : 3);
        Operation o;
        o.name = "Finish";
        o.type = "turn_finish";
        o.toolId = turn.id;
        o.presetId = turn.presets.front().id;
        o.parameters =
            Json{{"compensation", "control"},       {"side", inside ? "inside" : "outside"},
                 {"feed_offset", 2.0 * lead},       {"back_limit", past},
                 {"stock_to_leave_x", 2.0 * leave}, {"stock_to_leave_z", leave}};
        if (away) {
            o.parameters["direction"] = "away_from_chuck";
        }
        if (stop) {
            const std::string end = away ? "z_front" : "z_back";
            o.parameters[end + "_from"] = "value";
            o.parameters[end + "_offset"] = away ? *stop - 30.0 : -*stop;
        }
        if (limit) {
            // The far one of the pass: below it outside, or above it up a wall.
            const std::string end = (*limit > 0.0) != inside ? "outer" : "inner";
            o.parameters[end + "_from"] = "value";
            o.parameters[end + "_offset"] = 2.0 * (15.0 + (inside ? -*limit : *limit));
        }
        o.heights = defaultHeights(o);
        s.operations = {o};
        p.tools.tools = {turn};
    });
    const PostedNose path = checkSimulatedAsPosted(doc, "FINISH", nose, std::nullopt);
    REQUIRE(path.off.has_value() == goesOff);
    if (!goesOff) {
        return;
    }
    for (Vec2& q : surface) { // where the pass is to be
        q.y() += inside ? -leave : leave;
    }
    // From the last compensated block the nose goes straight out, by the length set.
    const Vec2 tip(away ? -nose : nose, inside ? -nose : nose);
    const Vec2 last = path.centre.back();
    const Vec2 out = *path.off + tip;
    CHECK(out.x() == Approx(last.x()).margin(6e-3));
    CHECK((inside ? last.y() - out.y() : out.y() - last.y()) > lead - 6e-3);
    if (shape.size() == 2) {
        CHECK((inside ? last.y() - out.y() : out.y() - last.y()) == Approx(lead).margin(6e-3));
    }
    if (limit && *limit < 0.0) {
        CHECK((last - tip).y() == Approx(15.0 + (inside ? -*limit : *limit)).margin(6e-3));
    } else if (!limit) {
        const double z = stop.value_or(tipEnd);
        CHECK((last - tip).x() == Approx(away ? z - 30.0 : -z).margin(6e-3));
    }
    const auto distance = [](const Vec2& q, const Vec2& a, const Vec2& b) {
        const double t = std::clamp((q - a).dot(b - a) / (b - a).squaredNorm(), 0.0, 1.0);
        return (q - a - t * (b - a)).norm();
    };
    Points centre = path.centre;
    centre.push_back(out);
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i + 1 < centre.size(); ++i) {
        for (int k = 0; k <= 200; ++k) {
            const Vec2 c = centre[i] + k / 200.0 * (centre[i + 1] - centre[i]);
            for (std::size_t n = 0; n + 1 < surface.size(); ++n) {
                nearest = std::min(nearest, distance(c, surface[n], surface[n + 1]));
            }
        }
    }
    CHECK(nearest > nose - 6e-3);
}

TEST_CASE("compensated in the control, the nose stays off the bottom of a blind bore (#586)",
          "[document][lathe][noseComp]") {
    constexpr double kNose = 1.6;
    constexpr double kBottom = -20.0;
    constexpr double kLead = 0.5;
    const double length = GENERATE(0.5, 1.5, 2.0); // of the pass along it, in to the axis
    INFO("a pass of " << length << " mm");
    const auto solid = [&](double bottom) {
        const std::vector<Vec2> outline{{0, 25},     {0, 9},   {bottom, 9},
                                        {bottom, 0}, {-40, 0}, {-40, 25}};
        return cad::revolvedAboutZ(outline);
    };
    Document doc;
    const Uuid part =
        ::ocam::test::edit(doc).addImportedModel(test::imported("part", solid(kBottom)));
    const Uuid stock =
        ::ocam::test::edit(doc).addImportedModel(test::imported("stock", solid(kBottom + 0.1)));
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(part);
    ::ocam::test::edit(doc).modify("finish", [&](Project& p) {
        Setup& s = *p.findSetup(setupId);
        s.machine = "generic-2axis-lathe";
        s.originFrom.reset();
        s.wcs = Frame{};
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stock;
        tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
        turn.insert.noseRadius = kNose;
        turn.insert.shape = "C";
        turn.insert.hand = "R";
        turn.insert.orientation = 2;
        Operation o;
        o.name = "Finish";
        o.type = "turn_finish";
        o.toolId = turn.id;
        o.presetId = turn.presets.front().id;
        o.parameters = Json{{"compensation", "control"},
                            {"side", "inside"},
                            {"feed_offset", 2.0 * kLead},
                            {"outer_from", "value"},
                            {"outer_offset", 2.0 * length}};
        o.heights = defaultHeights(o);
        s.operations = {o};
        p.tools.tools = {turn};
    });
    const auto posted = [&] {
        CancelToken cancel;
        NullProgress progress;
        const Setup& setup = doc.project().setups.front();
        const machine::Machine& machine = machineFor(doc.project(), setup);
        const PostOutput out =
            postSetup(doc, setup.id, machine, defaultPostFor(machine), cancel, progress);
        INFO(out.gcode);
        REQUIRE(out.ok());
        const std::size_t on = out.gcode.find("G41");
        REQUIRE(on != std::string::npos);
        const std::size_t off = out.gcode.find("G40", on);
        REQUIRE(off != std::string::npos);
        CHECK(out.gcode.find("G40", off + 1) == std::string::npos); // once
        return postedNose(out.gcode, "FINISH", kNose);
    };
    // The simulation has no pass shorter than the nose radius there.
    const PostedNose path =
        length < kNose ? posted() : checkSimulatedAsPosted(doc, "FINISH", kNose, std::nullopt);
    REQUIRE(path.off); // on the lead-out
    REQUIRE(path.blocks.size() == 2);
    CHECK((path.blocks.front() - Vec2(kBottom, length)).norm() < 2e-3);
    CHECK((path.blocks.back() - Vec2(kBottom, 0.0)).norm() < 2e-3);
    // Along the bottom to the axis, then straight out.
    const Vec2 out = *path.off + Vec2(kNose, -kNose);
    CHECK((path.centre.back() - Vec2(kBottom + kNose, 0.0)).norm() < 2e-3);
    CHECK((out - path.centre.back() - Vec2(kLead, 0.0)).norm() < 6e-3);
    for (const Vec2& c : path.centre) {
        CHECK(c.x() - kNose > kBottom - 2e-3);
    }
}

TEST_CASE("a bore with a cross hole is turned as it is without the hole (#626)",
          "[document][lathe][envelope]") {
    // Ø40, 60 long, bored Ø20 to 35 deep. The stock is the bar, drilled Ø16.
    const auto bored = [](double radius) {
        return cad::revolvedAboutZ(
            {{-60, 0}, {-35, 0}, {-35, radius}, {0, radius}, {0, 20}, {-60, 20}});
    };
    const cad::Model across = cad::cylinderSolid(Vec3(-50, 0, -28), Vec3::UnitX(), 4.0, 100.0);
    const bool inControl = GENERATE(false, true);
    CAPTURE(inControl);
    const auto passes = [&](const cad::Model& part) {
        Document doc;
        const Uuid partId = ::ocam::test::edit(doc).addImportedModel(test::imported("part", part));
        const Uuid stockId =
            ::ocam::test::edit(doc).addImportedModel(test::imported("stock", bored(8)));
        const Uuid setupId = ::ocam::test::edit(doc).addSetup(partId);
        ::ocam::test::edit(doc).modify("bore", [&](Project& p) {
            Setup& s = *p.findSetup(setupId);
            s.machine = "generic-2axis-lathe";
            s.originFrom.reset();
            s.wcs = Frame{};
            s.stock = Stock{};
            s.stock.kind = StockKind::Model;
            s.stock.model = stockId;
            tooling::Tool bar = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
            bar.insert.noseRadius = 0.4;
            bar.insert.orientation = 2;
            for (const char* type : {"turn_rough", "turn_finish"}) {
                Operation o;
                o.name = type;
                o.type = type;
                o.toolId = bar.id;
                o.presetId = bar.presets.front().id;
                o.parameters = Json{{"side", "inside"}};
                if (o.type == "turn_finish" && inControl) {
                    o.parameters["compensation"] = "control";
                }
                o.heights = defaultHeights(o);
                s.operations.push_back(o);
            }
            p.tools.tools = {bar};
        });
        CancelToken cancel;
        NullProgress progress;
        std::vector<std::vector<toolpath::Move>> out;
        const Setup& s = doc.project().setups.back();
        for (const Operation& o : s.operations) {
            out.push_back(generateToolpath(doc, s, o, cancel, progress).moves);
        }
        return out;
    };
    const auto without = passes(bored(10));
    const auto with = passes(cad::subtracted(bored(10), across));
    REQUIRE(with.size() == without.size());
    for (std::size_t n = 0; n < with.size(); ++n) {
        INFO((n == 0 ? "roughing" : "finishing"));
        REQUIRE(without[n].size() > 3);
        REQUIRE(with[n].size() == without[n].size());
        double apart = 0.0;
        for (std::size_t k = 0; k < with[n].size(); ++k) {
            CHECK(with[n][k].kind == without[n][k].kind);
            apart = std::max(apart, (with[n][k].end - without[n][k].end).norm());
        }
        CHECK(apart < 1e-5);
    }
}

TEST_CASE("a tailstock and a steady rest are kept clear of", "[document][lathe][supports]") {
    using namespace ocam::fixtures::shaft;
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "centres_project.ocam");
    const auto second = [&]() -> const Setup& {
        return doc.project().setups.back();
    };
    const auto generate = [&](std::size_t k) {
        return generateToolpath(doc, second(), second().operations[k], cancel, progress);
    };
    SECTION(
        "turning on the tailstock runs, clear of the centre, from the stock the first setup left") {
        SimulationOptions options;
        const SetupSimulation sim = simulateSetup(doc, second().id, options, cancel, progress);
        for (const auto& op : sim.operations) {
            INFO(op.name << ": " << op.error);
            CHECK(op.error.empty());
            CHECK(op.fixtureCollisions.empty());
        }
        REQUIRE(sim.comparison);
        // The centre hole is in the part: the first setup cut it, on purpose.
        CHECK(sim.comparison->maxGouge < 6.0);
    }
    SECTION("facing into the centre is refused") {
        ::ocam::test::edit(doc).modify(
            "face", [&](Project& p) { p.setups.back().operations[0].type = "turn_face"; });
        CHECK_THROWS_WITH(generate(0), ContainsSubstring("Tailstock"));
    }
    SECTION("a quill the tool cannot pass is refused") {
        ::ocam::test::edit(doc).modify("quill", [&](Project& p) {
            p.setups.back().tailstock->tipZ = -12.0;
            p.setups.back().tailstock->quillDiameter = 200.0;
        });
        CHECK_THROWS_WITH(generate(0), ContainsSubstring("Tailstock"));
    }
    SECTION("passes stop in front of a steady rest, which closes on the stock") {
        ::ocam::test::edit(doc).modify("steady", [&](Project& p) {
            p.setups.back().steadyRest = LatheSteadyRest{};
            p.setups.back().steadyRest->z = -40.0;
            p.setups.back().steadyRest->width = 20.0;
        });
        const auto supports = latheSupports(doc, second());
        REQUIRE(supports.size() == 2);
        CHECK(supports[1].name == "Steady rest");
        const toolpath::Toolpath tp = generate(0);
        for (const auto& m : tp.moves) {
            CHECK(m.end.z() > -30.0);
        }
        CHECK(std::any_of(tp.warnings.begin(), tp.warnings.end(), [](const std::string& w) {
            return w.find("not turned") != std::string::npos;
        }));
    }
    SECTION("the project keeps them") {
        ::ocam::test::edit(doc).modify("steady", [&](Project& p) {
            p.setups.back().steadyRest = LatheSteadyRest{};
            p.setups.back().steadyRest->z = -40.0;
        });
        const auto path = std::filesystem::temp_directory_path() / "oxcam_lathe_supports_test.ocam";
        doc.save(path);
        const Document reopened = Document::open(path);
        std::filesystem::remove(path);
        CHECK(reopened.project().setups.back().fixtureClearance == second().fixtureClearance);
        CHECK(reopened.project().setups.back().tailstock == second().tailstock);
        CHECK(reopened.project().setups.back().steadyRest == second().steadyRest);
        CHECK(reopened.project().validate().empty());
    }
    SECTION("on a mill they are nothing") {
        ::ocam::test::edit(doc).modify(
            "mill", [&](Project& p) { p.setups.back().machine = "generic-3axis-vmc"; });
        CHECK(latheSupports(doc, second()).empty());
    }
    SECTION("nonsense is reported") {
        ::ocam::test::edit(doc).modify(
            "bad", [&](Project& p) { p.setups.back().tailstock->quillLength = 0.0; });
        CHECK_FALSE(doc.project().validate().empty());
    }
}

TEST_CASE("a plain holder", "[document][lathe][holder]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "grooved_project.ocam");
    const auto hold = [&](const tooling::TurningStick& stick) {
        const tooling::Holder holder = tooling::makeTurningStick(stick);
        ::ocam::test::edit(doc).modify("holder", [&](Project& p) {
            p.tools.holders = {holder};
            p.tools.tools[1].holderId = holder.id;
        });
    };
    const auto generate = [&](std::size_t k) {
        const Setup& setup = doc.project().setups.front();
        return generateToolpath(doc, setup, setup.operations[k], cancel, progress);
    };
    SECTION("a shank runs outside") {
        hold({});
        CHECK_NOTHROW(generate(3));
        CHECK_THROWS_WITH(generate(4), ContainsSubstring("a shank, which cuts outside"));
    }
    SECTION("it runs along Z in a face") {
        hold({});
        CHECK_NOTHROW(generate(5));
    }
    SECTION("a thin bar runs in the bore, a thick one is refused across the axis") {
        hold({true, 12.0, 9.0, 150.0});
        CHECK_NOTHROW(generate(4));
        CHECK_THROWS_WITH(generate(3), ContainsSubstring("a bar, which cuts inside"));
        hold({true, 16.0, 11.0, 150.0});
        CHECK_THROWS_WITH(generate(4), ContainsSubstring("the holder of T2"));
    }
    SECTION("the library file keeps it") {
        tooling::ToolLibrary lib;
        lib.holders = {tooling::makeTurningStick({true, 12.0, 9.0, 150.0})};
        const tooling::ToolLibrary back = tooling::toolLibraryFromJson(tooling::toJson(lib));
        REQUIRE(back.holders.size() == 1);
        CHECK(back.holders[0].stick == lib.holders[0].stick);
        CHECK(back.holders[0].profile == lib.holders[0].profile);
        CHECK(tooling::holds(back.holders[0], tooling::ToolType::GroovingInsert));
    }
}

TEST_CASE("a part-off's end feed", "[document][lathe]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft_project.ocam");
    const auto generate = [&] {
        const Setup& setup = doc.project().setups.front();
        return generateToolpath(doc, setup, setup.operations[4], cancel, progress);
    };
    // The cut's last feed move over its first, which is the share of the feed per revolution.
    const auto endShare = [&] {
        std::vector<double> rates;
        for (const toolpath::Move& m : generate().moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                rates.push_back(m.feedRate);
            }
        }
        REQUIRE_FALSE(rates.empty());
        return rates.back() / rates.front();
    };
    const auto setPreset = [&](double f) {
        ::ocam::test::edit(doc).modify(
            "preset", [&](Project& p) { p.tools.tools[2].presets[0].partOffEndFeed = f; });
    };
    const auto setOwn = [&](std::optional<double> f) {
        ::ocam::test::edit(doc).modify("own", [&](Project& p) {
            p.setups.front().operations[4].presetOverrides.partOffEndFeed = f;
        });
    };
    SECTION("from the preset") {
        CHECK(endShare() == Approx(0.5)); // the preset starts at 0.025 of 0.05
        setPreset(0.01);
        CHECK(endShare() == Approx(0.2));
        setPreset(0.075); // not limited by the feed
        CHECK(endShare() == Approx(1.5));
    }
    SECTION("from the operation") {
        setOwn(0.04);
        CHECK(endShare() == Approx(0.8));
    }
    SECTION("0 is refused, not replaced") {
        setPreset(0.0);
        CHECK_THROWS_WITH(generate(), ContainsSubstring("the part-off end feed of T5 is 0"));
        setOwn(0.02);
        CHECK(endShare() == Approx(0.4));
        setPreset(0.05);
        setOwn(0.0);
        CHECK_THROWS_WITH(generate(), ContainsSubstring("the part-off end feed of T5 is 0"));
    }
    SECTION("no distance, no end feed") {
        setPreset(0.0);
        ::ocam::test::edit(doc).modify("distance", [&](Project& p) {
            p.setups.front().operations[4].parameters["slow_distance"] = 0.0;
        });
        CHECK(endShare() == Approx(1.0));
    }
}

TEST_CASE("turning's lead feed", "[document][lathe]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "shaft_project.ocam");
    const auto generate = [&](std::size_t k) {
        const Setup& setup = doc.project().setups.front();
        return generateToolpath(doc, setup, setup.operations[k], cancel, progress);
    };
    // Every lead move of an operation over its cutting feed, which is the lead's share of the feed
    // per revolution; every cutting move runs at the feed. Face, rough and finish all have leads.
    const auto leadShare = [&](std::size_t k) {
        const toolpath::Toolpath tp = generate(k);
        double cut = 0.0;
        double lead = 0.0;
        for (const toolpath::Move& m : tp.moves) {
            if (m.feedClass == toolpath::FeedClass::Cut) {
                CHECK((cut == 0.0 || m.feedRate == cut));
                cut = m.feedRate;
            } else if (m.feedClass == toolpath::FeedClass::LeadIn ||
                       m.feedClass == toolpath::FeedClass::LeadOut) {
                CHECK((lead == 0.0 || m.feedRate == lead));
                lead = m.feedRate;
            }
        }
        REQUIRE(cut > 0.0);
        REQUIRE(lead > 0.0);
        return lead / cut;
    };
    const auto setPreset = [&](double f) {
        ::ocam::test::edit(doc).modify(
            "preset", [&](Project& p) { p.tools.tools[0].presets[0].leadFeedPerRev = f; });
    };
    SECTION("from the preset") {
        for (const std::size_t k : {0u, 1u, 2u}) {
            CHECK(leadShare(k) == Approx(1.0)); // the preset starts at the feed
        }
        setPreset(0.1);
        for (const std::size_t k : {0u, 1u, 2u}) {
            CHECK(leadShare(k) == Approx(0.5));
        }
    }
    SECTION("from the operation") {
        ::ocam::test::edit(doc).modify("own", [&](Project& p) {
            p.setups.front().operations[2].presetOverrides.leadFeedPerRev = 0.05;
        });
        CHECK(leadShare(2) == Approx(0.25));
        CHECK(leadShare(0) == Approx(1.0));
    }
    SECTION("it does not follow the feed") {
        ::ocam::test::edit(doc).modify(
            "feed", [&](Project& p) { p.tools.tools[0].presets[0].feedPerTooth = 0.4; });
        CHECK(leadShare(2) == Approx(0.5));
    }
    SECTION("0 is refused, not replaced") {
        setPreset(0.0);
        for (const std::size_t k : {0u, 1u, 2u}) {
            CHECK_THROWS_WITH(generate(k),
                              ContainsSubstring("the lead feed of the cutting preset"));
        }
    }
}

TEST_CASE("a lathe setup's stock from a model is its turned outline", "[document][lathe][stock]") {
    Flip f;
    const Uuid partId = *f.first().modelId;
    // The same spool as the stock, 2 mm further along the spindle axis.
    const Uuid stockId = ::ocam::test::edit(f.doc).importModel(
        std::filesystem::path(OCAM_FIXTURE_DIR) / "spool.step", f.cancel, f.progress);
    const Frame partPlacement = f.doc.project().findModel(partId)->placement;
    const Vec3 along = f.first().wcs.normalized().zAxis;
    ::ocam::test::edit(f.doc).modify("stock", [&](Project& p) {
        for (ModelEntry& m : p.models) {
            if (m.id == stockId) {
                m.placement = partPlacement;
                m.placement.origin += 2.0 * along;
            }
        }
        Setup& s = p.setups.front();
        s.stock = Stock{};
        s.stock.kind = StockKind::Model;
        s.stock.model = stockId;
    });
    const LatheGeometry g = latheGeometry(f.doc, f.first(), f.cancel);
    CHECK(g.warnings.empty()); // round: its exact profile
    geom2d::Aabb2 part, stock;
    for (const auto& r : g.part) {
        part.extend(r.bounds());
    }
    for (const auto& r : g.stock) {
        stock.extend(r.bounds());
    }
    CHECK(stock.min.x() == Approx(part.min.x() + 2.0).margin(1e-3));
    CHECK(stock.max.x() == Approx(part.max.x() + 2.0).margin(1e-3));
    CHECK(stock.max.y() == Approx(part.max.y()).margin(1e-3));
    // The stock model cannot be the part.
    ::ocam::test::edit(f.doc).modify("part",
                                     [&](Project& p) { p.setups.front().stock.model = partId; });
    CHECK_THROWS_WITH(latheGeometry(f.doc, f.first(), f.cancel),
                      ContainsSubstring("choose its stock model"));
}

TEST_CASE("turning operations of earlier versions open as they were (#449)",
          "[document][lathe][heights]") {
    CancelToken cancel;
    NullProgress progress;
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "ranges_project.ocam");
    const auto generate = [&](const Document& d, std::size_t k) {
        const Setup& s = d.project().setups.front();
        return generateToolpath(d, s, s.operations[k], cancel, progress);
    };
    ::ocam::test::edit(doc).modify("wider", [&](Project& p) {
        p.setups.front().operations[2].parameters["clearance_offset"] = 3.0;
        p.setups.front().operations[2].parameters["feed_offset"] = 3.0;
        p.setups.front().operations[1].parameters = Json{{"z_front_from", "value"},
                                                         {"z_front_offset", 0.0},
                                                         {"z_back_from", "value"},
                                                         {"z_back_offset", -kLength}};
    });
    const toolpath::Toolpath now = generate(doc, 2);
    ::ocam::test::edit(doc).modify("as saved before", [&](Project& p) {
        Operation& range = p.setups.front().operations[2];
        range.parameters = Json{
            {"z_range", "limited"}, {"z_front", 0.0}, {"z_back", -kEndLength}, {"clearance", 1.5}};
        range.formulas = {{"clearance", "1 + 0.5"}, {"stock_to_leave", "#clearance - 1.5"}};
        // Its passes stopped at the part's back end.
        Operation& past = p.setups.front().operations[1];
        past.parameters = Json{{"z_range", "limited"}, {"z_front", 0.0}, {"z_back", -500.0}};
        past.formulas.clear();
    });
    const std::filesystem::path file =
        std::filesystem::temp_directory_path() / "ocam_turning_heights_449.ocam";
    doc.save(file);
    const Document old = Document::open(file);
    std::filesystem::remove(file);
    const Operation& op = old.project().setups.front().operations[2];
    CHECK(op.parameters.at("clearance_offset") == Json(3.0));
    CHECK(op.parameters.at("feed_offset") == Json(3.0));
    CHECK(op.parameters.at("z_back_offset") == Json(-kEndLength));
    CHECK_FALSE(op.parameters.contains("clearance"));
    CHECK_FALSE(op.parameters.contains("z_range"));
    CHECK(op.formulas.at("clearance_offset") == "(1 + 0.5) * 2");
    CHECK(op.formulas.at("stock_to_leave_x") == "((#clearance_offset / 2) - 1.5) * 2");
    CHECK(op.formulas.at("stock_to_leave_z") == "(#clearance_offset / 2) - 1.5");
    CHECK_FALSE(op.formulas.contains("stock_to_leave"));
    CHECK(op.parameters.at("stock_to_leave_z").get<double>() == Approx(0.0).margin(1e-9));
    const toolpath::Toolpath then = generate(old, 2);
    REQUIRE(then.moves.size() == now.moves.size());
    for (std::size_t k = 0; k < now.moves.size(); ++k) {
        CHECK((then.moves[k].end - now.moves[k].end).norm() < 1e-9);
    }
    const Operation& past = old.project().setups.front().operations[1];
    CHECK(past.parameters.at("z_back_offset").get<double>() == Approx(-kLength));
}

TEST_CASE("a formula of an earlier turning operation keeps reading its Stock to leave (#605)",
          "[document][lathe][formula]") {
    // The project has a variable by that name too. Before version 15 the operation's own came
    // first, also at its default, which the file leaves out.
    const int version = GENERATE(14, 15);
    INFO("version " << version);
    const Document doc =
        Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "ranges_project.ocam");
    Project p = doc.project();
    p.variables.push_back({"stock_to_leave", "0.4", {}});
    Operation& rough = p.setups.front().operations.front();
    rough.type = "turn_rough";
    rough.parameters = Json::object();
    rough.formulas = {{"retract", "#stock_to_leave * 2"}};
    Json saved = toJson(p);
    saved["version"] = version;
    const Project opened = projectFromJson(saved);
    const Operation& op = opened.setups.front().operations.front();
    CHECK(op.formulas.at("retract") ==
          (version == 14 ? "#stock_to_leave_z * 2" : "#stock_to_leave * 2"));
}

TEST_CASE("a Z range of an earlier version past the part's ends cuts what it did (#449)",
          "[document][lathe][heights]") {
    using Points =
        std::vector<Vec2>; // where the feed moves end, radius and Z, from a build before DL-0133
    CancelToken cancel;
    NullProgress progress;
    // The operations of `names`, the only ones left, saved as an earlier version did, and opened.
    const auto opened = [&](const char* project, const std::vector<std::string>& names,
                            const Json& range, const std::map<std::string, std::string>& formulas) {
        Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / project);
        ::ocam::test::edit(doc).modify("as saved before", [&](Project& p) {
            Setup& s = p.setups.front();
            // A bar to cut past the front, where that is the end.
            s.stock.offsetTop = range.contains("direction") ? 3.0 : 0.0;
            std::erase_if(s.operations, [&](const Operation& o) {
                return std::find(names.begin(), names.end(), o.name) == names.end();
            });
            for (Operation& o : s.operations) {
                o.parameters = range;
                o.formulas = formulas;
            }
        });
        const std::filesystem::path file =
            std::filesystem::temp_directory_path() / "ocam_turning_ends_449.ocam";
        doc.save(file);
        Document old = Document::open(file);
        std::filesystem::remove(file);
        return old;
    };
    const auto feeds = [&](const Document& d, std::size_t k) {
        const Setup& s = d.project().setups.front();
        Points out;
        for (const toolpath::Move& m :
             generateToolpath(d, s, s.operations.at(k), cancel, progress).moves) {
            if (m.kind != toolpath::MoveKind::Rapid) {
                out.emplace_back(m.end.x(), m.end.z());
            }
        }
        return out;
    };
    const auto check = [](const Points& now, const Points& before) {
        REQUIRE(now.size() == before.size());
        for (std::size_t i = 0; i < now.size(); ++i) {
            INFO("feed " << i << ": " << now[i].transpose() << ", was " << before[i].transpose());
            CHECK((now[i] - before[i]).norm() < 2e-4);
        }
    };
    const auto furthest = [](const Points& p, bool front) {
        double z = p.front().y();
        for (const Vec2& q : p) {
            z = front ? std::max(z, q.y()) : std::min(z, q.y());
        }
        return z;
    };
    const Json away{{"direction", "away_from_chuck"},
                    {"z_range", "limited"},
                    {"z_front", 10.0},
                    {"z_back", -kLength}};
    const std::vector<std::string> back{"Rough back", "Finish back"};
    SECTION("away from the chuck, past the front") {
        const Document old = opened("backturn_project.ocam", back, away, {});
        // The rough's rounds are from DL-0149, which moves the profile by the two Stock to leave
        // values; its passes end where they did.
        check(feeds(old, 0),
              {{19.6625, -35.3},    {20.1625, -35.8},    {18.325, -35.3},     {18.825, -35.8},
               {16.9875, -35.3},    {17.4875, -35.8},    {15.65, -35.3},      {16.15, -35.8},
               {14.3125, -35.3},    {14.8125, -35.8},    {12.975, -35.3},     {13.475, -35.8},
               {11.6375, -35.3},    {12.1375, -35.8},    {10.3, -35.3},       {10.8, -35.8},
               {10.2864, -60},      {10.2951, -59.9623}, {10.3, -59.9059},    {10.3, -35.3},
               {19.9, -35.3},       {19.9564, -35.296},  {20.0117, -35.2841}, {20.0647, -35.2645},
               {20.1144, -35.2377}, {20.1599, -35.2041}, {20.2002, -35.1644}, {20.2344, -35.1194},
               {20.262, -35.0701},  {20.2824, -35.0173}, {20.2951, -34.9623}, {20.3, -34.9059},
               {20.3, -24.3},       {20.296, -24.2436},  {18.14, 0.4},        {22, 0.4}});
        check(feeds(old, 1), {{9.6, -60},
                              {9.6564, -59.996},
                              {9.7117, -59.9841},
                              {9.7647, -59.9645},
                              {9.8144, -59.9377},
                              {9.8599, -59.9041},
                              {9.9002, -59.8644},
                              {9.9344, -59.8194},
                              {9.962, -59.7701},
                              {9.9824, -59.7173},
                              {9.9951, -59.6623},
                              {10, -59.6059},
                              {10, -35},
                              {19.6, -35},
                              {19.6564, -34.996},
                              {19.7117, -34.9841},
                              {19.7647, -34.9645},
                              {19.8144, -34.9377},
                              {19.8599, -34.9041},
                              {19.9002, -34.8644},
                              {19.9344, -34.8194},
                              {19.962, -34.7701},
                              {19.9824, -34.7173},
                              {19.9951, -34.6623},
                              {20, -34.6059},
                              {20, -24.6},
                              {19.996, -24.5436},
                              {17.8137, 0.4},
                              {22, 0.4}});
    }
    SECTION("towards it, past the back") {
        const Document old =
            opened("ranges_project.ocam", {"Finish to the flange"},
                   Json{{"z_range", "limited"}, {"z_front", 0.0}, {"z_back", -500.0}}, {});
        check(feeds(old, 0), {{9.6, 0},
                              {9.6564, -0.004},
                              {9.7117, -0.0159},
                              {9.7647, -0.0355},
                              {9.8144, -0.0623},
                              {9.8599, -0.0959},
                              {9.9002, -0.1356},
                              {9.9344, -0.1806},
                              {9.962, -0.2299},
                              {9.9824, -0.2827},
                              {9.9951, -0.3377},
                              {10, -0.3941},
                              {10, -25},
                              {19.6, -25},
                              {19.6564, -25.004},
                              {19.7117, -25.0159},
                              {19.7647, -25.0355},
                              {19.8144, -25.0623},
                              {19.8599, -25.0959},
                              {19.9002, -25.1356},
                              {19.9344, -25.1806},
                              {19.962, -25.2299},
                              {19.9824, -25.2827},
                              {19.9951, -25.3377},
                              {20, -25.3941},
                              {20, -35.4},
                              {19.996, -35.4564},
                              {17.8137, -60.4},
                              {18.8137, -60.4}});
    }
    SECTION("a formula, and Past back end") {
        Json past = away;
        past["back_limit"] = 2.0;
        Document old = opened("backturn_project.ocam", back, past, {{"z_front", "5 * 2"}});
        for (int k = 0; k < 2; ++k) {
            for (const std::size_t op : {0u, 1u}) {
                CHECK(furthest(feeds(old, op), true) == Approx(2.4).margin(1e-3)); // as then
                CHECK(furthest(feeds(old, op), false) == Approx(-kLength).margin(1e-3));
            }
            // An edit that evaluates every formula again.
            ::ocam::test::edit(old).modify("touch", [](Project& p) {
                p.setups.front().operations.front().parameters["retract"] = 0.75;
            });
        }
        const Operation& finish = old.project().setups.front().operations[1];
        CHECK(finish.formulas.at("z_front_offset") ==
              "min(5 * 2, #part_max_z + #back_limit + 0.4)");
    }
}

TEST_CASE("formulas of earlier turning operations keep what they read (#449)",
          "[document][lathe][heights]") {
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "ranges_project.ocam");
    // Saved as an earlier version did, and opened.
    const auto opened = [&](const Json& parameters, std::map<std::string, std::string> formulas) {
        ::ocam::test::edit(doc).modify("as saved before", [&](Project& p) {
            Operation& op = p.setups.front().operations[1];
            op.parameters = parameters;
            op.formulas = std::move(formulas);
        });
        const std::filesystem::path file =
            std::filesystem::temp_directory_path() / "ocam_turning_formulas_449.ocam";
        doc.save(file);
        Document old = Document::open(file);
        std::filesystem::remove(file);
        return old;
    };
    const auto value = [](const Document& d, const char* key) {
        return d.project().setups.front().operations[1].parameters.at(key).get<double>();
    };
    // An edit that evaluates every formula again.
    const auto touch = [](Document& d) {
        ::ocam::test::edit(d).modify("touch", [](Project& p) {
            p.setups.front().operations[1].parameters["retract"] = 0.75;
        });
    };
    SECTION("a Z back of a formula past the part's end stops at the end") {
        Document old =
            opened(Json{{"z_range", "limited"}, {"z_front", 0.0}, {"z_back", -500.0}},
                   {{"z_back", "-250 * 2"}, {"stock_to_leave", "0.3 + (#z_back + 500) / 100"}});
        for (int k = 0; k < 2; ++k) {
            CHECK(value(old, "z_back_offset") == Approx(-kLength).margin(1e-3));
            CHECK(value(old, "stock_to_leave_x") == Approx(0.6));
            CHECK(value(old, "stock_to_leave_z") == Approx(0.3));
            touch(old);
        }
    }
    SECTION("a formula that reads a Z back past the end goes on reading it") {
        Document old = opened(Json{{"z_range", "limited"}, {"z_front", 0.0}, {"z_back", -500.0}},
                              {{"stock_to_leave", "0.3 + (#z_back + 500) / 100"}});
        for (int k = 0; k < 2; ++k) {
            CHECK(value(old, "z_back_offset") == Approx(-kLength));
            CHECK(value(old, "stock_to_leave_x") == Approx(0.6));
            CHECK(value(old, "stock_to_leave_z") == Approx(0.3));
            touch(old);
        }
    }
    SECTION("names in capitals are the same names") {
        Document old = opened(Json{{"z_range", "limited"}, {"z_front", 0.0}, {"z_back", -500.0}},
                              {{"stock_to_leave", "0.3 + (#Z_BACK + 500) / 100 + #Clearance - 1"}});
        for (int k = 0; k < 2; ++k) {
            CHECK(value(old, "z_back_offset") == Approx(-kLength));
            CHECK(value(old, "stock_to_leave_x") == Approx(0.6));
            CHECK(value(old, "stock_to_leave_z") == Approx(0.3));
            touch(old);
        }
    }
    SECTION("a Stock to leave that is no number is still refused (#605)") {
        const Document old = opened(Json{{"stock_to_leave", "bad"}}, {});
        const Setup& setup = old.project().setups.front();
        CancelToken cancel;
        NullProgress progress;
        CHECK_THROWS_WITH(
            document::generateToolpath(old, setup, setup.operations[1], cancel, progress),
            ContainsSubstring("must be a number"));
    }
    SECTION("formulas that read Stock to leave read the one along Z (#605)") {
        const auto formula = [](const Document& d) {
            return d.project().setups.front().operations[1].formulas.at("retract");
        };
        Document old =
            opened(Json{{"stock_to_leave", 0.25}}, {{"retract", "#Stock_To_Leave * 2 + 0.5"}});
        CHECK(formula(old) == "#stock_to_leave_z * 2 + 0.5");
        touch(old);
        CHECK(value(old, "stock_to_leave_x") == Approx(0.5));
        CHECK(value(old, "stock_to_leave_z") == Approx(0.25));
        CHECK_FALSE(
            old.project().setups.front().operations[1].parameters.contains("stock_to_leave"));
        // One of the project's own by that name, in a file that has the two values already.
        ::ocam::test::edit(doc).modify(
            "own", [](Project& p) { p.variables.push_back({"stock_to_leave", "0.4 mm", ""}); });
        const Document own =
            opened(Json{{"stock_to_leave_z", 0.25}}, {{"retract", "#stock_to_leave * 2"}});
        CHECK(formula(own) == "#stock_to_leave * 2");
    }
    SECTION("a Z back within the part keeps its formula as it is") {
        const Document old =
            opened(Json{{"z_range", "limited"}, {"z_front", 0.0}, {"z_back", -10.0}},
                   {{"z_back", "-5 * 2"}});
        CHECK(old.project().setups.front().operations[1].formulas.at("z_back_offset") == "-5 * 2");
    }
    SECTION("a Z range that was not limited and a clearance never set have a value") {
        Document old = opened(
            Json{
                {"z_range", "whole"}, {"z_front", -1.0}, {"z_back", -3.0}, {"stock_to_leave", 0.3}},
            {{"z_front", "0 - 1"}, {"stock_to_leave", "(#z_front - #z_back + #clearance) / 10"}});
        touch(old);
        const Operation& op = old.project().setups.front().operations[1];
        CHECK(op.formulas.size() == 2);
        CHECK(op.formulas.at("stock_to_leave_z") == "((0 - 1) - (-3) + 1) / 10");
        CHECK(value(old, "stock_to_leave_x") == Approx(0.6));
        CHECK(value(old, "stock_to_leave_z") == Approx(0.3));
    }
}
