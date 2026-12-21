// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the CLI and the MCP tools report of generated toolpaths (agent::projectToolpaths).

#include "DocumentProbe.hpp"

#include <ocam/agent/Reports.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/PostFolder.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace ocam;

TEST_CASE("the toolpath report gives the places a wrapped toolpath runs into the workholding",
          "[agent][fixture_hits]") {
    // The rotary project's pocket with the test chuck on its 4th axis (DL-0100), facing +X: the
    // jaws cover the ring groove the pocket cuts (DL-0106).
    const std::filesystem::path fixtures(OCAM_FIXTURE_DIR);
    document::Document doc = document::Document::open(fixtures / "rotary_project.ocam");
    const Uuid setupId = doc.project().setups.front().id;
    CancelToken cancel;
    NullProgress progress;
    const document::WorkholdingPackage chuck =
        document::loadWorkholdingFile(fixtures / "chuck.ocamhold");
    doc.useWorkholding(chuck, document::importWorkholdingBodies(chuck, cancel, progress), setupId);
    ::ocam::test::edit(doc).modify("Face +X", [&](document::Project& p) {
        p.findSetup(setupId)->workholding->up = Vec3::UnitX();
    });

    const agent::Report r = agent::projectToolpaths(doc, {});
    const Json& op = r.json.at("setups").at(0).at("operations").at(0);
    REQUIRE(op.at("ok").get<bool>());
    CHECK(op.at("fixture_contact").get<bool>());
    REQUIRE_FALSE(op.at("fixture_hits").empty());
    const Json& hit = op.at("fixture_hits").at(0);
    CHECK(hit.at("contact").get<bool>());
    CHECK(hit.at("rotary") == "A");
    CHECK(hit.at("body").get<std::string>().rfind("Jaw", 0) == 0);
    CHECK(hit.at("place").get<std::string>().rfind("A ", 0) == 0);
    CHECK(hit.at("last_move").get<std::size_t>() >= hit.at("first_move").get<std::size_t>());
    REQUIRE_FALSE(op.at("fixture_messages").empty());
    CHECK(op.at("fixture_messages").at(0).get<std::string>().find(" into '") != std::string::npos);
    // Collision detection (DL-0114): the default, the jaws not the part.
    CHECK(op.at("collision_detection") == "avoid");
    CHECK_FALSE(hit.at("part").get<bool>());
    CHECK_FALSE(op.at("part_contact").get<bool>());

    // Disabled: no places.
    ::ocam::test::edit(doc).modify("Disabled", [&](document::Project& p) {
        p.findSetup(setupId)->operations.front().parameters["collision_detection"] = "disabled";
    });
    const agent::Report unchecked = agent::projectToolpaths(doc, {});
    const Json& off = unchecked.json.at("setups").at(0).at("operations").at(0);
    REQUIRE(off.at("ok").get<bool>());
    CHECK(off.at("collision_detection") == "disabled");
    CHECK_FALSE(off.contains("fixture_hits"));
}

TEST_CASE("the toolpath report's setup time counts the tool changes", "[agent][estimate]") {
    // A setup's estimate: its operations' times and its program's tool changes (#172).
    const std::filesystem::path fixtures(OCAM_FIXTURE_DIR);
    const document::Document doc = document::Document::open(fixtures / "sample_project.ocam");
    const agent::Report r = agent::projectToolpaths(doc, {});
    const document::Project& p = doc.project();
    for (const Json& setup : r.json.at("setups")) {
        const document::Setup* s = p.findSetup(*Uuid::parse(setup.at("id").get<std::string>()));
        REQUIRE(s);
        double operations = 0.0;
        for (const Json& op : setup.at("operations")) {
            REQUIRE(op.at("ok").get<bool>());
            operations += op.at("time").get<double>();
        }
        const document::ToolChangeEstimate changes = document::toolChangeEstimate(p, *s);
        CHECK(setup.at("tool_changes").get<int>() == changes.count);
        CHECK(setup.at("tool_change_time").get<double>() == changes.each);
        CHECK(setup.at("time").get<double>() ==
              Catch::Approx(operations + changes.count * changes.each));
    }
    // The first setup changes tools on a machine that takes time for it.
    const Json& first = r.json.at("setups").at(0);
    CHECK(first.at("tool_changes").get<int>() > 0);
    CHECK(first.at("tool_change_time").get<double>() > 0.0);
}

TEST_CASE("the CLI's and MCP's post uses your defaults of the post library folder (#315)",
          "[agent][post]") {
    const document::Document doc =
        document::Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    const std::filesystem::path library =
        std::filesystem::temp_directory_path() / "oxcam-agent-post-defaults-test";
    std::filesystem::remove_all(library);
    post::writePostDefaults(library, "haas-classic-mill", {{"lineNumbers", true}});
    auto gcode = [&](const std::filesystem::path& folder, const Json& options) {
        agent::PostArgs args;
        args.post = "haas-classic-mill";
        args.postLibrary = folder;
        args.optionValues = options;
        const agent::Report r = agent::projectPost(doc, args);
        REQUIRE(r.exitCode == agent::kExitOk);
        return r.json.at("gcode").get<std::string>();
    };
    CHECK(gcode({}, Json::object()).find("\nN") == std::string::npos);
    CHECK(gcode(library, Json::object()).find("\nN") != std::string::npos);
    // The values given for the call are over yours.
    CHECK(gcode(library, {{"lineNumbers", false}}).find("\nN") == std::string::npos);
    std::filesystem::remove_all(library);
}

TEST_CASE("defaults the post refuses are said, naming the file and the option (#486)",
          "[agent][post]") {
    const document::Document doc =
        document::Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    const std::filesystem::path library =
        std::filesystem::temp_directory_path() / "oxcam-agent-refused-defaults-test";
    std::filesystem::remove_all(library);
    post::writePostDefaults(library, "haas-classic-mill",
                            {{"units", "furlongs"},
                             {"positioningTime", 0},
                             {"noSuchOption", 1},
                             {"lineNumbers", true}});
    agent::PostArgs args;
    args.post = "haas-classic-mill";
    args.postLibrary = library;
    const agent::Report r = agent::projectPost(doc, args);
    REQUIRE(r.exitCode == agent::kExitOk);
    // What it takes is used; what it refuses is said, as --option would say it, and left out.
    CHECK(r.json.at("gcode").get<std::string>().find("\nN") != std::string::npos);
    const std::string file = agent::utf8(post::postDefaultsFile(library, "haas-classic-mill"));
    std::vector<std::string> said;
    for (const Json& w : r.json.at("warnings")) {
        if (w.get<std::string>().starts_with(file + ": ")) {
            said.push_back(w.get<std::string>());
        }
    }
    REQUIRE(said.size() == 3);
    const auto has = [&](std::string_view part) {
        return std::ranges::any_of(
            said, [&](const std::string& w) { return w.find(part) != std::string::npos; });
    };
    CHECK(has("option 'units' must be one of: mm, inch: the post's own value is used"));
    CHECK(has("option 'positioningTime' must be at least 0.05: the post's own value is used"));
    CHECK(has("the post has no option 'noSuchOption': the post's own value is used"));
    std::filesystem::remove_all(library);
}

TEST_CASE("a post file gets your defaults only as the library's post for its id (#315)",
          "[agent][post]") {
    const document::Document doc =
        document::Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "oxcam-agent-post-file-defaults-test";
    std::filesystem::remove_all(root);
    const std::filesystem::path library = root / "posts";
    const std::filesystem::path elsewhere = root / "elsewhere";
    std::filesystem::create_directories(library);
    std::filesystem::create_directories(elsewhere);
    const std::string& haas = post::builtinPost("haas-classic-mill").source();
    const std::string shop = post::withIdAndName(haas, "shop-mill", "Shop mill");
    writeFileAtomic(library / "shop-mill.js", shop);
    writeFileAtomic(elsewhere / "shop-mill.js", shop);
    writeFileAtomic(library / "haas-classic-mill.js", haas);
    // Any file name, as the library loads it; of two files with one id, the first by name.
    writeFileAtomic(library / "other-name.js",
                    post::withIdAndName(haas, "shop-other", "Shop other"));
    writeFileAtomic(library / "zz-shop.js", shop);
    post::writePostDefaults(library, "shop-mill", {{"lineNumbers", true}});
    post::writePostDefaults(library, "shop-other", {{"lineNumbers", true}});
    post::writePostDefaults(library, "haas-classic-mill", {{"lineNumbers", true}});
    auto numbered = [&](const std::filesystem::path& file) {
        agent::PostArgs args;
        args.post = agent::utf8(file);
        args.postLibrary = library;
        const agent::Report r = agent::projectPost(doc, args);
        REQUIRE(r.exitCode == agent::kExitOk);
        return r.json.at("gcode").get<std::string>().find("\nN") != std::string::npos;
    };
    CHECK(numbered(library / "shop-mill.js"));
    CHECK(numbered(library / "other-name.js"));
    CHECK_FALSE(numbered(library / "zz-shop.js"));
    // A file elsewhere that claims the id, or one claiming a built-in post's id, does not.
    CHECK_FALSE(numbered(elsewhere / "shop-mill.js"));
    CHECK_FALSE(numbered(library / "haas-classic-mill.js"));
    std::filesystem::remove_all(root);
}

TEST_CASE("the CLI's --verify takes the tolerance of the program's units (#399)",
          "[agent][post][verify]") {
    const document::Document doc =
        document::Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "holes_project.ocam");
    auto verify = [&](const char* units, std::optional<double> tolerance) {
        agent::PostArgs args;
        args.post = "haas-classic-mill";
        args.optionValues = {{"units", units}};
        args.verify = true;
        args.tolerance = tolerance;
        return agent::projectPost(doc, args);
    };
    // Inches to 4 decimals: within 0.00015 in.
    const agent::Report inch = verify("inch", std::nullopt);
    CHECK(inch.exitCode == agent::kExitOk);
    CHECK(inch.json.at("verified").get<bool>());
    CHECK(inch.json.at("tolerance").get<double>() == Catch::Approx(0.00381));
    // Millimetres to 3 decimals: within 0.0015 mm, as before.
    const agent::Report mm = verify("mm", std::nullopt);
    CHECK(mm.exitCode == agent::kExitOk);
    CHECK(mm.json.at("tolerance").get<double>() == 0.0015);
    // A tolerance given is the one used.
    const agent::Report given = verify("inch", 0.0015);
    CHECK(given.exitCode != agent::kExitOk);
    CHECK_FALSE(given.json.at("verified").get<bool>());
}
