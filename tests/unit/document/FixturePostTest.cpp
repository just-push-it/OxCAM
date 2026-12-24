// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Every fixture project, posted with the JavaScript built-in post for its machine: the program
// back-plots onto the toolpaths it came from, as `oxcam-cli project post --verify` checks.
// (Until DL-0039 step 5 removed it, the C++ formatter wrote the same programs byte for byte.)
// One test case per project, so they run in parallel.

#include "DocumentProbe.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/PostFolder.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::document;

namespace {

const char* const kProjects[] = {
    "angled_plate_project.ocam",
    "backturn_project.ocam",
    "boss_thread_project.ocam",
    "bored_project.ocam",
    "centres_project.ocam",
    "holes_project.ocam",
    "chuck_project.ocam",
    "dome5_machine_project.ocam",
    "dome5_project.ocam",
    "dome_project.ocam",
    "dome_steep_shallow_project.ocam",
    "fillet_pocket_project.ocam",
    "fixture_project.ocam",
    "grooved_project.ocam",
    "flip_project.ocam",
    "nose_project.ocam",
    "plate32_machine_project.ocam",
    "plate32_project.ocam",
    "ranges_project.ocam",
    "rotary_project.ocam",
    "sample_project.ocam",
    "shaft_project.ocam",
    "stepped_pockets_project.ocam",
    "threads_project.ocam",
    "trace_project.ocam",
    "vise_origin_project.ocam",
    "vise_project.ocam",
    "holders_project.ocam",
    "live_project.ocam",
    "flange_project.ocam",
    "millturn_project.ocam",
    "wrapped_project.ocam",
    "turret_project.ocam",
    "turret_tailstock_project.ocam",
    "turret_collisions_project.ocam",
    "turret_full_project.ocam",
    "turret_live_project.ocam",
    "turret_sub_project.ocam",
    "turret_blocks_project.ocam",
    "swarf_project.ocam",
};

/// Fixture projects that are not posted on purpose: problems_project.ocam has a machine the
/// project does not have (the CLI's problem reports); dovetail_project.ocam has no operations
/// (stock prepared for a dovetail fixture, for the GUI checks); barrel_cam_project.ocam's wrapped
/// contour has no geometry yet (gui.wrapped_pick picks it, #274).
const char* const kNotPosted[] = {
    "barrel_cam_project.ocam",
    "dovetail_project.ocam",
    "problems_project.ocam",
};

/// Posts every setup of a project with its machine's built-in post (or `with`, for the setups
/// whose machine it is for, with the program options `options`) and back-plots the program onto
/// the toolpaths, as `--verify` does at its default tolerance; returns the posts used.
/// `programs` receives the programs.
std::set<std::string> comparePosts(const Document& doc, const char* file,
                                   const post::PostScript* with = nullptr,
                                   std::string* programs = nullptr,
                                   const Json& options = Json::object()) {
    std::set<std::string> posts;
    for (const Setup& setup : doc.project().setups) {
        CAPTURE(file, setup.name);
        const machine::Machine& machine = machineFor(doc.project(), setup);
        if (with && std::ranges::find(with->manifest().machines,
                                      std::string(machine::toString(machine.kinematics))) ==
                        with->manifest().machines.end()) {
            continue;
        }
        const post::PostScript& script = with ? *with : defaultPostFor(machine);
        CancelToken cancel;
        NullProgress progress;
        const PostOutput out =
            postSetup(doc, setup.id, machine, script, cancel, progress, Json{{"program", options}});
        if (!out.ok()) {
            continue; // setups that cannot be posted
        }
        REQUIRE(script.manifest().verify);
        REQUIRE(out.backplot);
        const bool lathe = machine.isLathe();
        post::BackplotOptions reading = *out.backplot;
        reading.machine = &machine;
        const post::BackplotResult plotted = post::backplot(out.gcode, reading);
        // End points and arc centres within one and a half units of the last decimal.
        CHECK(post::compareBackplot(out.toolpaths, plotted, &machine,
                                    post::defaultVerifyTolerance(plotted), nullptr, !lathe)
                  .value_or("") == "");
        posts.insert(script.manifest().id);
        if (programs) {
            *programs += out.gcode;
        }
    }
    return posts;
}

std::set<std::string> comparePosts(const char* file, const post::PostScript* with = nullptr,
                                   std::string* programs = nullptr,
                                   const Json& options = Json::object()) {
    return comparePosts(Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / file), file, with,
                        programs, options);
}

} // namespace

TEST_CASE("the fixture list covers every fixture project", "[document][post][builtin]") {
    std::set<std::string> files;
    for (const auto& entry : std::filesystem::directory_iterator(OCAM_FIXTURE_DIR)) {
        if (entry.path().extension() == ".ocam") {
            files.insert(entry.path().filename().string());
        }
    }
    std::set<std::string> listed(std::begin(kProjects), std::end(kProjects));
    listed.insert(std::begin(kNotPosted), std::end(kNotPosted));
    CHECK(files == listed);
}

TEST_CASE("fixture posts: on a lathe's turret", "[document][post][builtin]") {
    const std::set<std::string> lathe{"fanuc-generic-lathe"};
    CHECK(comparePosts("turret_project.ocam") == lathe);
    CHECK(comparePosts("turret_tailstock_project.ocam") == lathe);
    CHECK(comparePosts("turret_blocks_project.ocam") == lathe);
}
TEST_CASE("fixture posts: trace", "[document][post][builtin]") {
    CHECK(comparePosts("trace_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: chuck", "[document][post][builtin]") {
    CHECK(comparePosts("chuck_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
}
TEST_CASE("fixture posts: dome5 machine", "[document][post][builtin]") {
    CHECK(comparePosts("dome5_machine_project.ocam") ==
          std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: dome5", "[document][post][builtin]") {
    CHECK(comparePosts("dome5_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: swarf", "[document][post][builtin]") {
    CHECK(comparePosts("swarf_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: dome", "[document][post][builtin]") {
    CHECK(comparePosts("dome_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: fixture", "[document][post][builtin]") {
    CHECK(comparePosts("fixture_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: plate32 machine", "[document][post][builtin]") {
    CHECK(comparePosts("plate32_machine_project.ocam") ==
          std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: plate32", "[document][post][builtin]") {
    CHECK(comparePosts("plate32_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: rotary", "[document][post][builtin]") {
    CHECK(comparePosts("rotary_project.ocam") == std::set<std::string>{"fanuc-generic-mill-4axis"});
}
TEST_CASE("fixture posts: an external thread milled around a boss", "[document][post][builtin]") {
    CHECK(comparePosts("boss_thread_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: holes drilled, tapped and bored", "[document][post][builtin]") {
    CHECK(comparePosts("holes_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
    // The setup's own post, whose smoothing options are not for the hole operations.
    std::string program;
    CHECK(comparePosts("holes_project.ocam", &post::builtinPost("haas-classic-mill"), &program) ==
          std::set<std::string>{"haas-classic-mill"});
    CHECK(program.find("G84") != std::string::npos);
}
namespace {

/// The hole plate with two copies of its Drill operation after it, with the cycles (and their
/// parameters) `first` and `second`.
Document holesWithCycles(const Json& first, const Json& second) {
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "holes_project.ocam");
    ::ocam::test::edit(doc).modify("Two cycles", [&](Project& p) {
        std::vector<Operation>& ops = p.setups.front().operations;
        const auto drill =
            std::ranges::find_if(ops, [](const Operation& op) { return op.name == "Drill"; });
        REQUIRE(drill != ops.end());
        std::vector<Operation> added;
        for (const Json& params : {first, second}) {
            Operation op = *drill;
            op.id = Uuid::generate();
            op.name = params.at("cycle").get<std::string>();
            op.parameters = params;
            added.push_back(op);
        }
        ops.insert(drill + 1, added.begin(), added.end());
    });
    return doc;
}

} // namespace

TEST_CASE("fixture posts: a cycle after one with a dwell has none (#397)",
          "[document][post][builtin][verify]") {
    // A bore with dwell (G89 P), cancelled, then a peck (G83 without P).
    const Document bored = holesWithCycles({{"cycle", "bore_dwell"}, {"dwell", 0.3}},
                                           {{"cycle", "peck"}, {"peck_depth", 3.0}});
    for (const char* id : {"fanuc-generic-mill", "fanuc-generic-mill-4axis"}) {
        std::string program;
        CHECK(comparePosts(bored, "holes, bore dwell then peck", &post::builtinPost(id),
                           &program) == std::set<std::string>{id});
        const auto g89 = program.find(" G89 ");
        REQUIRE(g89 != std::string::npos);
        CHECK(program.find(" P300 ", g89) != std::string::npos);
        CHECK(program.find(" G83 ", g89) != std::string::npos);
    }
    // A drill with dwell (G82 P), cancelled, then a chip break (G73 without P).
    const Document dwelled = holesWithCycles({{"cycle", "dwell"}, {"dwell", 0.5}},
                                             {{"cycle", "chip_break"}, {"peck_depth", 2.0}});
    std::string program;
    CHECK(comparePosts(dwelled, "holes, dwell then chip break",
                       &post::builtinPost("fanuc-generic-mill-4axis"),
                       &program) == std::set<std::string>{"fanuc-generic-mill-4axis"});
    const auto g82 = program.find(" G82 ");
    REQUIRE(g82 != std::string::npos);
    CHECK(program.find(" G73 ", g82) != std::string::npos);
}

TEST_CASE("fixture posts: inch programs verify at their last decimal (#399)",
          "[document][post][builtin][verify]") {
    const Json inch = {{"units", "inch"}};
    std::string program;
    CHECK(comparePosts("holes_project.ocam", &post::builtinPost("haas-classic-mill"), &program,
                       inch) == std::set<std::string>{"haas-classic-mill"});
    CHECK(program.find("G20") != std::string::npos);
    program.clear();
    CHECK(comparePosts("boss_thread_project.ocam", &post::builtinPost("centroid-cnc12-mill"),
                       &program, inch) == std::set<std::string>{"centroid-cnc12-mill"});
    CHECK(program.find("G20") != std::string::npos);
}

TEST_CASE("fixture posts: sample", "[document][post][builtin]") {
    CHECK(comparePosts("sample_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: shaft", "[document][post][builtin]") {
    CHECK(comparePosts("shaft_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("bored_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("holders_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    // Live tooling posts with a post that has the machine's codes.
    CHECK(comparePosts("millturn_project.ocam", &post::builtinPost("haas-lathe")) ==
          std::set<std::string>{"haas-lathe"});
    CHECK(comparePosts("live_project.ocam", &post::builtinPost("haas-lathe")) ==
          std::set<std::string>{"haas-lathe"});
    CHECK(comparePosts("flange_project.ocam", &post::builtinPost("haas-lathe")) ==
          std::set<std::string>{"haas-lathe"});
    CHECK(comparePosts("wrapped_project.ocam", &post::builtinPost("haas-lathe")) ==
          std::set<std::string>{"haas-lathe"});
    CHECK(comparePosts("flip_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("centres_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("nose_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("backturn_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("ranges_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("grooved_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
    CHECK(comparePosts("threads_project.ocam") == std::set<std::string>{"fanuc-generic-lathe"});
}
TEST_CASE("fixture posts: vise origin", "[document][post][builtin]") {
    CHECK(comparePosts("vise_origin_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}
TEST_CASE("fixture posts: vise", "[document][post][builtin]") {
    CHECK(comparePosts("vise_project.ocam") == std::set<std::string>{"fanuc-generic-mill"});
}

// The Haas-style post (no tool centre point control) on the mill fixtures: 3-axis, 3+2, 4-axis
// and 5-axis machine positions with inverse-time feeds.

namespace {

std::string haasPrograms(const char* file) {
    std::string programs;
    CHECK(comparePosts(file, &post::builtinPost("haas-classic-mill"), &programs) ==
          std::set<std::string>{"haas-classic-mill"});
    return programs;
}

} // namespace

TEST_CASE("Haas-style post: sample", "[document][post][builtin][haas]") {
    const std::string text = haasPrograms("sample_project.ocam");
    CHECK(text.starts_with("%\nO0"));
    CHECK(text.find("G93") == std::string::npos);
}
TEST_CASE("Haas-style post: plate32 (3+2)", "[document][post][builtin][haas]") {
    // Indexing without a tool change: Z returns with G28, which cancels the tool length offset,
    // so the approach applies it again.
    const std::string text = haasPrograms("plate32_project.ocam");
    const auto home = text.find("G91 G28 Z0.\nG90\n");
    REQUIRE(home != std::string::npos);
    const auto again = text.find("G43 H", home);
    CHECK(again != std::string::npos);
}
TEST_CASE("Haas-style post: plate32 machine", "[document][post][builtin][haas]") {
    (void)haasPrograms("plate32_machine_project.ocam");
}
TEST_CASE("Haas-style post: rotary (4-axis)", "[document][post][builtin][haas]") {
    const std::string text = haasPrograms("rotary_project.ocam");
    CHECK(text.find("G43.4") == std::string::npos);
}
TEST_CASE("Haas-style post: dome5 needs tool centre point control",
          "[document][post][builtin][haas]") {
    // The finishing pass crosses the singular tool axis at the top of the dome: as machine
    // positions the table swings half a turn within a short move, far above the machine's feed.
    // Posting refuses rather than writing it.
    const Document doc =
        Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "dome5_project.ocam");
    const Setup& setup = doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    const PostOutput out = postSetup(doc, setup.id, machineFor(doc.project(), setup),
                                     post::builtinPost("haas-classic-mill"), cancel, progress);
    REQUIRE_FALSE(out.ok());
    CHECK(out.gcode.empty());
    CHECK(out.errors.front().find("above the machine's max feed") != std::string::npos);
}

TEST_CASE("a machine's default post and option values; the post's work offsets",
          "[document][post]") {
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    const Uuid sid = doc.project().setups.front().id;
    machine::Machine haasMachine = machineFor(doc.project(), doc.project().setups.front());
    haasMachine.id = "my-haas";
    haasMachine.name = "My Haas";
    haasMachine.post = "haas-classic-mill";
    haasMachine.postOptions = {{"units", "inch"}, {"optionalStop", false}};
    haasMachine.workOffsets = 16; // G54-G59 and G154 P1-P10
    ::ocam::test::edit(doc).modify("machine", [&](Project& p) {
        p.machines.push_back(haasMachine);
        p.findSetup(sid)->machine = haasMachine.id;
    });
    auto setup = [&]() -> const Setup& {
        return *doc.project().findSetup(sid);
    };
    const machine::Machine machine = machineFor(doc.project(), setup());
    const post::PostScript haas = postFor(doc.project(), setup(), machine);
    CHECK(haas.manifest().id == "haas-classic-mill");

    // The machine's values, under the setup's; another post takes neither.
    Json options = postOptionsFor(doc.project(), setup(), machine, haas);
    CHECK(options["program"]["units"] == "inch");
    CHECK(options["program"]["optionalStop"] == false);
    ::ocam::test::edit(doc).modify("units", [&](Project& p) {
        p.findSetup(sid)->postOptions = {{"program", {{"units", "mm"}}}};
    });
    options = postOptionsFor(doc.project(), setup(), machine, haas);
    CHECK(options["program"]["units"] == "mm");
    CHECK(options["program"]["optionalStop"] == false);
    CHECK(postOptionsFor(doc.project(), setup(), machine, post::builtinPost("fanuc-generic-mill"))
              .at("program")
              .empty());
    CancelToken cancel;
    NullProgress progress;
    PostOutput out = postSetup(doc, sid, machine, cancel, progress);
    REQUIRE(out.ok());
    CHECK(out.gcode.find(" G21 ") != std::string::npos);
    CHECK(out.gcode.find("M01") == std::string::npos);

    // Work offsets as the post writes them, as many as the machine has.
    CHECK(workOffsetName(doc.project(), setup(), 8) == "G154 P2");
    CHECK(lastWorkOffset(haas.manifest(), machine) == 16);
    ::ocam::test::edit(doc).modify("offset",
                                   [&](Project& p) { p.findSetup(sid)->workOffset = 17; });
    out = postSetup(doc, sid, machine, cancel, progress);
    REQUIRE_FALSE(out.ok());
    CHECK(out.errors.front().find("work offset 17: the machine has 16") != std::string::npos);
    ::ocam::test::edit(doc).modify("offset",
                                   [&](Project& p) { p.findSetup(sid)->workOffset = 12; });
    out = postSetup(doc, sid, machine, cancel, progress);
    REQUIRE(out.ok());
    CHECK(out.gcode.find("G154 P6") != std::string::npos);
}

TEST_CASE("your defaults for a post's options, under the machine's and the setup's (#315)",
          "[document][post]") {
    Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "sample_project.ocam");
    const Uuid sid = doc.project().setups.front().id;
    machine::Machine haasMachine = machineFor(doc.project(), doc.project().setups.front());
    haasMachine.id = "my-haas";
    haasMachine.name = "My Haas";
    haasMachine.post = "haas-classic-mill";
    haasMachine.postOptions = {{"units", "inch"}};
    ::ocam::test::edit(doc).modify("machine", [&](Project& p) {
        p.machines.push_back(haasMachine);
        p.findSetup(sid)->machine = haasMachine.id;
        p.findSetup(sid)->postOptions = {{"program", {{"optionalStop", false}}}};
    });
    const Setup& setup = *doc.project().findSetup(sid);
    const machine::Machine machine = machineFor(doc.project(), setup);
    const post::PostScript haas = postFor(doc.project(), setup, machine);

    // Setup, then machine, then yours; what the post does not take of yours is left out.
    const Json yours = {{"units", "mm"},        {"optionalStop", true}, {"lineNumbers", true},
                        {"noSuchOption", 1},    {"smoothness", "high"}, // per operation
                        {"homeYAtEnd", "maybe"}};                       // a value the post refuses
    const Json program = postOptionsFor(doc.project(), setup, machine, haas, yours).at("program");
    CHECK(program.at("optionalStop") == false); // the setup's
    CHECK(program.at("units") == "inch");       // the machine's
    CHECK(program.at("lineNumbers") == true);   // yours
    CHECK_FALSE(program.contains("noSuchOption"));
    CHECK_FALSE(program.contains("smoothness"));
    CHECK_FALSE(program.contains("homeYAtEnd")); // the post's own default
    // A setup and a machine with a value for an option the post had before (DL-0139) still post:
    // it is left out, and said.
    Setup older = setup;
    older.postOptions["program"]["positioningTime"] = 1;
    machine::Machine olderMachine = machine;
    olderMachine.postOptions["positioningTime"] = 2;
    std::vector<std::string> problems;
    const Json kept =
        postOptionsFor(doc.project(), older, olderMachine, haas, Json::object(), &problems)
            .at("program");
    CHECK_FALSE(kept.contains("positioningTime"));
    CHECK(kept.at("optionalStop") == false);
    CHECK(kept.at("units") == "inch");
    REQUIRE(problems.size() == 2);
    CHECK(problems[0].starts_with("My Haas: "));
    CHECK(problems[1].starts_with(setup.name + ": "));
    CHECK(problems[1].find("has no option 'positioningTime'") != std::string::npos);
    // Another post takes none of the setup's or the machine's values, and yours only by its id.
    const post::PostScript fanuc = post::builtinPost("fanuc-generic-mill");
    CHECK(
        postOptionsFor(doc.project(), setup, machine, fanuc, Json::object()).at("program").empty());

    // The setup's own post with the defaults file of a post library folder.
    const std::filesystem::path library =
        std::filesystem::temp_directory_path() / "oxcam-post-defaults-test";
    std::filesystem::remove_all(library);
    post::writePostDefaults(library, "haas-classic-mill", {{"lineNumbers", true}});
    CancelToken cancel;
    NullProgress progress;
    const PostOutput plain = postSetup(doc, sid, machine, cancel, progress);
    const PostOutput numbered = postSetup(doc, sid, machine, cancel, progress, {}, library);
    REQUIRE(plain.ok());
    REQUIRE(numbered.ok());
    CHECK(plain.gcode.find("\nN") == std::string::npos);
    CHECK(numbered.gcode.find("\nN") != std::string::npos);
    std::filesystem::remove_all(library);
}

// The MASSO G3 posts (#248) on the fixtures their machines cover: the programs back-plot onto the
// toolpaths, and what MASSO's controller has no code for is refused rather than written.

namespace {

struct MassoPosted {
    std::string programs;
    std::vector<std::string> errors; ///< Of the setups the post refused.
    int posted = 0;
};

/// Posts the setups of a fixture project that the MASSO post is for (all their operations, or
/// all but those named in `skip`) and back-plots each program, on the setup's machine or
/// `machineGiven`.
MassoPosted massoPost(const char* file, const char* postId,
                      const std::vector<std::string>& skip = {},
                      const machine::Machine* machineGiven = nullptr) {
    const Document doc = Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / file);
    const post::PostScript& script = post::builtinPost(postId);
    MassoPosted result;
    for (const Setup& setup : doc.project().setups) {
        CAPTURE(file, setup.name);
        const machine::Machine machine =
            machineGiven ? *machineGiven : machineFor(doc.project(), setup);
        if (std::ranges::find(script.manifest().machines,
                              std::string(machine::toString(machine.kinematics))) ==
            script.manifest().machines.end()) {
            continue;
        }
        std::vector<Uuid> only;
        if (!skip.empty()) {
            for (const Operation& op : setup.operations) {
                if (op.enabled && std::ranges::find(skip, op.name) == skip.end()) {
                    only.push_back(op.id);
                }
            }
        }
        CancelToken cancel;
        NullProgress progress;
        PostOutput out;
        try {
            out = postSetup(doc, setup.id, machine, script, cancel, progress, Json::object(), only);
        } catch (const std::exception& e) {
            out.errors.emplace_back(e.what()); // what the post refuses
        }
        if (!out.ok()) {
            result.errors.insert(result.errors.end(), out.errors.begin(), out.errors.end());
            continue;
        }
        const bool lathe = machine.isLathe();
        REQUIRE(out.backplot);
        post::BackplotOptions options = *out.backplot;
        options.machine = &machine;
        const post::BackplotResult plotted = post::backplot(out.gcode, options);
        CHECK(post::compareBackplot(out.toolpaths, plotted, &machine,
                                    post::defaultVerifyTolerance(plotted), nullptr, !lathe)
                  .value_or("") == "");
        result.programs += out.gcode;
        ++result.posted;
    }
    return result;
}

/// Whether a program moves a C axis (a C word outside comments).
bool hasCWord(const std::string& programs) {
    std::istringstream in(programs);
    for (std::string line; std::getline(in, line);) {
        line = line.substr(0, line.find('('));
        for (std::size_t at = line.find(" C"); at != std::string::npos;
             at = line.find(" C", at + 1)) {
            const char next = at + 2 < line.size() ? line[at + 2] : ' ';
            if (next == '-' || next == '.' || (next >= '0' && next <= '9')) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

TEST_CASE("MASSO G3 mill post: 3-axis fixtures", "[document][post][builtin][masso]") {
    for (const char* file :
         {"sample_project.ocam", "fixture_project.ocam", "vise_project.ocam", "trace_project.ocam",
          "dome_project.ocam", "boss_thread_project.ocam", "fillet_pocket_project.ocam"}) {
        const MassoPosted out = massoPost(file, "masso-g3-mill");
        CAPTURE(file, out.errors);
        CHECK(out.errors.empty());
        CHECK(out.posted > 0);
        CHECK(out.programs.find("G43") == std::string::npos);
        CHECK(out.programs.find("\nM30\n") != std::string::npos);
    }
}
TEST_CASE("MASSO G3 mill post: rotary (4-axis)", "[document][post][builtin][masso]") {
    const MassoPosted out = massoPost("rotary_project.ocam", "masso-g3-mill");
    CAPTURE(out.errors);
    REQUIRE(out.posted == 1);
    CHECK(out.programs.find("G93") != std::string::npos);
    CHECK(out.programs.find(" A") != std::string::npos);
    CHECK_FALSE(hasCWord(out.programs));
}
TEST_CASE("MASSO G3 mill post: 5-axis trunnions, C written as B or A (#398)",
          "[document][post][builtin][masso][verify]") {
    // A/C trunnions: C goes out as B, and is read back as C.
    for (const char* file :
         {"plate32_project.ocam", "plate32_machine_project.ocam", "swarf_project.ocam"}) {
        const MassoPosted out = massoPost(file, "masso-g3-mill");
        CAPTURE(file, out.errors);
        CHECK(out.errors.empty());
        CHECK(out.posted > 0);
        CHECK_FALSE(hasCWord(out.programs));
        CHECK(out.programs.find(" B") != std::string::npos);
    }
    // A B/C trunnion: C goes out as A.
    const Document doc =
        Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / "plate32_project.ocam");
    machine::Machine bc = machineFor(doc.project(), doc.project().setups.front());
    REQUIRE(bc.kinematics == machine::Kinematics::Mill5TableAC);
    bc.kinematics = machine::Kinematics::Mill5TableBC;
    for (machine::Axis& axis : bc.axes) {
        if (axis.name == "A") {
            axis.name = "B";
        }
    }
    const MassoPosted out = massoPost("plate32_project.ocam", "masso-g3-mill", {}, &bc);
    CAPTURE(out.errors);
    CHECK(out.errors.empty());
    CHECK(out.posted > 0);
    CHECK_FALSE(hasCWord(out.programs));
    CHECK(out.programs.find(" A") != std::string::npos);
}
TEST_CASE("MASSO G3 mill post: no tapping or boring cycle", "[document][post][builtin][masso]") {
    // MASSO documents G73, G81, G82 and G83 only: the tapped hole is refused.
    const MassoPosted out = massoPost("holes_project.ocam", "masso-g3-mill");
    CHECK(out.posted == 0);
    CHECK_FALSE(out.errors.empty());
}
TEST_CASE("MASSO G3 lathe post: turning, facing, grooving and drilling",
          "[document][post][builtin][masso]") {
    for (const char* file :
         {"shaft_project.ocam", "centres_project.ocam", "bored_project.ocam",
          "holders_project.ocam", "flip_project.ocam", "backturn_project.ocam",
          "ranges_project.ocam", "grooved_project.ocam", "chuck_project.ocam",
          "turret_project.ocam", "turret_tailstock_project.ocam", "turret_blocks_project.ocam"}) {
        const MassoPosted out = massoPost(file, "masso-g3-lathe");
        CAPTURE(file, out.errors);
        CHECK(out.errors.empty());
        CHECK(out.posted > 0);
        CHECK(out.programs.find("G43") == std::string::npos);
        CHECK_FALSE(hasCWord(out.programs));
    }
}
TEST_CASE("MASSO G3 lathe post: threading", "[document][post][builtin][masso]") {
    // MASSO's G32 cuts along Z only: the straight threads post, the tapered one is refused.
    const MassoPosted all = massoPost("threads_project.ocam", "masso-g3-lathe");
    CHECK(all.posted == 0);
    CHECK_FALSE(all.errors.empty());
    const MassoPosted straight = massoPost("threads_project.ocam", "masso-g3-lathe", {"Tapered"});
    CAPTURE(straight.errors);
    REQUIRE(straight.posted == 1);
    CHECK(straight.programs.find("G32 Z-20 F1.5\n") != std::string::npos);
}
TEST_CASE("MASSO G3 lathe post: what the controller has no code for",
          "[document][post][builtin][masso]") {
    // Live tooling and nose radius compensation are not in MASSO's lathe G-code list.
    for (const char* file : {"live_project.ocam", "millturn_project.ocam", "nose_project.ocam"}) {
        const MassoPosted out = massoPost(file, "masso-g3-lathe");
        CAPTURE(file);
        CHECK(out.posted == 0);
        CHECK_FALSE(out.errors.empty());
    }
}
