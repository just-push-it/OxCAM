// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/tooling/ToolLibrary.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <vector>

using namespace ocam;
using namespace ocam::tooling;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

ToolLibrary sampleLibrary() {
    ToolLibrary lib;
    lib.name = "Test library";
    Holder holder;
    holder.name = "ER20 collet chuck";
    holder.vendor = "Generic";
    holder.partNumber = "ER20-70";
    holder.profile = geom2d::Polyline(
        {{{0, 0}, 0.0}, {{8, 0}, 0.0}, {{17, 30}, 0.2}, {{20, 45}, 0.0}, {{0, 45}, 0.0}}, false);
    lib.holders.push_back(holder);

    int number = 1;
    for (ToolType type : allToolTypes()) {
        const int toolNumber = number++;
        Tool t = makeDefaultTool(type, toolNumber, 6.0 + toolNumber);
        t.comment = "made by test";
        t.vendor = "Generic";
        t.partNumber = "P-" + std::to_string(number);
        t.holderId = holder.id;
        t.stickout = isTurningTool(type) ? 0.0 : t.mill.overallLength / 2.0;
        t.mill.leftHand = type == ToolType::Tap;
        if (type == ToolType::Probe) {
            t.mill.triggerOffset = 0.0125; // read back as written
        }
        CuttingPreset p;
        p.name = "Aluminium";
        p.materialGroup = "N";
        p.surfaceSpeed = 5000.0;
        p.feedPerTooth = 0.04;
        p.axialDepth = 3.0;
        p.radialDepth = 1.5;
        p.coolant = Coolant::Mist;
        t.presets.insert(t.presets.begin(), p);
        lib.tools.push_back(t);
    }
    return lib;
}

ErrorCode loadError(const Json& doc) {
    try {
        (void)toolLibraryFromJson(doc, "doc");
    } catch (const Error& e) {
        return e.code();
    }
    return ErrorCode::Internal;
}

} // namespace

TEST_CASE("ISO turning holders in library files", "[tooling][io]") {
    ToolLibrary lib;
    lib.holders.push_back(makeTurningHolder(*parseDesignation("S25T-PCLNR 12")));
    lib.holders.back().iso->f = 18.5;
    Tool t = makeDefaultTool(ToolType::TurningInsert, 1);
    t.holderId = lib.holders.back().id;
    fitToHolder(t, lib.holders.back());
    lib.tools.push_back(t);
    for (const LengthUnit unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        const ToolLibrary back = toolLibraryFromJson(toJson(lib, unit));
        REQUIRE(back.holders.size() == 1);
        REQUIRE(back.holders[0].iso);
        CHECK(back.holders[0].iso->boringBar);
        CHECK(back.holders[0].iso->style == 'L');
        CHECK(std::abs(back.holders[0].iso->f - 18.5) < 1e-9);
        CHECK(std::abs(back.tools[0].insert.cuttingEdgeAngle - t.insert.cuttingEdgeAngle) < 1e-9);
    }
    // Absent in other holders and tools: they read as before.
    ToolLibrary plain;
    plain.holders.push_back(makeHolder("collet", {}));
    plain.tools.push_back(makeDefaultTool(ToolType::TurningInsert, 1));
    const Json j = toJson(plain, LengthUnit::Millimeter);
    CHECK_FALSE(j.at("holders").at(0).contains("iso"));
    CHECK_FALSE(j.at("tools").at(0).at("insert").contains("cutting_edge_angle_deg"));
}

TEST_CASE("library lookups and validation", "[tooling][library]") {
    ToolLibrary lib = sampleLibrary();
    CHECK(lib.validate().empty());
    CHECK(lib.findToolByNumber(3) != nullptr);
    CHECK(lib.findTool(lib.tools[2].id) == &lib.tools[2]);
    CHECK(lib.findHolder(lib.holders[0].id) != nullptr);
    CHECK(lib.nextFreeNumber() == static_cast<int>(lib.tools.size()) + 1);

    lib.tools[1].number = lib.tools[0].number;
    lib.tools[2].holderId = Uuid::generate();
    lib.tools.push_back(lib.tools[3]);
    const auto issues = lib.validate();
    CHECK(issues.size() >= 4);
}

TEST_CASE("millimetre round-trip is exact", "[tooling][library]") {
    const ToolLibrary lib = sampleLibrary();
    const Json doc = toJson(lib);
    CHECK(doc.at("format") == "oxcam.toollib");
    CHECK(doc.at("version") == kToolLibraryVersion);
    const ToolLibrary back = toolLibraryFromJson(doc);
    CHECK(back == lib);
    CHECK(dumpJson(toJson(back)) == dumpJson(doc)); // deterministic output
}

TEST_CASE("a tool's Live tool is saved only when on", "[tooling][library][live]") {
    ToolLibrary lib = sampleLibrary();
    lib.tools[0].live = true;
    const Json doc = toJson(lib);
    CHECK(doc.at("tools").at(0).at("live") == true);
    CHECK_FALSE(doc.at("tools").at(1).contains("live"));
    const ToolLibrary back = toolLibraryFromJson(doc);
    CHECK(back.tools[0].live);
    CHECK_FALSE(back.tools[1].live); // absent, as in every older file: off
}

TEST_CASE("product and insert links round-trip", "[tooling][library]") {
    ToolLibrary lib = sampleLibrary();
    Tool& t = lib.tools.front();
    t.productUrl = "https://example.com/tools/em-6?unit=mm&x=\"q\"";
    t.insertPartNumber = "CCMT 09T304-PM";
    t.insertUrl = "https://example.com/inserts/ccmt-09t304";
    lib.tools[1].insertPartNumber = "only the insert";

    for (LengthUnit unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        const Json doc = toJson(lib, unit);
        const Json& written = doc.at("tools").at(0);
        CHECK(written.at("product_url") == t.productUrl);
        CHECK(written.at("insert_part_number") == t.insertPartNumber);
        CHECK(written.at("insert_url") == t.insertUrl);
        // Empty fields are left out.
        CHECK_FALSE(doc.at("tools").at(1).contains("product_url"));
        CHECK_FALSE(doc.at("tools").at(1).contains("insert_url"));
        CHECK_FALSE(doc.at("tools").at(2).contains("insert_part_number"));

        const ToolLibrary back = toolLibraryFromJson(parseJson(dumpJson(doc), "links"));
        REQUIRE(back.tools.size() == lib.tools.size());
        CHECK(back.tools[0].productUrl == t.productUrl);
        CHECK(back.tools[0].insertPartNumber == t.insertPartNumber);
        CHECK(back.tools[0].insertUrl == t.insertUrl);
        CHECK(back.tools[1].insertPartNumber == "only the insert");
        CHECK(back.tools[1].productUrl.empty());
        CHECK(back.tools[2].insertPartNumber.empty());
    }

    const auto path = std::filesystem::temp_directory_path() / "ocam-links-test.ocamtools";
    saveToolLibrary(lib, path);
    const ToolLibrary loaded = loadToolLibrary(path);
    std::filesystem::remove(path);
    CHECK(loaded == lib);

    ToolFilter filter;
    filter.text = "ccmt 09t";
    CHECK(filter.matches(lib.tools[0]));
    CHECK_FALSE(filter.matches(lib.tools[2]));
}

TEST_CASE("version 1 files load without the links", "[tooling][library]") {
    const Json v1 = Json::parse(R"({
        "format": "oxcam.toollib", "version": 1, "units": "mm", "tools": [
            {"id": "00000000-0000-4000-8000-000000000001", "number": 1, "type": "drill",
             "vendor": "Generic", "part_number": "D-6"}
        ], "holders": []
    })");
    const ToolLibrary lib = toolLibraryFromJson(v1);
    REQUIRE(lib.tools.size() == 1);
    CHECK(lib.tools[0].partNumber == "D-6");
    CHECK(lib.tools[0].productUrl.empty());
    CHECK(lib.tools[0].insertPartNumber.empty());
    CHECK(lib.tools[0].insertUrl.empty());
    CHECK(toJson(lib).at("version") == kToolLibraryVersion);
}

TEST_CASE("inch files convert lengths and surface speed", "[tooling][library]") {
    const ToolLibrary lib = sampleLibrary();
    const Json doc = toJson(lib, LengthUnit::Inch);
    CHECK(doc.at("units") == "in");
    const Json& t0 = doc.at("tools").at(0);
    CHECK_THAT(t0.at("geometry").at("diameter").get<double>(),
               WithinRel(lib.tools[0].mill.diameter / 25.4, 1e-12));
    // 5000 mm/s = 300 m/min = 984.25 ft/min
    CHECK_THAT(t0.at("presets").at(0).at("surface_speed").get<double>(),
               WithinRel(5000.0 * 60.0 / 304.8, 1e-12));

    const ToolLibrary back = toolLibraryFromJson(doc);
    REQUIRE(back.tools.size() == lib.tools.size());
    CHECK_THAT(back.tools[0].mill.diameter, WithinRel(lib.tools[0].mill.diameter, 1e-12));
    CHECK_THAT(back.tools[0].presets[0].surfaceSpeed, WithinRel(5000.0, 1e-12));
    CHECK_THAT(back.holders[0].profile.vertices()[2].p.x(), WithinRel(17.0, 1e-12));
}

TEST_CASE("hand-written minimal file uses defaults", "[tooling][library]") {
    const Json doc = Json::parse(R"({
        "format": "oxcam.toollib", "version": 1, "units": "in",
        "tools": [{
            "id": "00000000-0000-4000-8000-000000000001", "number": 4, "type": "flat_end_mill",
            "geometry": {"diameter": 0.5, "flute_length": 1.0, "overall_length": 3.0},
            "presets": [{"id": "00000000-0000-4000-8000-000000000002", "surface_speed": 600}]
        }],
        "holders": []
    })");
    const ToolLibrary lib = toolLibraryFromJson(doc);
    REQUIRE(lib.tools.size() == 1);
    const Tool& t = lib.tools[0];
    CHECK_THAT(t.mill.diameter, WithinRel(12.7, 1e-12));
    CHECK(t.mill.flutes == 2);
    CHECK_FALSE(t.holderId.has_value());
    CHECK_THAT(t.presets[0].surfaceSpeed, WithinRel(600.0 * 304.8 / 60.0, 1e-12));
    CHECK(t.presets[0].coolant == Coolant::Flood);
    CHECK(t.validate().empty());
}

TEST_CASE("plunge feeds: inch files, and shares of the feed in older files", "[tooling][library]") {
    const Json doc = Json::parse(R"({
        "format": "oxcam.toollib", "version": 1, "units": "in",
        "tools": [{
            "id": "00000000-0000-4000-8000-000000000001", "number": 4, "type": "flat_end_mill",
            "geometry": {"diameter": 0.5, "flute_length": 1.0, "overall_length": 3.0, "flutes": 3},
            "presets": [
                {"id": "00000000-0000-4000-8000-000000000002", "surface_speed": 600,
                 "feed_per_tooth": 0.002, "plunge_feed": 12, "ramp_feed": 20, "lead_feed": 25},
                {"id": "00000000-0000-4000-8000-000000000003", "surface_speed": 600,
                 "feed_per_tooth": 0.002, "plunge_feed_factor": 0.3},
                {"id": "00000000-0000-4000-8000-000000000004", "surface_speed": 600,
                 "feed_per_tooth": 0.002}
            ]
        }],
        "holders": []
    })");
    const ToolLibrary lib = toolLibraryFromJson(doc);
    const Tool& t = lib.tools.at(0);
    CHECK_THAT(t.presets[0].plungeFeed, WithinRel(12.0 * 25.4 / 60.0, 1e-12)); // in/min
    const double vf = t.presets[1].feedRate(t.mill.diameter, t.mill.flutes);
    CHECK_THAT(t.presets[1].plungeFeed, WithinRel(0.3 * vf, 1e-12));
    CHECK(t.presets[2].plungeFeed == 0.0); // not given: nothing is assumed (ADR-0004)
    // Ramp feeds: as given; files from before they had their own ramped at the cutting feed.
    CHECK_THAT(t.presets[0].rampFeed, WithinRel(20.0 * 25.4 / 60.0, 1e-12));
    CHECK_THAT(t.presets[1].rampFeed, WithinRel(vf, 1e-12));
    CHECK_THAT(t.presets[2].rampFeed, WithinRel(vf, 1e-12));
    // Lead feeds the same way.
    CHECK_THAT(t.presets[0].leadFeed, WithinRel(25.0 * 25.4 / 60.0, 1e-12));
    CHECK_THAT(t.presets[1].leadFeed, WithinRel(vf, 1e-12));
    // Written back as feed rates in the file's unit.
    const Json out = toJson(lib, LengthUnit::Inch);
    const Json& presets = out.at("tools").at(0).at("presets");
    CHECK_THAT(presets.at(0).at("plunge_feed").get<double>(), WithinRel(12.0, 1e-12));
    CHECK_THAT(presets.at(0).at("ramp_feed").get<double>(), WithinRel(20.0, 1e-12));
    CHECK_THAT(presets.at(0).at("lead_feed").get<double>(), WithinRel(25.0, 1e-12));
    CHECK_FALSE(presets.at(1).contains("plunge_feed_factor"));

    // New tools' default presets plunge at half the cutting feed (drills at all of it).
    const Tool mill = makeDefaultTool(ToolType::FlatEndMill, 1, 10.0);
    CHECK(mill.presets.at(0).name == "Default");
    CHECK_THAT(mill.presets[0].plungeFeed,
               WithinAbs(0.5 * mill.presets[0].feedRate(10.0, mill.mill.flutes), 0.5 / 60.0));
    const Tool drill = makeDefaultTool(ToolType::Drill, 2, 8.0);
    CHECK_THAT(drill.presets[0].plungeFeed,
               WithinAbs(drill.presets[0].feedRate(8.0, drill.mill.flutes), 0.5 / 60.0));
}

TEST_CASE("a part-off's end feed in tool library files", "[tooling][library]") {
    ToolLibrary lib;
    lib.tools = {makeDefaultTool(ToolType::PartingInsert, 1),
                 makeDefaultTool(ToolType::GroovingInsert, 2),
                 makeDefaultTool(ToolType::TurningInsert, 3)};
    lib.tools[0].presets[0].partOffEndFeed = 0.012;
    lib.tools[1].presets[0].partOffEndFeed = 0.0;
    Json j = toJson(lib);
    SECTION("the value and a 0 stay as they are") {
        const ToolLibrary back = toolLibraryFromJson(j);
        CHECK_THAT(back.tools[0].presets[0].partOffEndFeed, WithinRel(0.012, 1e-12));
        CHECK(back.tools[1].presets[0].partOffEndFeed == 0.0);
    }
    SECTION("older files ran the end at half the feed per revolution") {
        for (Json& t : j["tools"]) {
            t["presets"][0].erase("part_off_end_feed");
        }
        const ToolLibrary back = toolLibraryFromJson(j);
        CHECK_THAT(back.tools[0].presets[0].partOffEndFeed, WithinRel(0.025, 1e-12));
        CHECK_THAT(back.tools[1].presets[0].partOffEndFeed, WithinRel(0.025, 1e-12));
        CHECK(back.tools[2].presets[0].partOffEndFeed == 0.0);
    }
    SECTION("negative is refused") {
        j["tools"][0]["presets"][0]["part_off_end_feed"] = -1.0;
        CHECK(loadError(j) != ErrorCode::Internal);
    }
}

TEST_CASE("turning's lead feed in tool library files", "[tooling][library]") {
    ToolLibrary lib;
    lib.tools = {makeDefaultTool(ToolType::TurningInsert, 1),
                 makeDefaultTool(ToolType::TurningInsert, 2),
                 makeDefaultTool(ToolType::PartingInsert, 3)};
    lib.tools[0].presets[0].leadFeedPerRev = 0.12;
    lib.tools[1].presets[0].leadFeedPerRev = 0.0;
    Json j = toJson(lib);
    SECTION("the value and a 0 stay as they are") {
        const ToolLibrary back = toolLibraryFromJson(j);
        CHECK_THAT(back.tools[0].presets[0].leadFeedPerRev, WithinRel(0.12, 1e-12));
        CHECK(back.tools[1].presets[0].leadFeedPerRev == 0.0);
    }
    SECTION("older files led at the feed per revolution") {
        for (Json& t : j["tools"]) {
            t["presets"][0].erase("lead_feed_per_rev");
        }
        const ToolLibrary back = toolLibraryFromJson(j);
        CHECK_THAT(back.tools[0].presets[0].leadFeedPerRev, WithinRel(0.2, 1e-12));
        CHECK(back.tools[2].presets[0].leadFeedPerRev == 0.0);
    }
    SECTION("negative is refused") {
        j["tools"][0]["presets"][0]["lead_feed_per_rev"] = -1.0;
        CHECK(loadError(j) != ErrorCode::Internal);
    }
}

TEST_CASE("an ISO holder's custom values in tool library files", "[tooling][library]") {
    TurningHolderCode c = *parseDesignation("PCLNR 2525M 12");
    c.style = kCustomStyle;
    c.customStyle = 70.0;
    c.clearance = kCustomClearance;
    c.customClearance = 11.0;
    c.length = kCustomLength;
    c.customLength = 175.0;
    ToolLibrary lib;
    lib.holders = {makeTurningHolder(c), makeTurningHolder(*parseDesignation("PCLNR 2525M 12"))};
    const Json j = toJson(lib);
    CHECK_FALSE(j["holders"][1]["iso"].contains("custom_style_deg"));
    const ToolLibrary back = toolLibraryFromJson(j);
    CHECK(back.holders[0].iso == lib.holders[0].iso);
    CHECK(back.holders[0].profile == lib.holders[0].profile);
    CHECK(back.holders[1].iso == lib.holders[1].iso);
}

TEST_CASE("an insert's locking style in tool library files", "[tooling][library]") {
    ToolLibrary lib;
    lib.tools = {makeDefaultTool(ToolType::TurningInsert, 1),
                 makeDefaultTool(ToolType::TurningInsert, 2)};
    lib.tools[0].insert.locking = InsertLocking::CountersunkHole;
    Json j = toJson(lib);
    // An older file has none, and neither does an insert with none set.
    CHECK_FALSE(j["tools"][1]["insert"].contains("locking"));
    const ToolLibrary back = toolLibraryFromJson(j);
    CHECK(back.tools[0].insert.locking == InsertLocking::CountersunkHole);
    CHECK(back.tools[1].insert.locking == InsertLocking::NotSet);
    j["tools"][0]["insert"]["locking"] = "glue";
    CHECK(loadError(j) == ErrorCode::Parse);
}

TEST_CASE("invalid tool library documents are rejected", "[tooling][library]") {
    const Json good = toJson(sampleLibrary());
    CHECK(loadError(good) == ErrorCode::Internal); // i.e. no error

    Json badType = good;
    badType["tools"][0]["type"] = "spork";
    CHECK(loadError(badType) == ErrorCode::Parse);

    Json negative = good;
    negative["tools"][0]["geometry"]["diameter"] = -3;
    CHECK(loadError(negative) == ErrorCode::Parse);

    Json unknownKey = good;
    unknownKey["tools"][0]["colour"] = "blue";
    CHECK(loadError(unknownKey) == ErrorCode::Parse);

    Json missing = good;
    missing.erase("tools");
    CHECK(loadError(missing) == ErrorCode::Parse);

    Json badUuid = good;
    badUuid["tools"][0]["id"] = "not-a-uuid";
    CHECK(loadError(badUuid) == ErrorCode::Parse);

    Json future = good;
    future["version"] = kToolLibraryVersion + 1;
    CHECK(loadError(future) == ErrorCode::Unsupported);

    Json wrongFormat = good;
    wrongFormat["format"] = "oxcam.project";
    CHECK(loadError(wrongFormat) == ErrorCode::Parse);

    try {
        (void)toolLibraryFromJson(negative, "lib.ocamtools");
    } catch (const Error& e) {
        CHECK_THAT(std::string(e.what()), ContainsSubstring("lib.ocamtools"));
        CHECK_THAT(std::string(e.what()), ContainsSubstring("/tools/0/geometry/diameter"));
    }
}

TEST_CASE("holder kinds: written for turning holders, migrated in older files",
          "[tooling][library]") {
    ToolLibrary lib = sampleLibrary();
    Holder block = makeHolder("Turret block", {});
    block.kind = HolderKind::Turning;
    lib.holders.push_back(block);
    const Json doc = toJson(lib);
    CHECK_FALSE(doc.at("holders").at(0).contains("kind")); // milling: as before
    CHECK(doc.at("holders").at(1).at("kind") == "turning");
    CHECK(toolLibraryFromJson(doc) == lib);

    // Files written before holders had a kind: a holder only turning tools use is a turning
    // holder; one used by milling tools too, or by none, a milling holder.
    const Json old = Json::parse(R"({
        "format": "oxcam.toollib", "version": 1, "units": "mm",
        "tools": [
            {"id": "00000000-0000-4000-8000-000000000001", "number": 1, "type": "turning_insert",
             "holder": "00000000-0000-4000-8000-0000000000a1"},
            {"id": "00000000-0000-4000-8000-000000000002", "number": 2, "type": "parting_insert",
             "holder": "00000000-0000-4000-8000-0000000000a1"},
            {"id": "00000000-0000-4000-8000-000000000003", "number": 3, "type": "turning_insert",
             "holder": "00000000-0000-4000-8000-0000000000a2"},
            {"id": "00000000-0000-4000-8000-000000000004", "number": 4, "type": "drill",
             "holder": "00000000-0000-4000-8000-0000000000a2"}
        ],
        "holders": [
            {"id": "00000000-0000-4000-8000-0000000000a1", "profile": [[0,0],[20,0],[20,30],[0,30]]},
            {"id": "00000000-0000-4000-8000-0000000000a2", "profile": [[0,0],[20,0],[20,30],[0,30]]},
            {"id": "00000000-0000-4000-8000-0000000000a3", "profile": [[0,0],[20,0],[20,30],[0,30]]}
        ]
    })");
    const ToolLibrary migrated = toolLibraryFromJson(old);
    REQUIRE(migrated.holders.size() == 3);
    CHECK(migrated.holders[0].kind == HolderKind::Turning);
    CHECK(migrated.holders[1].kind == HolderKind::Milling);
    CHECK(migrated.holders[2].kind == HolderKind::Milling);
    // The tools keep their holders, fitting or not.
    CHECK(migrated.tools[3].holderId == migrated.holders[1].id);
    CHECK(toolLibraryFromJson(toJson(migrated)) == migrated);

    Json badKind = doc;
    badKind["holders"][1]["kind"] = "boring";
    CHECK(loadError(badKind) == ErrorCode::Parse);
}

TEST_CASE("a holder's unit in tool library files", "[tooling][library][holder_unit]") {
    ToolLibrary lib = sampleLibrary();
    lib.holders[0].unit = LengthUnit::Inch;
    Holder metric = makeHolder("Metric holder", {});
    lib.holders.push_back(metric);
    const Json doc = toJson(lib);
    CHECK(doc.at("version") == kToolLibraryVersion);
    CHECK(doc.at("holders").at(0).at("units") == "in");
    CHECK_FALSE(doc.at("holders").at(1).contains("units")); // mm: as before
    // The unit is how the holder is shown: its lengths stay in the file's unit.
    CHECK(doc.at("holders").at(0).at("profile") ==
          toJson(sampleLibrary()).at("holders").at(0).at("profile"));
    const ToolLibrary back = toolLibraryFromJson(doc);
    CHECK(back == lib);
    CHECK(back.holders[0].unit == LengthUnit::Inch);
    CHECK(back.holders[1].unit == LengthUnit::Millimeter);
    // Inch files too.
    CHECK(toolLibraryFromJson(toJson(lib, LengthUnit::Inch)).holders[0].unit == LengthUnit::Inch);

    // Version 2 files have no holder units: their holders are in mm, unchanged.
    const Json v2 = Json::parse(R"({
        "format": "oxcam.toollib", "version": 2, "units": "in", "tools": [],
        "holders": [
            {"id": "00000000-0000-4000-8000-0000000000a1", "name": "CT40 ER32",
             "profile": [[0,0],[1,0],[1,2.5],[0,2.5]]}
        ]
    })");
    const ToolLibrary old = toolLibraryFromJson(v2);
    REQUIRE(old.holders.size() == 1);
    CHECK(old.holders[0].unit == LengthUnit::Millimeter);
    CHECK_THAT(old.holders[0].maxRadius(), WithinAbs(25.4, 1e-9));
    CHECK_THAT(old.holders[0].length(), WithinAbs(63.5, 1e-9));
    CHECK(toJson(old).at("version") == kToolLibraryVersion);

    Json badUnit = doc;
    badUnit["holders"][0]["units"] = "ft";
    CHECK(loadError(badUnit) == ErrorCode::Parse);
}

TEST_CASE("a holder's gauge line in tool library files", "[tooling][library][gauge_line]") {
    ToolLibrary lib = sampleLibrary();
    Holder tapered = makeHolder("Tapered", {});
    std::vector<geom2d::Vertex> v = tapered.profile.vertices();
    v.back().p = {20.0, v.back().p.y()};
    v.push_back({{12.0, 110.0}, 0.0});
    v.push_back({{0.0, 110.0}, 0.0});
    tapered.profile = geom2d::Polyline(std::move(v), false);
    tapered.gaugeLine = 76.0;
    REQUIRE(tapered.validate().empty());
    lib.holders.push_back(tapered);

    const Json doc = toJson(lib);
    CHECK(doc.at("version") == kToolLibraryVersion);
    CHECK_FALSE(doc.at("holders").at(0).contains("gauge_line")); // none: as before
    CHECK(doc.at("holders").back().at("gauge_line") == 76.0);
    const ToolLibrary back = toolLibraryFromJson(doc);
    CHECK(back == lib);
    CHECK_FALSE(back.holders[0].gaugeLine);
    CHECK(back.holders.back().gaugeLine == 76.0);
    // Inch files: in the file's unit.
    const Json inch = toJson(lib, LengthUnit::Inch);
    CHECK_THAT(inch.at("holders").back().at("gauge_line").get<double>(),
               WithinAbs(76.0 / 25.4, 1e-12));
    CHECK_THAT(*toolLibraryFromJson(inch).holders.back().gaugeLine, WithinAbs(76.0, 1e-9));

    // Version 4 files have no gauge lines: the top of the outline, unchanged.
    const ToolLibrary sample = sampleLibrary();
    Json v4 = toJson(sample);
    v4["version"] = 4;
    const ToolLibrary old = toolLibraryFromJson(v4);
    CHECK(old == sample);
    CHECK_FALSE(old.holders[0].gaugeLine);
    CHECK(toJson(old).at("version") == kToolLibraryVersion);

    Json bad = doc;
    bad["holders"].back()["gauge_line"] = "high";
    CHECK(loadError(bad) == ErrorCode::Parse);
}

TEST_CASE("tool list filters", "[tooling][library]") {
    const ToolLibrary lib = sampleLibrary();
    auto shown = [&](const ToolFilter& f) {
        std::vector<int> numbers;
        for (const Tool& t : lib.tools) {
            if (f.matches(t)) {
                numbers.push_back(t.number);
            }
        }
        return numbers;
    };
    CHECK(ToolFilter{}.empty());
    CHECK(shown({}).size() == lib.tools.size());

    ToolFilter turning;
    turning.family = ToolFamily::Turning;
    CHECK_FALSE(turning.empty());
    for (int n : shown(turning)) {
        const ToolType type = lib.findToolByNumber(n)->type;
        CHECK((isTurningTool(type) || type == ToolType::BarPuller)); // a lathe's (DL-0091)
    }
    CHECK(shown(turning).size() == toolTypesOf(ToolFamily::Turning).size());

    ToolFilter drills;
    drills.type = ToolType::Drill;
    REQUIRE(shown(drills).size() == 1);
    CHECK(lib.findToolByNumber(shown(drills)[0])->type == ToolType::Drill);

    // Diameter range: inclusive, and tools without a diameter drop out.
    const Tool& t3 = *lib.findToolByNumber(3);
    ToolFilter size;
    size.minDiameter = t3.mill.diameter;
    size.maxDiameter = t3.mill.diameter;
    CHECK(shown(size) == std::vector<int>{3});
    size.maxDiameter = 0.0; // no upper limit
    for (int n : shown(size)) {
        const Tool& t = *lib.findToolByNumber(n);
        CHECK_FALSE(isTurningTool(t.type));
        CHECK(t.mill.diameter >= t3.mill.diameter);
    }

    // Text: the name, vendor or part number (any case), or the tool number.
    ToolFilter text;
    text.text = "T4";
    CHECK(shown(text) == std::vector<int>{4});
    text.text = " 4 "; // also the names with a 4 in them
    CHECK(std::ranges::count(shown(text), 4) == 1);
    text.text = "p-5";
    CHECK(shown(text) == std::vector<int>{4}); // part number "P-5"
    text.text = "GENERIC";
    CHECK(shown(text).size() == lib.tools.size());
    text.text = "no such tool";
    CHECK(shown(text).empty());
    text.text = "generic";
    text.family = ToolFamily::HoleMaking;
    CHECK(shown(text).size() == toolTypesOf(ToolFamily::HoleMaking).size());
}

TEST_CASE("holder list search", "[tooling][library]") {
    Holder collet = makeHolder("ER32 collet chuck", {});
    collet.vendor = "Rego-Fix";
    collet.partNumber = "7232.40005";
    collet.comment = "Spare in drawer 3";
    Holder stick = makeTurningHolder(*parseDesignation("PCLNR 2525M 12"));
    stick.name = "Roughing";
    const auto shown = [&](const std::string& text) {
        HolderFilter filter;
        filter.text = text;
        std::vector<std::string> names;
        for (const Holder* h : {&collet, &stick}) {
            if (filter.matches(*h)) {
                names.push_back(h->name);
            }
        }
        return names;
    };
    using Names = std::vector<std::string>;
    CHECK(HolderFilter{}.empty());
    CHECK(HolderFilter{"  "}.empty());
    CHECK_FALSE(HolderFilter{"er"}.empty());
    CHECK(shown("") == Names{"ER32 collet chuck", "Roughing"});
    CHECK(shown("  ") == Names{"ER32 collet chuck", "Roughing"});
    CHECK(shown("COLLET") == Names{"ER32 collet chuck"});   // name, any case
    CHECK(shown("rego") == Names{"ER32 collet chuck"});     // vendor
    CHECK(shown(" 7232.4 ") == Names{"ER32 collet chuck"}); // part number, spaces around
    CHECK(shown("drawer") == Names{"ER32 collet chuck"});   // comment
    CHECK(shown("clnr 2525") == Names{"Roughing"});         // ISO designation
    CHECK(shown("rough") == Names{"Roughing"});
    CHECK(shown("hsk").empty());
}

TEST_CASE("save and load a library file", "[tooling][library]") {
    const auto path = std::filesystem::temp_directory_path() / "oxcam_test.ocamtools";
    const ToolLibrary lib = sampleLibrary();
    saveToolLibrary(lib, path);
    CHECK(loadToolLibrary(path) == lib);
    std::filesystem::remove(path);
}

TEST_CASE("bundled sample library is valid", "[tooling][library]") {
    const ToolLibrary lib = loadToolLibrary(OCAM_SAMPLE_TOOL_LIBRARY);
    CHECK(lib.tools.size() >= 5);
    CHECK(lib.validate().empty());
}

TEST_CASE("version 6 tool libraries open as version 7", "[tooling][library][legacy]") {
    // The sample library as 0.4.0 shipped it, under version 6 (tests/fixtures/toollib-v6; never
    // regenerate it). Its presets have no link feed (#331): 0, never a value made up for them.
    const Json v6 = parseJson(readFileBytes(OCAM_TOOL_LIBRARY_V6), "sample-metric.ocamtools");
    REQUIRE(v6.at("version") == 6);
    const ToolLibrary lib = toolLibraryFromJson(v6, "sample-metric.ocamtools");
    CHECK(lib.validate().empty());
    std::size_t presets = 0;
    for (const Tool& t : lib.tools) {
        for (const CuttingPreset& p : t.presets) {
            CHECK(p.linkFeed == 0.0);
            ++presets;
        }
    }
    CHECK(presets > 0);
    CHECK(toJson(lib).at("version") == kToolLibraryVersion);
    CHECK(kToolLibraryVersion == 7);

    // A build that reads up to version 6 (0.4.0) refuses a version 7 file as newer, before its
    // schema sees the link feed (ADR-0002, 2026-12-18 amendment).
    FormatSpec v6Build = toolLibraryFormat();
    v6Build.currentVersion = 6;
    v6Build.migrations.erase(6);
    Json saved = toJson(lib);
    try {
        (void)v6Build.upgrade(saved, "lib.ocamtools");
        FAIL("a version 7 file was read as version 6");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Unsupported);
        CHECK_THAT(e.what(), ContainsSubstring("version 7 is newer than this build supports"));
    }
}

TEST_CASE("a bar puller and its pull feed in tool library files", "[tooling][library]") {
    ToolLibrary lib;
    lib.tools = {makeDefaultTool(ToolType::BarPuller, 7, 40.0)};
    lib.tools[0].presets[0].pullFeed = 1500.0 / 60.0;
    Json j = toJson(lib);
    CHECK(j["tools"][0]["type"] == "bar_puller");
    SECTION("the type, the largest bar and the feed come back") {
        const ToolLibrary back = toolLibraryFromJson(j);
        CHECK(back.tools[0].type == ToolType::BarPuller);
        CHECK_THAT(back.tools[0].mill.tipDiameter, WithinRel(40.0, 1e-12));
        CHECK_THAT(back.tools[0].presets[0].pullFeed, WithinRel(25.0, 1e-12));
    }
    SECTION("older files have no pull feed: 0, never a guess") {
        j["tools"][0]["presets"][0].erase("pull_feed");
        CHECK(toolLibraryFromJson(j).tools[0].presets[0].pullFeed == 0.0);
    }
    SECTION("negative is refused") {
        j["tools"][0]["presets"][0]["pull_feed"] = -1.0;
        CHECK(loadError(j) != ErrorCode::Internal);
    }
}

TEST_CASE("folders organize a library's tools", "[tooling][library][folders]") {
    CHECK(normalizedFolder(" Drills / Carbide ") == "Drills/Carbide");
    CHECK(normalizedFolder("/Drills//") == "Drills");
    CHECK(normalizedFolder(" / ").empty());
    CHECK(parentFolder("Drills/Carbide/Long") == "Drills/Carbide");
    CHECK(parentFolder("Drills").empty());
    CHECK(folderName("Drills/Carbide") == "Carbide");
    CHECK(isInFolder("Drills/Carbide", "Drills"));
    CHECK(isInFolder("Drills", "Drills"));
    CHECK(isInFolder("Drills", ""));
    CHECK_FALSE(isInFolder("Drills and taps", "Drills"));
    CHECK_FALSE(isInFolder("Drills", "Drills/Carbide"));

    ToolLibrary lib;
    lib.tools = {makeFlatEndMill(1, 6.0, 12.0, 50.0), makeFlatEndMill(2, 8.0, 16.0, 60.0),
                 makeFlatEndMill(3, 10.0, 20.0, 70.0)};
    CHECK(lib.addFolder("Mills/Steel ") == "Mills/Steel"); // its parent comes with it
    lib.addFolder("Empty");
    CHECK(lib.folders == std::vector<std::string>{"Empty", "Mills", "Mills/Steel"});
    lib.tools[0].folder = "Mills";
    lib.tools[1].folder = "Mills/Steel";

    // The filter shows a folder's tools and those of the folders in it.
    ToolFilter filter;
    filter.folder = "Mills";
    CHECK_FALSE(filter.empty());
    CHECK(filter.matches(lib.tools[0]));
    CHECK(filter.matches(lib.tools[1]));
    CHECK_FALSE(filter.matches(lib.tools[2]));
    filter.folder = "Mills/Steel";
    CHECK_FALSE(filter.matches(lib.tools[0]));
    CHECK(filter.matches(lib.tools[1]));

    SECTION("in the file: folders and each tool's folder, empty folders too") {
        const Json doc = toJson(lib);
        CHECK(doc.at("folders") == Json({"Empty", "Mills", "Mills/Steel"}));
        CHECK(doc.at("tools").at(1).at("folder") == "Mills/Steel");
        CHECK_FALSE(doc.at("tools").at(2).contains("folder")); // the top level
        CHECK(toolLibraryFromJson(doc) == lib);

        // A library without folders is written as before.
        ToolLibrary plain;
        plain.tools = {makeFlatEndMill(1, 6.0, 12.0, 50.0)};
        CHECK_FALSE(toJson(plain).contains("folders"));

        // A tool in a folder the file does not list: the folder is added, with its parents.
        Json loose = toJson(plain);
        loose["tools"][0]["folder"] = " A / B ";
        const ToolLibrary read = toolLibraryFromJson(loose);
        CHECK(read.tools[0].folder == "A/B");
        CHECK(read.folders == std::vector<std::string>{"A", "A/B"});
    }
    SECTION("a folder moves with its folders and tools") {
        lib.moveFolder("Mills", "End mills");
        CHECK(lib.folders == std::vector<std::string>{"Empty", "End mills", "End mills/Steel"});
        CHECK(lib.tools[0].folder == "End mills");
        CHECK(lib.tools[1].folder == "End mills/Steel");
        lib.moveFolder("End mills/Steel", "Empty/Steel"); // into another folder
        CHECK(lib.tools[1].folder == "Empty/Steel");
        CHECK_THROWS_AS(lib.moveFolder("Empty", "Empty/Deeper"), Error); // into itself
        CHECK_THROWS_AS(lib.moveFolder("Empty", "End mills"), Error);    // taken
        CHECK_THROWS_AS(lib.moveFolder("Nowhere", "X"), Error);
        CHECK_THROWS_AS(lib.moveFolder("Empty", " "), Error);
    }
    SECTION("removing a folder keeps its tools, in the folder it was in") {
        lib.removeFolder("Mills/Steel");
        CHECK(lib.tools[1].folder == "Mills");
        lib.removeFolder("Mills");
        CHECK(lib.tools[0].folder.empty());
        CHECK(lib.tools[1].folder.empty());
        CHECK(lib.folders == std::vector<std::string>{"Empty"});
        CHECK(lib.tools.size() == 3);
    }
}

TEST_CASE("corner chamfer, edge angle and body height in the file", "[tooling][library]") {
    // DL-0111. A file without them is written as before.
    ToolLibrary lib;
    lib.id = Uuid::generate();
    lib.tools.push_back(makeFlatEndMill(1, 10.0, 20.0, 60.0));
    lib.tools.push_back(makeFlatEndMill(2, 10.0, 20.0, 60.0));
    lib.tools.back().mill.cornerChamfer = 0.5;
    lib.tools.push_back(makeDefaultTool(ToolType::FaceMill, 3, 10.0));
    lib.tools.push_back(makeDefaultTool(ToolType::Dovetail, 4, 10.0));
    lib.tools.push_back(makeDefaultTool(ToolType::FaceMill, 5, 10.0));
    lib.tools.back().mill.taperAngle = 0.0; // a square shoulder
    lib.tools.back().mill.bodyLength = 0.0;
    REQUIRE(lib.validate().empty());
    const Json doc = toJson(lib);
    const Json& tools = doc.at("tools");
    for (const char* key : {"corner_chamfer", "taper_angle_deg", "body_length"}) {
        CHECK_FALSE(tools.at(0).at("geometry").contains(key));
        CHECK_FALSE(tools.at(4).at("geometry").contains(key));
    }
    CHECK(tools.at(1).at("geometry").at("corner_chamfer") == 0.5);
    CHECK(tools.at(2).at("type") == "face_mill");
    CHECK_THAT(tools.at(2).at("geometry").at("taper_angle_deg").get<double>(),
               WithinRel(45.0, 1e-12));
    CHECK(tools.at(2).at("geometry").at("body_length") == 40.0);
    CHECK(tools.at(3).at("type") == "dovetail_cutter");
    CHECK_THAT(tools.at(3).at("geometry").at("taper_angle_deg").get<double>(),
               WithinRel(30.0, 1e-12));

    const ToolLibrary back = toolLibraryFromJson(doc);
    REQUIRE(back.tools.size() == 5);
    CHECK(back.tools[1].mill.cornerChamfer == 0.5);
    CHECK(back.tools[2].type == ToolType::FaceMill);
    CHECK_THAT(back.tools[2].mill.taperAngle, WithinRel(degToRad(45.0), 1e-12));
    CHECK(back.tools[2].mill.bodyLength == 40.0);
    CHECK(back.tools[3].type == ToolType::Dovetail);
    CHECK_THAT(back.tools[3].mill.taperAngle, WithinRel(degToRad(30.0), 1e-12));
    CHECK(back.tools[4].mill.taperAngle == 0.0);
    CHECK(toJson(back) == doc);
}

TEST_CASE("a library file's tools may have no number, or share one", "[tooling][library]") {
    ToolLibrary lib;
    lib.tools = {makeFlatEndMill(1, 6.0, 12.0, 50.0), makeFlatEndMill(1, 8.0, 16.0, 60.0),
                 makeFlatEndMill(0, 10.0, 20.0, 70.0), makeFlatEndMill(0, 12.0, 24.0, 80.0)};
    // A tool without a number is a whole tool: it has a profile and a preview.
    CHECK(lib.tools[2].validate().empty());
    CHECK(lib.validate(ToolNumbers::Optional).empty());
    // A project calls its tools by number: each needs its own.
    const auto issues = lib.validate(); // ToolNumbers::Required
    CHECK(std::count_if(issues.begin(), issues.end(), [](const std::string& issue) {
              return issue.find("tool number must be at least 1") != std::string::npos;
          }) == 2);
    CHECK(std::count_if(issues.begin(), issues.end(), [](const std::string& issue) {
              return issue.find("is used more than once") != std::string::npos;
          }) == 2);
    CHECK(lib.nextFreeNumber() == 2);
    // The file keeps "none" (0).
    const ToolLibrary read = toolLibraryFromJson(toJson(lib));
    CHECK(read.tools[2].number == 0);
    CHECK(read == lib);
    // No number is not the number 0: searching "0" or "T0" does not find such a tool.
    ToolFilter filter;
    filter.text = "T0";
    CHECK_FALSE(filter.matches(lib.tools[2]));
    lib.tools[0].number = -1;
    CHECK_FALSE(lib.validate(ToolNumbers::Optional).empty());
}

TEST_CASE("single-point thread mills in the file; older files' thread mills are multi-form",
          "[tooling][library][thread_mill]") {
    // DL-0112.
    ToolLibrary lib;
    lib.id = Uuid::generate();
    lib.tools.push_back(makeDefaultTool(ToolType::ThreadMill, 1, 8.0));
    Tool single = makeDefaultTool(ToolType::ThreadMill, 2, 8.0);
    single.mill.singlePoint = true;
    single.mill.threadPitch = 0.0;
    single.mill.minPitch = 0.75;
    single.mill.maxPitch = 1.75;
    single.unit = LengthUnit::Inch;
    lib.tools.push_back(single);
    REQUIRE(lib.validate().empty());
    const Json doc = toJson(lib);
    CHECK(doc.at("version") == kToolLibraryVersion);
    const Json& multi = doc.at("tools").at(0).at("geometry");
    for (const char* key : {"single_point", "min_pitch", "max_pitch"}) {
        CHECK_FALSE(multi.contains(key)); // written as before
    }
    const Json& g = doc.at("tools").at(1).at("geometry");
    CHECK(g.at("single_point") == true);
    CHECK(g.at("min_pitch") == 0.75);
    CHECK(g.at("max_pitch") == 1.75);
    const ToolLibrary back = toolLibraryFromJson(doc);
    CHECK(back == lib);
    CHECK(toolLibraryFromJson(toJson(lib, LengthUnit::Inch)).tools[1].mill.singlePoint);
    CHECK_THAT(toolLibraryFromJson(toJson(lib, LengthUnit::Inch)).tools[1].mill.maxPitch,
               WithinAbs(1.75, 1e-9));

    // A version 3 file's thread mill opens as it was: multi-form, with its pitch.
    const Json v3 = Json::parse(R"({
        "format": "oxcam.toollib", "version": 3, "units": "mm", "holders": [],
        "tools": [{"id": "00000000-0000-4000-8000-0000000000b1", "number": 4,
                   "type": "thread_mill", "presets": [],
                   "geometry": {"diameter": 8, "flute_length": 16, "overall_length": 60,
                                "thread_pitch": 1.25}}]
    })");
    const ToolLibrary old = toolLibraryFromJson(v3);
    REQUIRE(old.tools.size() == 1);
    CHECK_FALSE(old.tools[0].mill.singlePoint);
    CHECK(old.tools[0].mill.threadPitch == 1.25);
    CHECK(madePitch(old.tools[0]) == 1.25);
    CHECK(old.tools[0].validate().empty());
    CHECK(toJson(old).at("version") == kToolLibraryVersion);

    // Only a thread mill is single point.
    Json tap = v3;
    tap["version"] = kToolLibraryVersion;
    tap["tools"][0]["type"] = "tap";
    tap["tools"][0]["geometry"]["single_point"] = true;
    CHECK_FALSE(toolLibraryFromJson(tap).tools[0].mill.singlePoint);

    Json badRange = doc;
    badRange["tools"][1]["geometry"]["min_pitch"] = "fine";
    CHECK(loadError(badRange) == ErrorCode::Parse);
}

TEST_CASE("a preset's coolant: a set, and the names of older files",
          "[tooling][library][coolant]") {
    const ToolLibrary base = sampleLibrary();
    ToolLibrary lib = base;
    lib.tools[0].presets[0].coolant = {Coolant::Flood, Coolant::ThroughTool};
    lib.tools[1].presets[0].coolant = Coolant::Mql;
    const Json doc = toJson(lib);
    CHECK(doc.at("version") == kToolLibraryVersion);
    CHECK(doc.at("tools").at(0).at("presets").at(0).at("coolant") ==
          Json::array({"flood", "through_tool"}));
    CHECK(doc.at("tools").at(1).at("presets").at(0).at("coolant") == "mql");
    CHECK(toolLibraryFromJson(doc) == lib);

    // A version 5 file with one coolant reads as it did.
    Json old = toJson(base);
    old["version"] = 5;
    CHECK(old.at("tools").at(0).at("presets").at(0).at("coolant") == "mist");
    CHECK(toolLibraryFromJson(old) == base);

    Json wrong = doc;
    wrong["tools"][0]["presets"][0]["coolant"] = Json::array({"flood"}); // a set of one is a name
    CHECK(loadError(wrong) != ErrorCode::Internal);
}
