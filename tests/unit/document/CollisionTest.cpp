// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Collision detection (DL-0114): the operation's choice of Disabled, Avoid / trim and Fail, and
// the shank and holder kept clear of the part. The fixtures and workholding under each choice are
// in WorkholdingTest (a vise on a 3-axis setup, a chuck on a 4th axis).

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/FixtureHits.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;

namespace {

const std::filesystem::path kFixtures(OCAM_FIXTURE_DIR);

bool anyWarning(const toolpath::Toolpath& tp, const std::string& text) {
    return std::any_of(tp.warnings.begin(), tp.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

/// The lowest point the tool cuts at (feed moves at the cutting feed).
double lowestCut(const toolpath::Toolpath& tp) {
    double low = std::numeric_limits<double>::infinity();
    for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
        if (run.feedClass == toolpath::FeedClass::Cut) {
            for (const Vec3& q : run.points) {
                low = std::min(low, q.z());
            }
        }
    }
    return low;
}

} // namespace

TEST_CASE("collision detection: the holder kept out of a deep narrow pocket",
          "[document][generate][collisions]") {
    using namespace fixtures::block_pocket;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "block_pocket.step", cancel, progress);
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(model);
    // A 6 mm end mill only 8 mm out of a chuck with a 30 mm nose: the pocket is 20 mm wide and
    // 10 deep (WCS: its top at -1, its floor at -11).
    tooling::Tool mill = testing::withPreset(tooling::makeFlatEndMill(1, 6.0, 6.0, 50.0));
    mill.stickout = 8.0;
    tooling::HolderDimensions nose;
    nose.noseDiameter = 30.0;
    const tooling::Holder chuck = tooling::makeHolder("ER32", nose);
    mill.holderId = chuck.id;
    ::ocam::test::edit(doc).modify("tool", [&](Project& p) {
        p.tools.tools.push_back(mill);
        p.tools.holders.push_back(chuck);
    });
    ShapeRef floor;
    for (const auto& f : cad::findPlanarFaces(*doc.model(model))) {
        if (std::abs(f.height - (kHeight - kPocketDepth)) < 1e-6) {
            floor = {model, cad::SubShapeType::Face, f.face,
                     cad::signatureOf(*doc.model(model), cad::SubShapeType::Face, f.face)};
        }
    }
    REQUIRE(floor.index > 0);
    Operation op;
    op.name = "Pocket";
    op.type = "pocket2d";
    op.toolId = mill.id;
    op.presetId = mill.presets.front().id;
    op.geometry = {floor};
    op.parameters =
        Json{{"multiple_step_downs", true}, {"stock_to_leave_xy", 0.0}, {"stock_to_leave_z", 0.0}};
    op.presetOverrides = testing::stepDown(3.0);
    ::ocam::test::edit(doc).modify(
        "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    auto set = [&](const char* key, const Json& value) {
        ::ocam::test::edit(doc).modify("param", [&](Project& p) {
            p.findSetup(setupId)->operations.front().parameters[key] = value;
        });
    };
    auto generate = [&] {
        return generateToolpath(doc, setup(), setup().operations.front(), cancel, progress);
    };
    auto stickout = [&](double length) {
        ::ocam::test::edit(doc).modify(
            "stickout", [&](Project& p) { p.tools.tools.front().stickout = length; });
    };
    constexpr double kFloor = (kHeight - kPocketDepth) - (kHeight + 1);

    // A project saved before collision detection: no value, read as Avoid / trim.
    CHECK_FALSE(setup().operations.front().parameters.contains("collision_detection"));
    CHECK(collisionDetection(setup().operations.front()) == "avoid");

    // Avoid / trim: the nose (from 8 mm up, less the 1 mm holder clearance) keeps above the part's
    // top at -1, so the tip goes no lower than -8. The levels below are left out, without a
    // warning: that is what Avoid / trim is for (#176).
    const toolpath::Toolpath trimmed = generate();
    CHECK(lowestCut(trimmed) >= -8.0 - 1e-3);
    // Four levels from the stock's top at 0: -2.75 and -5.5 are cut, -8.25 and -11 are not.
    CHECK(std::abs(lowestCut(trimmed) + 5.5) < 1e-3);
    CHECK(trimmed.fixtureHits.empty());
    CHECK(std::none_of(trimmed.warnings.begin(), trimmed.warnings.end(), [](const std::string& w) {
        return w.find("trimmed") != std::string::npos;
    }));
    // The same as Avoid / trim set.
    set("collision_detection", "avoid");
    CHECK(generate().moves == trimmed.moves);

    // A larger holder clearance reaches less deep.
    set("holder_clearance", 3.0);
    CHECK(lowestCut(generate()) >= -6.0 - 1e-3);
    set("holder_clearance", 1.0);

    // Fail: refused in one short line, naming the tool part, the part and the move: the shank,
    // which rubs the walls first (Shank / neck), else the holder.
    set("collision_detection", "fail");
    CHECK_THROWS_WITH(generate(), StartsWith("Shank collides with the part at move "));
    set("check_shank", false);
    CHECK_THROWS_WITH(generate(), StartsWith("Holder collides with the part at move "));
    ::ocam::test::edit(doc).modify("default", [&](Project& p) {
        p.findSetup(setupId)->operations.front().parameters.erase("check_shank");
    });

    // Disabled: the strategy's own toolpath, down to the floor, with nothing said of the part.
    set("collision_detection", "disabled");
    const toolpath::Toolpath unchecked = generate();
    CHECK(std::abs(lowestCut(unchecked) - kFloor) < 1e-3);
    CHECK_FALSE(anyWarning(unchecked, "the part"));
    CHECK(unchecked.fixtureHits.empty());
    // Posted, with nothing said of collisions.
    {
        const PostOutput out =
            postSetup(doc, setupId, machineFor(doc.project(), setup()), cancel, progress);
        REQUIRE(out.ok());
        CHECK(std::none_of(out.warnings.begin(), out.warnings.end(), [](const std::string& w) {
            return w.find("ollision") != std::string::npos;
        }));
    }

    // Out far enough for the holder: the 6 mm flutes still end below the pocket's walls (10
    // deep), and the shank, as wide as the cutter, would rub them below -7. With Shank / neck
    // (the default) the passes along the walls there are left out; the middle is still cut.
    stickout(30.0);
    CHECK_FALSE(setup().operations.front().parameters.contains("check_shank"));
    set("collision_detection", "avoid");
    const toolpath::Toolpath rubbing = generate();
    CHECK(rubbing.moves != unchecked.moves);
    CHECK(std::abs(lowestCut(rubbing) - kFloor) < 1e-3);
    CHECK(std::none_of(rubbing.warnings.begin(), rubbing.warnings.end(), [](const std::string& w) {
        return w.find("trimmed") != std::string::npos; // no warning under Avoid / trim (#176)
    }));
    set("collision_detection", "fail");
    CHECK_THROWS_WITH(generate(), StartsWith("Shank collides with the part at move "));
    // A neck relieved below the cutter's diameter, longer than the pocket is deep: nothing rubs.
    ::ocam::test::edit(doc).modify("neck", [&](Project& p) {
        p.tools.tools.front().mill.neckDiameter = 5.6;
        p.tools.tools.front().mill.neckLength = 14.0;
    });
    for (const char* mode : {"avoid", "fail"}) {
        INFO(mode);
        set("collision_detection", mode);
        const toolpath::Toolpath free = generate();
        CHECK(free.moves == unchecked.moves);
        CHECK(free.warnings == unchecked.warnings);
    }
    doc.undo();
    // Shank / neck off: only the holder is checked, and it is out of reach.
    set("check_shank", false);
    for (const char* mode : {"avoid", "fail"}) {
        INFO(mode);
        set("collision_detection", mode);
        const toolpath::Toolpath free = generate();
        CHECK(free.moves == unchecked.moves);
        CHECK(free.warnings == unchecked.warnings);
    }
    // And it posts without a word about collisions.
    const PostOutput out =
        postSetup(doc, setupId, machineFor(doc.project(), setup()), cancel, progress);
    REQUIRE(out.ok());
    CHECK(std::none_of(out.warnings.begin(), out.warnings.end(), [](const std::string& w) {
        return w.find("ollision") != std::string::npos;
    }));
}

TEST_CASE("collision detection: the shank on a 4th axis is flagged against the part",
          "[document][generate][collisions][wrap]") {
    CancelToken cancel;
    NullProgress progress;
    // The wrapped grooves of the rotary shaft (3 mm deep), cut with a tool whose 12 mm shank
    // starts 2 mm above its 6 mm cutter's tip.
    Document doc = Document::open(kFixtures / "rotary_project.ocam");
    const Uuid setupId = doc.project().setups.front().id;
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    REQUIRE(setup().operations.front().type == "rotary_pocket");
    // Saved before collision detection: read as Avoid / trim.
    CHECK(collisionDetection(setup().operations.front()) == "avoid");
    auto generate = [&] {
        return generateToolpath(doc, setup(), setup().operations.front(), cancel, progress);
    };
    const toolpath::Toolpath before = generate();
    CHECK(before.fixtureHits.empty());
    ::ocam::test::edit(doc).modify("short flutes", [&](Project& p) {
        tooling::Tool& t = p.tools.tools.front();
        t.mill.fluteLength = 2.0;
        t.mill.shankDiameter = 12.0;
    });

    // Avoid / trim: the same moves, the places kept with the part as the body (DL-0106).
    const toolpath::Toolpath flagged = generate();
    CHECK(flagged.moves == before.moves);
    REQUIRE_FALSE(flagged.fixtureHits.empty());
    const std::string name = doc.project().models.front().name;
    for (const toolpath::FixtureHit& h : flagged.fixtureHits) {
        CHECK(h.part);
        CHECK(h.body == name);
        CHECK(h.toolPart == "tool shank");
        CHECK(h.rotary == "A");
        CHECK(h.clearance == 1.0);
    }
    CHECK(flagged.hasFixtureContact());
    const std::vector<std::string> said = fixtureHitMessages(flagged.fixtureHits, LengthUnit::Inch);
    REQUIRE_FALSE(said.empty());
    CHECK(said.front() == "The tool's shank hits the part");
    CHECK(fixtureHitBodies(flagged.fixtureHits, true) == "the part");
    // The cache keeps them, and that they are on the part.
    const toolpath::Toolpath read = toolpath::toolpathFromJson(toolpath::toJson(flagged));
    REQUIRE(read.fixtureHits.size() == flagged.fixtureHits.size());
    CHECK(std::all_of(read.fixtureHits.begin(), read.fixtureHits.end(),
                      [](const toolpath::FixtureHit& h) { return h.part; }));
    // A contact is not posted.
    {
        const PostOutput out =
            postSetup(doc, setupId, machineFor(doc.project(), setup()), cancel, progress);
        REQUIRE_FALSE(out.ok());
        CHECK_THAT(out.errors.front(), ContainsSubstring("is not posted: it runs into the part"));
    }

    // Fail: refused in one short line, naming the shank, the part and the move.
    ::ocam::test::edit(doc).modify("fail", [&](Project& p) {
        p.findSetup(setupId)->operations.front().parameters["collision_detection"] = "fail";
    });
    CHECK_THROWS_WITH(generate(), StartsWith("Shank collides with the part at move "));

    // Disabled: no check, no places; posted with nothing said of collisions.
    ::ocam::test::edit(doc).modify("disabled", [&](Project& p) {
        p.findSetup(setupId)->operations.front().parameters["collision_detection"] = "disabled";
    });
    const toolpath::Toolpath unchecked = generate();
    CHECK(unchecked.moves == before.moves);
    CHECK(unchecked.fixtureHits.empty());
    const PostOutput out =
        postSetup(doc, setupId, machineFor(doc.project(), setup()), cancel, progress);
    REQUIRE(out.ok());
    CHECK(std::none_of(out.warnings.begin(), out.warnings.end(), [](const std::string& w) {
        return w.find("ollision") != std::string::npos;
    }));
}

TEST_CASE("collision detection: a chamfer goes edge by edge around the holder, at two heights "
          "(#232)",
          "[document][generate][collisions][chamfer]") {
    using namespace fixtures::slot_plate;
    CancelToken cancel;
    NullProgress progress;
    Document doc;
    const Uuid model =
        ::ocam::test::edit(doc).importModel(kFixtures / "slot_plate.step", cancel, progress);
    const Uuid setupId = ::ocam::test::edit(doc).addSetup(model);
    // A 10 mm chamfer mill 15 mm out of a chuck with a 24 mm nose. Its tip 1 mm under the slot's
    // floor, the nose is 6 mm under the top of the slot's walls: it must keep 13 mm from them.
    tooling::Tool mill =
        testing::withPreset(tooling::makeChamferMill(1, 10.0, 0.0, degToRad(90.0), 50.0));
    mill.stickout = 15.0;
    tooling::HolderDimensions nose;
    nose.noseDiameter = 24.0;
    const tooling::Holder chuck = tooling::makeHolder("ER25", nose);
    mill.holderId = chuck.id;
    ::ocam::test::edit(doc).modify("tool", [&](Project& p) {
        p.tools.tools.push_back(mill);
        p.tools.holders.push_back(chuck);
    });
    // The top hole's edge, the slot hole's edge and the slot floor's front edge (y 0), between
    // the walls: two heights, two of the edges at the bottom of the slot.
    const cad::Model& part = *doc.model(model);
    std::vector<ShapeRef> edges;
    for (int i = 1; i <= cad::subShapeCount(part, cad::SubShapeType::Edge); ++i) {
        const auto sig = cad::signatureOf(part, cad::SubShapeType::Edge, i);
        const auto onHole = [&](const double(&at)[2], double z) {
            return std::abs(sig.centroid.z() - z) < 1e-6 &&
                   (sig.centroid.head<2>() - Vec2(at[0], at[1])).norm() < 0.5 * kHoleDiameter;
        };
        const bool front = std::abs(sig.centroid.z() - kFloor) < 1e-6 &&
                           std::abs(sig.centroid.y()) < 1e-6 &&
                           std::abs(sig.measure - (kSlotX1 - kSlotX0)) < 1e-6;
        if (onHole(kTopHole, kHeight) || onHole(kSlotHole, kFloor) || front) {
            edges.push_back({model, cad::SubShapeType::Edge, i, sig});
            if (front) {
                edges.back().contour = 1; // an open run (DL-0109)
            }
        }
    }
    REQUIRE(edges.size() >= 3);
    Operation op;
    op.name = "Chamfer";
    op.type = "chamfer2d";
    op.toolId = mill.id;
    op.presetId = mill.presets.front().id;
    op.geometry = edges;
    op.parameters = Json{{"width", 0.5}};
    // A feed height 2 mm over the stock, under the retract height (5 mm over it).
    op.heights.feed = {HeightRef::StockTop, 2.0, std::nullopt};
    ::ocam::test::edit(doc).modify(
        "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
    const auto& setup = [&]() -> const Setup& {
        return *doc.project().findSetup(setupId);
    };
    const auto generate = [&] {
        return generateToolpath(doc, setup(), setup().operations.front(), cancel, progress);
    };
    const OperationHeightValues hv = operationHeights(doc, setup(), setup().operations.front());
    REQUIRE(hv.feed);
    REQUIRE(*hv.feed < hv.retract - 1.0);
    // WCS: the stock 1 mm proud, its top corner the origin.
    const auto modelX = [](double x) {
        return x - 1.0;
    };
    const double topCut = -2.0;    // the top hole: its edge at -1, the tip 1 under it
    const double floorCut = -22.0; // the slot's floor at -21

    const toolpath::Toolpath tp = generate();
    REQUIRE_FALSE(tp.moves.empty());
    using toolpath::FeedClass;
    using toolpath::MoveKind;
    // Every stretch of the chamfer is entered as every edge is: straight down from the feed
    // height in the open, its vertical lead-in and lead arc; and left by its lead-out. Between
    // them the tool only rapids, and across only at the retract height: no ramp, no feed move
    // across the part.
    Vec3 at = tp.start;
    FeedClass before = FeedClass::Rapid; // the class of the move before the current run
    int entries = 0;
    for (std::size_t i = 0; i < tp.moves.size(); ++i) {
        const toolpath::Move& m = tp.moves[i];
        INFO("move " << i);
        const bool across = (m.end.head<2>() - at.head<2>()).norm() > 1e-6;
        CHECK(m.feedClass != FeedClass::Ramp);
        if (m.kind == MoveKind::Rapid) {
            if (across) {
                CHECK(m.end.z() >= hv.retract - 1e-6);
                CHECK(at.z() >= hv.retract - 1e-6);
            }
        } else if (m.feedClass == FeedClass::Plunge) {
            // Straight down, from the feed height (at every edge, the slot's too).
            CHECK_FALSE(across);
            CHECK(std::abs(at.z() - *hv.feed) < 1e-6);
            CHECK(i > 0);
            CHECK(tp.moves[i - 1].kind == MoveKind::Rapid);
            ++entries;
        } else if (m.feedClass == FeedClass::LeadIn) {
            CHECK((before == FeedClass::Plunge || before == FeedClass::LeadIn));
        } else if (m.feedClass == FeedClass::Cut) {
            // Each run of the chamfer comes straight after its lead-in.
            CHECK((before == FeedClass::LeadIn || before == FeedClass::Cut));
        } else {
            CHECK(m.feedClass == FeedClass::LeadOut);
            CHECK((before == FeedClass::Cut || before == FeedClass::LeadOut));
        }
        before = m.kind == MoveKind::Rapid ? FeedClass::Rapid : m.feedClass;
        at = m.end;
    }
    // The top hole, the slot hole and the stretch of the front edge clear of the walls.
    CHECK(entries == 3);

    // Both heights are cut; the slot hole all round, and the front edge only where the nose
    // keeps 13 mm from the walls (from 43 to 77), less the leads' room at each end.
    double frontLo = 1e9, frontHi = -1e9;
    double holeLo = 1e9, holeHi = -1e9;
    bool top = false;
    for (const auto& run : toolpath::sampleRuns(tp, 0.01)) {
        if (run.feedClass != FeedClass::Cut) {
            continue;
        }
        for (const Vec3& q : run.points) {
            top |= std::abs(q.z() - topCut) < 1e-6;
            if (std::abs(q.z() - floorCut) > 1e-6) {
                continue;
            }
            if (q.y() < 1.0) { // along the front edge (WCS y 1), outside the part
                frontLo = std::min(frontLo, modelX(q.x()));
                frontHi = std::max(frontHi, modelX(q.x()));
            } else {
                holeLo = std::min(holeLo, modelX(q.x()));
                holeHi = std::max(holeHi, modelX(q.x()));
            }
        }
    }
    CHECK(top);
    CHECK(holeLo < kSlotHole[0] - 2.0);
    CHECK(holeHi > kSlotHole[0] + 2.0);
    CHECK(frontLo > kSlotX0 + 13.0 - 1e-3);
    CHECK(frontHi < kSlotX1 - 13.0 + 1e-3);
    CHECK(frontHi - frontLo > 10.0);

    // Without collision detection the front edge runs from wall to wall.
    ::ocam::test::edit(doc).modify("off", [&](Project& p) {
        p.findSetup(setupId)->operations.front().parameters["collision_detection"] = "disabled";
    });
    double fullLo = 1e9, fullHi = -1e9;
    for (const auto& run : toolpath::sampleRuns(generate(), 0.01)) {
        for (const Vec3& q : run.points) {
            if (run.feedClass == FeedClass::Cut && std::abs(q.z() - floorCut) < 1e-6 &&
                q.y() < 1.0) {
                fullLo = std::min(fullLo, modelX(q.x()));
                fullHi = std::max(fullHi, modelX(q.x()));
            }
        }
    }
    CHECK(fullLo < kSlotX0 + 1.0);
    CHECK(fullHi > kSlotX1 - 1.0);
}
