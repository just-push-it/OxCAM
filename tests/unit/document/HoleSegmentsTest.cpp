// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Top height of hole operations and "Include hole segments" (DL-0135): what the R plane of each
// hole is measured from, and the projects saved before hole operations had a Top height.

#include "DocumentProbe.hpp"
#include "FixtureSpecs.hpp"
#include "TestProject.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::document;
using namespace ocam::fixtures::hole_segments;
using Catch::Matchers::WithinAbs;

namespace {

struct Fixture {
    Document doc;
    Uuid modelId;
    Uuid setupId;
    CancelToken cancel;
    NullProgress progress;
    double top = 0.0; ///< The block's top in the WCS.

    Fixture() {
        modelId = ::ocam::test::edit(doc).importModel(
            std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_segments.step", cancel, progress);
        setupId = ::ocam::test::edit(doc).addSetup(modelId);
        top = kHeight - setup().wcs.origin.z();
    }

    const Setup& setup() const { return *doc.project().findSetup(setupId); }

    /// A wall of the Ø8 hole about (x, y).
    ShapeRef holeAt(double x, double y) const {
        const cad::Model& model = *doc.model(modelId);
        for (const cad::Hole& h : cad::findHoles(model)) {
            if (std::hypot(h.entry.x() - x, h.entry.y() - y) < 1e-6 &&
                std::abs(h.diameter - kSlotWidth) < 1e-6) {
                const int face = h.faces.front();
                return {modelId, cad::SubShapeType::Face, face,
                        cad::signatureOf(model, cad::SubShapeType::Face, face)};
            }
        }
        FAIL("no hole at " << x << ", " << y);
        return {};
    }

    Uuid add(const std::string& type, tooling::Tool tool, std::vector<ShapeRef> geometry,
             Json parameters = Json::object()) {
        tool = testing::withPreset(std::move(tool));
        Operation op;
        op.name = type;
        op.type = type;
        op.toolId = tool.id;
        op.presetId = tool.presets.front().id;
        op.geometry = std::move(geometry);
        op.parameters = std::move(parameters);
        op.heights = defaultHeights(op); // as an operation added in the app starts
        ::ocam::test::edit(doc).modify("op", [&](Project& p) {
            p.tools.tools.push_back(tool);
            p.findSetup(setupId)->operations.push_back(op);
        });
        return op.id;
    }

    void change(const Uuid& id, const std::function<void(Operation&)>& how) {
        ::ocam::test::edit(doc).modify("change", [&](Project& p) { how(*p.findOperation(id)); });
    }
    void include(const Uuid& id, bool on = true) {
        change(id, [&](Operation& o) { o.parameters["include_hole_segments"] = on; });
    }

    toolpath::Toolpath generate(const Uuid& id) {
        const Setup* owner = nullptr;
        const Operation* op = doc.project().findOperation(id, &owner);
        return generateToolpath(doc, *owner, *op, cancel, progress);
    }

    /// The R plane and bottom of the cycle at (x, y) in the model.
    std::pair<double, double> cycleAt(const toolpath::Toolpath& tp, double x, double y) const {
        const Vec3& origin = setup().wcs.origin;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::Cycle &&
                std::hypot(m.end.x() + origin.x() - x, m.end.y() + origin.y() - y) < 1e-3) {
                const toolpath::DrillCycle& c = tp.cycles.at(static_cast<std::size_t>(m.cycle));
                return {c.retractZ, c.bottomZ};
            }
        }
        FAIL("no cycle at " << x << ", " << y);
        return {};
    }
};

tooling::Tool drill() {
    return tooling::makeDrill(1, 6.0, degToRad(118.0), 60.0, 100.0);
}

} // namespace

TEST_CASE("the round faces on a hole's axis above it", "[cad][holes][segments]") {
    const cad::Model model =
        cad::Model::importStep(std::filesystem::path(OCAM_FIXTURE_DIR) / "hole_segments.step");
    const std::vector<cad::RoundSegment> segments = cad::roundSegments(model);
    int slotEnds = 0;
    for (const cad::Hole& h : cad::findHoles(model)) {
        if (std::abs(h.diameter - kSlotWidth) > 1e-6) {
            CHECK_THAT(cad::segmentsAbove(segments, h), WithinAbs(0.0, 1e-9)); // the wide slot's
            continue;
        }
        const bool slot = std::abs(h.entry.y() - kSlotY) < 1e-6 && h.entry.x() < kBlindX - 1.0;
        const bool sink = std::abs(h.entry.x() - kSinkX) < 1e-6;
        slotEnds += slot ? 1 : 0;
        CAPTURE(h.entry.x(), h.entry.y());
        CHECK_THAT(cad::segmentsAbove(segments, h), WithinAbs(slot   ? kWideDepth
                                                              : sink ? kSinkDepth
                                                                     : 0.0,
                                                              1e-6));
    }
    CHECK(slotEnds == 2);
}

TEST_CASE("the Feed height is above each hole's top, with its segments when they are included",
          "[document][generate][holes][segments]") {
    Fixture f;
    const Uuid id = f.add("drill", drill(),
                          {f.holeAt(kSlotX0, kSlotY), f.holeAt(kSinkX, kSinkY),
                           f.holeAt(kPlainX, kPlainY), f.holeAt(kBlindX, kBlindY1)});
    const auto planes = [&](const toolpath::Toolpath& tp) {
        return std::vector<double>{
            f.cycleAt(tp, kSlotX0, kSlotY).first, f.cycleAt(tp, kSinkX, kSinkY).first,
            f.cycleAt(tp, kPlainX, kPlainY).first, f.cycleAt(tp, kBlindX, kBlindY1).first};
    };
    const auto check = [&](const std::vector<double>& got, const std::vector<double>& want) {
        for (std::size_t i = 0; i < want.size(); ++i) {
            CAPTURE(i);
            CHECK_THAT(got.at(i), WithinAbs(want[i], 1e-6));
        }
    };
    const toolpath::Toolpath off = f.generate(id);
    check(planes(off),
          {f.top - kWideDepth + 2.0, f.top - kSinkDepth + 2.0, f.top + 2.0, f.top + 2.0});
    f.include(id);
    const toolpath::Toolpath on = f.generate(id);
    check(planes(on), std::vector<double>(4, f.top + 2.0));
    // The bottoms stay.
    for (const auto& [x, y] : {std::pair{kSlotX0, kSlotY}, std::pair{kSinkX, kSinkY}}) {
        CHECK_THAT(f.cycleAt(on, x, y).second, WithinAbs(f.cycleAt(off, x, y).second, 1e-9));
    }
    // One measured from each hole's top too: from the picked hole's.
    f.change(id, [](Operation& o) {
        o.heights.bottom = {HeightRef::HoleTop, -4.0, std::nullopt};
        o.parameters["depth_mode"] = "tip";
    });
    CHECK_THAT(f.cycleAt(f.generate(id), kSlotX0, kSlotY).second,
               WithinAbs(f.top - kWideDepth - 4.0, 1e-6));

    // The Top's own offset, and one height for all, carry the Feed with them.
    f.change(id, [](Operation& o) { o.heights.top.offset = 1.5; });
    check(planes(f.generate(id)), std::vector<double>(4, f.top + 3.5));
    f.include(id, false);
    f.change(id, [](Operation& o) { o.heights.top = {HeightRef::PartTop, 0.5, std::nullopt}; });
    check(planes(f.generate(id)), std::vector<double>(4, f.top + 2.5));

    // A Retract measured from each hole's top: from the highest.
    f.change(id, [](Operation& o) {
        o.heights.top = {HeightRef::HoleTop, 0.0, std::nullopt};
        o.heights.retract = {HeightRef::TopHeight, 9.0, std::nullopt};
    });
    CHECK_THAT(operationHeights(f.doc, f.setup(), *f.doc.project().findOperation(id)).retract,
               WithinAbs(f.top + 9.0, 1e-6));
}

TEST_CASE("a thread is as long with the hole's segments included", "[document][holes][segments]") {
    Fixture f;
    auto tool = tooling::makeDefaultTool(tooling::ToolType::ThreadMill, 1, 6.0);
    tool.mill.threadPitch = 1.25;
    const Uuid id = f.add("threadmill", tool, {f.holeAt(kSinkX, kSinkY)}, Json{{"pitch", 1.25}});
    const auto arcs = [](const toolpath::Toolpath& tp) {
        std::vector<double> z;
        for (const toolpath::Move& m : tp.moves) {
            if (m.kind == toolpath::MoveKind::ArcCW || m.kind == toolpath::MoveKind::ArcCCW) {
                z.push_back(m.end.z());
            }
        }
        return z;
    };
    const std::vector<double> off = arcs(f.generate(id));
    REQUIRE_FALSE(off.empty());
    f.include(id);
    CHECK(arcs(f.generate(id)) == off);
}

TEST_CASE("hole operations saved before they had a Top height keep their heights",
          "[document][io][legacy][holes][segments]") {
    Fixture f;
    const Uuid id = f.add("drill", drill(), {f.holeAt(kSlotX0, kSlotY)});
    // As version 4 has it, with these rows.
    const auto reopened = [&](const Json& heights) {
        Json saved = toJson(f.doc.project());
        saved["version"] = 4;
        saved["setups"][0]["operations"][0]["heights"] = heights;
        const Project p = projectFromJson(saved);
        return effectiveHeights(*p.findOperation(id));
    };
    const HeightSetting eachTop{HeightRef::HoleTop, 0.0, std::nullopt};
    // No Feed stored, and the Top it never used: 2 mm above each hole's top.
    OperationHeights h = reopened(Json{{"top", {{"from", "part_top"}, {"offset", 4.0}}}});
    CHECK(h.feed == HeightSetting{HeightRef::TopHeight, 2.0, std::nullopt});
    CHECK(h.top == eachTop);
    // Every row stored; "Top height" was the stock's top.
    h = reopened(Json{{"clearance", {{"from", "retract"}, {"offset", 5.08}}},
                      {"retract", {{"from", "top"}, {"offset", 6.0}}},
                      {"feed", {{"from", "top"}, {"offset", 3.0}}},
                      {"top", {{"from", "part_top"}, {"offset", 0.0}}},
                      {"bottom", {{"from", "hole_bottom"}, {"offset", 0.0}}}});
    CHECK(h.feed == HeightSetting{HeightRef::StockTop, 3.0, std::nullopt});
    CHECK(h.retract == HeightSetting{HeightRef::StockTop, 6.0, std::nullopt});
    CHECK(h.top == eachTop);
    // From each hole's top, as most were saved.
    h = reopened(Json{{"feed", {{"from", "hole_top"}, {"offset", 1.0}}}});
    CHECK(h.feed == HeightSetting{HeightRef::HoleTop, 1.0, std::nullopt});
    // Saved by this version, everything stays as set.
    f.change(id, [](Operation& o) {
        o.heights.top = {HeightRef::PartTop, 1.0, std::nullopt};
        o.heights.feed = {HeightRef::TopHeight, 3.0, std::nullopt};
    });
    CHECK(projectFromJson(toJson(f.doc.project())).findOperation(id)->heights ==
          f.doc.project().findOperation(id)->heights);
}

TEST_CASE("a project saved by 0.5.3 opens with its hole operations' heights as they were",
          "[document][io][legacy][holes][segments]") {
    // Written by 0.5.3, version 4 (tests/fixtures/project-v4; never regenerate it).
    const auto file =
        std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/project-v4/hole_heights.json";
    const Json v4 = parseJson(readFileBytes(file), "hole_heights.json");
    REQUIRE(v4.at("version") == 4);
    const Project p = projectFromJson(v4, "hole_heights.json");
    const auto of = [&](const std::string& name) {
        for (const Operation& op : p.setups.front().operations) {
            if (op.name == name) {
                return effectiveHeights(op);
            }
        }
        FAIL("no operation " << name);
        return OperationHeights{};
    };
    const HeightSetting eachTop{HeightRef::HoleTop, 0.0, std::nullopt};
    for (const char* name : {"Drill 6.6", "Never edited"}) {
        CAPTURE(name);
        CHECK(of(name).feed == HeightSetting{HeightRef::HoleTop, 2.0, std::nullopt});
        CHECK(of(name).top == eachTop);
    }
    const OperationHeights top = of("From the top height");
    CHECK(top.feed == HeightSetting{HeightRef::StockTop, 3.0, std::nullopt});
    CHECK(top.retract == HeightSetting{HeightRef::StockTop, 6.0, std::nullopt});
    CHECK(top.top == eachTop);
    CHECK(of("One height for all").feed == HeightSetting{HeightRef::PartTop, 1.5, std::nullopt});
    // A Bore had its Top height already.
    CHECK(of("Counterbores").feed == HeightSetting{HeightRef::TopHeight, 2.0, std::nullopt});
    CHECK(of("Counterbores").top == HeightSetting{HeightRef::Geometry, 0.0, std::nullopt});
}
