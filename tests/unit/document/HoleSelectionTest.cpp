// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Hole operations machine only the holes selected (#19): nothing selected is refused, and
// picking one hole can add every hole of its size, on its Z level or any.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/HoleSelection.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <set>
#include <utility>

using namespace ocam;
using namespace ocam::document;
using Catch::Matchers::ContainsSubstring;

namespace {

constexpr const char* kNoHoles = "No holes selected: pick hole faces in the Geometry tab";

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    Uuid toolId;
    Uuid presetId;
    CancelToken cancel;
    NullProgress progress;

    Fixture(const char* step, tooling::Tool tool) {
        tool = testing::withPreset(std::move(tool));
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / step, cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        toolId = tool.id;
        presetId = tool.presets.front().id;
        ::ocam::test::edit(doc).modify("tool", [&](Project& p) { p.tools.tools.push_back(tool); });
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }
    const cad::Model& model() const { return *doc.model(modelId); }

    Uuid addOperation(const std::string& type, std::vector<ShapeRef> geometry = {},
                      Json params = Json::object()) {
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = toolId;
        op.presetId = presetId;
        op.geometry = std::move(geometry);
        op.parameters = std::move(params);
        ::ocam::test::edit(doc).modify(
            "op", [&](Project& p) { p.findSetup(setupId)->operations.push_back(op); });
        return op.id;
    }

    toolpath::Toolpath generate(const Uuid& opId) {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(opId, &owner);
        return generateToolpath(doc, *owner, *op, cancel, progress);
    }

    /// A wall face of the hole drilled from the top whose axis is at (x, y) in the model.
    ShapeRef holeAt(double x, double y, bool lastFace = false) const {
        for (const cad::Hole& h : cad::findHoles(model())) {
            if (std::hypot(h.entry.x() - x, h.entry.y() - y) < 1e-6 && h.direction.z() < -0.5) {
                const int face = lastFace ? h.faces.back() : h.faces.front();
                return {modelId, cad::SubShapeType::Face, face,
                        cad::signatureOf(model(), cad::SubShapeType::Face, face)};
            }
        }
        FAIL("no hole at " << x << ", " << y);
        return {};
    }

    /// The model (x, y) of the holes a selection drills, from the cycles of a drilling
    /// operation on it, with each hole's top in the WCS.
    std::set<std::pair<long, long>> drilled(const std::vector<ShapeRef>& refs,
                                            std::set<long>* tops = nullptr) {
        const toolpath::Toolpath tp = generate(addOperation("drill", refs));
        const Vec3 origin = setup().wcs.origin;
        std::set<std::pair<long, long>> at;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Cycle) {
                at.insert(
                    {std::lround(m.end.x() + origin.x()), std::lround(m.end.y() + origin.y())});
            }
        }
        if (tops) {
            for (const auto& c : tp.cycles) {
                tops->insert(std::lround(c.topZ * 1000.0));
            }
        }
        return at;
    }
};

std::pair<long, long> xy(const double (&at)[2]) {
    return {std::lround(at[0]), std::lround(at[1])};
}

} // namespace

TEST_CASE("a hole operation with nothing selected is refused", "[document][generate][holes]") {
    using namespace fixtures::hole_plate;
    SECTION("drilling, even with holes of the drill's size in the part") {
        Fixture f("hole_plate.step",
                  tooling::makeDrill(1, kThroughDiameter, degToRad(118.0), 40.0, 90.0));
        CHECK_THROWS_WITH(f.generate(f.addOperation("drill")), kNoHoles);
        // A selected hole is drilled.
        const toolpath::Toolpath tp =
            f.generate(f.addOperation("drill", {f.holeAt(kThroughX, kThroughY)}));
        CHECK(tp.cycles.size() == 1);
    }
    SECTION("tapping, thread milling and boring") {
        tooling::Tool tap = tooling::makeDefaultTool(tooling::ToolType::Tap, 1, 10.0);
        tap.mill.threadPitch = 1.5;
        Fixture f("hole_plate.step", tap);
        CHECK_THROWS_WITH(f.generate(f.addOperation("tap")), kNoHoles);
        ::ocam::test::edit(f.doc).modify("thread mill", [&](Project& p) {
            tooling::Tool mill = tooling::makeDefaultTool(tooling::ToolType::ThreadMill, 2, 6.0);
            mill.mill.threadPitch = 1.5;
            p.tools.tools.push_back(testing::withPreset(mill));
            tooling::Tool reamer = tooling::makeDefaultTool(tooling::ToolType::Reamer, 3, 10.0);
            p.tools.tools.push_back(testing::withPreset(reamer));
        });
        const auto use = [&](const Uuid& op, std::size_t tool) {
            ::ocam::test::edit(f.doc).modify("tool", [&](Project& p) {
                p.findOperation(op)->toolId = p.tools.tools[tool].id;
                p.findOperation(op)->presetId = p.tools.tools[tool].presets.front().id;
            });
            return op;
        };
        CHECK_THROWS_WITH(
            f.generate(use(f.addOperation("threadmill", {}, Json{{"major_diameter", 12.0}}), 1)),
            kNoHoles);
        CHECK_THROWS_WITH(f.generate(use(f.addOperation("bore"), 2)), kNoHoles);
    }
    SECTION("an external thread: no bosses") {
        using namespace fixtures::boss_plate;
        tooling::Tool mill = tooling::makeDefaultTool(tooling::ToolType::ThreadMill, 1, 6.0);
        mill.mill.threadPitch = 1.5;
        Fixture f("boss_plate.step", mill);
        CHECK_THROWS_WITH(
            f.generate(f.addOperation(
                "threadmill", {}, Json{{"side", "external"}, {"major_diameter", kBossDiameter}})),
            "No bosses selected: pick boss faces in the Geometry tab");
    }
    SECTION("a project saved with nothing selected opens empty and is refused the same way") {
        Fixture f("hole_plate.step",
                  tooling::makeDrill(1, kThroughDiameter, degToRad(118.0), 40.0, 90.0));
        const Uuid id = f.addOperation("drill");
        const std::filesystem::path file =
            std::filesystem::temp_directory_path() / "ocam-hole-selection-test.ocam";
        f.doc.save(file);
        const Document reopened = Document::open(file);
        std::filesystem::remove(file);
        const Setup* owner = nullptr;
        const Operation* op = reopened.project().findOperation(id, &owner);
        REQUIRE(op);
        CHECK(op->geometry.empty());
        CHECK_THROWS_WITH(generateToolpath(reopened, *owner, *op, f.cancel, f.progress), kNoHoles);
    }
}

TEST_CASE("picking all holes of the same size", "[document][holes][selection]") {
    using namespace fixtures::hole_levels;
    Fixture f("hole_levels.step", tooling::makeDrill(1, kDiameter, degToRad(118.0), 40.0, 90.0));
    const ShapeRef picked = f.holeAt(kHighA[0], kHighA[1]);

    SECTION("at any Z: every hole of its diameter, within 0.05 mm, drillable from the top") {
        const std::vector<ShapeRef> refs = sameSizeHoles(f.doc, f.setup(), picked, false, false);
        REQUIRE(refs.size() == 6);
        CHECK(std::count(refs.begin(), refs.end(), picked) == 1); // the picked face itself
        // One face for each hole, each a hole of its own.
        CHECK(f.drilled(refs) == std::set<std::pair<long, long>>{xy(kHighA), xy(kHighB),
                                                                 xy(kHighNear), xy(kLowA),
                                                                 xy(kLowB), xy(kLowBlind)});
    }
    SECTION("on the same Z level: only those whose top is the picked hole's") {
        const std::vector<ShapeRef> refs = sameSizeHoles(f.doc, f.setup(), picked, false, true);
        REQUIRE(refs.size() == 3);
        std::set<long> tops;
        CHECK(f.drilled(refs, &tops) ==
              std::set<std::pair<long, long>>{xy(kHighA), xy(kHighB), xy(kHighNear)});
        CHECK(tops.size() == 1);
        // From the low level, the low level's.
        const std::vector<ShapeRef> low =
            sameSizeHoles(f.doc, f.setup(), f.holeAt(kLowB[0], kLowB[1]), false, true);
        CHECK(f.drilled(low) ==
              std::set<std::pair<long, long>>{xy(kLowA), xy(kLowB), xy(kLowBlind)});
    }
    SECTION("another size: only its own") {
        const ShapeRef other = f.holeAt(kHighOther[0], kHighOther[1]);
        const std::vector<ShapeRef> refs = sameSizeHoles(f.doc, f.setup(), other, false, false);
        CHECK(refs == std::vector<ShapeRef>{other});
    }
    SECTION("holes selected already are not added again, by any of their faces") {
        const ShapeRef lowA = f.holeAt(kLowA[0], kLowA[1], true);
        const std::vector<ShapeRef> refs =
            sameSizeHoles(f.doc, f.setup(), picked, false, false, {picked, lowA});
        CHECK(refs.size() == 5);
        CHECK(std::none_of(refs.begin(), refs.end(), [&](const ShapeRef& r) {
            return r.sameShape(f.holeAt(kLowA[0], kLowA[1]));
        }));
    }
    SECTION("a face that is no hole's wall adds nothing") {
        ShapeRef top;
        for (const auto& pf : cad::findPlanarFaces(f.model())) {
            if (std::abs(pf.height - kHigh) < 1e-6) {
                top = {f.modelId, cad::SubShapeType::Face, pf.face,
                       cad::signatureOf(f.model(), cad::SubShapeType::Face, pf.face)};
            }
        }
        REQUIRE(top.index > 0);
        CHECK(sameSizeHoles(f.doc, f.setup(), top, false, false).empty());
    }
}
