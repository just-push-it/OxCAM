// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "RunPost.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/geom2d/Clip.hpp>
#include <ocam/post/Post.hpp>
#include <ocam/strategies/Strategies.hpp>
#include <ocam/strategies/Turning.hpp>
#include <ocam/toolpath/PathBuilder.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <numbers>
#include <sstream>

using namespace ocam;
using namespace ocam::post;
using namespace ocam::post::testing;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;

namespace {

/// One left-hand tap at (10, 10), on a mill.
PostJob leftHandTap() {
    toolpath::Toolpath path;
    path.toolNumber = 1;
    path.spindleSpeed = 10.0;
    path.spindleReverse = true;
    path.start = Vec3(10.0, 10.0, 5.0);
    toolpath::DrillCycle cycle;
    cycle.type = toolpath::CycleType::TapLeft;
    cycle.bottomZ = -10.0;
    cycle.retractZ = 5.0;
    cycle.feedRate = 15.0;
    cycle.pitch = 1.5;
    path.cycles.push_back(cycle);
    toolpath::Move hole;
    hole.kind = toolpath::MoveKind::Cycle;
    hole.cycle = 0;
    hole.end = Vec3(10.0, 10.0, 5.0);
    path.moves.push_back(hole);
    PostJob job;
    job.name = "Tap";
    job.path = path;
    return job;
}

/// The left-hand tap's hole, peck tapping 4 mm at a time (right- or left-hand).
PostJob peckTap(bool left) {
    PostJob job = leftHandTap();
    job.name = "Peck tap";
    job.path.spindleReverse = left;
    job.path.cycles[0].type =
        left ? toolpath::CycleType::TapLeftPeck : toolpath::CycleType::TapPeck;
    job.path.cycles[0].peck = 4.0;
    return job;
}

toolpath::Toolpath loadGoldenToolpath(const std::string& name) {
    const auto path = std::filesystem::path(OCAM_GOLDEN_DIR) / (name + ".json");
    return toolpath::toolpathFromJson(parseJson(readFileBytes(path), name));
}

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string l; std::getline(in, l);) {
        out.push_back(l);
    }
    return out;
}

// Compares G-code line by line; numbers may differ by one unit in the last printed digit.
void checkGoldenGcode(const std::string& name, const std::string& gcode) {
    const auto path = std::filesystem::path(OCAM_GOLDEN_DIR) / (name + ".nc");
    const char* update = std::getenv("OCAM_UPDATE_GOLDEN");
    if (update && std::string(update) == "1") {
        writeFileAtomic(path, gcode);
        SUCCEED("golden G-code updated");
        return;
    }
    INFO("golden file " << path.string());
    REQUIRE(std::filesystem::exists(path));
    const auto expected = lines(readFileBytes(path));
    const auto actual = lines(gcode);
    REQUIRE(expected.size() == actual.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (expected[i] == actual[i]) {
            continue;
        }
        // Allow last-digit rounding differences between platforms.
        const auto ew = backplot(expected[i]).path;
        const auto aw = backplot(actual[i]).path;
        INFO("line " << i + 1 << ": '" << expected[i] << "' vs '" << actual[i] << "'");
        CHECK(ew.moves.size() == aw.moves.size());
        for (std::size_t k = 0; k < std::min(ew.moves.size(), aw.moves.size()); ++k) {
            CHECK((ew.moves[k].end - aw.moves[k].end).norm() <= 1.5e-3);
        }
    }
}

} // namespace

TEST_CASE("exact formatting of a small program", "[post]") {
    toolpath::Toolpath tp;
    tp.toolNumber = 3;
    tp.spindleSpeed = 8000.0 / 60.0;
    tp.start = Vec3(10, 0, 15);
    toolpath::PathBuilder b(tp);
    b.rapid(Vec3(10, 0, 2));
    b.feed(Vec3(10, 0, -1), toolpath::FeedClass::Plunge, 300.0 / 60.0);
    b.feed(Vec3(20.5, 0, -1), toolpath::FeedClass::Cut, 1200.0 / 60.0);
    b.arc(Vec3(20.5, 10, -1), Vec2(20.5, 5), false, toolpath::FeedClass::Cut, 1200.0 / 60.0);
    b.retractTo(15);
    toolpath::DrillCycle c;
    c.type = toolpath::CycleType::Peck;
    c.topZ = 0;
    c.bottomZ = -12;
    c.retractZ = 2;
    c.peck = 4;
    c.feedRate = 150.0 / 60.0;
    b.cycle({30, 0}, c);
    b.cycle({40, 0}, c);
    b.retractTo(15);

    const std::string gcode =
        postJobs({{"Test op", tp, "6mm end mill", 1}}, mill(), "Bracket", 1001);
    const std::string expected = "%\n"
                                 "O1001 (BRACKET)\n"
                                 "N10 G17 G21 G40 G49 G80 G90 G94\n"
                                 "(TEST OP)\n"
                                 "N20 T3 M06 (6MM END MILL)\n"
                                 "N30 G0 G54 X10. Y0.\n"
                                 "N40 S8000 M03\n"
                                 "N50 G43 H3 Z15.\n"
                                 "N60 M08\n"
                                 "N70 Z2.\n"
                                 "N80 G1 Z-1. F300.\n"
                                 "N90 X20.5 F1200.\n"
                                 "N100 G3 X20.5 Y10. I0. J5.\n"
                                 "N110 G0 Z15.\n"
                                 "N120 G99 G83 X30. Y0. Z-12. R2. Q4. F150.\n"
                                 "N130 X40.\n"
                                 "N140 G80\n"
                                 "N150 G0 Z15.\n"
                                 "N160 M09\n"
                                 "N170 M05\n"
                                 "N180 G91 G28 Z0.\n"
                                 "N190 G90\n"
                                 "N200 M30\n"
                                 "%\n";
    CHECK(gcode == expected);
}

TEST_CASE("golden G-code for the golden toolpaths", "[post][golden]") {
    for (const char* name :
         {"facing_rect_zigzag", "pocket_rect_island", "contour_rect_outside", "drill_mixed"}) {
        INFO(name);
        const toolpath::Toolpath tp = loadGoldenToolpath(name);
        checkGoldenGcode(name, postJobs({{name, tp, "test tool", 1}}, mill(), name, 1000));
    }
}

TEST_CASE("back-plot of posted toolpaths matches the CL within 1e-4 mm", "[post][backplot]") {
    for (const char* name :
         {"facing_rect_zigzag", "pocket_rect_island", "contour_rect_outside", "drill_mixed"}) {
        INFO(name);
        const toolpath::Toolpath tp = loadGoldenToolpath(name);
        const std::string gcode = postJobs({{name, tp, "", 1}}, fineMill(), name, 1000);
        const BackplotResult plotted = backplot(gcode);
        CHECK(plotted.warnings.empty());
        double dev = 0.0;
        const auto diff = compareBackplot({tp}, plotted.path, 1e-4, &dev);
        CHECK(diff.value_or("") == "");
        CHECK(dev <= 1e-4);

        // The production post (3 decimals) stays within half a micron plus arc-centre rounding.
        const auto coarse = backplot(postJobs({{name, tp, "", 1}}, mill(), name, 1000));
        CHECK(compareBackplot({tp}, coarse.path, 1.5e-3).value_or("") == "");
    }
}

TEST_CASE("dialect options: radius arcs, inch, expanded cycles, no line numbers",
          "[post][backplot]") {
    const toolpath::Toolpath pocket = loadGoldenToolpath("pocket_rect_island");
    const toolpath::Toolpath drill = loadGoldenToolpath("drill_mixed");

    const PostScript r = millWith("this.decimals = { ...this.decimals, linear: 4, feed: 2 };"
                                  "this.arcFormat = 'r';"
                                  "this.maxArcSweep = 90;"); // forces splitting
    const std::string rCode = postJobs({{"p", pocket, "", 1}}, r, "r", 1);
    CHECK_THAT(rCode, ContainsSubstring(" R"));
    // Radius format rebuilds centres from rounded end points and radius: less precise than IJK.
    CHECK(compareBackplot({pocket}, backplot(rCode).path, 1e-3).value_or("") == "");

    const PostScript inch = millWith("this.decimals = { ...this.decimals, linear: 5, feed: 2 };"
                                     "this.units = 'in';"
                                     "this.safeStart = 'G17 G20 G40 G49 G80 G90 G94';");
    const std::string inchCode = postJobs({{"p", pocket, "", 1}}, inch, "in", 1);
    CHECK_THAT(inchCode, ContainsSubstring("G20"));
    // 5 decimals in inches is a 0.254 um step; centres are rounded independently of end points.
    CHECK(compareBackplot({pocket}, backplot(inchCode).path, 4e-4).value_or("") == "");

    // No canned cycles declared: OxCAM expands them before the post.
    const PostScript expanded = millWith("this.decimals = { ...this.decimals, linear: 4, feed: 2 };"
                                         "this.lineNumbers = null;",
                                         "cycles: [],");
    const std::string flat = postJobs({{"d", drill, "", 1}}, expanded, "flat", 1);
    CHECK(flat.find("G83") == std::string::npos);
    CHECK(flat.find("G81") == std::string::npos);
    CHECK(flat.find("N10") == std::string::npos);
    CHECK(compareBackplot({drill}, backplot(flat).path, 1e-4).value_or("") == "");
}

TEST_CASE("multi-tool programs and tool changes", "[post][backplot]") {
    toolpath::Toolpath a = loadGoldenToolpath("facing_rect_zigzag");
    toolpath::Toolpath b = loadGoldenToolpath("drill_mixed");
    a.toolNumber = 1;
    b.toolNumber = 5;
    const std::string gcode =
        postJobs({{"face", a, "face mill", 1}, {"drill", b, "drill", 2}}, fineMill(), "multi", 2);
    CHECK_THAT(gcode, ContainsSubstring("T5 M06"));
    CHECK_THAT(gcode, ContainsSubstring("G55"));
    const BackplotResult plotted = backplot(gcode);
    CHECK(plotted.toolChanges == std::vector<int>{1, 5});
    CHECK(compareBackplot({a, b}, plotted.path, 1e-4).value_or("") == "");

    // A missing job is detected.
    toolpath::Toolpath shifted = b;
    shifted.start.x() += 1.0;
    CHECK(compareBackplot({a, shifted}, plotted.path, 1e-4).has_value());
}

TEST_CASE("cutter compensation in control", "[post]") {
    tooling::Tool tool = tooling::makeFlatEndMill(4, 10, 25, 70);
    CancelToken cancel;
    NullProgress progress;
    const strategies::Context ctx{
        tool, strategies::Feeds{}, strategies::Heights{}, 0.002, cancel, progress};
    strategies::ContourParams p;
    p.compensation = strategies::CompensationMode::Control;
    p.leadLength = 5.0;
    const auto tp =
        strategies::contour({{geom2d::Polyline::rectangle({0, 0}, {50, 30}), {}}}, 0, -5, p, ctx);
    std::vector<std::string> warnings;
    const std::string gcode = postJobs({{"profile", tp, "", 1}}, mill(), "comp", 3, &warnings);
    CHECK(warnings.empty());
    const auto g41 = gcode.find("G41 D4 "); // on the straight lead-in line
    REQUIRE(g41 != std::string::npos);
    CHECK(gcode.find("G40", g41) != std::string::npos);

    p.leadLength = 0.0; // arc straight after the plunge: compensation cannot start there
    const auto noLine =
        strategies::contour({{geom2d::Polyline::rectangle({0, 0}, {50, 30}), {}}}, 0, -5, p, ctx);
    warnings.clear();
    postJobs({{"profile", noLine, "", 1}}, mill(), "comp", 3, &warnings);
    CHECK_FALSE(warnings.empty());
}

TEST_CASE("back-plotter handles common G-code forms", "[post][backplot]") {
    const auto r = backplot("%\nO0001 (TEST)\nG21 G90 G17\nG0 X0 Y0 Z5\nG1 Z-1 F600 ; plunge\n"
                            "G91 X10\nG90 G2 X20 Y0 R5 F1200\nG4 P250\nG0 Z5\nG98 G81 X30 Y0 Z-5 "
                            "R1 F100\nX40\nG80\nM30\n%\n");
    CHECK(r.warnings.empty());
    const auto& m = r.path.moves;
    REQUIRE(m.size() == 8);
    CHECK(m[2].end == Vec3(10, 0, -1)); // incremental
    CHECK(m[3].kind == toolpath::MoveKind::ArcCW);
    CHECK((m[3].center - Vec3(15, 0, -1)).norm() < 1e-12); // R5 over a 10 mm chord: centre on it
    CHECK_THAT(m[3].feedRate * 60, WithinAbs(1200.0, 1e-9));
    CHECK(m[4].kind == toolpath::MoveKind::Dwell);
    CHECK_THAT(m[4].dwell, WithinAbs(0.25, 1e-12));
    CHECK(m[6].kind == toolpath::MoveKind::Cycle);
    CHECK(m[6].end.z() == 5.0); // G98: back to the initial level
    CHECK(r.path.cycles.size() == 1);

    const auto inch = backplot("G20 G90\nG0 X1 Y2 Z0.5\n");
    CHECK((inch.path.moves.back().end - Vec3(25.4, 50.8, 12.7)).norm() < 1e-9);

    // A macro variable in a word: the line is read past, and said so (#488).
    const auto macro = backplot("G1 X10 Y#5\n");
    CHECK(macro.path.moves.empty());
    CHECK(macro.warnings ==
          std::vector<std::string>{"1 macro line not read (line 1): what it does is not drawn"});
    CHECK_THROWS_AS(backplot("G1 X10 Y$5\n"), Error); // not G-code at all
    CHECK_THROWS_WITH(backplot("G1 X+ Y5. F100.\n"), ContainsSubstring("word 'X' has no value"));
    CHECK_THROWS_WITH(backplot("N+\n"), ContainsSubstring("word 'N' has no value"));
    CHECK_THROWS_WITH(backplot("G1 X- Y5. F100.\n"), ContainsSubstring("word 'X' has no value"));
    CHECK_THROWS_AS(backplot("G0 X0 Y0\nG2 X10 Y0 F100\n"), Error); // arc without centre
    // G18: arcs in the ZX plane, the centre from I and K.
    const auto zx = backplot("G18\nG0 X0 Y0 Z0\nG2 X10 Z10 I0 K10 F100\n");
    CHECK(zx.warnings.empty());
    REQUIRE(zx.path.moves.size() == 2);
    CHECK(zx.path.moves.back().plane == toolpath::ArcPlane::ZX);
    CHECK((zx.path.moves.back().center - Vec3(0, 0, 10)).norm() < 1e-12);
}

TEST_CASE("a cycle's dwell does not outlive its cancel (#397)", "[post][backplot][verify]") {
    // G80 cancels the cycle and its P: the peck after a bore with dwell has no dwell.
    const auto g80 = backplot("G21 G90 G17\nG0 X0 Y0 Z10\n"
                              "G99 G89 X21. Y21. Z-25.004 R1. P300 F446.\nG80\n"
                              "G99 G83 X21. Y21. Z-25.004 R1. Q3. F446.\nG80\n");
    CHECK(g80.warnings.empty());
    REQUIRE(g80.path.cycles.size() == 2);
    CHECK(g80.path.cycles[0].type == toolpath::CycleType::BoreDwell);
    CHECK_THAT(g80.path.cycles[0].dwell, WithinAbs(0.3, 1e-12));
    CHECK(g80.path.cycles[1].type == toolpath::CycleType::Peck);
    CHECK(g80.path.cycles[1].dwell == 0.0);
    CHECK_THAT(g80.path.cycles[1].peck, WithinAbs(3.0, 1e-12));

    // G00 and G01 cancel it too: a chip break after a drill with dwell, and a peck after a chip
    // break with a dwell and pecks getting shallower (I J K).
    const auto g0 = backplot("G21 G90 G17\nG0 X0 Y0 Z10\n"
                             "G98 G82 X5 Y5 Z-3 R1 P500 F100\nX15\nG0 Z10\n"
                             "G98 G73 X5 Y15 Z-8 R1 Q2 P250 I3 J1 K1 F100\nG1 Z10 F100\n"
                             "G98 G83 X15 Y15 Z-8 R1 Q2 F100\nG80\n");
    CHECK(g0.warnings.empty());
    REQUIRE(g0.path.cycles.size() == 3);
    // Within the cycle P stays: both holes drill the one cycle.
    CHECK(g0.path.cycles[0].type == toolpath::CycleType::Dwell);
    CHECK_THAT(g0.path.cycles[0].dwell, WithinAbs(0.5, 1e-12));
    CHECK(std::ranges::count_if(g0.path.moves, [](const toolpath::Move& m) {
              return m.kind == toolpath::MoveKind::Cycle && m.cycle == 0;
          }) == 2);
    CHECK(g0.path.cycles[1].type == toolpath::CycleType::ChipBreak);
    CHECK_THAT(g0.path.cycles[1].dwell, WithinAbs(0.25, 1e-12));
    CHECK_THAT(g0.path.cycles[1].peck, WithinAbs(3.0, 1e-12)); // I: the first peck
    CHECK(g0.path.cycles[2].type == toolpath::CycleType::Peck);
    CHECK(g0.path.cycles[2].dwell == 0.0);
    CHECK_THAT(g0.path.cycles[2].peck, WithinAbs(2.0, 1e-12));
    CHECK(g0.path.cycles[2].peckReduction == 0.0);

    // Not cancelled, a cycle takes the P of the one before it (as on a Haas).
    const auto kept = backplot("G21 G90 G17\nG0 X0 Y0 Z10\n"
                               "G98 G82 X5 Y5 Z-3 R1 P500 F100\nG83 X15 Z-8 Q2\nG80\n");
    REQUIRE(kept.path.cycles.size() == 2);
    CHECK_THAT(kept.path.cycles[1].dwell, WithinAbs(0.5, 1e-12));
}

namespace {

/// A toolpath from the origin through `moves` (linear, or a CCW arc about the origin in XY when
/// `arc` is set for it) at 600 mm/min.
toolpath::Toolpath through(const std::vector<std::pair<Vec3, bool>>& moves) {
    toolpath::Toolpath path;
    path.start = Vec3::Zero();
    for (const auto& [end, arc] : moves) {
        toolpath::Move m;
        m.kind = arc ? toolpath::MoveKind::ArcCCW : toolpath::MoveKind::Linear;
        m.feedClass = toolpath::FeedClass::Cut;
        m.feedRate = 10.0;
        m.end = end;
        m.center = Vec3::Zero();
        path.moves.push_back(m);
    }
    return path;
}

std::string compareWith(const toolpath::Toolpath& path, const std::string& program) {
    const auto plotted = backplot("G21 G90 G17\nG0 X0 Y0 Z0\n" + program);
    return compareBackplot({path}, plotted.path, 0.0015).value_or("");
}

} // namespace

TEST_CASE("moves near the tolerance keep the comparison in step (#405)",
          "[post][backplot][verify]") {
    // Over the tolerance in the toolpath (0.0016 mm there and back), under it at 3 decimals
    // (0.001 mm): the program has them, and the next pass is compared with the next pass.
    const toolpath::Toolpath reversing = through({{Vec3(9.9996, 0, 0), false},
                                                  {Vec3(10.0012, 0, 0), false},
                                                  {Vec3(9.9996, 0, 0), false},
                                                  {Vec3(20, 0, 0), false}});
    CHECK(compareWith(reversing, "G1 X10. F600\nX10.001\nX10.\nX20.\n") == "");
    // The same with the post leaving the short moves out.
    CHECK(compareWith(reversing, "G1 X10. F600\nX20.\n") == "");
    // Under the tolerance in the toolpath (0.0014 mm), over it at 3 decimals (0.002 mm), before
    // an arc.
    const toolpath::Toolpath beforeArc = through(
        {{Vec3(5.0004, 0, 0), false}, {Vec3(5.0018, 0, 0), false}, {Vec3(0, 5.0018, 0), true}});
    CHECK(compareWith(beforeArc, "G1 X5. F600\nX5.002\nG3 X0. Y5.002 I-5.002 J0.\n") == "");

    // A real difference is still found, at its move.
    CHECK(compareWith(reversing, "G1 X10. F600\nX10.012\nX10.\nX20.\n") ==
          "toolpath 1, move 2 (linear): end point differs by 0.010800 mm");
    CHECK(compareWith(reversing, "G1 X10. F600\nX10.001\nX10.\nX20.01\n") ==
          "toolpath 1, move 4 (linear): end point differs by 0.010000 mm");
    CHECK(compareWith(beforeArc, "G1 X5. F600\nX5.002\nG3 X0. Y5.012 I-5.002 J0.\n")
              .starts_with("toolpath 1, move 3 (arc_ccw): "));

    // A short move that turns the tool axis is compared, on either side.
    const auto withAxes = [](toolpath::Toolpath path, const std::vector<Vec3>& axes) {
        for (std::size_t k = 0; k < axes.size(); ++k) {
            path.moves[k].axis = axes[k];
        }
        return path;
    };
    const Vec3 z = Vec3::UnitZ(), x = Vec3::UnitX();
    const toolpath::Toolpath turning = withAxes(
        through({{Vec3(10, 0, 0), false}, {Vec3(10.002, 0, 0), false}, {Vec3(20, 0, 0), false}}),
        {z, x, z});
    const toolpath::Toolpath straight =
        withAxes(through({{Vec3(10.001, 0, 0), false}, {Vec3(20, 0, 0), false}}), {z, z});
    CHECK(compareBackplot({turning}, straight, 0.0015).value_or("") ==
          "toolpath 1, move 2 (linear): end point differs by 9.998000 mm");
    const toolpath::Toolpath tilted =
        withAxes(through({{Vec3(10, 0, 0), false}, {Vec3(20, 0, 0), false}}), {x, x});
    const toolpath::Toolpath plottedTurn = withAxes(
        through({{Vec3(10, 0, 0), false}, {Vec3(10.0012, 0, 0), false}, {Vec3(20, 0, 0), false}}),
        {x, z, x});
    CHECK(compareBackplot({tilted}, plottedTurn, 0.0015).value_or("") ==
          "toolpath 1, move 2 (linear): end point differs by 9.998800 mm");
}

TEST_CASE("verify's default tolerance follows the program's units (#399)",
          "[post][backplot][verify]") {
    CHECK(defaultVerifyTolerance(backplot("G21 G90\nG0 X1 Y2 Z0.5\n")) == 0.0015);
    CHECK_THAT(defaultVerifyTolerance(backplot("G20 G90\nG0 X1 Y2 Z0.5\n")),
               WithinAbs(0.00381, 1e-12));
}

TEST_CASE("arcs in the ZX and YZ planes post as G18 and G19 and back-plot", "[post][backplot]") {
    // A finishing profile: a half circle over a dome in the ZX plane, one in the YZ plane, then
    // an XY arc and a canned cycle, which need G17 again.
    toolpath::Toolpath tp;
    tp.toolNumber = 1;
    tp.start = Vec3(0, 0, 20);
    toolpath::PathBuilder b(tp);
    b.rapid(Vec3(-10, 0, 20));
    b.feed(Vec3(-10, 0, 0), toolpath::FeedClass::Plunge, 5.0);
    toolpath::Move zx;
    zx.kind = toolpath::MoveKind::ArcCCW; // over the top: seen from +Y, Z right and X up (G18)
    zx.feedClass = toolpath::FeedClass::Cut;
    zx.end = Vec3(10, 0, 0);
    zx.center = Vec3(0, 0, 0);
    zx.plane = toolpath::ArcPlane::ZX;
    zx.feedRate = 20.0;
    tp.moves.push_back(zx);
    toolpath::Move yz = zx;
    yz.kind = toolpath::MoveKind::ArcCCW;
    yz.end = Vec3(10, 10, 5);
    yz.center = Vec3(10, 5, 5);
    yz.plane = toolpath::ArcPlane::YZ;
    tp.moves.push_back(yz);
    toolpath::Move xy = zx;
    xy.kind = toolpath::MoveKind::ArcCCW;
    xy.end = Vec3(0, 20, 5);
    xy.center = Vec3(0, 10, 5);
    xy.plane = toolpath::ArcPlane::XY;
    tp.moves.push_back(xy);
    const std::string gcode = postJobs({{"profile", tp, "", 1}}, fineMill(), "arcs", 1000);
    CHECK_THAT(gcode, ContainsSubstring("G18"));
    CHECK_THAT(gcode, ContainsSubstring("G19"));
    // After the vertical arcs the XY arc selects G17 again.
    const auto g19 = gcode.find("G19");
    REQUIRE(g19 != std::string::npos);
    CHECK(gcode.find("G17", g19) != std::string::npos);
    const BackplotResult plotted = backplot(gcode);
    CHECK(plotted.warnings.empty());
    double dev = 0.0;
    const auto diff = compareBackplot({tp}, plotted.path, 1e-4, &dev);
    CHECK(diff.value_or("") == "");
    // The ZX arc goes over the top: its highest point is z = 10.
    const auto stats = toolpath::computeStats(tp);
    CHECK_THAT(stats.bounds.max.z(), WithinAbs(20.0, 1e-9));
    const auto pts = toolpath::sampleArc(Vec3(-10, 0, 0), zx, 1e-3);
    double top = -1e9;
    for (const Vec3& q : pts) {
        top = std::max(top, q.z());
        CHECK_THAT(q.y(), WithinAbs(0.0, 1e-12));
    }
    CHECK_THAT(top, WithinAbs(10.0, 1e-3));
}

TEST_CASE("comments are plain ASCII", "[post]") {
    toolpath::Toolpath tp;
    tp.toolNumber = 1;
    tp.start = Vec3(0, 0, 10);
    toolpath::PathBuilder b(tp);
    b.rapid(Vec3(1, 0, 10));
    const std::string gcode = postJobs({{"\xC3\x84 (pocket); 90\xC2\xB0", tp,
                                         "\xC3\x98"
                                         "10 end mill",
                                         1}},
                                       mill(), "p\xC3\xB8st", 1);
    CHECK_THAT(gcode, ContainsSubstring("(D10 END MILL)"));
    CHECK_THAT(gcode, ContainsSubstring("( POCKET 90DEG)"));
    CHECK(std::none_of(gcode.begin(), gcode.end(),
                       [](char c) { return static_cast<unsigned char>(c) >= 0x80; }));
}

TEST_CASE("post API: NC programs round-trip through JSON", "[post][api]") {
    std::vector<PostJob> jobs;
    for (const char* name :
         {"facing_rect_zigzag", "pocket_rect_island", "contour_rect_outside", "drill_mixed"}) {
        jobs.push_back({name, loadGoldenToolpath(name), "test tool", 1});
    }
    tooling::Tool tool = tooling::makeFlatEndMill(4, 10, 25, 70);
    CancelToken cancel;
    NullProgress progress;
    const strategies::Context ctx{
        tool, strategies::Feeds{}, strategies::Heights{}, 0.002, cancel, progress};
    strategies::ContourParams cp;
    cp.compensation = strategies::CompensationMode::Control;
    cp.leadLength = 5.0;
    jobs.push_back(
        {"comp",
         strategies::contour({{geom2d::Polyline::rectangle({0, 0}, {50, 30}), {}}}, 0, -5, cp, ctx),
         "", 2});
    const NcProgram program = lower(jobs, "api", 1234);
    const Json doc = toJson(program);
    CHECK(doc.at("format") == "oxcam-ncprogram");
    CHECK(doc.at("instructions").size() == program.instrs.size());
    // Units are conventional: feeds in mm/min.
    for (const Json& i : doc.at("instructions")) {
        if (i.at("op") == "linear") {
            CHECK(i.at("feed").get<double>() > 60.0);
            break;
        }
    }
    const NcProgram back = ncProgramFromJson(Json::parse(dumpJson(doc)));
    CHECK(runPost(mill(), back) == runPost(mill(), program));
    CHECK(runPost(fineMill(), back) == runPost(fineMill(), program));
    CHECK_THROWS_AS(ncProgramFromJson(Json{{"format", "something else"}}), Error);
    Json bad = doc;
    bad["instructions"][0]["op"] = "teleport";
    CHECK_THROWS_AS(ncProgramFromJson(bad), Error);
}

TEST_CASE("3+2 jobs index the table between operations", "[post][index]") {
    const toolpath::Toolpath a = loadGoldenToolpath("facing_rect_zigzag");
    const toolpath::Toolpath b = loadGoldenToolpath("contour_rect_outside");
    PostJob top{"top", a, "face mill", 1, machine::IndexAngles{}, "AC"};
    PostJob side{"side", b, "face mill", 2, machine::IndexAngles{kPi / 2.0, 0.0, -kPi / 2.0}, "AC"};
    side.path.toolNumber = top.path.toolNumber; // same tool: no tool change between them
    const NcProgram program = lower({top, side}, "indexed", 3000);
    const std::string gcode = runPost(mill(), program);
    INFO(gcode);
    CHECK_THAT(gcode, ContainsSubstring("G0 G54 A0. C0."));
    const auto turn = gcode.find("A90. C-90.");
    REQUIRE(turn != std::string::npos);
    // The tool goes home in Z before the table turns.
    const auto home = gcode.rfind("G91 G28 Z0.", turn);
    REQUIRE(home != std::string::npos);
    CHECK(gcode.find("G55", home) != std::string::npos);
    // The back-plot still matches (rotary words carry no linear motion).
    CHECK(compareBackplot({a, side.path}, backplot(gcode).path, 1e-3).value_or("") == "");
    // The post API carries the index.
    const NcProgram back = ncProgramFromJson(toJson(program));
    CHECK(runPost(mill(), back) == gcode);
}

TEST_CASE("the same tool goes up before going across to a higher start", "[post][link]") {
    // DL-0099: the next toolpath starts higher than the last one ended, so the tool rises to the
    // start's height first and never crosses lower than either rapid level.
    toolpath::Toolpath low = loadGoldenToolpath("facing_rect_zigzag");
    toolpath::Toolpath high = loadGoldenToolpath("contour_rect_outside");
    high.toolNumber = low.toolNumber;
    const double end = low.moves.back().end.z();
    high = toolpath::transformed(
        high, Transform3(Eigen::Translation3d(0, 0, end + 20.0 - high.start.z())));
    REQUIRE(high.start.z() > end);
    const NcProgram program = lower({{"low", low, "mill", 1}, {"high", high, "mill", 1}}, "up", 1);
    // From the second operation's begin: Z up, across, then down to the start.
    std::vector<NcInstr> link;
    bool in = false;
    for (const NcInstr& i : program.instrs) {
        if (i.op == NcOp::OperationBegin) {
            in = i.operation == 1;
        } else if (in && (i.op == NcOp::Rapid || i.op == NcOp::ToolLength)) {
            link.push_back(i);
            if (link.size() == 3) {
                break;
            }
        }
    }
    REQUIRE(link.size() == 3);
    CHECK(std::isnan(link[0].target.x()));
    CHECK_THAT(link[0].target.z(), WithinAbs(high.start.z(), 1e-9));
    CHECK_THAT(link[1].target.x(), WithinAbs(high.start.x(), 1e-9));
    CHECK(std::isnan(link[1].target.z()));
    CHECK((link[2].target - high.start).norm() < 1e-9);
    const std::string gcode = runPost(mill(), program);
    CHECK(compareBackplot({low, high}, backplot(gcode).path, 1e-3).value_or("") == "");
}

TEST_CASE("lathe post: diameters, constant surface speed, threads", "[post][lathe]") {
    const geom2d::Regions part = geom2d::unite(
        geom2d::Regions{{geom2d::Polyline::rectangle(Vec2(-30, 0), Vec2(0, 10)), {}}},
        geom2d::Regions{{geom2d::Polyline::rectangle(Vec2(-60, 0), Vec2(-30, 15)), {}}});
    const geom2d::Regions stock{{geom2d::Polyline::rectangle(Vec2(-60, 0), Vec2(1, 16)), {}}};
    tooling::Tool turn = tooling::makeDefaultTool(tooling::ToolType::TurningInsert, 1);
    turn.insert.noseRadius = 0.4;
    tooling::Tool thread = tooling::makeDefaultTool(tooling::ToolType::ThreadingInsert, 3);
    thread.insert.threadPitch = 1.5;
    CancelToken cancel;
    NullProgress progress;
    strategies::Feeds feeds;
    feeds.spindle = 1500.0 / 60.0;
    feeds.cut = 0.2 * feeds.spindle;
    feeds.lead = feeds.cut;
    strategies::TurnRoughParams rp;
    rp.common.surfaceSpeed = 200.0 * 1000.0 / 60.0;
    rp.common.maxSpindle = 3000.0 / 60.0;
    const auto rough = strategies::turnRough(
        {part, stock}, rp, strategies::Context{turn, feeds, {}, 0.002, cancel, progress});
    strategies::TurnThreadParams tp;
    tp.length = 20.0;
    const auto threads = strategies::turnThread(
        {part, stock}, tp, strategies::Context{thread, feeds, {}, 0.002, cancel, progress});
    const std::string gcode =
        postJobs({{"rough", rough, "turning", 1}, {"thread", threads, "threading", 1}},
                 builtinPost("fanuc-generic-lathe"), "shaft", 2000);
    INFO(gcode);
    CHECK_THAT(gcode, ContainsSubstring("G18"));
    CHECK_THAT(gcode, ContainsSubstring("T0101"));
    CHECK_THAT(gcode, ContainsSubstring("T0303"));
    CHECK_THAT(gcode, ContainsSubstring("G50 S3000"));
    CHECK_THAT(gcode, ContainsSubstring("G96 S200 M03"));
    CHECK_THAT(gcode, ContainsSubstring("G97 S1500 M03")); // threads at constant rpm
    CHECK_THAT(gcode, ContainsSubstring("G32"));
    CHECK_THAT(gcode, ContainsSubstring("F1.5"));
    CHECK_THAT(gcode, ContainsSubstring("F0.2")); // feed per revolution
    CHECK(gcode.find(" Y") == std::string::npos);
    // Diameter programming: the first pass below the 16 mm radius stock runs at radius 14.
    CHECK_THAT(gcode, ContainsSubstring("X28."));
    const BackplotResult plotted =
        backplot(gcode, readingOf(builtinPost("fanuc-generic-lathe"), true));
    CHECK(plotted.toolChanges == std::vector<int>{1, 3});
    CHECK(compareBackplot({rough, threads}, plotted.path, 2e-3, nullptr, false).value_or("") == "");
    // The post API carries the turning data.
    const NcProgram program = lower({{"rough", rough, "turning", 1}}, "shaft", 2000);
    CHECK(runPost(builtinPost("fanuc-generic-lathe"), ncProgramFromJson(toJson(program))) ==
          runPost(builtinPost("fanuc-generic-lathe"), program));
}

TEST_CASE("a left-hand tap on a mill runs the spindle the other way", "[post][tap]") {
    for (const char* id : {"fanuc-generic-mill", "haas-classic-mill"}) {
        CAPTURE(id);
        const std::string gcode = postJobs({leftHandTap()}, builtinPost(id), "lh", 1000);
        CHECK_THAT(gcode, ContainsSubstring("S600 M04"));
        CHECK_THAT(gcode, ContainsSubstring("G74"));
        CHECK_THAT(gcode, !ContainsSubstring("G84"));
        CHECK_THAT(gcode, !ContainsSubstring("M03"));
        const toolpath::Toolpath back = backplot(gcode).path;
        REQUIRE(back.cycles.size() == 1);
        CHECK(back.cycles[0].type == toolpath::CycleType::TapLeft);
    }
    SECTION("a post that does not say it takes one refuses") {
        LowerOptions options;
        options.cycleTypes = {toolpath::CycleType::Tap};
        CHECK_THROWS_WITH(lower({leftHandTap()}, "lh", 1000, options),
                          ContainsSubstring("left-hand tap"));
    }
}

TEST_CASE("peck tapping is G84 or G74 with the peck depth, where the post takes it",
          "[post][tap]") {
    for (const char* id : {"fanuc-generic-mill", "fanuc-generic-mill-4axis"}) {
        CAPTURE(id);
        const PostScript post = builtinPost(id);
        const std::string right = postJobs({peckTap(false)}, post, "peck", 1000);
        INFO(right);
        CHECK_THAT(right, ContainsSubstring("G99 G84 X10. Y10. Z-10. R5. Q4."));
        CHECK_THAT(right, ContainsSubstring("M03"));
        const toolpath::Toolpath back = backplot(right).path;
        REQUIRE(back.cycles.size() == 1);
        CHECK(back.cycles[0].type == toolpath::CycleType::TapPeck);
        CHECK_THAT(back.cycles[0].peck, WithinAbs(4.0, 1e-9));
        const std::string left = postJobs({peckTap(true)}, post, "peck", 1000);
        INFO(left);
        CHECK_THAT(left, ContainsSubstring("G99 G74 X10. Y10. Z-10. R5. Q4."));
        CHECK(backplot(left).path.cycles.at(0).type == toolpath::CycleType::TapLeftPeck);
    }
    // A rigid tap reads back as one.
    const std::string rigid = postJobs({leftHandTap()}, builtinPost("fanuc-generic-mill"), "r", 1);
    CHECK(backplot(rigid).path.cycles.at(0).type == toolpath::CycleType::TapLeft);
    // Plain moves cannot reverse the spindle: a post that does not take it refuses.
    const PostScript& lathe = builtinPost("fanuc-generic-lathe");
    CHECK(std::ranges::find(lathe.manifest().cycles, "tap_peck") == lathe.manifest().cycles.end());
    PostJob onLathe = peckTap(false);
    CHECK_THROWS_WITH(lower({onLathe}, "peck", 1000, lowerOptionsFor(lathe.manifest())),
                      ContainsSubstring("takes no peck tapping cycle"));
    CHECK_THROWS_WITH(lower({peckTap(true)}, "peck", 1000, lowerOptionsFor(lathe.manifest())),
                      ContainsSubstring("takes no left-hand peck tapping cycle"));
}

namespace {

/// A peck or chip break cycle at (10, 10), from R5 down to Z-10 in 4 mm pecks.
PostJob peckHole(toolpath::CycleType type, const std::function<void(toolpath::DrillCycle&)>& set) {
    PostJob job = leftHandTap();
    job.name = "Peck";
    job.path.spindleReverse = false;
    toolpath::DrillCycle& c = job.path.cycles[0];
    c.type = type;
    c.pitch = 0.0;
    c.feedRate = 2.0;
    c.peck = 4.0;
    set(c);
    return job;
}

} // namespace

TEST_CASE("peck options: written where the post declares them, else expanded into moves",
          "[post][cycles]") {
    using toolpath::CycleType;
    const auto reduce = [](toolpath::DrillCycle& c) {
        c.peckReduction = 1.0;
        c.minPeck = 1.5;
    };
    const auto cumulative = [](toolpath::DrillCycle& c) {
        c.cumulativeDepth = 8.0;
    };
    const auto dwell = [](toolpath::DrillCycle& c) {
        c.dwell = 0.5;
    };
    const auto retract = [](toolpath::DrillCycle& c) {
        c.chipBreakRetract = 1.0;
    };
    const auto both = [&](toolpath::DrillCycle& c) {
        reduce(c);
        cumulative(c);
    };
    struct Case {
        const char* name;
        CycleType type;
        std::function<void(toolpath::DrillCycle&)> set;
        const char* haas; ///< What the Haas-style post writes, or nullptr: moves.
    };
    const std::vector<Case> cases{
        {"peck reduction", CycleType::Peck, reduce, "G99 G83 X10. Y10. Z-10. R5. I4. J1. K1.5 P0."},
        {"chip break reduction", CycleType::ChipBreak, reduce,
         "G99 G73 X10. Y10. Z-10. R5. I4. J1. K1.5 P0."},
        {"cumulative depth", CycleType::ChipBreak, cumulative,
         "G99 G73 X10. Y10. Z-10. R5. Q4. K8. P0."},
        {"peck dwell", CycleType::Peck, dwell, "G99 G83 X10. Y10. Z-10. R5. Q4. P0.5"},
        {"reduction with a cumulative depth", CycleType::ChipBreak, both, nullptr},
        {"chip break retract", CycleType::ChipBreak, retract, nullptr},
    };
    for (const Case& k : cases) {
        CAPTURE(k.name);
        const PostJob job = peckHole(k.type, k.set);
        // The generic Fanuc post declares none: always moves, never the cycle.
        const std::string fanuc = postJobs({job}, builtinPost("fanuc-generic-mill"), "p", 1000);
        INFO(fanuc);
        CHECK_THAT(fanuc, !ContainsSubstring("G83"));
        CHECK_THAT(fanuc, !ContainsSubstring("G73"));
        CHECK(
            compareBackplot({job.path}, backplot(fanuc).path, 2e-3, nullptr, false).value_or("") ==
            "");
        const std::string haas = postJobs({job}, builtinPost("haas-classic-mill"), "p", 1000);
        INFO(haas);
        if (k.haas) {
            CHECK_THAT(haas, ContainsSubstring(k.haas));
        } else {
            CHECK_THAT(haas, !ContainsSubstring("G73"));
        }
        // Read back, the program goes where the simulation goes.
        CHECK(compareBackplot({job.path},
                              backplot(haas, readingOf(builtinPost("haas-classic-mill"))).path,
                              2e-3, nullptr, false)
                  .value_or("") == "");
    }
    // Without the options both write the plain cycle, as before.
    const PostJob plain = peckHole(CycleType::ChipBreak, [](toolpath::DrillCycle&) {});
    CHECK_THAT(postJobs({plain}, builtinPost("fanuc-generic-mill"), "p", 1000),
               ContainsSubstring("G99 G73 X10. Y10. Z-10. R5. Q4. F"));
    CHECK_THAT(postJobs({plain}, builtinPost("haas-classic-mill"), "p", 1000),
               ContainsSubstring("G99 G73 X10. Y10. Z-10. R5. Q4. P0. F"));
}

TEST_CASE("boring cycles: G89 and G86 where the post takes them, else moves", "[post][cycles]") {
    using toolpath::CycleType;
    const auto boring = [](CycleType type) {
        return peckHole(type, [](toolpath::DrillCycle& c) {
            c.peck = 0.0;
            c.dwell = 0.5;
            c.shift = Vec2(-0.2, 0.0);
            c.orient = degToRad(30.0);
        });
    };
    const PostJob dwell = boring(CycleType::BoreDwell);
    const PostJob stop = boring(CycleType::BoreStop);
    const std::string fanuc = postJobs({dwell}, builtinPost("fanuc-generic-mill"), "b", 1000);
    INFO(fanuc);
    CHECK_THAT(fanuc, ContainsSubstring("G99 G89 X10. Y10. Z-10. R5. P500 F"));
    const std::string haas = postJobs({dwell}, builtinPost("haas-classic-mill"), "b", 1000);
    INFO(haas);
    CHECK_THAT(haas, ContainsSubstring("G99 G89 X10. Y10. Z-10. R5. P0.5 F"));
    for (const char* id : {"fanuc-generic-mill", "haas-classic-mill"}) {
        CAPTURE(id);
        const std::string text = postJobs({stop}, builtinPost(id), "b", 1000);
        INFO(text);
        CHECK_THAT(text, ContainsSubstring("G99 G86 X10. Y10. Z-10. R5. F"));
        CHECK_THAT(text, !ContainsSubstring(" P"));
        for (const PostJob& job : {dwell, stop}) {
            const std::string g = postJobs({job}, builtinPost(id), "b", 1000);
            CHECK(compareBackplot({job.path}, backplot(g, readingOf(builtinPost(id))).path, 2e-3,
                                  nullptr, false)
                      .value_or("") == "");
        }
    }
    SECTION("a post that does not take them gets moves: the spindle stops, then starts again") {
        LowerOptions options;
        options.cycleTypes = {CycleType::Drill};
        const NcProgram program = lower({stop}, "b", 1000, options);
        std::vector<double> spindle;
        for (const NcInstr& i : program.instrs) {
            if (i.op == NcOp::Spindle) {
                spindle.push_back(i.spindle);
            }
            CHECK(i.op != NcOp::Cycle);
        }
        CHECK(spindle == std::vector<double>{10.0, 0.0, 10.0, 0.0}); // and off at the end
    }
    SECTION("fine boring is moves on the built-in posts: M19 at its angle, shifted, out") {
        const PostJob fine = boring(CycleType::FineBore);
        for (const char* id : {"fanuc-generic-mill", "haas-classic-mill"}) {
            CAPTURE(id);
            const std::string text = postJobs({fine}, builtinPost(id), "b", 1000);
            INFO(text);
            CHECK_THAT(text, !ContainsSubstring("G76"));
            CHECK_THAT(text, ContainsSubstring("M19 R30."));
            CHECK_THAT(text, ContainsSubstring("X9.8"));
            CHECK(compareBackplot({fine.path}, backplot(text, readingOf(builtinPost(id))).path,
                                  2e-3, nullptr, false)
                      .value_or("") == "");
        }
        // A post that declares it writes G76 with Q, the shift.
        const PostScript takes = millWith("", R"(cycles: ["fine_bore"],)");
        const std::string text = postJobs({fine}, takes, "b", 1000);
        INFO(text);
        CHECK_THAT(text, ContainsSubstring("G99 G76 X10. Y10. Z-10. R5. Q0.2 P500 F"));
    }
}

TEST_CASE("Haas peck tapping repeats G84 or G74 a peck deeper, with Setting 133 on",
          "[post][tap]") {
    const PostScript& haas = builtinPost("haas-classic-mill");
    CancelToken cancel;
    const auto program = [&](bool left) {
        return lower({peckTap(left)}, "peck", 1000, lowerOptionsFor(haas.manifest()));
    };
    // The control taps a hole again only with Setting 133 on, which the option says.
    CHECK_THROWS_WITH(haas.run(program(false), haas.optionValues({}), cancel),
                      ContainsSubstring("Setting 133"));
    const Json on{{"repeatRigidTap", true}};
    for (const bool left : {false, true}) {
        CAPTURE(left);
        const std::string text = haas.run(program(left), haas.optionValues(on), cancel).text;
        INFO(text);
        const std::string code = left ? "G74" : "G84";
        // R5 down to Z-10 in 4 mm pecks from R: Z1, Z-3, Z-7, then the bottom.
        CHECK_THAT(text, ContainsSubstring("G99 " + code + " X10. Y10. Z1. R5. F"));
        CHECK_THAT(text, ContainsSubstring("\nX10. Y10. Z-3.\n"));
        CHECK_THAT(text, ContainsSubstring("\nX10. Y10. Z-7.\n"));
        CHECK_THAT(text, ContainsSubstring("\nX10. Y10. Z-10.\n"));
        CHECK_THAT(text, !ContainsSubstring("Q"));
        // Read back, the taps go where the simulation's pecks go.
        const toolpath::Toolpath back = backplot(text, readingOf(haas)).path;
        const std::vector<double> depths{1.0, -3.0, -7.0, -10.0};
        REQUIRE(back.cycles.size() == depths.size());
        for (std::size_t k = 0; k < depths.size(); ++k) {
            CHECK_THAT(back.cycles[k].bottomZ, WithinAbs(depths[k], 1e-9));
            CHECK_THAT(back.cycles[k].retractZ, WithinAbs(5.0, 1e-9));
        }
    }
}

namespace {

/// One tap at (10, 10) of `diameter` and `pitch` [mm] at a surface speed [m/min], fed at the
/// speed times the pitch from the unrounded rpm, as strategies::tappingFeed gives it.
PostJob tapAt(double diameter, double pitch, double metresPerMinute,
              toolpath::CycleType type = toolpath::CycleType::Tap) {
    PostJob job = leftHandTap();
    job.name = "Tap";
    const bool left =
        type == toolpath::CycleType::TapLeft || type == toolpath::CycleType::TapLeftPeck;
    job.path.spindleReverse = left;
    job.path.spindleSpeed = metresPerMinute * 1000.0 / (std::numbers::pi * diameter) / 60.0;
    toolpath::DrillCycle& c = job.path.cycles[0];
    c.type = type;
    c.pitch = pitch;
    c.feedRate = job.path.spindleSpeed * pitch;
    if (type == toolpath::CycleType::TapPeck || type == toolpath::CycleType::TapLeftPeck) {
        c.peck = 4.0;
    }
    return job;
}

/// The number after `letter` in the first block holding `code` (from `from` on).
double wordIn(const std::string& gcode, const std::string& code, char letter,
              std::size_t from = 0) {
    const auto at = gcode.find(code, from);
    REQUIRE(at != std::string::npos);
    const auto start = gcode.rfind('\n', at) + 1;
    const std::string block = gcode.substr(start, gcode.find('\n', at) - start);
    INFO(block);
    const auto w = block.find(std::string(" ") + letter);
    REQUIRE(w != std::string::npos);
    return std::stod(block.substr(w + 2));
}

/// The S word of the program's spindle start.
double spindleWord(const std::string& gcode) {
    const auto m = gcode.find(" M03") != std::string::npos ? gcode.find(" M03") : gcode.find(" M3");
    REQUIRE(m != std::string::npos);
    const auto s = gcode.rfind('S', m);
    REQUIRE(s != std::string::npos);
    return std::stod(gcode.substr(s + 1));
}

std::string tapProgram(const PostScript& post, const PostJob& job, const Json& options = {}) {
    CancelToken cancel;
    return post
        .run(lower({job}, "tap", 1000, lowerOptionsFor(post.manifest())),
             post.optionValues(options.is_null() ? Json::object() : options), cancel)
        .text;
}

const PostScript& exampleVmc() {
    static const PostScript post = [] {
        CancelToken cancel;
        const auto file =
            std::filesystem::path(OCAM_SOURCE_DIR) / "examples" / "posts" / "example-vmc.js";
        return PostScript::load(readFileBytes(file), "example-vmc.js", cancel);
    }();
    return post;
}

} // namespace

TEST_CASE("a tap's F over S is its pitch: M10 x 1.5 at 10.01 m/min (#396)",
          "[post][tap][tap-feed]") {
    // 318.63 rpm: S319, and the toolpath's 477.94 mm/min would round to F478 (1.4984 mm/rev).
    const PostJob job = tapAt(10.0, 1.5, 10.01);
    const std::string gcode = tapProgram(builtinPost("fanuc-generic-mill"), job);
    INFO(gcode);
    CHECK_THAT(gcode, ContainsSubstring("S319 M03"));
    CHECK_THAT(gcode, ContainsSubstring("G99 G84 X10. Y10. Z-10. R5. F478.5\n"));
    CHECK(wordIn(gcode, "G84", 'F') / spindleWord(gcode) == 1.5);
    // The verification takes the tap's F as the post writes it.
    CHECK(compareBackplot({job.path}, backplot(gcode).path, 2e-3).value_or("") == "");
}

TEST_CASE("a tap's F over S is its pitch: M30 x 3.5 at 5 m/min on CNC12 (#396)",
          "[post][tap][tap-feed]") {
    // 53.05 rpm: S53, and the toolpath's 185.68 mm/min would round to F186 (3.509 mm/rev).
    const PostJob job = tapAt(30.0, 3.5, 5.0);
    const PostScript& centroid = builtinPost("centroid-cnc12-mill");
    for (const bool rigid : {false, true}) {
        CAPTURE(rigid);
        const std::string gcode = tapProgram(centroid, job, {{"rigidTapping", rigid}});
        INFO(gcode);
        CHECK(spindleWord(gcode) == 53.0);
        CHECK(wordIn(gcode, "G84", 'F') == 185.5);
        CHECK(wordIn(gcode, "G84", 'F') / spindleWord(gcode) == 3.5);
    }
}

TEST_CASE("every built-in mill post writes a tap's F as S times the pitch (#396)",
          "[post][tap][tap-feed]") {
    struct Case {
        const PostScript* post;
        Json options;
        toolpath::CycleType type;
        bool inch;
    };
    using toolpath::CycleType;
    const Json haasPeck{{"repeatRigidTap", true}};
    const std::vector<Case> cases{
        {&builtinPost("fanuc-generic-mill"), {}, CycleType::TapLeft, false},
        {&builtinPost("fanuc-generic-mill"), {}, CycleType::TapPeck, false},
        {&builtinPost("fanuc-generic-mill-4axis"), {}, CycleType::TapLeftPeck, false},
        {&builtinPost("haas-classic-mill"), {}, CycleType::Tap, false},
        {&builtinPost("haas-classic-mill"), {{"units", "inch"}}, CycleType::Tap, true},
        {&builtinPost("haas-classic-mill"), haasPeck, CycleType::TapPeck, false},
        {&builtinPost("haas-classic-mill"),
         {{"repeatRigidTap", true}, {"units", "inch"}},
         CycleType::TapLeftPeck,
         true},
        {&builtinPost("centroid-cnc12-mill"), {{"units", "inch"}}, CycleType::TapLeft, true},
        {&exampleVmc(), {}, CycleType::Tap, false},
    };
    for (const Case& c : cases) {
        CAPTURE(c.post->manifest().id, c.options.dump(), toolpath::toString(c.type));
        // M8 x 1.25 at 7.3 m/min: 290.46 rpm, S290.
        const PostJob job = tapAt(8.0, 1.25, 7.3, c.type);
        const std::string gcode = tapProgram(*c.post, job, c.options);
        INFO(gcode);
        const std::string code =
            c.type == CycleType::TapLeft || c.type == CycleType::TapLeftPeck ? "G74" : "G84";
        const auto m = gcode.find(code == "G74" ? " M04" : " M03");
        const auto m3 = gcode.find(code == "G74" ? " M4\n" : " M3\n");
        const auto start = m != std::string::npos ? m : m3;
        REQUIRE(start != std::string::npos);
        const double s = std::stod(gcode.substr(gcode.rfind('S', start) + 1));
        CHECK(s == 290.0);
        const double f = wordIn(gcode, code, 'F');
        if (c.inch) {
            // 1.25 mm is 0.04921... in: F to 4 decimals, 14.2717 in/min.
            CHECK(f == 14.2717);
            CHECK_THAT(f / s, WithinAbs(1.25 / 25.4, 0.5e-4 / s));
        } else {
            CHECK(f == 362.5);
            CHECK(f / s == 1.25);
        }
    }
}

TEST_CASE("every built-in mill post goes from hole to hole at the clearance height",
          "[post][cycles][clearance]") {
    using toolpath::CycleType;
    // Three holes in pocket floors 10 mm below the part's top: R plane Z-8, clearance Z15.
    const std::vector<strategies::HoleTarget> holes{{{10, 10}, -10.0, 12.0, false, 8.5},
                                                    {{40, 10}, -10.0, 12.0, false, 8.5},
                                                    {{40, 35}, -10.0, 12.0, false, 8.5}};
    CancelToken cancel;
    NullProgress progress;
    strategies::Feeds feeds;
    feeds.cut = feeds.plunge = feeds.lead = 10.0;
    feeds.spindle = 20.0;
    const strategies::Heights heights{15.0, 5.0, 1.0};
    std::vector<const PostScript*> posts{&exampleVmc()};
    for (const std::string& id : builtinPostIds()) {
        if (id.find("mill") != std::string::npos) {
            posts.push_back(&builtinPost(id));
        }
    }
    REQUIRE(posts.size() >= 6);
    for (const PostScript* post : posts) {
        for (const CycleType type : {CycleType::Drill, CycleType::Dwell, CycleType::Peck,
                                     CycleType::ChipBreak, CycleType::Bore, CycleType::BoreDwell,
                                     CycleType::BoreStop, CycleType::FineBore, CycleType::Tap}) {
            CAPTURE(post->manifest().id, toolpath::toString(type));
            const auto& cycles = post->manifest().cycles;
            if (type == CycleType::Tap &&
                std::ranges::find(cycles, std::string("tap")) == cycles.end()) {
                continue; // refused: tapping has no moves of its own
            }
            if (type == CycleType::FineBore && (post->manifest().id == "centroid-cnc12-mill" ||
                                                post->manifest().id == "masso-g3-mill")) {
                continue; // refused: these controls have no code for the spindle's angle
            }
            tooling::Tool tool = tooling::makeDrill(1, 8.5, degToRad(118.0), 60.0, 100.0);
            if (type == CycleType::Tap) {
                tool = tooling::makeDefaultTool(tooling::ToolType::Tap, 1, 10.0);
                tool.mill.threadPitch = 1.5;
            }
            strategies::DrillParams p;
            p.cycle = type;
            p.peckDepth = 4.0;
            p.dwell = 0.2;
            p.shift = 0.5;
            PostJob job;
            job.name = "Holes";
            job.path = strategies::drill(holes, p, {tool, feeds, heights, 0.002, cancel, progress});
            const std::string gcode = postJobs({job}, *post, "holes", 1000);
            INFO(gcode);
            const toolpath::Toolpath read = post::backplot(gcode, readingOf(*post)).path;
            CHECK(compareBackplot({job.path}, read, 2e-3).value_or("") == "");
            // Read back as the control runs it: no sideways move longer than the bar's shift
            // below the clearance height.
            Vec3 at = read.start;
            int across = 0;
            for (const toolpath::Move& m : toolpath::expandCycles(read).moves) {
                if ((m.end - at).head<2>().norm() > 5.0 && at.x() > 5.0) {
                    CHECK_THAT(at.z(), WithinAbs(15.0, 1e-3));
                    CHECK_THAT(m.end.z(), WithinAbs(15.0, 1e-3));
                    ++across;
                }
                at = m.end;
            }
            CHECK(across == 2);
        }
    }
}
