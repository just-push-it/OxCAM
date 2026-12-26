// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Files written under the program's former name, OpenCAM (ADR-0005), keep opening. The files in
// tests/fixtures/opencam-0.1/ were written by OpenCAM 0.1.0 (the vise files at main dcbf95e) and
// must never be regenerated.

#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/ProjectIo.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/document/ToolpathCache.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/post/Post.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

std::filesystem::path frozen(const char* name) {
    return std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/opencam-0.1" / name;
}

} // namespace

TEST_CASE("an OpenCAM project opens and saves under the new name", "[document][io][legacy]") {
    const Document doc = Document::open(frozen("sample_project.ocam"));
    CHECK(doc.project().name == "block_pocket");
    CHECK_FALSE(doc.project().setups.empty());
    CHECK_FALSE(doc.project().tools.tools.empty());
    CHECK(doc.project().validate().empty());
    CHECK(toJson(doc.project()).at("format") == "oxcam.project");
    CHECK(toJson(doc.project()).at("tools").at("format") == "oxcam.toollib");
}

TEST_CASE("an OpenCAM vise and a project holding it open", "[document][io][legacy]") {
    const WorkholdingPackage vise = loadWorkholdingFile(frozen("vise.ocamhold"));
    CHECK(vise.workholding.parts.size() == 3);
    CHECK(vise.workholding.validate().empty());
    CHECK(toJson(vise.workholding).at("format") == "oxcam.workholding");
    CHECK(toJson(vise.workholding).at("version") == kWorkholdingVersion);

    const Document doc = Document::open(frozen("vise_project.ocam"));
    REQUIRE(doc.project().workholdings.size() == 1);
    REQUIRE(doc.project().setups.front().workholding.has_value());
    CHECK(doc.project().validate().empty());
    CHECK(toJson(doc.project()).at("workholdings").at(0).at("format") == "oxcam.workholding");
    // The version 1 vise (DL-0035) holds the stock as it did: the jaws closed on its 62 mm.
    const auto pose = setupWorkholdingPose(doc, doc.project().setups.front());
    REQUIRE(pose);
    CHECK(std::abs(pose->opening - 62.0) < 1e-6);
    CancelToken cancel;
    NullProgress progress;
    for (const Operation& op : doc.project().setups.front().operations) {
        CHECK_NOTHROW(generateToolpath(doc, doc.project().setups.front(), op, cancel, progress));
    }
}

TEST_CASE("version 2 workholding templates open", "[document][io][legacy]") {
    // Written by OxCAM at main bd2258b (before chucks); never regenerate them.
    const auto dir = std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/workholding-v2";
    const WorkholdingPackage centring = loadWorkholdingFile(dir / "selfcentring.ocamhold");
    CHECK(centring.workholding.validate().empty());
    CHECK(centring.workholding.members.size() == 2);
    CHECK(toJson(centring.workholding).at("version") == kWorkholdingVersion);
    const WorkholdingPackage dovetail = loadWorkholdingFile(dir / "dovetail.ocamhold");
    CHECK(dovetail.workholding.validate().empty());
    REQUIRE(dovetail.workholding.holdings.size() == 1);
    CHECK(dovetail.workholding.holdings.front().kind == HoldingKind::Dovetail);
}

TEST_CASE("version 4 workholding templates open", "[document][io][legacy]") {
    // The version 2 dovetail as version 4 has it (its kind and two locating slots), made for
    // #338 before version 5 added a fixed flank and a centre; never regenerate it.
    const auto dir = std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/workholding-v4";
    const WorkholdingPackage dovetail = loadWorkholdingFile(dir / "dovetail.ocamhold");
    CHECK(dovetail.workholding.validate().empty());
    REQUIRE(dovetail.workholding.holdings.size() == 1);
    const StockHolding& h = dovetail.workholding.holdings.front();
    CHECK(h.kind == HoldingKind::Dovetail);
    CHECK(h.slotOffsets == std::vector<double>{-20.0, 20.0});
    // Self-centring, with no centre: the tenon's middle between the flanks, as before.
    CHECK(h.fixedFlank == FixedFlank::None);
    CHECK(h.centre.empty());
    const Json written = toJson(dovetail.workholding);
    CHECK(written.at("version") == kWorkholdingVersion);
    CHECK_FALSE(written.at("holdings").at(0).contains("fixed_flank"));
    CHECK_FALSE(written.at("holdings").at(0).contains("centre"));
}

TEST_CASE("version 5 workholding templates open", "[document][io][legacy]") {
    // The test vise as version 5 has it, before version 6 added a bed and parallels (#557); never
    // regenerate it.
    const auto dir = std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures/workholding-v5";
    const WorkholdingTemplate vise = loadWorkholdingFile(dir / "vise.ocamhold").workholding;
    CHECK(vise.validate().empty());
    REQUIRE(vise.holdings.size() == 1);
    CHECK(vise.holdings.front().gripDepth == 5.0);
    CHECK(vise.holdings.front().bed.empty());
    CHECK(vise.parallels == Parallels{});
    const Json written = toJson(vise);
    CHECK(written.at("version") == kWorkholdingVersion);
    CHECK_FALSE(written.contains("parallels"));
    CHECK_FALSE(written.at("holdings").at(0).contains("bed"));
}

TEST_CASE("a version 12 project and its version 6 vise open", "[document][io][legacy]") {
    // As saved before soft jaws (#558); never regenerate them.
    const auto dir = std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures";
    const WorkholdingTemplate vise =
        loadWorkholdingFile(dir / "workholding-v6/vise.ocamhold").workholding;
    CHECK(vise.validate().empty());
    CHECK_FALSE(vise.softJaws);
    CHECK(toJson(vise).at("version") == kWorkholdingVersion);
    CHECK_FALSE(toJson(vise).contains("soft_jaws"));

    const Document doc = Document::open(dir / "project-v12/vise_project.ocam");
    CHECK_FALSE(doc.isModified());
    CHECK(doc.openNotes().empty());
    REQUIRE(doc.project().setups.front().workholding);
    CHECK_FALSE(doc.project().setups.front().workholding->softJaws);
    CHECK(toJson(doc.project()).dump().find("soft_jaws") == std::string::npos);
}

TEST_CASE("a version 13 project with soft jaws and its version 7 vise open",
          "[document][io][legacy][softjaws]") {
    // As saved before stops and a flat moving jaw (#578); never regenerate them.
    const auto dir = std::filesystem::path(OCAM_SOURCE_DIR) / "tests/fixtures";
    const WorkholdingTemplate vise =
        loadWorkholdingFile(dir / "workholding-v7/soft_jaw_vise.ocamhold").workholding;
    CHECK(vise.softJaws);
    CHECK_FALSE(vise.softJawGap);
    CHECK(vise.softJawClearance == 0.0);
    CHECK(vise.softJawRelief == 0.0);
    CHECK(toJson(vise).at("version") == kWorkholdingVersion);
    CHECK_FALSE(toJson(vise).contains("soft_jaws_start"));

    Document doc = Document::open(dir / "project-v13/soft_jaws_project.ocam");
    CHECK_FALSE(doc.isModified());
    CHECK(doc.openNotes().empty());
    int holding = 0;
    for (const Setup& s : doc.project().setups) {
        CHECK_FALSE(softJawsOutOfDate(doc, s));
        if (s.workholding && s.workholding->softJaws) {
            ++holding;
            REQUIRE(s.workholding->softJaws->model);
            CHECK(s.workholding->softJaws->clearance == 0.2);
            CHECK(s.workholding->softJaws->stops.empty());
            CHECK_FALSE(s.workholding->softJaws->flat);
        }
    }
    CHECK(holding == 1);
    const std::string written = toJson(doc.project()).dump();
    for (const char* key : {"\"stops\"", "\"moving_jaw\"", "\"fixed_jaw\""}) {
        CHECK(written.find(key) == std::string::npos);
    }
}

TEST_CASE("an OpenCAM tool library and machine load", "[document][io][legacy]") {
    const auto library = tooling::loadToolLibrary(frozen("sample-metric.ocamtools"));
    CHECK_FALSE(library.tools.empty());
    CHECK(tooling::toJson(library).at("format") == "oxcam.toollib");

    const auto machine = machine::loadMachine(frozen("generic-5axis-trunnion-ac.json"));
    CHECK(machine::toJson(machine).at("format") == "oxcam.machine");
    // OpenCAM 0.1 post configurations (JSON) are no longer read: posts are JavaScript
    // (ADR-0006).
}

TEST_CASE("an OpenCAM NC program reads", "[document][post][legacy]") {
    const Json doc = parseJson(readFileBytes(frozen("sample_program.json")), "program");
    REQUIRE(doc.at("format") == "opencam-ncprogram");
    const post::NcProgram program = post::ncProgramFromJson(doc);
    CHECK(program.instrs.size() == 263);
    CHECK(post::toJson(program).at("format") == "oxcam-ncprogram");
}

TEST_CASE("an OpenCAM toolpath cache loads", "[document][cache][legacy]") {
    const Document doc = Document::open(frozen("sample_project.ocam"));
    const Setup& setup = doc.project().setups.front();
    const Operation& op = setup.operations.front();
    CancelToken cancel;
    NullProgress progress;
    REQUIRE(cachedToolpath(doc, setup, op, cancel, progress) != nullptr);

    const std::map<Uuid, std::string> current{{op.id, toolpathInputKey(doc, setup, op)}};
    Json saved = doc.toolpathCache().toJson(current);
    CHECK(saved.at("format") == "oxcam.toolpath-cache");
    saved["format"] = "opencam.toolpath-cache";
    ToolpathCache other;
    CHECK(other.load(saved) == 1);
    saved["format"] = "something.else";
    CHECK(ToolpathCache().load(saved) == 0);
}

TEST_CASE("stock moved by Base X/Y/Z opens where it was", "[document][io][legacy][stock]") {
    // In the format before stock positions by side and offset (the stock's 'shift'): the sample
    // project written by the fixture generator of a build of that time, three setups added and
    // the stock set in the file to every shape moved from centred; `oxcam-cli project info` of
    // that build reads it. Never regenerate it.
    const auto file = std::filesystem::path(OCAM_SOURCE_DIR) /
                      "tests/fixtures/stock-shift/stock_shift_project.ocam";
    const Document doc = Document::open(file);
    const auto& setups = doc.project().setups;
    REQUIRE(setups.size() == 4);
    CHECK(doc.project().validate().empty());
    auto near = [](const Vec3& a, const Vec3& b) {
        return (a - b).norm() < 1e-9;
    };
    // Every shift read as Centre and the same offset.
    const Vec3 shifts[] = {{0, 0, 1.5}, {2, -3, 4}, {5, 1, -2}, {0, 0, -3}};
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t a = 0; a < 3; ++a) {
            CHECK(setups[i].stock.position[a].side == StockSide::Centre);
            CHECK(setups[i].stock.position[a].offset == shifts[i][static_cast<int>(a)]);
        }
    }
    // The part is the 100 x 60 x 30 block from the origin (centre 50, 30, 15). Where the earlier
    // version put the stock: centred on it (an offset box: 1 at the sides and the top), moved.
    const auto offsetBox = doc.stockShape(setups[0].id);
    REQUIRE(offsetBox);
    CHECK(near(offsetBox->box.min, Vec3(-1, -1, 1.5)));
    CHECK(near(offsetBox->box.max, Vec3(101, 61, 32.5)));
    const auto fixedBox = doc.stockShape(setups[1].id);
    REQUIRE(fixedBox);
    CHECK(near(fixedBox->box.min, Vec3(-3, -8, -1)));
    CHECK(near(fixedBox->box.max, Vec3(107, 62, 39)));
    const auto cylinder = doc.stockShape(setups[2].id);
    REQUIRE(cylinder);
    CHECK(cylinder->kind == StockShape::Kind::Cylinder);
    CHECK(near(cylinder->base, Vec3(-5, 31, 13)));
    CHECK(near(cylinder->axis, Vec3::UnitX()));
    CHECK(cylinder->length == 120.0);
    const auto tube = doc.stockShape(setups[3].id);
    REQUIRE(tube);
    CHECK(near(tube->base, Vec3(50, 30, -8)));
    CHECK(tube->innerDiameter == 10.0);
    // Saved in the new keys, it reads back the same.
    const Project back = projectFromJson(toJson(doc.project()));
    for (std::size_t i = 0; i < 4; ++i) {
        CHECK(back.setups[i].stock == setups[i].stock);
    }
}
