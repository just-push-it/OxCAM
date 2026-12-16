// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Centroid CNC12 posts (centroid-cnc12-mill, centroid-cnc12-lathe) on the fixture projects:
// each program back-plots onto the toolpaths it came from, and writes only codes the CNC12
// operator's manuals document, one M code a line, with ";" comments.

#include "DocumentProbe.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/post/Engine.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <functional>
#include <set>
#include <sstream>
#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;

namespace {

const post::PostScript& millPost() {
    return post::builtinPost("centroid-cnc12-mill");
}
const post::PostScript& lathePost() {
    return post::builtinPost("centroid-cnc12-lathe");
}

Document openFixture(const char* file) {
    return Document::open(std::filesystem::path(OCAM_FIXTURE_DIR) / file);
}

/// Posts every setup of `doc` whose machine the post is for, back-plots each program onto its
/// toolpaths within `tolerance` [mm] (not when it is 0) and returns the programs; fails on a
/// setup the post refuses.
std::string postAll(const Document& doc, const post::PostScript& script,
                    const Json& options = Json::object(), double tolerance = 1.5e-3) {
    std::string programs;
    int posted = 0;
    for (const Setup& setup : doc.project().setups) {
        CAPTURE(setup.name);
        const machine::Machine& machine = machineFor(doc.project(), setup);
        const auto& machines = script.manifest().machines;
        if (std::ranges::find(machines, std::string(machine::toString(machine.kinematics))) ==
            machines.end()) {
            continue;
        }
        CancelToken cancel;
        NullProgress progress;
        const PostOutput out = postSetup(doc, setup.id, machine, script, cancel, progress, options);
        INFO((out.errors.empty() ? std::string() : out.errors.front()));
        REQUIRE(out.ok());
        const bool lathe = *script.manifest().verify == "fanuc-lathe";
        post::BackplotOptions backplot;
        backplot.lathe = lathe;
        backplot.machine = &machine;
        const post::BackplotResult plotted = post::backplot(out.gcode, backplot);
        if (tolerance > 0) {
            CHECK(post::compareBackplot(out.toolpaths, plotted.path, tolerance, nullptr, !lathe)
                      .value_or("") == "");
        }
        programs += out.gcode;
        ++posted;
    }
    CHECK(posted > 0);
    return programs;
}

std::string postFixture(const char* file, const post::PostScript& script,
                        const Json& options = Json::object(), double tolerance = 1.5e-3) {
    CAPTURE(file);
    return postAll(openFixture(file), script, options, tolerance);
}

/// The G and M codes of a program ("G0", "G43", "M6"), outside its comments. Fails on a line
/// with more than one M code, a "%" line or a parenthesised comment.
std::set<std::string> codesOf(const std::string& program) {
    std::set<std::string> codes;
    std::istringstream lines(program);
    std::string line;
    while (std::getline(lines, line)) {
        CAPTURE(line);
        const std::string code = line.substr(0, line.find(';'));
        CHECK(code.find('(') == std::string::npos);
        CHECK(code.find('%') == std::string::npos);
        int mCodes = 0;
        for (std::size_t k = 0; k < code.size(); ++k) {
            const char letter = code[k];
            if ((letter != 'G' && letter != 'M') ||
                (k > 0 && std::isalpha(static_cast<unsigned char>(code[k - 1])))) {
                continue;
            }
            std::size_t end = k + 1;
            while (end < code.size() &&
                   (std::isdigit(static_cast<unsigned char>(code[end])) || code[end] == '.')) {
                ++end;
            }
            if (end == k + 1) {
                continue;
            }
            // "G00" and "G0" are the same code.
            std::string number = code.substr(k + 1, end - k - 1);
            const std::size_t point = number.find('.');
            std::string whole = number.substr(0, point);
            whole.erase(0, std::min(whole.find_first_not_of('0'), whole.size() - 1));
            codes.insert(std::string(1, letter) + whole +
                         (point == std::string::npos ? "" : number.substr(point)));
            mCodes += letter == 'M' ? 1 : 0;
        }
        CHECK(mCodes <= 1);
    }
    return codes;
}

/// The codes the CNC12 mill operator's manual documents that the mill post may write (1.9, 12,
/// 13).
const std::set<std::string> kMillCodes{
    "G0",  "G1",  "G2",  "G3",  "G4",  "G17", "G18", "G19", "G20",  "G21",  "G28", "G40", "G41",
    "G42", "G43", "G49", "G54", "G55", "G56", "G57", "G58", "G59",  "G73",  "G74", "G80", "G81",
    "G82", "G83", "G84", "G85", "G89", "G90", "G91", "G93", "G94",  "G99",  "M1",  "M3",  "M4",
    "M5",  "M6",  "M7",  "M8",  "M9",  "M10", "M11", "M30", "M115", "M125", "M0"};

/// The codes the CNC12 lathe operator's manual documents that the lathe post may write (9, 10).
const std::set<std::string> kLatheCodes{
    "G0",  "G1",  "G2",  "G3",  "G4",  "G17", "G18", "G19", "G20", "G21", "G28",
    "G32", "G40", "G41", "G42", "G50", "G54", "G55", "G56", "G57", "G58", "G59",
    "G80", "G83", "G84", "G96", "G97", "G98", "G99", "M1",  "M3",  "M4",  "M5",
    "M7",  "M8",  "M9",  "M10", "M11", "M29", "M30", "M50", "M51", "M0"};

void checkDocumented(const std::string& program, const std::set<std::string>& documented) {
    for (const std::string& code : codesOf(program)) {
        CAPTURE(code);
        CHECK(documented.contains(code));
    }
}

/// `file` with its operation named `name` changed by `change`.
Document withOperation(const char* file, const char* name,
                       const std::function<void(Operation&)>& change) {
    Document doc = openFixture(file);
    ::ocam::test::edit(doc).modify("change", [&](Project& p) {
        bool found = false;
        for (Setup& setup : p.setups) {
            for (Operation& op : setup.operations) {
                if (op.name == name) {
                    change(op);
                    found = true;
                }
            }
        }
        REQUIRE(found);
    });
    return doc;
}

/// `file` with a stop and raw G-code `raw` between its first setup's first two operations.
Document withInserts(const char* file, const char* raw) {
    Document doc = openFixture(file);
    const Setup& setup = doc.project().setups.front();
    REQUIRE(setup.operations.size() >= 2);
    const std::string setupName = setup.name;
    const auto add = [&](const char* name, const Json& parameters, int index) {
        (void)cmd::run(doc, "operation.add",
                       Json{{"setup", setupName},
                            {"type", "nc_insert"},
                            {"name", name},
                            {"parameters", parameters}});
        (void)cmd::run(doc, "operation.move", Json{{"operation", name}, {"index", index}});
    };
    add("Check", Json{{"kind", "stop"}, {"message", "Check the part"}}, 1);
    add("Macro", Json{{"kind", "raw"}, {"text", raw}}, 2);
    return doc;
}

/// The first setup of `doc` posted (not back-plotted: the raw code is the user's).
std::string postFirst(const Document& doc, const post::PostScript& script,
                      const Json& options = Json::object()) {
    const Setup& setup = doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    const PostOutput out = postSetup(doc, setup.id, machineFor(doc.project(), setup), script,
                                     cancel, progress, options);
    INFO((out.errors.empty() ? std::string() : out.errors.front()));
    REQUIRE(out.ok());
    return out.gcode;
}

} // namespace

TEST_CASE("Centroid CNC12 posts are built in for their machines", "[document][post][centroid]") {
    CHECK(millPost().manifest().machines == std::vector<std::string>{"mill3", "mill4_a"});
    CHECK(lathePost().manifest().machines == std::vector<std::string>{"lathe2"});
    CHECK(millPost().manifest().extension == "cnc");
    CHECK(lathePost().manifest().extension == "cnc");
}

TEST_CASE("Centroid CNC12 mill: a 3-axis job", "[document][post][centroid]") {
    const std::string text = postFixture("sample_project.ocam", millPost());
    checkDocumented(text, kMillCodes);
    CHECK(text.starts_with("; "));
    CHECK_THAT(text, ContainsSubstring("G17 G21 G40 G49 G80 G90 G94\n"));
    CHECK_THAT(text, ContainsSubstring("\nM30\n"));
    CHECK(text.find("G93") == std::string::npos);

    // Inch units, line numbers and the program number, as options. Four decimals of an inch:
    // within 0.0001" in each axis.
    const std::string inch = postFixture(
        "sample_project.ocam", millPost(),
        Json{{"program", {{"units", "inch"}, {"lineNumbers", true}, {"programNumber", true}}}},
        3e-3);
    CHECK(inch.starts_with("O"));
    CHECK_THAT(inch, ContainsSubstring("G20"));
    CHECK_THAT(inch, ContainsSubstring("\nN10 "));
}

TEST_CASE("Centroid CNC12 mill: tool changes with length and work offsets",
          "[document][post][centroid]") {
    const std::string text = postFixture("holes_project.ocam", millPost());
    checkDocumented(text, kMillCodes);
    CHECK_THAT(text, ContainsSubstring("\nT1 M6\n"));
    CHECK_THAT(text, ContainsSubstring("\nT2 M6\n"));
    CHECK_THAT(text, ContainsSubstring("\nG43 H1 Z"));
    CHECK_THAT(text, ContainsSubstring("\nG43 H2 Z"));
    CHECK_THAT(text, ContainsSubstring("G54 "));
    // An optional stop between tools, when asked for.
    const std::string stops =
        postFixture("holes_project.ocam", millPost(), Json{{"program", {{"optionalStop", true}}}});
    CHECK_THAT(stops, ContainsSubstring("\nM1\n"));

    // An extended work offset: G54 P1-P12 are WCS 7-18.
    Document doc = openFixture("holes_project.ocam");
    const Uuid sid = doc.project().setups.front().id;
    machine::Machine m = machineFor(doc.project(), doc.project().setups.front());
    m.id = "centroid-mill";
    m.name = "Centroid mill";
    m.workOffsets = 18;
    ::ocam::test::edit(doc).modify("machine", [&](Project& p) {
        p.machines.push_back(m);
        p.findSetup(sid)->machine = m.id;
        p.findSetup(sid)->workOffset = 9;
    });
    CHECK_THAT(postAll(doc, millPost()), ContainsSubstring("G54 P3"));
}

TEST_CASE("Centroid CNC12 mill: drilling, the control's cycles and the others as moves",
          "[document][post][centroid]") {
    // The fixture's drilling and tapping: G81-G84 cycles.
    std::string text = postFixture("holes_project.ocam", millPost());
    checkDocumented(text, kMillCodes);
    CHECK_THAT(text, ContainsSubstring("G84 X"));
    CHECK_THAT(text, ContainsSubstring("\nG80\n"));
    // Rigid tapping: the lead on the tapping line. Not back-plotted: the reader takes Q on G84
    // for a peck.
    text = postFixture("holes_project.ocam", millPost(),
                       Json{{"program", {{"rigidTapping", true}}}}, 0);
    CHECK_THAT(text, ContainsSubstring(" Q1.5"));

    const auto drillAs = [](const Json& parameters) {
        Document doc = withOperation("holes_project.ocam", "Drill", [&](Operation& op) {
            for (const auto& [key, value] : parameters.items()) {
                op.parameters[key] = value;
            }
        });
        const std::string program = postAll(doc, millPost());
        checkDocumented(program, kMillCodes);
        return program;
    };
    // Cycles the control has: a dwell in seconds, pecks with Q.
    text = drillAs(Json{{"cycle", "dwell"}, {"dwell", 0.5}});
    CHECK_THAT(text, ContainsSubstring("G82 X"));
    CHECK_THAT(text, ContainsSubstring(" P0.5 "));
    text = drillAs(Json{{"cycle", "peck"}, {"peck_depth", 2.0}});
    CHECK_THAT(text, ContainsSubstring("G83 X"));
    CHECK_THAT(text, ContainsSubstring(" Q2. "));
    text = drillAs(Json{{"cycle", "chip_break"}, {"peck_depth", 2.0}});
    CHECK_THAT(text, ContainsSubstring("G73 X"));
    text = drillAs(Json{{"cycle", "bore_dwell"}, {"dwell", 1.0}});
    CHECK_THAT(text, ContainsSubstring("G89 X"));
    // A zero dwell is written too: P is stored until G80 [MM 12.28].
    text = drillAs(Json{{"cycle", "dwell"}, {"dwell", 0.0}});
    CHECK_THAT(text, ContainsSubstring("G82 X"));
    CHECK_THAT(text, ContainsSubstring(" P0. "));
    // Cycles it has not (or not with these settings): moves.
    text = drillAs(Json{{"cycle", "bore_stop"}});
    CHECK(text.find("G86") == std::string::npos);
    text = drillAs(Json{{"cycle", "peck"}, {"peck_depth", 2.0}, {"peck_reduction", 0.5}});
    CHECK(text.find("G83") == std::string::npos);
    text = drillAs(Json{{"cycle", "peck"}, {"peck_depth", 2.0}, {"dwell", 0.5}});
    CHECK(text.find("G83") == std::string::npos);
}

TEST_CASE("Centroid CNC12 mill: a rotary (4th axis) job", "[document][post][centroid]") {
    const std::string text = postFixture("rotary_project.ocam", millPost());
    checkDocumented(text, kMillCodes);
    CHECK_THAT(text, ContainsSubstring("\nG93 "));
    CHECK_THAT(text, ContainsSubstring(" A"));
    CHECK(text.find("G43.4") == std::string::npos);
    // The rotary clamp around rotary motion, when asked for.
    const std::string clamp =
        postFixture("rotary_project.ocam", millPost(), Json{{"program", {{"rotaryClamp", true}}}});
    const auto release = clamp.find("\nM11\n");
    REQUIRE(release != std::string::npos);
    CHECK(clamp.find("\nM10\n", release) != std::string::npos);
}

TEST_CASE("Centroid CNC12 lathe: turning and facing", "[document][post][centroid]") {
    const std::string text = postFixture("shaft_project.ocam", lathePost());
    checkDocumented(text, kLatheCodes);
    CHECK(text.starts_with("; "));
    CHECK_THAT(text, ContainsSubstring("G18 G21 G40 G80 G99\n"));
    CHECK_THAT(text, ContainsSubstring("\nT0101\n"));
    CHECK_THAT(text, ContainsSubstring("G96 S"));
    CHECK_THAT(text, ContainsSubstring("\nG28 U0.\nG28 W0.\nM30\n"));
    // G90 is a turning cycle on the lathe: never written.
    CHECK(text.find("G90") == std::string::npos);
    // Nose radius compensation.
    CHECK_THAT(postFixture("nose_project.ocam", lathePost()), ContainsSubstring("G42 G1 X"));

    // Radius mode halves X; not back-plotted (the reader takes diameters).
    Document doc = openFixture("shaft_project.ocam");
    const Setup& setup = doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    const PostOutput diameter =
        postSetup(doc, setup.id, machineFor(doc.project(), setup), lathePost(), cancel, progress);
    const PostOutput radius =
        postSetup(doc, setup.id, machineFor(doc.project(), setup), lathePost(), cancel, progress,
                  Json{{"program", {{"xMode", "radius"}}}});
    REQUIRE(diameter.ok());
    REQUIRE(radius.ok());
    CHECK(diameter.gcode != radius.gcode);
}

TEST_CASE("Centroid CNC12 lathe: grooving", "[document][post][centroid]") {
    checkDocumented(postFixture("grooved_project.ocam", lathePost()), kLatheCodes);
}

TEST_CASE("Centroid CNC12 lathe: threading", "[document][post][centroid]") {
    const std::string text = postFixture("threads_project.ocam", lathePost());
    checkDocumented(text, kLatheCodes);
    CHECK_THAT(text, ContainsSubstring("G32 "));
}

TEST_CASE("Centroid CNC12 lathe: drilling", "[document][post][centroid]") {
    // A plain drill: moves (the lathe manual's drilling cycle is G83's pecks).
    std::string text = postFixture("bored_project.ocam", lathePost());
    checkDocumented(text, kLatheCodes);
    CHECK(text.find("G81") == std::string::npos);
    CHECK(text.find("G83") == std::string::npos);
    // Pecks: G83 with Q.
    const Document doc = withOperation("bored_project.ocam", "Drill", [](Operation& op) {
        op.parameters["cycle"] = "peck";
        op.parameters["peck_depth"] = 5.0;
    });
    text = postAll(doc, lathePost());
    checkDocumented(text, kLatheCodes);
    CHECK_THAT(text, ContainsSubstring("G83 X0. Z"));
    CHECK_THAT(text, ContainsSubstring(" Q5. "));
}

TEST_CASE("Centroid CNC12 lathe: live tooling needs the machine's codes",
          "[document][post][centroid]") {
    const Document doc = openFixture("live_project.ocam");
    const Setup& setup = doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    const PostOutput out =
        postSetup(doc, setup.id, machineFor(doc.project(), setup), lathePost(), cancel, progress);
    REQUIRE_FALSE(out.ok());
    CHECK_THAT(out.errors.front(), ContainsSubstring("Live tool on"));
}

TEST_CASE("Centroid CNC12 lathe: a live tap is the machine's blocks, never G84",
          "[document][post][centroid]") {
    // G84 reverses the main spindle: a tap with a driven tool needs the user's live-tap blocks.
    const Document doc = openFixture("millturn_project.ocam");
    const Setup& setup = doc.project().setups.front();
    const machine::Machine& machine = machineFor(doc.project(), setup);
    Json program{{"liveToolOn", "M200 S{rpm}"},
                 {"liveToolOff", "M201"},
                 {"polarOn", "G112"},
                 {"polarOff", "G113"}};
    CancelToken cancel;
    NullProgress progress;
    const PostOutput refused = postSetup(doc, setup.id, machine, lathePost(), cancel, progress,
                                         Json{{"program", program}});
    REQUIRE_FALSE(refused.ok());
    CHECK_THAT(refused.errors.front(), ContainsSubstring("Live tap along Z"));

    program["liveTapAxial"] = "M202 X{x} Z{z} C{c} R{r} S{rpm} F{lead}";
    program["liveTapRadial"] = "M203 X{x} Z{z} C{c} R{r} S{rpm} F{lead}";
    const PostOutput tapped = postSetup(doc, setup.id, machine, lathePost(), cancel, progress,
                                        Json{{"program", program}});
    INFO((tapped.errors.empty() ? std::string() : tapped.errors.front()));
    REQUIRE(tapped.ok());
    CHECK_THAT(tapped.gcode, ContainsSubstring("\nM202 X24. Z-10. C270. R2. S531 F1.\n"));
    CHECK(tapped.gcode.find("G84") == std::string::npos);

    // In radius mode the blocks take X as a radius, as every other X of the program.
    program["xMode"] = "radius";
    const PostOutput radius = postSetup(doc, setup.id, machine, lathePost(), cancel, progress,
                                        Json{{"program", program}});
    INFO((radius.errors.empty() ? std::string() : radius.errors.front()));
    REQUIRE(radius.ok());
    CHECK_THAT(radius.gcode, ContainsSubstring("\nM202 X12. Z-10. C270. R2. S531 F1.\n"));
}

TEST_CASE("Centroid CNC12 mill: a bore that orients the spindle is refused",
          "[document][post][centroid]") {
    // M19 is a machine macro with no angle [MM 13.16].
    const Document doc = withOperation("holes_project.ocam", "Drill",
                                       [](Operation& op) { op.parameters["cycle"] = "fine_bore"; });
    const Setup& setup = doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    const PostOutput out =
        postSetup(doc, setup.id, machineFor(doc.project(), setup), millPost(), cancel, progress);
    REQUIRE_FALSE(out.ok());
    CHECK_THAT(out.errors.front(), ContainsSubstring("M19"));
}

TEST_CASE("Centroid CNC12 lathe: a bore that orients the spindle is refused",
          "[document][post][centroid]") {
    // A lathe has no oriented spindle stop: OxCAM refuses it before the post, so the post never
    // has to write M19 (a machine macro with no angle [LM 10.16]).
    const Document doc = withOperation("bored_project.ocam", "Drill",
                                       [](Operation& op) { op.parameters["cycle"] = "fine_bore"; });
    const Setup& setup = doc.project().setups.front();
    CancelToken cancel;
    NullProgress progress;
    const PostOutput out =
        postSetup(doc, setup.id, machineFor(doc.project(), setup), lathePost(), cancel, progress);
    REQUIRE_FALSE(out.ok());
    CHECK_THAT(out.errors.front(), ContainsSubstring("oriented stop"));
}

TEST_CASE("Centroid CNC12 mill: a stop and raw G-code between operations",
          "[document][post][centroid]") {
    // M00 with its message [MM 13.3]; after the raw code the full safe start, even with the
    // option for the top of the program off.
    const Document doc = withInserts("holes_project.ocam", "G65 P9001");
    const std::string text = postFirst(doc, millPost(), Json{{"program", {{"safeStart", false}}}});
    CHECK_THAT(text, ContainsSubstring("\n; CHECK THE PART\nM00\n"));
    CHECK_THAT(text, ContainsSubstring("\nG65 P9001\nG17 G21 G40 G49 G80 G90 G94\n"));
}

TEST_CASE("Centroid CNC12 lathe: a stop and raw G-code between operations",
          "[document][post][centroid]") {
    // M00 with its message [LM 10.3]; after the raw code the post's safe start.
    const Document doc = withInserts("bored_project.ocam", "M31");
    const std::string text = postFirst(doc, lathePost());
    CHECK_THAT(text, ContainsSubstring("M00\n"));
    CHECK_THAT(text, ContainsSubstring("\nM31\nG18 G21 G40 G80 G99\n"));
}
