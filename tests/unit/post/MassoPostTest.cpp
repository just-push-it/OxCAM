// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The MASSO G3 posts (masso-g3-mill, masso-g3-lathe; docs/user/posts/masso-g3.md): the codes they
// write, their options, and what they refuse. The fixture projects are posted with them in
// tests/unit/document/FixturePostTest.cpp.

#include "RunPost.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/machine/Kinematics.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>
#include <ocam/strategies/Probing.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <filesystem>
#include <sstream>
#include <vector>

using namespace ocam;
using namespace ocam::post;
using namespace ocam::post::testing;
using Catch::Matchers::ContainsSubstring;

namespace {

toolpath::Toolpath loadGolden(const std::string& name) {
    const auto path = std::filesystem::path(OCAM_GOLDEN_DIR) / (name + ".json");
    return toolpath::toolpathFromJson(parseJson(readFileBytes(path), name));
}

/// The golden facing, pocket, contour and drilling toolpaths, each with its own tool (T1-T4).
std::vector<PostJob> jobs() {
    std::vector<PostJob> out;
    int tool = 1;
    for (const char* name :
         {"facing_rect_zigzag", "pocket_rect_island", "contour_rect_outside", "drill_mixed"}) {
        toolpath::Toolpath path = loadGolden(name);
        path.toolNumber = tool;
        PostJob job{name, path, std::string(name) + " tool", 1};
        job.operationId = "op" + std::to_string(tool);
        out.push_back(job);
        ++tool;
    }
    return out;
}

std::vector<toolpath::Toolpath> pathsOf(const std::vector<PostJob>& jobs) {
    std::vector<toolpath::Toolpath> paths;
    for (const PostJob& job : jobs) {
        paths.push_back(job.path);
    }
    return paths;
}

const PostScript& massoMill() {
    return builtinPost("masso-g3-mill");
}

std::string postMill(const std::vector<PostJob>& jobs, const Json& options = Json::object(),
                     const machine::Machine* machine = nullptr) {
    const PostScript& p = massoMill();
    NcProgram program = lower(jobs, "Masso test", 1000, lowerOptionsFor(p.manifest()));
    if (machine) {
        program.machine = ncMachine(*machine);
    }
    CancelToken cancel;
    return p.run(program, p.optionValues(options), cancel).text;
}

/// The program back-plots onto the toolpaths it came from.
void checkBackplot(const std::string& text, const std::vector<PostJob>& jobs,
                   double tolerance = 1.5e-3) {
    const BackplotResult plotted = backplot(text, readingOf(massoMill()));
    CHECK(plotted.warnings.empty());
    CHECK(compareBackplot(pathsOf(jobs), plotted.path, tolerance).value_or("") == "");
}

/// Every line, for checks that hold on each.
std::vector<std::string> linesOf(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
    }
    return lines;
}

} // namespace

TEST_CASE("the MASSO posts are built in and declare the control", "[post][builtin][masso]") {
    const std::vector<std::string> ids = builtinPostIds();
    CHECK(std::ranges::find(ids, "masso-g3-mill") != ids.end());
    CHECK(std::ranges::find(ids, "masso-g3-lathe") != ids.end());

    const PostManifest& mill = massoMill().manifest();
    CHECK_FALSE(mill.tcp); // no tool centre point control: machine positions
    CHECK(mill.machines ==
          std::vector<std::string>{"mill3", "mill4_a", "mill5_table_ac", "mill5_table_bc"});
    // The Fanuc-style mill's codes, with a trunnion's C read from the letter it is written as.
    REQUIRE(mill.verify);
    CHECK(mill.verify->codes == builtinPost("fanuc-generic-mill").manifest().verify->codes);
    CHECK(mill.verify->axes.at("mill5_table_ac").at('B') == 'C');
    CHECK(mill.verify->axes.at("mill5_table_bc").at('A') == 'C');
    // G81, G82 and G83 only.
    CHECK(lowerOptionsFor(mill).cycleTypes == std::vector{toolpath::CycleType::Drill,
                                                          toolpath::CycleType::Dwell,
                                                          toolpath::CycleType::Peck});
    // G54-G59, then G54.1 P1-P100.
    CHECK(workOffsetCode(mill, 6) == "G59");
    CHECK(workOffsetCode(mill, 7) == "G54.1 P1");
    CHECK(workOffsetCode(mill, 106) == "G54.1 P100");
    CHECK_FALSE(workOffsetCode(mill, 107));

    const PostManifest& lathe = builtinPost("masso-g3-lathe").manifest();
    CHECK(lathe.machines == std::vector<std::string>{"lathe2"});
    REQUIRE(lathe.verify); // a Fanuc-style lathe, G94/G95 feed per minute/revolution
    CHECK(lathe.verify->diameter);
    CHECK(lathe.verify->codes.at(940).meanings == std::vector{GMeaning::FeedPerMinute});
    CHECK(lathe.verify->codes.at(950).meanings == std::vector{GMeaning::FeedPerRev});
    CHECK(lowerOptionsFor(lathe).cycleTypes.empty()); // no lathe canned cycles
    CHECK(lastWorkOffset(lathe) == 6);
}

TEST_CASE("MASSO mill: a 3-axis job with tool changes and work offsets", "[post][builtin][masso]") {
    std::vector<PostJob> js = jobs();
    js[1].workOffset = 2;
    js[2].workOffset = 7;
    js[3].workOffset = 106;
    const std::string text = postMill(js);
    INFO(text.substr(0, 3000));

    // No "%", no program number: the name, then the safe start; M30 at the end.
    CHECK(text.starts_with("(MASSO TEST)\nG17 G21 G80 G90 G94\n"));
    CHECK(text.ends_with("\nM09\nM05\nG91 G28 Z0\nG90\nM30\n"));
    CHECK(text.find('%') == std::string::npos);
    CHECK(text.find("\nO") == std::string::npos);
    CHECK(text.find("\nN") == std::string::npos);
    // The spindle stops before every tool change; M01 before all but the first.
    CHECK_THAT(text, ContainsSubstring("\nM05\nT1 M06 (FACING_RECT_ZIGZAG TOOL)\n"));
    CHECK_THAT(text, ContainsSubstring("\nM05\nM01\nT2 M06 (POCKET_RECT_ISLAND TOOL)\n"));
    CHECK(text.find("M01\nT1 M06") == std::string::npos);
    // The tool length applies at M06: no G43, H or G49, and the approach is a plain G0 Z.
    for (const char* absent : {"G43", " H", "G49", "G40", " D", "G54.1 P101", "G28 Y"}) {
        CAPTURE(absent);
        CHECK(text.find(absent) == std::string::npos);
    }
    const auto t2 = text.find("T2 M06");
    const auto approach = text.find("\nZ15\nM08\n", t2);
    REQUIRE(approach != std::string::npos);
    CHECK(approach < text.find("\nG1", t2));
    // Work offsets: standard and extended.
    CHECK_THAT(text, ContainsSubstring("G0 G54 X"));
    CHECK_THAT(text, ContainsSubstring("G0 G55 X"));
    CHECK_THAT(text, ContainsSubstring("G0 G54.1 P1 X"));
    CHECK_THAT(text, ContainsSubstring("G0 G54.1 P100 X"));
    // MASSO's examples: no trailing point; whole feeds.
    CHECK(text.find(".\n") == std::string::npos);
    CHECK(text.find(". ") == std::string::npos);
    // Arcs with I/J, never R (MASSO's R stops at 90 degrees).
    CHECK_THAT(text, ContainsSubstring(" I"));
    for (const std::string& line : linesOf(text)) {
        CAPTURE(line);
        if (line.starts_with("G2 ") || line.starts_with("G3 ")) {
            CHECK(line.find(" R") == std::string::npos);
        }
    }
    checkBackplot(text, js);

    // The machine's tool capacity and MASSO's tool numbers.
    std::vector<PostJob> big = jobs();
    big[0].path.toolNumber = 101; // MASSO's multi-head spindle 1
    CHECK_THROWS_WITH(postMill(big), ContainsSubstring("MASSO's spindle tools are T1 to T100"));
    CHECK_THROWS_WITH(
        [&] {
            std::vector<PostJob> off = jobs();
            off[0].workOffset = 107;
            return postMill(off);
        }(),
        ContainsSubstring("work offset 107"));
}

TEST_CASE("MASSO mill: drilling with its cycles, the rest as moves or refused",
          "[post][builtin][masso]") {
    using toolpath::CycleType;
    std::vector<PostJob> js = jobs();
    std::vector<toolpath::DrillCycle>& cycles = js[3].path.cycles;
    REQUIRE(cycles.size() == 4);
    REQUIRE(cycles[0].type == CycleType::Drill);
    REQUIRE(cycles[1].type == CycleType::Peck);
    cycles[2].type = CycleType::Dwell;
    cycles[2].dwell = 0.5;
    cycles[3].type = CycleType::ChipBreak; // moves: MASSO's G73 retract is fixed
    cycles[3].peck = 2.0;
    const std::string text = postMill(js);
    INFO(text);
    CHECK_THAT(text, ContainsSubstring("G99 G81 X"));
    CHECK_THAT(text, ContainsSubstring("G99 G83 X"));
    CHECK_THAT(text, ContainsSubstring(" Q8 "));
    CHECK_THAT(text, ContainsSubstring("G99 G82 X"));
    CHECK_THAT(text, ContainsSubstring(" P500 F"));
    CHECK(text.find("G73") == std::string::npos);
    CHECK(text.find(" K") == std::string::npos); // MASSO's K repeats a hole: never written
    // G80 before each new cycle, as MASSO requires.
    const auto g81 = text.find("G99 G81");
    const auto g83 = text.find("G99 G83");
    REQUIRE(g81 < g83);
    CHECK(text.find("\nG80\n", g81) < g83);
    const auto g82 = text.find("G99 G82");
    CHECK(text.find("\nG80\n", g83) < g82);
    checkBackplot(text, js);

    // Even with MASSO's own 1 mm retract.
    cycles[3].chipBreakRetract = 1.0;
    const std::string oneMm = postMill(js);
    CHECK(oneMm.find("G73") == std::string::npos);
    checkBackplot(oneMm, js);

    // Boring: MASSO documents no boring cycle; moves.
    cycles[3].type = CycleType::Bore;
    const std::string bore = postMill(js);
    for (const char* absent : {"G85", "G86", "G89", "G76"}) {
        CHECK(bore.find(absent) == std::string::npos);
    }
    checkBackplot(bore, js);

    // Tapping: no cycle, and moves cannot reverse the spindle.
    cycles[3].type = CycleType::Tap;
    cycles[3].pitch = 1.0;
    CHECK_THROWS(postMill(js));
}

namespace {

toolpath::Move move(toolpath::MoveKind kind, const Vec3& end, const Vec3& axis, double feed) {
    toolpath::Move m;
    m.kind = kind;
    m.feedClass =
        kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid : toolpath::FeedClass::Cut;
    m.end = end;
    m.axis = axis.normalized();
    m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : feed;
    return m;
}

/// A groove wound around a cylinder of radius 20 about X: one and a half turns along 30 mm.
toolpath::Toolpath wrappedGroove() {
    toolpath::Toolpath tp;
    tp.toolNumber = 3;
    tp.spindleSpeed = 8000.0 / 60.0;
    tp.start = Vec3(0, 0, 35);
    auto at = [](double x, double ang, double r) {
        return std::pair{Vec3(x, r * std::sin(ang), r * std::cos(ang)),
                         Vec3(0, std::sin(ang), std::cos(ang))};
    };
    auto [p0, u0] = at(0, 0, 25);
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, p0, u0, 0));
    auto [p1, u1] = at(0, 0, 18);
    tp.moves.push_back(move(toolpath::MoveKind::Linear, p1, u1, 5.0));
    const int n = 270;
    for (int k = 1; k <= n; ++k) {
        const double t = static_cast<double>(k) / n;
        auto [p, u] = at(30.0 * t, 3.0 * kPi * t, 18);
        tp.moves.push_back(move(toolpath::MoveKind::Linear, p, u, 15.0));
    }
    auto [p2, u2] = at(30, 3.0 * kPi, 30);
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, p2, u2, 0));
    return tp;
}

/// A ball tool rolling around a hemisphere with the axis tilted from the normal.
toolpath::Toolpath tiltedRing() {
    toolpath::Toolpath tp;
    tp.toolNumber = 5;
    tp.spindleSpeed = 12000.0 / 60.0;
    const double polar = degToRad(40.0), lead = degToRad(20.0);
    auto at = [&](double az) {
        const Vec3 n(std::sin(polar) * std::cos(az), std::sin(polar) * std::sin(az),
                     std::cos(polar));
        const Vec3 axis(std::sin(polar + lead) * std::cos(az),
                        std::sin(polar + lead) * std::sin(az), std::cos(polar + lead));
        return std::pair{Vec3(28.0 * n - 3.0 * axis), axis};
    };
    auto [p0, u0] = at(0);
    tp.start = p0 + 20.0 * u0;
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, p0 + 5.0 * u0, u0, 0));
    tp.moves.push_back(move(toolpath::MoveKind::Linear, p0, u0, 5.0));
    for (int k = 1; k <= 120; ++k) {
        auto [p, u] = at(2.0 * kPi * k / 120.0);
        tp.moves.push_back(move(toolpath::MoveKind::Linear, p, u, 20.0));
    }
    auto [p1, u1] = at(2.0 * kPi);
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, p1 + 20.0 * u1, u1, 0));
    return tp;
}

} // namespace

TEST_CASE("MASSO mill: a rotary job as machine positions with inverse-time feeds",
          "[post][builtin][masso][multiaxis]") {
    machine::SolveOptions opt;
    opt.tcp = false;
    const machine::Machine& m4 = machine::genericMill4A();
    const machine::SolveResult solved =
        machine::solve(m4, wrappedGroove(), Transform3::Identity(), opt);
    REQUIRE(solved.ok());
    REQUIRE(solved.rotary);
    PostJob job{"wound", solved.path, "ball 6", 1, std::nullopt, "", solved.rotary};
    job.tool = NcTool{solved.path.toolNumber, "ball 6"};
    job.tool->gaugeLength = 50.0;
    const std::string text = postMill({job}, {{"unwindRotary", true}}, &m4);
    INFO(text.substr(text.size() > 400 ? text.size() - 400 : 0));
    CHECK_THAT(text, ContainsSubstring("(NO TCP: VALID ONLY FOR T3 GAUGE LENGTH 50 MM)"));
    CHECK_THAT(text, ContainsSubstring("\nG93 X"));
    CHECK_THAT(text, ContainsSubstring(" A540 "));
    CHECK(text.find("G43") == std::string::npos);
    // In G93 every feed move has its F; G0 is allowed and stays G0.
    bool inverse = false;
    for (const std::string& line : linesOf(text)) {
        CAPTURE(line);
        if (line.find("G93") != std::string::npos)
            inverse = true;
        if (line.find("G94") != std::string::npos)
            inverse = false;
        if (inverse && line.find(" A") != std::string::npos && !line.starts_with("G0") &&
            line.find("G28") == std::string::npos) {
            CHECK(line.find(" F") != std::string::npos);
        }
    }
    // The table unwinds within a turn after Z is home.
    CHECK(text.ends_with("\nM09\nM05\nG94\nG91 G28 Z0\nG91 G28 A0\nG90\nM30\n"));
    // Staying where the last cut ended would turn the table with the tool down: refused.
    CHECK_THROWS_WITH(postMill({job}, {{"unwindRotary", true}, {"endPosition", "stay"}}, &m4),
                      ContainsSubstring("needs Z raised first, and the end position is \"stay\""));
    CHECK_NOTHROW(postMill({job}, {{"endPosition", "stay"}}, &m4));
    // G30 leaves Z at its parking height: the table unwinds with Z home, then parks.
    CHECK(postMill({job}, {{"unwindRotary", true}, {"endPosition", "parking position (G30)"}}, &m4)
              .ends_with("\nG94\nG91 G28 Z0\nG91 G28 A0\nG90\nG30\nM30\n"));
    BackplotOptions bo = readingOf(massoMill());
    bo.machine = &m4;
    const BackplotResult plotted = backplot(text, bo);
    CHECK(compareBackplot({solved.path}, plotted.path, 2e-3).value_or("") == "");

    // An A/C trunnion: MASSO has no C axis, so C is written as B.
    const machine::Machine& m5 = machine::genericMill5TableAC();
    const machine::SolveResult ring = machine::solve(m5, tiltedRing(), Transform3::Identity(), opt);
    REQUIRE(ring.ok());
    PostJob five{"ring", ring.path, "ball 6", 1, std::nullopt, "", ring.rotary};
    const std::string ac = postMill({five}, Json::object(), &m5);
    INFO(ac.substr(0, 1500));
    CHECK(ac.find(" C") == std::string::npos);
    CHECK_THAT(ac, ContainsSubstring(" B"));
    CHECK_THAT(ac, ContainsSubstring(" A"));
}

TEST_CASE("MASSO mill: program options", "[post][builtin][masso]") {
    const std::vector<PostJob> js = jobs();
    const std::string text = postMill(js, {{"units", "inch"},
                                           {"lineNumbers", true},
                                           {"optionalStop", false},
                                           {"toolMessage", true},
                                           {"zUpBeforeToolChange", true},
                                           {"endPosition", "parking position (G30)"},
                                           {"partLoop", "count"},
                                           {"partCount", 5}});
    INFO(text.substr(0, 2000));
    CHECK(text.starts_with("(MASSO TEST)\nN10 G17 G20 G80 G90 G94\n"));
    CHECK(text.find("M01") == std::string::npos);
    CHECK_THAT(text, ContainsSubstring(" M05\nN"));
    CHECK_THAT(text, ContainsSubstring(" G53 G00 Z0\nN"));
    CHECK_THAT(text, ContainsSubstring(" MSG T2 POCKET_RECT_ISLAND TOOL\nN"));
    CHECK_THAT(text, ContainsSubstring(" G30\nN"));
    CHECK(text.ends_with(" M30 L5\n"));
    CHECK(text.find("G28") == std::string::npos);
    for (const std::string& line : linesOf(text)) {
        if (line.find("MSG ") != std::string::npos) {
            CHECK(line.size() - line.find("MSG ") - 4 <= 34); // MASSO shows 34 characters
        }
    }

    const std::string repeat = postMill(
        js, {{"partLoop", "repeat"}, {"endPosition", "Z then X Y home"}, {"homeWith", "G53"}});
    CHECK(repeat.ends_with("\nG91 G28 Z0\nG28 X0 Y0\nG90\nM30 L0\n"));
}

namespace {

/// A 20 mm square cut at Z-1 with cutter compensation in the control, tool 3 of 6 mm: a lead-in
/// line, the four sides and a lead-out line of `leadOut` along -X (none for 0), then up.
PostJob compensatedSquare(double leadOut,
                          toolpath::FeedClass leadOutClass = toolpath::FeedClass::LeadOut) {
    using toolpath::FeedClass;
    using toolpath::MoveKind;
    toolpath::Toolpath t = jobs()[2].path;
    t.moves.clear();
    t.toolNumber = 3;
    t.start = Vec3(-10, 0, 5);
    t.compensation = toolpath::Compensation::Left;
    auto add = [&](MoveKind kind, const Vec3& end, FeedClass feedClass = FeedClass::Cut) {
        toolpath::Move m;
        m.kind = kind;
        m.end = end;
        m.feedClass = feedClass;
        m.feedRate = kind == MoveKind::Rapid ? 0.0 : 10.0;
        t.moves.push_back(m);
    };
    add(MoveKind::Rapid, Vec3(-10, 0, 5));
    add(MoveKind::Linear, Vec3(-10, 0, -1), FeedClass::Plunge);
    add(MoveKind::Linear, Vec3(0, 0, -1), FeedClass::LeadIn);
    add(MoveKind::Linear, Vec3(20, 0, -1));
    add(MoveKind::Linear, Vec3(20, 20, -1));
    add(MoveKind::Linear, Vec3(0, 20, -1));
    add(MoveKind::Linear, Vec3(0, 0, -1));
    if (leadOut > 0.0) {
        add(MoveKind::Linear, Vec3(-leadOut, 0, -1), leadOutClass);
    }
    add(MoveKind::Rapid, Vec3(-leadOut, 0, 5));
    PostJob job{"Square", t, "em 6", 1};
    job.tool = NcTool{3, "em 6"};
    job.tool->diameter = 6.0;
    return job;
}

} // namespace

TEST_CASE("MASSO mill: cutter compensation only on a control that has it",
          "[post][builtin][masso]") {
    const std::vector<PostJob> js = {compensatedSquare(5.0)};
    CHECK_THROWS_WITH(postMill(js), ContainsSubstring("Advanced portfolio"));
    const std::string text = postMill(js, {{"cutterCompensation", true}});
    INFO(text);
    CHECK(text.starts_with("(MASSO TEST)\nG17 G21 G40 G80 G90 G94\n"));
    // On at the lead-in line, without D (the tool table's diameter).
    CHECK_THAT(text, ContainsSubstring("\nG1 Z-1 F600\nG41 X0\n"));
    // Off with the lead-out line: G40, then out in X and Y both, then up [G: G41].
    CHECK_THAT(text, ContainsSubstring("\nX0\nY0\nG40 X-5 Y0\nG0 Z5\n"));
    CHECK(text.find("G40", text.find("G41")) == text.find("G40 X-5 Y0"));
}

TEST_CASE("MASSO mill: with only the wear in the tool table the lead lines can be short",
          "[post][builtin][masso]") {
    const Json on = {{"cutterCompensation", true}};
    PostJob wear = compensatedSquare(2.0);
    wear.path.wearOnly = true;
    CHECK_THAT(postMill({wear}, on), ContainsSubstring("\nX0\nY0\nG40 X-2 Y0\nG0 Z5\n"));
    // The tool's diameter is not what the table holds.
    wear.tool->diameter = 0.0;
    CHECK_NOTHROW(postMill({wear}, on));
    // It still goes off on a line.
    PostJob none = compensatedSquare(0.0);
    none.path.wearOnly = true;
    CHECK_THROWS_WITH(postMill({none}, on), ContainsSubstring("ends with a cutting move"));
}

TEST_CASE("MASSO mill: what cutter compensation cannot do", "[post][builtin][masso]") {
    using toolpath::MoveKind;
    const Json on = {{"cutterCompensation", true}};

    // MASSO's lead-out after G40 is a straight line longer than the cutter's radius: no lead
    // line, one of 2 mm (radius 3) or a last move that cuts is refused.
    CHECK_THROWS_WITH(postMill({compensatedSquare(0.0)}, on),
                      ContainsSubstring("the compensated cut ends with a cutting move"));
    CHECK_THROWS_WITH(postMill({compensatedSquare(2.0)}, on),
                      ContainsSubstring("ends with a line of 2 mm: set the operation's \"Lead "
                                        "line length\" longer than the cutter's radius"));
    CHECK_THROWS_WITH(postMill({compensatedSquare(5.0, toolpath::FeedClass::Cut)}, on),
                      ContainsSubstring("ends with a cutting move"));
    // The length is the written line's: 3.0001 mm is written X-3, a line of 3 mm, in mm and in
    // inches alike.
    CHECK_THROWS_WITH(postMill({compensatedSquare(3.0001)}, on),
                      ContainsSubstring("ends with a line of 3 mm"));
    CHECK_THROWS_WITH(
        postMill({compensatedSquare(3.0001)}, {{"cutterCompensation", true}, {"units", "inch"}}),
        ContainsSubstring("ends with a line of"));
    // Without the cutter's diameter the lead-out cannot be checked.
    {
        PostJob none = compensatedSquare(5.0);
        none.tool.reset();
        CHECK_THROWS_WITH(postMill({none}, on), ContainsSubstring("needs the cutter's diameter"));
        PostJob zero = compensatedSquare(5.0);
        zero.tool->diameter = 0.0;
        CHECK_THROWS_WITH(postMill({zero}, on), ContainsSubstring("needs the cutter's diameter"));
    }
    {
        // Ending on an arc: no line to cancel on.
        PostJob arc = compensatedSquare(0.0);
        auto& moves = arc.path.moves;
        moves.pop_back(); // the rapid up
        toolpath::Move lead;
        lead.kind = MoveKind::ArcCCW;
        lead.feedClass = toolpath::FeedClass::LeadOut;
        lead.end = Vec3(-5, 5, -1);
        lead.center = Vec3(0, 5, -1);
        lead.feedRate = 10.0;
        moves.push_back(lead);
        toolpath::Move up;
        up.kind = MoveKind::Rapid;
        up.end = Vec3(-5, 5, 5);
        moves.push_back(up);
        CHECK_THROWS_WITH(postMill({arc}, on), ContainsSubstring("ends with an arc"));
    }

    // Only X and Y move under G41/G42: a feed move that changes Z (a tab, a ramp) is refused.
    {
        PostJob z = compensatedSquare(5.0);
        z.path.moves[4].end.z() = -0.5; // the second side climbs
        CHECK_THROWS_WITH(postMill({z}, on), ContainsSubstring("and a move changes Z"));
        // As written: 0.0006 mm up is Z-0.999, a move; 0.0000004 mm rounds away.
        z.path.moves[4].end.z() = -0.9994;
        CHECK_THROWS_WITH(postMill({z}, on), ContainsSubstring("and a move changes Z"));
        z.path.moves[4].end.z() = -1.0000004;
        CHECK_NOTHROW(postMill({z}, on));
    }
    // G41/G42 goes on a straight lead-in longer than the cutter's radius too: 2 mm is refused.
    {
        PostJob in = compensatedSquare(5.0);
        in.path.start.x() = -2.0;
        in.path.moves[0].end.x() = -2.0;
        in.path.moves[1].end.x() = -2.0;
        CHECK_THROWS_WITH(postMill({in}, on),
                          ContainsSubstring("the compensated cut starts with a line of 2 mm: set "
                                            "the operation's \"Lead line length\""));
    }
    // An arc out of the XY plane is refused, even one that starts and ends at the same Z.
    {
        PostJob zx = compensatedSquare(5.0);
        toolpath::Move half;
        half.kind = MoveKind::ArcCW;
        half.plane = toolpath::ArcPlane::ZX;
        half.end = Vec3(10, 0, -1); // over a semicircle in ZX from (20, 0, -1)
        half.center = Vec3(15, 0, -1);
        half.feedRate = 10.0;
        zx.path.moves.insert(zx.path.moves.begin() + 4, half);
        zx.path.moves[5].end = Vec3(10, 20, -1);
        CHECK_THROWS_WITH(postMill({zx}, on), ContainsSubstring("MASSO moves only X and Y"));
    }
}

TEST_CASE("MASSO mill: coolants, and outputs for the others", "[post][builtin][masso]") {
    using tooling::Coolant;
    std::vector<PostJob> js = jobs();
    for (PostJob& j : js) {
        j.path.toolNumber = 1;
    }
    js[0].path.coolant = Coolant::Mist;
    js[1].path.coolant = {Coolant::Flood, Coolant::Air};
    js[2].path.coolant = Coolant::Air;
    js[3].path.coolant = Coolant::Off;
    CHECK_THROWS_WITH(postMill(js),
                      ContainsSubstring("air blast coolant, which MASSO has no code"));
    const std::string text = postMill(js, {{"airOutput", 3}});
    INFO(text);
    std::vector<std::string> codes;
    for (const std::string& line : linesOf(text)) {
        if (line == "M07" || line == "M08" || line == "M09" || line.starts_with("M64") ||
            line.starts_with("M65")) {
            codes.push_back(line);
        }
    }
    // Mist; flood and air (M09 turns mist off); air alone (M09 turns flood off); all off.
    CHECK(codes == std::vector<std::string>{"M07", "M09", "M08", "M64 P3", "M09", "M65 P3"});

    // Outputs are numbered 1 to 16: a fraction is refused, not written as P1.5.
    CHECK_THROWS_WITH(postMill(js, {{"airOutput", 1.5}}),
                      ContainsSubstring("air blast coolant is 1.5: MASSO's are numbered 1 to 16"));
}

TEST_CASE("MASSO mill: two coolants on one auxiliary output", "[post][builtin][masso]") {
    using tooling::Coolant;
    std::vector<PostJob> js = jobs();
    for (PostJob& j : js) {
        j.path.toolNumber = 1;
    }
    js[0].path.coolant = {Coolant::Air, Coolant::ThroughTool};
    js[1].path.coolant = Coolant::ThroughTool; // air off, but its output still on
    js[2].path.coolant = Coolant::Air;
    js[3].path.coolant = Coolant::Mist;
    const std::string text = postMill(js, {{"airOutput", 1}, {"throughToolOutput", 1}});
    INFO(text);
    std::vector<std::string> codes;
    for (const std::string& line : linesOf(text)) {
        if (line == "M07" || line == "M09" || line.starts_with("M64") || line.starts_with("M65")) {
            codes.push_back(line);
        }
    }
    CHECK(codes == std::vector<std::string>{"M64 P1", "M65 P1", "M07", "M09"});
}

TEST_CASE("MASSO lathe: the air blast's output is 1 to 16", "[post][builtin][masso]") {
    std::vector<PostJob> js = jobs();
    js[0].path.coolant = tooling::Coolant::Air;
    const PostScript& p = builtinPost("masso-g3-lathe");
    const NcProgram program = lower(js, "Masso test", 1000, lowerOptionsFor(p.manifest()));
    CancelToken cancel;
    CHECK_THROWS_WITH(p.run(program, p.optionValues({{"airOutput", 2.5}}), cancel),
                      ContainsSubstring("air blast is 2.5: MASSO's are numbered 1 to 16"));
}

TEST_CASE("MASSO mill: a bore's centre sets a work offset with G38.7",
          "[post][builtin][masso][probing]") {
    tooling::Tool tool = tooling::makeDefaultTool(tooling::ToolType::Probe, 20, 6.0);
    CancelToken cancel;
    NullProgress progress;
    auto cycle = [&](strategies::ProbeParams p) {
        p.approach = 5.0;
        p.overtravel = 4.0;
        p.fastFeed = 1000.0 / 60.0;
        p.measureFeed = 100.0 / 60.0;
        const strategies::Context ctx{tool, {}, {25.0, 5.0, 1.0}, 0.002, cancel, progress};
        return strategies::probe(p, ctx);
    };
    strategies::ProbeParams bore;
    bore.feature = toolpath::ProbeFeature::Bore;
    bore.nominal = Vec3(0, 0, -6);
    bore.size = 20.0;
    bore.workOffset = 2;
    NcTool table{20, "Probe"};
    table.type = "probe";
    PostJob job{"Probe bore", cycle(bore), "Probe", 1};
    job.tool = table;
    const std::string text = postMill({job});
    INFO(text);
    CHECK_THAT(text, ContainsSubstring("(PROBE BORE CENTRE: SET G55 XY)\n"));
    // Out of the bore straight up after G10, to the cycle's retract height (5).
    CHECK_THAT(text, ContainsSubstring("\nG38.7 F100\nG10 L2.1 P2 X0 Y0\nG1 Z5 F1000\n"));
    CHECK(text.find("G31") == std::string::npos);
    // Nothing switches the probe on.
    std::vector<std::string> warnings;
    postJobs({job}, builtinPost("masso-g3-mill"), "Masso test", 1000, &warnings);
    CHECK(warnings.size() == 1);
    // A copy of the post that does, in its own block or with the next one: before the probe moves.
    for (const char* write : {"out.block(\"M1001\");", "this.pending.push(\"M1001\");"}) {
        std::string source = readFileBytes(std::filesystem::path(OCAM_SOURCE_DIR) / "data" /
                                           "posts" / "masso-g3-mill.js");
        const std::size_t at = source.find("  probe(i) {");
        REQUIRE(at != std::string::npos);
        source.insert(at, std::string("  probeOn(cycle) { ") + write + " }\n");
        const PostScript copy = PostScript::load(source, "masso-g3-mill.js", cancel);
        warnings.clear();
        const std::string posted = postJobs({job}, copy, "Masso test", 1000, &warnings);
        INFO(posted);
        CHECK(warnings.empty());
        CHECK_THAT(posted, ContainsSubstring("\nM1001\n(PROBE BORE CENTRE: SET G55 XY)\n"));
    }

    // Extended offsets: L20.1.
    job.path = [&] {
        strategies::ProbeParams p = bore;
        p.workOffset = 9;
        return cycle(p);
    }();
    CHECK_THAT(postMill({job}), ContainsSubstring("G10 L20.1 P3 X0 Y0"));

    // A centre away from 0, a check, a boss: refused.
    for (const auto& [feature, nominal, offset] :
         std::vector<std::tuple<toolpath::ProbeFeature, Vec3, int>>{
             {toolpath::ProbeFeature::Bore, Vec3(40, 30, -6), 2},
             {toolpath::ProbeFeature::Bore, Vec3(0, 0, -6), 0},
             {toolpath::ProbeFeature::Boss, Vec3(0, 0, -4), 2}}) {
        strategies::ProbeParams p = bore;
        p.feature = feature;
        p.nominal = nominal;
        p.workOffset = offset;
        if (offset == 0) {
            p.tolerance = 0.02;
        }
        job.path = cycle(p);
        CHECK_THROWS_WITH(postMill({job}), ContainsSubstring("Probe bore"));
    }

    // A pocket (a width across one axis): G38.7 would search the other axis too, where a slot
    // may be open.
    strategies::ProbeParams pocket = bore;
    pocket.feature = toolpath::ProbeFeature::Pocket;
    pocket.direction = Vec3(1, 0, 0);
    job.path = cycle(pocket);
    CHECK_THROWS_WITH(postMill({job}), ContainsSubstring("it cannot probe a pocket"));
}

namespace {

/// A short cut with tool 1 at 2000 rev/min: down and along at 600 mm/min, then up. On a lathe X
/// is the radius.
PostJob shortCut(const std::string& name, bool lathe, tooling::CoolantSet coolant) {
    toolpath::Toolpath tp;
    tp.strategy = lathe ? "turn_finish" : "contour2d";
    tp.toolNumber = 1;
    tp.spindleSpeed = 2000.0 / 60.0;
    tp.coolant = coolant;
    tp.start = lathe ? Vec3(20.0, 0.0, 5.0) : Vec3(0.0, 0.0, 10.0);
    toolpath::Move down;
    down.kind = toolpath::MoveKind::Linear;
    down.feedClass = toolpath::FeedClass::Plunge;
    down.end = lathe ? Vec3(15.0, 0.0, 2.0) : Vec3(0.0, 0.0, -1.0);
    down.feedRate = 10.0;
    toolpath::Move along = down;
    along.feedClass = toolpath::FeedClass::Cut;
    along.end = lathe ? Vec3(15.0, 0.0, -20.0) : Vec3(30.0, 0.0, -1.0);
    toolpath::Move up;
    up.kind = toolpath::MoveKind::Rapid;
    up.feedClass = toolpath::FeedClass::Rapid;
    up.end = lathe ? Vec3(25.0, 0.0, -20.0) : Vec3(30.0, 0.0, 10.0);
    tp.moves = {down, along, up};
    PostJob job;
    job.name = name;
    job.path = tp;
    job.toolName = "T1";
    job.workOffset = 1;
    return job;
}

PostJob insertJob(const std::string& name, NcOp op, const std::string& text, bool optional) {
    PostJob job;
    job.name = name;
    NcInstr i;
    i.op = op;
    i.text = text;
    i.optionalStop = optional;
    job.insert = i;
    return job;
}

std::size_t findIn(const std::string& text, const std::string& what, std::size_t from = 0) {
    const std::size_t found = text.find(what, from);
    INFO("looking for '" << what << "' from " << from << " in\n" << text);
    REQUIRE(found != std::string::npos);
    return found;
}

} // namespace

TEST_CASE("MASSO posts: the coolant after a stop and after raw code", "[post][builtin][masso]") {
    using tooling::Coolant;
    for (const bool lathe : {false, true}) {
        const char* id = lathe ? "masso-g3-lathe" : "masso-g3-mill";
        INFO(id);
        const std::string text = postJobs(
            {shortCut("WET", lathe, Coolant::Flood), insertJob("Check", NcOp::Stop, "CHECK", true),
             shortCut("WET AGAIN", lathe, Coolant::Flood),
             insertJob("Raw", NcOp::Raw, "M07", false), shortCut("DRY", lathe, Coolant::Off)},
            builtinPost(id), "P", 1000);
        // M01 may have stopped the flood: on again before the next cut, though it was on before.
        const std::size_t stop = findIn(text, "M01", findIn(text, "(CHECK)"));
        const std::size_t again = findIn(text, "(WET AGAIN)", stop);
        CHECK(findIn(text, "M08", again) < findIn(text, "G1 ", again));
        // Raw code may have turned any coolant on: off before the dry cut.
        const std::size_t raw = findIn(text, "M07\n", again);
        if (!lathe) {
            findIn(text, "G17 G21 G80 G90 G94", raw);
        }
        const std::size_t dry = findIn(text, "(DRY)", raw);
        CHECK(findIn(text, "M09", raw) < findIn(text, "G1 ", dry));
    }
}

TEST_CASE("MASSO lathe: a stopped spindle feeds per minute after raw code too",
          "[post][builtin][masso]") {
    // A move with the spindle stopped (a bar pull) selects G94; raw code's safe start is G95, so
    // the next one selects G94 again.
    PostJob pull = shortCut("PULL", true, tooling::Coolant::Off);
    pull.path.spindleSpeed = 0.0;
    PostJob again = pull;
    again.name = "PULL AGAIN";
    const std::string text = postJobs({pull, insertJob("Raw", NcOp::Raw, "M31", false), again},
                                      builtinPost("masso-g3-lathe"), "P", 1000);
    const std::size_t first = findIn(text, "(PULL AGAIN)", findIn(text, "M31\n"));
    CHECK(findIn(text, "G94\n", first) < findIn(text, "G1 ", first));
}
