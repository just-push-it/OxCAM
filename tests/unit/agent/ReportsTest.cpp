// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the CLI and the MCP tools report of generated toolpaths (agent::projectToolpaths).

#include "DocumentProbe.hpp"

#include <ocam/agent/Reports.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Workholding.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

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
    CHECK_FALSE(op.contains("collision_note"));

    // Disabled: no places, and a note that nothing was checked.
    ::ocam::test::edit(doc).modify("Disabled", [&](document::Project& p) {
        p.findSetup(setupId)->operations.front().parameters["collision_detection"] = "disabled";
    });
    const agent::Report unchecked = agent::projectToolpaths(doc, {});
    const Json& off = unchecked.json.at("setups").at(0).at("operations").at(0);
    REQUIRE(off.at("ok").get<bool>());
    CHECK(off.at("collision_detection") == "disabled");
    CHECK_FALSE(off.contains("fixture_hits"));
    CHECK(off.at("collision_note").get<std::string>().find("not checked") != std::string::npos);
}
