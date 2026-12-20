// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A new tool has the cutting diameter it is given (#407): a face mill, a slot cutter and a
// dovetail cutter too, with their neck, shank and body following from it and the tool valid.

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Project.hpp>
#include <ocam/tooling/Tool.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;

namespace {

/// The shape every tool of these types keeps, whatever its diameter.
void checkProportions(const tooling::Tool& t, double diameter) {
    INFO(tooling::toString(t.type) << " at " << diameter);
    CHECK(t.mill.diameter == diameter);
    CHECK(t.validate().empty());
    CHECK(t.mill.shankDiameter > 0.0);
    CHECK(t.mill.shankDiameter < diameter);
    CHECK(t.mill.fluteLength > 0.0);
    CHECK(t.mill.overallLength > t.mill.fluteLength);
    if (t.type == tooling::ToolType::SlotCutter || t.type == tooling::ToolType::Dovetail) {
        CHECK(t.mill.neckDiameter > 0.0);
        CHECK(t.mill.neckDiameter < diameter);
    }
    if (t.type == tooling::ToolType::Dovetail) {
        CHECK(t.mill.neckDiameter / 2.0 < tooling::dovetailTopRadius(t.mill));
    }
    if (t.type == tooling::ToolType::FaceMill) {
        CHECK(t.mill.bodyLength >= t.mill.fluteLength);
    }
}

} // namespace

TEST_CASE("new tools: the cutting diameter given, its proportions from it", "[tooling][new_tool]") {
    for (const tooling::ToolType type : tooling::allToolTypes()) {
        if (tooling::isTurningTool(type) || type == tooling::ToolType::BarPuller) {
            continue; // an insert has no diameter; a bar puller's is the bar's it grips
        }
        for (const double d : {8.0, 20.0}) {
            const tooling::Tool t = tooling::makeDefaultTool(type, 1, d);
            INFO(tooling::toString(type) << " at " << d);
            CHECK(t.mill.diameter == d);
            CHECK(t.validate().empty());
        }
    }
    for (const double d : {6.0, 20.0, 50.0, 100.0}) {
        checkProportions(tooling::makeDefaultTool(tooling::ToolType::FaceMill, 1, d), d);
        checkProportions(tooling::makeDefaultTool(tooling::ToolType::SlotCutter, 1, d), d);
        checkProportions(tooling::makeDefaultTool(tooling::ToolType::Dovetail, 1, d), d);
    }
}

TEST_CASE("new tools: with no diameter, the type's typical size", "[tooling][new_tool]") {
    // The tool library's New tool and the commands without a diameter: as before #407.
    const tooling::Tool face = tooling::makeDefaultTool(tooling::ToolType::FaceMill, 1);
    CHECK(face.mill.diameter == 50.0);
    CHECK(face.mill.shankDiameter == 20.0);
    CHECK(face.mill.bodyLength == 40.0);
    CHECK(face.mill.overallLength == 60.0);
    const tooling::Tool slot = tooling::makeDefaultTool(tooling::ToolType::SlotCutter, 1);
    CHECK(slot.mill.diameter == 30.0);
    CHECK(slot.mill.neckDiameter == 10.0);
    const tooling::Tool dovetail = tooling::makeDefaultTool(tooling::ToolType::Dovetail, 1);
    CHECK(dovetail.mill.diameter == 20.0);
    CHECK(dovetail.mill.neckDiameter == 10.0);
    CHECK(tooling::makeDefaultTool(tooling::ToolType::FlatEndMill, 1).mill.diameter == 10.0);
    for (const tooling::ToolType type : {tooling::ToolType::FaceMill, tooling::ToolType::SlotCutter,
                                         tooling::ToolType::Dovetail}) {
        CHECK(tooling::makeDefaultTool(type, 1).mill.diameter == tooling::typicalDiameter(type));
    }
}

TEST_CASE("new tools: toollib.add makes a face mill of the diameter given", "[tooling][new_tool]") {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "oxcam-new-tool-diameter";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path file = dir / "face.ocamtools";
    (void)cmd::runLibrary(file, "toollib.new", Json{{"name", "Face"}});
    (void)cmd::runLibrary(file, "toollib.add",
                          Json{{"type", "face_mill"}, {"number", 1}, {"diameter", 50.0}});
    (void)cmd::runLibrary(file, "toollib.add",
                          Json{{"type", "dovetail_cutter"}, {"number", 2}, {"diameter", 10.0}});
    const tooling::ToolLibrary lib = tooling::loadToolLibrary(file);
    REQUIRE(lib.tools.size() == 2);
    checkProportions(lib.tools[0], 50.0);
    checkProportions(lib.tools[1], 10.0);
    std::filesystem::remove_all(dir);
}

TEST_CASE("new tools: tool.add makes a slot cutter of the diameter given", "[tooling][new_tool]") {
    Document doc = cmd::newProject(Json{{"name", "Slots"}});
    (void)cmd::run(doc, "tool.add",
                   Json{{"type", "slot_cutter"}, {"number", 3}, {"diameter", 20.0}});
    (void)cmd::run(doc, "tool.add", Json{{"type", "face_mill"}, {"number", 4}, {"diameter", 63.0}});
    const tooling::Tool* slot = doc.project().tools.findToolByNumber(3);
    const tooling::Tool* face = doc.project().tools.findToolByNumber(4);
    REQUIRE(slot);
    REQUIRE(face);
    checkProportions(*slot, 20.0);
    checkProportions(*face, 63.0);
    // Its geometry given beside the diameter is kept: a wider neck than the default's.
    (void)cmd::run(doc, "tool.add",
                   Json{{"type", "slot_cutter"},
                        {"number", 5},
                        {"diameter", 20.0},
                        {"fields", Json{{"geometry", Json{{"neck_diameter", 8.0}}}}}});
    const tooling::Tool* wide = doc.project().tools.findToolByNumber(5);
    REQUIRE(wide);
    CHECK(wide->mill.diameter == 20.0);
    CHECK(wide->mill.neckDiameter == 8.0);
    CHECK(wide->validate().empty());
}

TEST_CASE("new tools: a type change keeps the diameter and the stickout set",
          "[tooling][new_tool]") {
    // A 10 mm end mill 60 long, all of it out of the holder (ADR-0013: the stickout is the
    // user's, the new type's overall length a default).
    tooling::Tool mill = tooling::makeDefaultTool(tooling::ToolType::FlatEndMill, 4, 10.0);
    mill.mill.overallLength = 60.0;
    mill.stickout = 60.0;
    REQUIRE(mill.validate().empty());
    for (const tooling::ToolType type :
         {tooling::ToolType::FaceMill, tooling::ToolType::SlotCutter, tooling::ToolType::Dovetail,
          tooling::ToolType::BallEndMill, tooling::ToolType::Drill}) {
        const tooling::Tool t = tooling::retypedTool(mill, type);
        INFO(tooling::toString(type));
        CHECK(t.type == type);
        CHECK(t.id == mill.id);
        CHECK(t.number == 4);
        CHECK(t.mill.diameter == 10.0);
        CHECK(t.stickout == 60.0);
        CHECK(t.mill.overallLength >= 60.0);
        CHECK(t.validate().empty());
    }
    // No stickout of its own (the overall length) stays so; a short one is kept, and the new
    // type's overall length with it.
    mill.stickout = 0.0;
    CHECK(tooling::retypedTool(mill, tooling::ToolType::FaceMill).stickout == 0.0);
    mill.stickout = 30.0;
    const tooling::Tool face = tooling::retypedTool(mill, tooling::ToolType::FaceMill);
    CHECK(face.stickout == 30.0);
    CHECK(face.mill.overallLength ==
          tooling::makeDefaultTool(tooling::ToolType::FaceMill, 4, 10.0).mill.overallLength);
    // A turning tool has no stickout.
    mill.stickout = 60.0;
    CHECK(tooling::retypedTool(mill, tooling::ToolType::TurningInsert).stickout == 0.0);
}
