// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The documents below are written by hand with made-up tools (docs/ip/IP-POLICY.md): no exported
// library is part of the repository.

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Math.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/tooling/FusionImport.hpp>
#include <ocam/tooling/Profile.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::tooling;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

/// A two-step holder, 50 mm from its face to the gauge line.
const char* const kHolder = R"({
  "description": "Test chuck", "guid": "{11111111-2222-4333-8444-555555555555}",
  "product-id": "TC-50", "vendor": "Made Up", "type": "holder", "unit": "millimeters",
  "segments": [
    {"height": 30, "lower-diameter": 20, "upper-diameter": 30},
    {"height": 20, "lower-diameter": 44, "upper-diameter": 44}
  ]})";

Json library(const std::string& entries) {
    return parseJson("{\"data\": [" + entries + "], \"version\": 1}", "test");
}

bool hasNote(const ImportedTools& in, const std::string& part) {
    return std::any_of(in.notes.begin(), in.notes.end(),
                       [&](const std::string& n) { return n.find(part) != std::string::npos; });
}

} // namespace

TEST_CASE("an exported end mill: geometry, holder and presets as the file states them",
          "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(std::string(R"({
      "type": "bull nose end mill", "unit": "millimeters", "description": "Test 12 R2",
      "guid": "aaaaaaaa-0000-4000-8000-000000000001", "BMC": "carbide", "vendor": "Made Up",
      "product-id": "MU-12", "product-link": "https://example.invalid/mu-12",
      "geometry": {"DC": 12, "LCF": 30, "OAL": 90, "SFDM": 12, "NOF": 3, "RE": 2, "LB": 40,
                   "shoulder-diameter": 12, "shoulder-length": 30},
      "post-process": {"number": 0, "comment": "three flutes"},
      "start-values": {"presets": [{
        "guid": "bbbbbbbb-0000-4000-8000-000000000001", "name": "Aluminium rough",
        "v_c": 282.74333882308139, "n": 7500, "f_z": 0.1, "v_f": 2250,
        "v_f_plunge": 600, "v_f_ramp": 750, "v_f_leadIn": 2250, "v_f_leadOut": 2250,
        "v_f_transition": 1800,
        "ramp-angle": 2.5, "stepdown": 18, "use-stepdown": true, "stepover": 6,
        "use-stepover": false, "tool-coolant": "flood"}]},
      "holder": )") + kHolder + "}"),
                                               "test");
    REQUIRE(in.tools.size() == 1);
    REQUIRE(in.holders.size() == 1);
    const Tool& t = in.tools.front();
    CHECK(t.type == ToolType::BullNoseEndMill);
    CHECK(t.id.toString() == "aaaaaaaa-0000-4000-8000-000000000001");
    CHECK(t.name == "Test 12 R2");
    CHECK(t.number == 0); // none yet, as the file has it
    CHECK(t.comment == "three flutes");
    CHECK(t.material == "carbide");
    CHECK(t.partNumber == "MU-12");
    CHECK(t.productUrl == "https://example.invalid/mu-12");
    CHECK(t.unit == LengthUnit::Millimeter);
    CHECK(t.mill.diameter == 12.0);
    CHECK(t.mill.cornerRadius == 2.0);
    CHECK(t.mill.fluteLength == 30.0);
    CHECK(t.mill.overallLength == 90.0);
    CHECK(t.mill.flutes == 3);
    CHECK(t.mill.neckDiameter == 0.0); // the shoulder is as wide as the cutter: no neck
    CHECK(t.stickout == 40.0);
    CHECK(t.validate().empty());

    // The holder: its id without the braces, its outline from the face up to the gauge line.
    const Holder& h = in.holders.front();
    CHECK(t.holderId == h.id);
    CHECK(h.id.toString() == "11111111-2222-4333-8444-555555555555");
    CHECK(h.name == "Test chuck");
    CHECK(h.partNumber == "TC-50");
    CHECK(h.validate().empty());
    CHECK(h.length() == 50.0);
    CHECK(h.maxRadius() == 22.0);
    REQUIRE(h.profile.vertices().size() == 6);
    CHECK(h.profile.vertices()[1].p == Vec2(10.0, 0.0));
    CHECK(h.profile.vertices()[2].p == Vec2(15.0, 30.0));
    CHECK(h.profile.vertices()[3].p == Vec2(22.0, 30.0));
    CHECK(gaugeLength(t, &h) == 90.0);
    CHECK_FALSE(h.gaugeLine); // the file gives none: the top of the segments

    // The preset: what the editors show is what the file states (ADR-0004).
    REQUIRE(t.presets.size() == 1);
    const CuttingPreset& p = t.presets.front();
    CHECK(p.name == "Aluminium rough");
    CHECK(p.id.toString() == "bbbbbbbb-0000-4000-8000-000000000001");
    CHECK_THAT(p.spindleSpeed(t.mill.diameter) * 60.0, WithinRel(7500.0, 1e-12));
    CHECK_THAT(p.feedRate(t.mill.diameter, t.mill.flutes) * 60.0, WithinRel(2250.0, 1e-12));
    CHECK(p.feedPerTooth == 0.1);
    CHECK(p.plungeFeed == 10.0); // mm/s
    CHECK(p.rampFeed == 12.5);
    CHECK(p.leadFeed == 37.5);
    CHECK(p.linkFeed == 30.0); // its transition feed
    CHECK_THAT(p.rampAngle, WithinRel(degToRad(2.5), 1e-12));
    CHECK(p.axialDepth == 18.0);
    CHECK(p.radialDepth == 0.0); // not in use in the file
    CHECK(p.coolant == Coolant::Flood);
    CHECK(in.notes.empty());
}

TEST_CASE("inch tools: lengths, cutting speed in ft/min, feeds in in/min", "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(R"({
      "type": "flat end mill", "unit": "inches", "description": "Half inch",
      "guid": "aaaaaaaa-0000-4000-8000-000000000002",
      "geometry": {"DC": 0.5, "LCF": 1.25, "OAL": 3, "SFDM": 0.5, "NOF": 2, "LB": 1.5},
      "post-process": {"number": 7, "comment": ""},
      "start-values": {"presets": [{"name": "A", "v_c": 500, "n": 3819.7186342054883,
        "f_z": 0.002, "v_f_plunge": 10, "tool-coolant": "tool"}]}})"),
                                               "test");
    REQUIRE(in.tools.size() == 1);
    const Tool& t = in.tools.front();
    CHECK(t.unit == LengthUnit::Inch);
    CHECK(t.number == 7);
    CHECK_THAT(t.mill.diameter, WithinRel(12.7, 1e-12));
    REQUIRE(t.presets.size() == 1);
    const CuttingPreset& p = t.presets.front();
    CHECK_THAT(p.surfaceSpeed, WithinRel(500.0 * 304.8 / 60.0, 1e-12));
    CHECK_THAT(p.feedPerTooth, WithinRel(0.0508, 1e-12));
    CHECK_THAT(p.plungeFeed, WithinRel(254.0 / 60.0, 1e-12));
    CHECK(p.coolant == Coolant::ThroughTool);
    // What the file does not state stays 0: nothing is made up.
    CHECK(p.rampFeed == 0.0);
    CHECK(p.leadFeed == 0.0);
    CHECK(p.linkFeed == 0.0);
    CHECK(p.rampAngle == 0.0);
    CHECK(in.notes.empty());
}

TEST_CASE("a drill's feed, given per revolution or as a plunge feed", "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(R"({
      "type": "drill", "unit": "millimeters", "description": "Drill 8",
      "guid": "aaaaaaaa-0000-4000-8000-000000000003",
      "geometry": {"DC": 8, "LCF": 40, "OAL": 90, "SFDM": 8, "NOF": 2, "SIG": 140, "LB": 55},
      "post-process": {"number": 1},
      "start-values": {"presets": [
        {"name": "per rev", "v_c": 80, "n": 3183.0988618379069, "f_n": 0.2,
         "use-feed-per-revolution": true, "tool-coolant": "air"},
        {"name": "plunge", "v_c": 80, "n": 3183.0988618379069, "v_f_plunge": 500,
         "use-feed-per-revolution": false, "tool-coolant": "air"}]}})"),
                                               "test");
    REQUIRE(in.tools.size() == 1);
    const Tool& t = in.tools.front();
    CHECK(t.type == ToolType::Drill);
    CHECK_THAT(t.mill.tipAngle, WithinRel(degToRad(140.0), 1e-12));
    CHECK(t.validate().empty());
    REQUIRE(t.presets.size() == 2);
    // 0.2 mm per revolution with two flutes: 0.1 per tooth, the same feed rate.
    CHECK(t.presets[0].feedPerTooth == 0.1);
    CHECK(t.presets[0].plungeFeed == 0.0); // the file gives none
    CHECK(t.presets[0].coolant == Coolant::Air);
    // 500 mm/min: the drilling feed rate the editors show is 500.
    CHECK_THAT(t.presets[1].feedRate(t.mill.diameter, t.mill.flutes) * 60.0,
               WithinRel(500.0, 1e-12));
    CHECK_THAT(t.presets[1].plungeFeed * 60.0, WithinRel(500.0, 1e-12));
    CHECK(hasNote(in, "1 drill preset(s) give the feed per revolution"));
    CHECK(hasNote(in, "1 drill preset(s) give the feed as a plunge feed rate"));
}

TEST_CASE("tool types: what maps, what is left out", "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(R"(
      {"type": "ball end mill", "unit": "millimeters", "description": "Ball",
       "geometry": {"DC": 6, "LCF": 12, "OAL": 50, "SFDM": 6, "NOF": 2}},
      {"type": "bull nose end mill", "unit": "millimeters", "description": "No radius",
       "geometry": {"DC": 6, "LCF": 12, "OAL": 50, "SFDM": 6, "NOF": 2, "RE": 0}},
      {"type": "chamfer mill", "unit": "millimeters", "description": "Chamfer",
       "geometry": {"DC": 10, "LCF": 5, "OAL": 60, "SFDM": 10, "NOF": 4, "TA": 45,
                    "tip-diameter": 0.5}},
      {"type": "counter sink", "unit": "millimeters", "description": "Countersink",
       "geometry": {"DC": 10, "LCF": 5, "OAL": 60, "SFDM": 8, "NOF": 3, "SIG": 82,
                    "tip-diameter": 2}},
      {"type": "tap right hand", "unit": "millimeters", "description": "M6",
       "geometry": {"DC": 6, "LCF": 15, "OAL": 80, "SFDM": 6, "NOF": 3, "TP": 1}},
      {"type": "thread mill", "unit": "millimeters", "description": "Thread mill",
       "geometry": {"DC": 5, "LCF": 2, "OAL": 60, "SFDM": 6, "NOF": 3, "TPN": 0.5, "TPX": 1.5,
                    "shoulder-diameter": 3, "shoulder-length": 15}},
      {"type": "slot mill", "unit": "millimeters", "description": "Saw",
       "geometry": {"DC": 60, "LCF": 1.5, "OAL": 100, "SFDM": 8, "NOF": 30,
                    "shoulder-diameter": 8, "shoulder-length": 1.5}},
      {"type": "lollipop mill", "unit": "millimeters", "description": "Lollipop",
       "geometry": {"DC": 10, "LCF": 8, "OAL": 100, "SFDM": 6, "NOF": 4,
                    "shoulder-diameter": 6, "shoulder-length": 40}},
      {"type": "face mill", "unit": "millimeters", "description": "Shoulder mill",
       "geometry": {"DC": 50, "LCF": 10, "OAL": 40, "SFDM": 22, "NOF": 5, "RE": 0.8, "TA": 0}},
      {"type": "face mill", "unit": "millimeters", "description": "Leaning face mill",
       "geometry": {"DC": 50, "DCX": 58, "LCF": 4, "OAL": 40, "SFDM": 22, "NOF": 5, "RE": 0,
                    "TA": 45, "shoulder-diameter": 58, "shoulder-length": 20}},
      {"type": "face mill", "unit": "millimeters", "description": "Odd face mill",
       "geometry": {"DC": 50, "DCX": 60, "LCF": 4, "OAL": 40, "SFDM": 22, "NOF": 5, "TA": 45,
                    "shoulder-diameter": 50, "shoulder-length": 20}},
      {"type": "dovetail mill", "unit": "millimeters", "description": "Dovetail",
       "geometry": {"DC": 12, "LCF": 4, "OAL": 60, "SFDM": 8, "NOF": 3, "TA": 45}},
      {"type": "probe", "unit": "millimeters", "description": "Probe",
       "geometry": {"DC": 6, "SFDM": 4, "LB": 100}},
      {"type": "boring bar", "unit": "millimeters", "description": "Unknown type",
       "geometry": {"DC": 6}},
      {"type": "flat end mill", "unit": "furlongs", "description": "Odd unit",
       "geometry": {"DC": 6}})"),
                                               "test");
    const auto find = [&](const std::string& name) -> const Tool* {
        const auto it = std::find_if(in.tools.begin(), in.tools.end(),
                                     [&](const Tool& t) { return t.name == name; });
        return it == in.tools.end() ? nullptr : &*it;
    };
    REQUIRE(in.tools.size() == 13);
    CHECK(find("Ball")->type == ToolType::BallEndMill);
    CHECK(find("Ball")->number == 0); // the file gives none
    CHECK(find("Ball")->validate().empty());

    CHECK(find("No radius")->type == ToolType::FlatEndMill);
    CHECK(hasNote(in, "'No radius': a bull nose end mill with no corner radius"));

    // A chamfer mill's angle is from its axis; here it is the included angle.
    CHECK(find("Chamfer")->type == ToolType::Chamfer);
    CHECK_THAT(find("Chamfer")->mill.tipAngle, WithinRel(degToRad(90.0), 1e-12));
    CHECK(find("Chamfer")->mill.tipDiameter == 0.5);
    CHECK(find("Chamfer")->validate().empty());

    CHECK(find("Countersink")->type == ToolType::Chamfer);
    CHECK_THAT(find("Countersink")->mill.tipAngle, WithinRel(degToRad(82.0), 1e-12));
    CHECK(hasNote(in, "'Countersink': a countersink"));

    CHECK(find("M6")->type == ToolType::Tap);
    CHECK(find("M6")->mill.threadPitch == 1.0);
    CHECK_FALSE(find("M6")->mill.leftHand);
    CHECK(find("M6")->validate().empty());

    // A thread mill for a range of pitches: a single-point one (DL-0112).
    CHECK(find("Thread mill")->type == ToolType::ThreadMill);
    CHECK(find("Thread mill")->mill.singlePoint);
    CHECK(find("Thread mill")->mill.minPitch == 0.5);
    CHECK(find("Thread mill")->mill.maxPitch == 1.5);
    CHECK(find("Thread mill")->mill.threadPitch == 0.0);
    CHECK(find("Thread mill")->mill.neckDiameter == 3.0);
    CHECK(find("Thread mill")->mill.neckLength == 15.0);
    CHECK(find("Thread mill")->validate().empty());
    CHECK_FALSE(hasNote(in, "'Thread mill'"));

    // A saw on its shank: the shank is its neck.
    CHECK(find("Saw")->type == ToolType::SlotCutter);
    CHECK(find("Saw")->mill.neckDiameter == 8.0);
    CHECK(find("Saw")->mill.neckLength == 100.0);
    CHECK(find("Saw")->validate().empty());

    CHECK(find("Lollipop")->type == ToolType::Lollipop);
    CHECK(find("Lollipop")->mill.neckDiameter == 6.0);
    CHECK(find("Lollipop")->mill.neckLength == 40.0);
    CHECK(find("Lollipop")->validate().empty());

    // A face mill with a square shoulder, and one whose edge leans: the angle is from the axis,
    // the file's shoulder is the cutter body.
    CHECK(find("Shoulder mill")->type == ToolType::FaceMill);
    CHECK(find("Shoulder mill")->mill.cornerRadius == 0.8);
    CHECK(find("Shoulder mill")->mill.taperAngle == 0.0);
    CHECK(find("Shoulder mill")->validate().empty());
    CHECK_FALSE(hasNote(in, "'Shoulder mill'"));
    CHECK(find("Leaning face mill")->type == ToolType::FaceMill);
    CHECK(find("Leaning face mill")->mill.diameter == 50.0);
    CHECK_THAT(find("Leaning face mill")->mill.taperAngle, WithinRel(degToRad(45.0), 1e-12));
    CHECK(find("Leaning face mill")->mill.fluteLength == 4.0);
    CHECK(find("Leaning face mill")->mill.bodyLength == 20.0);
    CHECK_THAT(faceMillWidestDiameter(find("Leaning face mill")->mill), WithinRel(58.0, 1e-12));
    CHECK(find("Leaning face mill")->validate().empty());
    CHECK_FALSE(hasNote(in, "'Leaning face mill'"));
    // A widest diameter that is not what the angle and the height give is said.
    CHECK(find("Odd face mill")->type == ToolType::FaceMill);
    CHECK(hasNote(in, "'Odd face mill': the file's widest diameter (60"));
    // So is a shoulder that is not as wide as the cutter body here.
    CHECK(hasNote(in, "'Odd face mill': the file's shoulder diameter (50"));

    CHECK(find("Dovetail")->type == ToolType::Dovetail);
    CHECK_THAT(find("Dovetail")->mill.taperAngle, WithinRel(degToRad(45.0), 1e-12));
    CHECK_THAT(dovetailTopRadius(find("Dovetail")->mill), WithinAbs(2.0, 1e-9));
    CHECK(find("Dovetail")->mill.neckDiameter == 0.0);
    CHECK(find("Dovetail")->validate().empty());

    // A probe: its ball, stem and stylus length below the holder (DL-0112).
    CHECK(find("Probe")->type == ToolType::Probe);
    CHECK(find("Probe")->mill.diameter == 6.0);
    CHECK(find("Probe")->mill.neckDiameter == 4.0);
    CHECK(find("Probe")->mill.fluteLength == 100.0);
    CHECK(find("Probe")->validate().empty());
    CHECK(hasNote(in, "'Probe': a probe: the file does not give its body diameter"));

    CHECK(find("Unknown type") == nullptr);
    CHECK(hasNote(in, "'Unknown type': a 'boring bar' has no tool type here"));
    CHECK(find("Odd unit") == nullptr);
    CHECK(hasNote(in, "'Odd unit': its unit 'furlongs'"));
}

TEST_CASE("values that disagree in the file are reported, not hidden", "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(R"({
      "type": "flat end mill", "unit": "millimeters", "description": "Odd",
      "geometry": {"DC": 10, "LCF": 5, "OAL": 60, "SFDM": 10, "NOF": 2},
      "start-values": {"presets": [{"name": "P", "v_c": 100, "n": 5000, "f_z": 0.05,
        "v_f": 999, "v_f_leadIn": 300, "v_f_leadOut": 400, "tool-coolant": "fog"}]}})"),
                                               "test");
    REQUIRE(in.tools.size() == 1);
    const CuttingPreset& p = in.tools.front().presets.at(0);
    CHECK_THAT(p.surfaceSpeed, WithinRel(100.0 * 1000.0 / 60.0, 1e-12));
    CHECK(p.feedPerTooth == 0.05);
    CHECK(p.leadFeed == 5.0);
    CHECK(p.coolant == Coolant::Off);
    CHECK(hasNote(in, "'Odd' preset 'P': the file's spindle speed (5000 rpm)"));
    CHECK(hasNote(in, "'Odd' preset 'P': the file's feed rate (999 mm/min)"));
    CHECK(hasNote(in, "'Odd' preset 'P': its lead-out feed"));
    CHECK(hasNote(in, "'Odd' preset 'P': its coolant 'fog'"));
}

TEST_CASE("a tool's problems come with the import", "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(R"({
      "type": "ball end mill", "unit": "millimeters", "description": "Long flutes",
      "geometry": {"DC": 10, "LCF": 70, "OAL": 60, "SFDM": 10, "NOF": 2}})"),
                                               "test");
    REQUIRE(in.tools.size() == 1); // imported as it is, for the user to correct
    CHECK(hasNote(in, "'Long flutes': flute length must not exceed overall length"));
}

TEST_CASE("holders: listed alone, shared by tools, the same id with another outline",
          "[tooling][import]") {
    const std::string tool = R"({"type": "flat end mill", "unit": "millimeters",
      "description": "T", "geometry": {"DC": 6, "LCF": 12, "OAL": 50, "SFDM": 6, "NOF": 2},
      "holder": )";
    const std::string other = R"({"description": "Test chuck",
      "guid": "11111111-2222-4333-8444-555555555555", "type": "holder", "unit": "inches",
      "segments": [{"height": 2, "lower-diameter": 1, "upper-diameter": 1}]})";
    const ImportedTools in =
        importFusionTools(library(std::string(kHolder) + "," + tool + kHolder + "}," + tool +
                                  kHolder + "}," + tool + other + "}"),
                          "test");
    REQUIRE(in.tools.size() == 3);
    REQUIRE(in.holders.size() == 2); // the listed one, used twice, and the other outline
    CHECK(in.tools[0].holderId == in.holders[0].id);
    CHECK(in.tools[1].holderId == in.holders[0].id);
    CHECK(in.tools[2].holderId == in.holders[1].id);
    CHECK(in.holders[1].id != in.holders[0].id);
    CHECK_THAT(in.holders[1].length(), WithinRel(50.8, 1e-12)); // inches

    const ImportedTools bad = importFusionTools(
        library(tool + R"({"type": "holder", "unit": "millimeters", "segments": []})" + "}"),
        "test");
    REQUIRE(bad.tools.size() == 1);
    CHECK_FALSE(bad.tools[0].holderId);
    CHECK(hasNote(bad, "its holder's outline could not be read"));
}

TEST_CASE("a Fusion holder's gauge length below its segments' top",
          "[tooling][import][gauge_line]") {
    const auto holderWith = [](const char* gauge) {
        return std::string(R"({"description": "Tapered", "type": "holder", "unit": "millimeters",
          "guid": "11111111-2222-4333-8444-777777777777", )") +
               gauge + R"("segments": [
            {"height": 40, "lower-diameter": 32, "upper-diameter": 32},
            {"height": 10, "lower-diameter": 63.5, "upper-diameter": 63.5},
            {"height": 60, "lower-diameter": 44, "upper-diameter": 28}]})";
    };
    const auto imported = [&](const char* gauge) {
        const std::string tool = R"({"type": "flat end mill", "unit": "millimeters",
          "description": "A", "geometry": {"DC": 6, "LCF": 12, "OAL": 50, "SFDM": 6, "NOF": 2,
          "LB": 30}, "holder": )";
        const ImportedTools in = importFusionTools(library(tool + holderWith(gauge) + "}"), "t");
        REQUIRE(in.holders.size() == 1);
        return in.holders.front();
    };
    // At the flange face: the taper above it is in the spindle.
    const Holder h = imported(R"("gaugeLength": 50, )");
    CHECK(h.length() == 110.0);
    CHECK(h.gaugeLine == 50.0);
    CHECK(h.validate().empty());
    // 0, the top or none: the top, as before.
    CHECK_FALSE(imported(R"("gaugeLength": 0, )").gaugeLine);
    CHECK_FALSE(imported(R"("gaugeLength": 110, )").gaugeLine);
    CHECK_FALSE(imported("").gaugeLine);
}

TEST_CASE("imported tools go into a folder of the library, once", "[tooling][import]") {
    const Json doc = library(std::string(R"({"type": "flat end mill", "unit": "millimeters",
      "description": "A", "guid": "aaaaaaaa-0000-4000-8000-00000000000a",
      "post-process": {"number": 1},
      "geometry": {"DC": 6, "LCF": 12, "OAL": 50, "SFDM": 6, "NOF": 2}, "holder": )") +
                             kHolder + R"(},
      {"type": "flat end mill", "unit": "millimeters",
      "description": "B", "guid": "aaaaaaaa-0000-4000-8000-00000000000b",
      "post-process": {"number": 1},
      "geometry": {"DC": 8, "LCF": 12, "OAL": 50, "SFDM": 8, "NOF": 2}})");
    ToolLibrary lib;
    ImportCounts counts = addImported(lib, importFusionTools(doc, "test"), " End mills ");
    CHECK(counts.tools == 2);
    CHECK(counts.holders == 1);
    CHECK(counts.present == 0);
    CHECK(lib.folders == std::vector<std::string>{"End mills"});
    CHECK(lib.tools[0].folder == "End mills");
    CHECK(lib.tools[0].holderId == lib.holders[0].id);
    // Two tools numbered 1: fine in a library file, a problem in a project's tools.
    CHECK(lib.validate(ToolNumbers::Optional).empty());
    CHECK_FALSE(lib.validate(ToolNumbers::Required).empty());

    // Again, into another folder: the library has them, where the user put them.
    counts = addImported(lib, importFusionTools(doc, "test"), "Elsewhere");
    CHECK(counts.tools == 0);
    CHECK(counts.holders == 0);
    CHECK(counts.present == 2);
    CHECK(lib.tools.size() == 2);
    CHECK(lib.holders.size() == 1);
    CHECK(lib.tools[0].folder == "End mills");

    // The library round-trips through its own file format.
    CHECK(toolLibraryFromJson(toJson(lib)) == lib);
}

TEST_CASE("documents that are not an exported tool library are refused", "[tooling][import]") {
    CHECK_THROWS_AS(importFusionTools(parseJson("[]", "t"), "t"), Error);
    CHECK_THROWS_AS(importFusionTools(parseJson("{\"data\": 3}", "t"), "t"), Error);
    CHECK_THROWS_WITH(importFusionTools(parseJson("{\"tools\": []}", "t"), "mine.json"),
                      ContainsSubstring("mine.json: not a tool library exported as JSON"));
    // Entries of the wrong shape are passed over; values of the wrong kind count as not given.
    const ImportedTools in = importFusionTools(
        library(R"(3, "x", {"type": "drill", "unit": "millimeters", "description": 5,
                   "geometry": {"DC": "wide", "NOF": 2.0}, "start-values": {"presets": [1]}})"),
        "test");
    REQUIRE(in.tools.size() == 1);
    CHECK(in.tools[0].mill.diameter == 0.0);
    CHECK_FALSE(in.notes.empty()); // diameter must be positive, ...
}

TEST_CASE("the notes in their parts: the kind, the names and the imported tool",
          "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(R"(
      {"type": "boring bar", "unit": "millimeters", "description": "Made-up boring bar",
       "geometry": {"DC": 6}},
      {"type": "thread mill", "unit": "millimeters", "description": "Made-up thread mill",
       "guid": "aaaaaaaa-0000-4000-8000-0000000000f1",
       "geometry": {"DC": 8, "LCF": 15, "OAL": 60, "SFDM": 8, "NOF": 3, "LB": 25}},
      {"type": "flat end mill", "unit": "millimeters", "description": "Made-up end mill",
       "geometry": {"DC": 10, "LCF": 25, "OAL": 75, "SFDM": 10, "NOF": 3, "LB": 35},
       "start-values": {"presets": [{"name": "Steel", "tool-coolant": "fog"}]}},
      {"type": "drill", "unit": "millimeters", "description": "Made-up drill",
       "geometry": {"DC": 8, "LCF": 40, "OAL": 90, "SFDM": 8, "NOF": 2, "SIG": 140, "LB": 55},
       "start-values": {"presets": [{"name": "Steel", "v_c": 80, "f_n": 0.2}]}})"),
                                               "test");
    REQUIRE(in.tools.size() == 3);
    REQUIRE(in.details.size() == in.notes.size());
    const auto find = [&](const std::string& name, const std::string& preset) {
        const auto it =
            std::find_if(in.details.begin(), in.details.end(),
                         [&](const ImportNote& n) { return n.name == name && n.preset == preset; });
        REQUIRE(it != in.details.end());
        return *it;
    };
    // Left out: no tool to go to.
    const ImportNote bar = find("Made-up boring bar", "");
    CHECK(bar.kind == ImportNote::Kind::LeftOut);
    CHECK(bar.tool.isNil());
    // Needs a value: the imported tool's id.
    const ImportNote pitch = find("Made-up thread mill", "");
    CHECK(pitch.kind == ImportNote::Kind::Needs);
    CHECK(pitch.tool == in.tools[0].id);
    CHECK(pitch.text == "thread pitch must be positive");
    // A preset's note names the tool and the preset; the whole note is the two with the text.
    const ImportNote coolant = find("Made-up end mill", "Steel");
    CHECK(coolant.kind == ImportNote::Kind::Changed);
    CHECK(coolant.tool == in.tools[1].id);
    CHECK(hasNote(in, "'Made-up end mill' preset 'Steel': " + coolant.text));
    // A note on the file's tools together has no name.
    const ImportNote drills = find("", "");
    CHECK(drills.kind == ImportNote::Kind::Changed);
    CHECK(drills.about == ImportNote::About::File);
    CHECK(bar.about == ImportNote::About::Tool);
    CHECK(coolant.about == ImportNote::About::Preset);
    CHECK(drills.tool.isNil());
    CHECK(drills.text == in.notes.back());
}

TEST_CASE("notes on a tool or a preset without a name say what they are about",
          "[tooling][import]") {
    const ImportedTools in = importFusionTools(library(R"(
      {"type": "boring bar", "unit": "millimeters", "geometry": {"DC": 6}},
      {"type": "flat end mill", "unit": "millimeters", "description": "Made-up end mill",
       "geometry": {"DC": 10, "LCF": 25, "OAL": 75, "SFDM": 10, "NOF": 3, "LB": 35},
       "start-values": {"presets": [{"tool-coolant": "fog"}]}})"),
                                               "test");
    REQUIRE(in.details.size() == 2);
    // A tool left out, not a note on the file.
    CHECK(in.details[0].about == ImportNote::About::Tool);
    CHECK(in.details[0].name.empty());
    // The preset's note still says it is a preset's.
    CHECK(in.details[1].about == ImportNote::About::Preset);
    CHECK(in.details[1].preset.empty());
    CHECK(hasNote(in, "'Made-up end mill' preset '': its coolant 'fog'"));
}

TEST_CASE("high-feed and indexable ball mills: a corner or ball above the flutes, no note",
          "[tooling][import][high_feed]") {
    // DL-0112. Made-up tools shaped like a high-feed bull nose and an indexable ball mill.
    const ImportedTools in = importFusionTools(library(R"(
      {"type": "bull nose end mill", "unit": "inches", "description": "Made-up high feed 1.25",
       "geometry": {"DC": 1.25, "LCF": 0.06, "OAL": 6, "SFDM": 1, "NOF": 4, "RE": 0.12,
                    "LB": 3}},
      {"type": "ball end mill", "unit": "inches", "description": "Made-up indexable ball 0.5",
       "geometry": {"DC": 0.5, "LCF": 0.15, "OAL": 5, "SFDM": 0.5, "NOF": 2, "LB": 2}})"),
                                               "test");
    REQUIRE(in.tools.size() == 2);
    CHECK(in.notes.empty());
    const Tool& highFeed = in.tools[0];
    CHECK(highFeed.type == ToolType::BullNoseEndMill);
    CHECK_THAT(highFeed.mill.cornerRadius, WithinRel(0.12 * 25.4, 1e-12));
    CHECK_THAT(highFeed.mill.fluteLength, WithinRel(0.06 * 25.4, 1e-12));
    CHECK(highFeed.validate().empty());
    CHECK_THAT(toolProfile(highFeed).cuttingLength, WithinRel(0.12 * 25.4, 1e-12));
    const Tool& ball = in.tools[1];
    CHECK(ball.type == ToolType::BallEndMill);
    CHECK_THAT(ball.mill.fluteLength, WithinRel(0.15 * 25.4, 1e-12));
    CHECK(ball.validate().empty());
    CHECK_THAT(toolProfile(ball).cuttingLength, WithinRel(0.25 * 25.4, 1e-12));
}

TEST_CASE("thread mills for a range of pitches are single point, with that range",
          "[tooling][import][thread_mill]") {
    // DL-0112. TPN and TPX are the finest and coarsest pitch, in the file's unit; TP is the one
    // pitch of a multi-form tool.
    const ImportedTools in = importFusionTools(library(R"(
      {"type": "thread mill", "unit": "inches", "description": "Made-up TM 0.18D 20-56TPI",
       "geometry": {"DC": 0.18, "LB": 0.99, "LCF": 0.1, "NOF": 4, "NT": 1, "OAL": 2.5,
                    "SFDM": 0.25, "TPN": 0.017857142857142856, "TPX": 0.05,
                    "shoulder-diameter": 0.0934, "shoulder-length": 0.5}},
      {"type": "thread mill", "unit": "millimeters", "description": "Made-up TM 0.75-1.75mm",
       "geometry": {"DC": 7.4, "LB": 30, "LCF": 2, "NOF": 3, "NT": 1, "OAL": 63, "SFDM": 8,
                    "TPN": 0.75, "TPX": 1.75}},
      {"type": "thread mill", "unit": "inches", "description": "Made-up NPT 27TPI",
       "geometry": {"DC": 0.3, "LB": 1.33, "LCF": 0.592, "NOF": 4, "NT": 15, "OAL": 3,
                    "SFDM": 0.3125, "TP": 0.03704}})"),
                                               "test");
    REQUIRE(in.tools.size() == 3);
    CHECK(in.notes.empty());
    const Tool& small = in.tools[0];
    CHECK(isSinglePointThreadMill(small));
    CHECK_THAT(small.mill.minPitch, WithinRel(25.4 / 56.0, 1e-12));
    CHECK_THAT(small.mill.maxPitch, WithinRel(25.4 / 20.0, 1e-12));
    CHECK(small.mill.threadPitch == 0.0);
    CHECK(small.validate().empty());
    const Tool& metric = in.tools[1];
    CHECK(isSinglePointThreadMill(metric));
    CHECK(metric.mill.minPitch == 0.75);
    CHECK(metric.mill.maxPitch == 1.75);
    CHECK(metric.validate().empty());
    const Tool& npt = in.tools[2];
    CHECK_FALSE(isSinglePointThreadMill(npt));
    CHECK_THAT(npt.mill.threadPitch, WithinRel(0.03704 * 25.4, 1e-12));
    CHECK(npt.validate().empty());

    // A range with one end only: the tool says what is missing, once.
    const ImportedTools half = importFusionTools(library(R"(
      {"type": "thread mill", "unit": "millimeters", "description": "Half a range",
       "geometry": {"DC": 7.4, "LCF": 2, "NOF": 3, "OAL": 63, "SFDM": 8, "TPX": 1.75}})"),
                                                 "test");
    REQUIRE(half.tools.size() == 1);
    CHECK(half.tools[0].mill.singlePoint);
    REQUIRE(half.details.size() == 1);
    CHECK(half.details[0].kind == ImportNote::Kind::Needs);
    CHECK_THAT(half.details[0].text, ContainsSubstring("pitch range"));
}

TEST_CASE("a probe: its stylus length from the file, one note to check its body",
          "[tooling][import][probe]") {
    // DL-0112. The holder is the probe's body, 85.5346 mm from its face to the gauge line.
    const std::string probeHolder = R"({
      "description": "Made-up probe body", "guid": "{11111111-2222-4333-8444-666666666666}",
      "type": "holder", "unit": "millimeters",
      "segments": [{"height": 45.5346, "lower-diameter": 40, "upper-diameter": 40},
                   {"height": 40, "lower-diameter": 63, "upper-diameter": 63}]})";
    const auto entry = [&](const std::string& name, const std::string& geometry) {
        return R"({"type": "probe", "unit": "millimeters", "description": ")" + name +
               R"(", "geometry": )" + geometry + R"(, "holder": )" + probeHolder + "}";
    };
    const ImportedTools in = importFusionTools(
        library(entry("Made-up probe 6mm x 100mm",
                      R"({"DC": 6, "LB": 100, "SFDM": 4.5, "assemblyGaugeLength": 185.5346})") +
                "," +
                entry("Made-up probe, odd gauge",
                      R"({"DC": 6, "LB": 100, "SFDM": 4.5, "assemblyGaugeLength": 190})") +
                "," + entry("Made-up probe, no LB", R"({"DC": 6, "SFDM": 4.5})")),
        "test");
    REQUIRE(in.tools.size() == 3);
    const auto notesOf = [&](const Tool& t) {
        std::vector<ImportNote> notes;
        std::copy_if(in.details.begin(), in.details.end(), std::back_inserter(notes),
                     [&](const ImportNote& n) { return n.tool == t.id; });
        return notes;
    };

    const Tool& probe = in.tools[0];
    CHECK(probe.type == ToolType::Probe);
    CHECK(probe.mill.diameter == 6.0);      // the ball
    CHECK(probe.mill.neckDiameter == 4.5);  // the stem
    CHECK(probe.mill.fluteLength == 100.0); // the stylus: LB
    CHECK(probe.stickout == 100.0);
    CHECK(probe.mill.overallLength >= 100.0);
    // A new probe's body and trigger offset, as the tool library makes one.
    const Tool typical = makeDefaultTool(ToolType::Probe, 0, 6.0);
    CHECK(probe.mill.shankDiameter == typical.mill.shankDiameter);
    CHECK(probe.mill.triggerOffset == typical.mill.triggerOffset);
    CHECK(probe.validate().empty());
    REQUIRE(probe.holderId);
    const auto holder = std::find_if(in.holders.begin(), in.holders.end(),
                                     [&](const Holder& h) { return h.id == *probe.holderId; });
    REQUIRE(holder != in.holders.end());
    CHECK_THAT(gaugeLength(probe, &*holder), WithinAbs(185.5346, 1e-9));
    const auto notes = notesOf(probe);
    REQUIRE(notes.size() == 1); // only the body and trigger offset to check
    CHECK(notes[0].kind == ImportNote::Kind::Check);
    CHECK_THAT(notes[0].text, ContainsSubstring("body diameter or trigger offset"));

    // A gauge length the holder and stickout do not give is said.
    const auto odd = notesOf(in.tools[1]);
    REQUIRE(odd.size() == 2);
    CHECK(odd[1].kind == ImportNote::Kind::Check);
    CHECK_THAT(odd[1].text, ContainsSubstring("assembly gauge length (190"));

    // Without LB: one note asks for the lengths, and validation's sentences about them are not
    // repeated.
    const auto missing = notesOf(in.tools[2]);
    REQUIRE(missing.size() == 2);
    CHECK(missing[0].kind == ImportNote::Kind::Needs);
    CHECK_THAT(missing[0].text, ContainsSubstring("(LB)"));
    CHECK(missing[1].kind == ImportNote::Kind::Check);
    CHECK_FALSE(in.tools[2].validate().empty());
}
