// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "RunPost.hpp"

#include <ocam/machine/Kinematics.hpp>
#include <ocam/post/Post.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <sstream>

using namespace ocam;
using namespace ocam::post;
using namespace ocam::post::testing;
using Catch::Matchers::ContainsSubstring;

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

/// A groove wound around a cylinder of radius 20 about X: radial tool axis, one and a half
/// turns while moving 30 mm along X.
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

/// A ball tool rolling around a hemisphere of radius 25 with the axis tilted 20 degrees more
/// than the surface normal.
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
        const Vec3 centre = 28.0 * n; // ball radius 3 on a sphere of radius 25
        return std::pair{Vec3(centre - 3.0 * axis), axis};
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

TEST_CASE("4-axis program with machine positions and inverse-time feeds", "[post][multiaxis]") {
    const machine::Machine& m4 = machine::genericMill4A();
    machine::SolveOptions opt;
    opt.tcp = false;
    const toolpath::Toolpath cl = wrappedGroove();
    const machine::SolveResult solved = machine::solve(m4, cl, Transform3::Identity(), opt);
    REQUIRE(solved.ok());
    REQUIRE(solved.rotary);
    PostJob job{"wrap", solved.path, "ball 6", 1, std::nullopt, "", solved.rotary};
    const PostScript& cfg = builtinPost("fanuc-generic-mill-4axis");
    CHECK_FALSE(cfg.manifest().tcp);
    const std::string gcode = postJobs({job}, cfg, "wrap", 4000);
    INFO(gcode.substr(0, 2000));
    CHECK_THAT(gcode, ContainsSubstring("G93"));
    CHECK_THAT(gcode, ContainsSubstring("A540."));
    CHECK_THAT(gcode, ContainsSubstring("G43 H3"));
    CHECK(gcode.find("G43.4") == std::string::npos);
    // Machine positions stay on top of the cylinder: Z is the radius.
    CHECK_THAT(gcode, ContainsSubstring("Z18."));

    machine::IndexAngles home;
    BackplotOptions bo = readingOf(mill());
    bo.machine = &m4;
    const BackplotResult plotted = backplot(gcode, bo);
    double dev = 0.0;
    CHECK(compareBackplot({solved.path}, plotted.path, 2e-3, &dev).value_or("") == "");
    CHECK(dev < 2e-3);

    // A feed move the program gives no feed is not one rounded away.
    toolpath::Toolpath unfed = plotted.path;
    const auto fed = std::ranges::find_if(unfed.moves, [](const toolpath::Move& m) {
        return m.kind == toolpath::MoveKind::Linear && m.feedRate > 0.0;
    });
    REQUIRE(fed != unfed.moves.end());
    fed->feedRate = 0.0;
    CHECK_THAT(compareBackplot({solved.path}, unfed, 2e-3).value_or(""),
               ContainsSubstring("program has 0.0"));

    // A 3-axis job afterwards turns the table back to zero after homing Z.
    toolpath::Toolpath flat;
    flat.toolNumber = 3;
    flat.spindleSpeed = cl.spindleSpeed;
    flat.start = Vec3(0, 0, 30);
    flat.moves.push_back(move(toolpath::MoveKind::Rapid, Vec3(10, 0, 22), Vec3::UnitZ(), 0));
    flat.moves.push_back(move(toolpath::MoveKind::Linear, Vec3(10, 0, 19), Vec3::UnitZ(), 5));
    PostJob after{"flat", flat, "ball 6", 1, home, "A"};
    const std::string two = postJobs({job, after}, cfg, "two", 4001);
    const auto zero = two.rfind("A0.");
    REQUIRE(zero != std::string::npos);
    CHECK(two.rfind("G91 G28 Z0.", zero) != std::string::npos);
    CHECK(two.find("G94", two.rfind("G93")) != std::string::npos);
}

TEST_CASE("verify takes inverse-time moves that only turn the part", "[post][multiaxis][verify]") {
    // The tool's tip next to the rotary axis while A turns 2 degrees a move: each move is shorter
    // than the program's rounding, so no feed along it can be read back from the positions.
    toolpath::Toolpath tp;
    tp.toolNumber = 3;
    tp.spindleSpeed = 8000.0 / 60.0;
    tp.start = Vec3(10, 0, 30);
    const double r = 0.05;
    auto at = [&](double ang) {
        return std::pair{Vec3(10, r * std::sin(ang), r * std::cos(ang)),
                         Vec3(0, std::sin(ang), std::cos(ang))};
    };
    auto [p0, u0] = at(0);
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, p0 + 20.0 * u0, u0, 0));
    tp.moves.push_back(move(toolpath::MoveKind::Linear, p0, u0, 5.0));
    for (int k = 1; k <= 45; ++k) {
        auto [p, u] = at(degToRad(2.0 * k));
        tp.moves.push_back(move(toolpath::MoveKind::Linear, p, u, 10.0));
    }
    auto [p1, u1] = at(degToRad(90.0));
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, p1 + 20.0 * u1, u1, 0));
    const machine::Machine& m4 = machine::genericMill4A();
    machine::SolveOptions opt;
    opt.tcp = false;
    const machine::SolveResult solved = machine::solve(m4, tp, Transform3::Identity(), opt);
    REQUIRE(solved.ok());
    PostJob job{"turn", solved.path, "mill 6", 1, std::nullopt, "", solved.rotary};
    const std::string gcode =
        postJobs({job}, builtinPost("fanuc-generic-mill-4axis"), "turn", 4002);
    BackplotOptions bo = readingOf(mill());
    bo.machine = &m4;
    const BackplotResult plotted = backplot(gcode, bo);
    CHECK(compareBackplot({solved.path}, plotted.path, 2e-3).value_or("") == "");
}

TEST_CASE("5-axis program with tool centre point control", "[post][multiaxis]") {
    const machine::Machine& m5 = machine::genericMill5TableAC();
    const toolpath::Toolpath cl = tiltedRing();
    const machine::SolveResult solved =
        machine::solve(m5, cl, Transform3::Identity(), machine::SolveOptions{});
    REQUIRE(solved.ok());
    REQUIRE(solved.rotary);
    CHECK(solved.rotary->axes == "AC");
    PostJob job{"ring", solved.path, "ball 6", 1, std::nullopt, "", solved.rotary};
    const NcProgram program = lower({job}, "ring", 5000);
    const std::string gcode = runPost(mill(), program);
    INFO(gcode.substr(0, 2000));
    CHECK_THAT(gcode, ContainsSubstring("G43.4 H5"));
    CHECK_THAT(gcode, ContainsSubstring("G49"));
    CHECK(gcode.find("G93") == std::string::npos);
    // The tool axis is 60 degrees from vertical: A tilts by 60 degrees.
    CHECK((gcode.find("A60.") != std::string::npos || gcode.find("A-60.") != std::string::npos));
    // C turns continuously through a full revolution.
    const auto c = gcode.rfind(" C");
    REQUIRE(c != std::string::npos);

    BackplotOptions bo = readingOf(mill());
    bo.machine = &m5;
    double dev = 0.0;
    CHECK(compareBackplot({solved.path}, backplot(gcode, bo).path, 2e-3, &dev).value_or("") == "");
    CHECK(dev < 2e-3);

    // The post API carries the rotary positions and the TCP flag.
    const NcProgram back = ncProgramFromJson(Json::parse(dumpJson(toJson(program))));
    CHECK(runPost(mill(), back) == gcode);

    // A wrong axis is caught by the verification.
    toolpath::Toolpath tampered = solved.path;
    tampered.moves[10].axis = Vec3(0, 0, 1);
    CHECK(compareBackplot({tampered}, backplot(gcode, bo).path, 2e-3).has_value());
}

TEST_CASE("Haas-style post: simultaneous 4- and 5-axis without tool centre point control",
          "[post][multiaxis][haas]") {
    const PostScript& haas = builtinPost("haas-classic-mill");
    machine::SolveOptions opt;
    opt.tcp = false;
    for (const bool fiveAxis : {false, true}) {
        CAPTURE(fiveAxis);
        const machine::Machine& m =
            fiveAxis ? machine::genericMill5TableAC() : machine::genericMill4A();
        const machine::SolveResult solved = machine::solve(
            m, fiveAxis ? tiltedRing() : wrappedGroove(), Transform3::Identity(), opt);
        REQUIRE(solved.ok());
        REQUIRE(solved.rotary);
        PostJob job{"wound", solved.path, "ball 6", 1, std::nullopt, "", solved.rotary};
        job.tool = NcTool{solved.path.toolNumber, "ball 6"};
        job.tool->gaugeLength = 50.0;
        NcProgram program = lower({job}, "wound", 1000, lowerOptionsFor(haas.manifest()));
        program.machine = ncMachine(m);
        CancelToken cancel;
        const std::string gcode = haas.run(program, haas.optionValues({}), cancel).text;
        INFO(gcode.substr(0, 2500));
        CHECK(gcode.find("G43.4") == std::string::npos);
        // The program says which tool length its positions are for.
        CHECK_THAT(gcode, ContainsSubstring("(NO TCP: VALID ONLY FOR T"));
        CHECK_THAT(gcode, ContainsSubstring(" GAUGE LENGTH 50. MM)"));
        // The brakes are released just before the first G93 move and engaged after the toolpath.
        const std::string release = fiveAxis ? "\nM11\nM13\n" : "\nM11\n";
        const std::string engage = fiveAxis ? "\nM10\nM12\n" : "\nM10\n";
        const auto m11 = gcode.find(release);
        const auto g93 = gcode.find("G93");
        REQUIRE(m11 != std::string::npos);
        REQUIRE(g93 != std::string::npos);
        CHECK(gcode.find('\n', m11 + release.size()) > g93); // the next block starts G93
        const auto m10 = gcode.find(engage, g93);
        REQUIRE(m10 != std::string::npos);
        // Inside: every block a G1 feed move with its own F, no rapids.
        std::istringstream lines(gcode.substr(m11 + release.size(), m10 - m11 - release.size()));
        int blocks = 0;
        for (std::string line; std::getline(lines, line);) {
            CAPTURE(line);
            CHECK(line.find("G0 ") == std::string::npos);
            CHECK(line.find(" F") != std::string::npos);
            ++blocks;
        }
        CHECK(blocks >= 120);
        BackplotOptions bo = readingOf(haas);
        bo.machine = &m;
        const BackplotResult plotted = backplot(gcode, bo);
        CHECK(plotted.warnings.empty());
        double dev = 0.0;
        CHECK(compareBackplot({solved.path}, plotted.path, 2e-3, &dev).value_or("") == "");
        CHECK(dev < 2e-3);
    }
}

namespace {

/// `path` solved on `m` without tool centre point control and posted with the Haas-style post.
struct HaasPosted {
    toolpath::Toolpath path; ///< In the machine's axes.
    std::string gcode;
    std::vector<std::string> warnings;
    std::vector<std::string> lines; ///< From the G93 on, to the brakes.
};

HaasPosted haasPosted(const machine::Machine& m, const toolpath::Toolpath& path,
                      const Json& options = Json::object()) {
    const PostScript& haas = builtinPost("haas-classic-mill");
    machine::SolveOptions opt;
    opt.tcp = false;
    const machine::SolveResult solved = machine::solve(m, path, Transform3::Identity(), opt);
    REQUIRE(solved.ok());
    PostJob job{"wound", solved.path, "ball 6", 1, std::nullopt, "", solved.rotary};
    NcProgram program = lower({job}, "wound", 1000, lowerOptionsFor(haas.manifest()));
    program.machine = ncMachine(m);
    CancelToken cancel;
    PostResult result = haas.run(program, haas.optionValues(options), cancel);
    HaasPosted posted{solved.path, std::move(result.text), std::move(result.warnings), {}};
    std::istringstream lines(posted.gcode.substr(posted.gcode.find("G93")));
    for (std::string line; std::getline(lines, line) && line != "M10";) {
        posted.lines.push_back(line);
    }
    return posted;
}

/// The program's F [1/min] on `line`.
double feedOf(const std::string& line) {
    return std::stod(line.substr(line.find('F') + 1));
}

/// How the program differs from the toolpath, "" when it does not.
std::string difference(const HaasPosted& posted, const machine::Machine& m) {
    BackplotOptions bo = readingOf(builtinPost("haas-classic-mill"));
    bo.machine = &m;
    const BackplotResult plotted = backplot(posted.gcode, bo);
    return compareBackplot({posted.path}, plotted, &m, defaultVerifyTolerance(plotted))
        .value_or("");
}

/// The wound groove, then back over the part to its start for the next pass: the lift ends 30
/// from the axis, `pieces` rapids turn the part back one and a half turns, and it comes down.
toolpath::Toolpath returningGroove(int pieces) {
    toolpath::Toolpath tp = wrappedGroove();
    for (int k = pieces - 1; k >= 0; --k) {
        const double t = static_cast<double>(k) / pieces;
        const double angle = 3.0 * kPi * t;
        const Vec3 u(0, std::sin(angle), std::cos(angle));
        tp.moves.push_back(move(toolpath::MoveKind::Rapid, Vec3(30.0 * t, 0, 0) + 30.0 * u, u, 0));
    }
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, Vec3(0, 0, 25), Vec3::UnitZ(), 0));
    return tp;
}

} // namespace

TEST_CASE("Haas-style post: a return in many pieces on one line is one move",
          "[post][multiaxis][haas]") {
    const machine::Machine& m = machine::genericMill4A();
    const HaasPosted posted = haasPosted(m, returningGroove(270));
    INFO(posted.gcode);
    // The lift, the way back and the way down, each on its own, in that order.
    REQUIRE(posted.lines.size() > 3);
    const auto last = posted.lines.end();
    CHECK((last - 3)->starts_with("Z30. F"));
    CHECK((last - 2)->starts_with("X0. A0. F"));
    CHECK((last - 1)->starts_with("Z25. F"));
    // The cut before them is as it was.
    CHECK((last - 4)->starts_with("X30. A540. F"));
    // F: the feed over the length of the tip's path, the lift's 12 mm. The default feed is above
    // this machine's max feed, 10000...
    CHECK_THAT(feedOf(*(last - 3)), Catch::Matchers::WithinAbs(10000.0 / 12.0, 1e-3));
    CHECK(difference(posted, m) == "");

    // The feed is the user's, in mm/min in an inch program too.
    const HaasPosted slow =
        haasPosted(m, returningGroove(270), {{"positioningFeed", 1200}, {"units", "inch"}});
    CHECK_THAT(feedOf(*(slow.lines.end() - 3)), Catch::Matchers::WithinAbs(100.0, 1e-3));
    // ... and of the way back a helix 30 mm long, one and a half turns at 30 mm.
    const double helix = std::hypot(30.0, 3.0 * kPi * 30.0);
    CHECK_THAT(feedOf(*(slow.lines.end() - 2)), Catch::Matchers::WithinRel(1200.0 / helix, 1e-3));
    CHECK(difference(slow, m) == "");
}

TEST_CASE("Haas-style post: returns are no faster than the machine's axes",
          "[post][multiaxis][haas]") {
    machine::Machine m = machine::genericMill4A();
    const std::string slowed = "Returns are slowed to A's max rate, 300 deg/s";
    // The way back at 10000 mm/min would turn A by 540 degrees in 1.71 s: at 300 deg/s it is 1.8.
    const HaasPosted posted = haasPosted(m, returningGroove(270));
    CHECK_THAT(feedOf(*(posted.lines.end() - 2)), Catch::Matchers::WithinAbs(60.0 / 1.8, 1e-3));
    // Said once, and nothing of the feed: the default is not a number the user set.
    CHECK(posted.warnings == std::vector<std::string>{slowed});

    // Slow enough, nothing is said.
    CHECK(haasPosted(m, returningGroove(270), {{"positioningFeed", 1200}}).warnings.empty());

    // A feed above the max feed is the max feed, and that is said.
    const HaasPosted fast = haasPosted(m, returningGroove(270), {{"positioningFeed", 20000}});
    CHECK(fast.lines == posted.lines);
    CHECK(fast.warnings ==
          std::vector<std::string>{
              "Positioning feed set back to the machine's max feed, 10000 mm/min", slowed});

    // An axis without a max rate does not limit them.
    for (machine::Axis& axis : m.axes) {
        axis.maxRate = 0.0;
    }
    const HaasPosted free = haasPosted(m, returningGroove(270));
    const double helix = std::hypot(30.0, 3.0 * kPi * 30.0);
    CHECK_THAT(feedOf(*(free.lines.end() - 2)), Catch::Matchers::WithinRel(10000.0 / helix, 1e-3));
    CHECK(free.warnings.empty());

    // A linear axis has a max rate too: X's 30 mm at 600 mm/min take longer than all the rest.
    m.axes.at(0).maxRate = 10.0;
    REQUIRE(m.axes.at(0).name == "X");
    const HaasPosted slowX = haasPosted(m, returningGroove(270));
    CHECK_THAT(feedOf(*(slowX.lines.end() - 2)), Catch::Matchers::WithinAbs(20.0, 1e-3));
    CHECK(slowX.warnings ==
          std::vector<std::string>{"Returns are slowed to X's max rate, 600 mm/min"});
    CHECK(feedOf(*(slowX.lines.end() - 3)) == feedOf(*(free.lines.end() - 3))); // the lift: Z only

    // The cuts are the same whatever the limits.
    const auto cuts = [](const HaasPosted& p) {
        return std::vector<std::string>(p.lines.begin(), p.lines.end() - 3);
    };
    CHECK(cuts(free) == cuts(posted));
    CHECK(cuts(slowX) == cuts(posted));
}

TEST_CASE("verify: rapids joined into one move are on its line", "[post][multiaxis][haas]") {
    const machine::Machine& m = machine::genericMill4A();
    HaasPosted posted = haasPosted(m, returningGroove(270));
    REQUIRE(difference(posted, m) == "");
    auto& moves = posted.path.moves;
    const std::size_t middle = moves.size() - 100;
    REQUIRE(moves[middle].kind == toolpath::MoveKind::Rapid);
    // One of them away from it: in a linear axis, then with the part turned otherwise.
    const toolpath::Move was = moves[middle];
    moves[middle].end.z() += 0.01;
    CHECK(difference(posted, m) != "");
    moves[middle] = was;
    moves[middle].axis = moves[middle - 1].axis;
    CHECK(difference(posted, m) != "");
    moves[middle] = was;
    // A cut is never one of them.
    moves[middle].kind = toolpath::MoveKind::Linear;
    moves[middle].feedRate = 10.0;
    CHECK(difference(posted, m) != "");
}

TEST_CASE("verify: a joined move that cuts a corner is refused", "[post][multiaxis][haas]") {
    const machine::Machine& m = machine::genericMill4A();
    const HaasPosted posted = haasPosted(m, returningGroove(270));
    REQUIRE(difference(posted, m) == "");
    REQUIRE(posted.lines.size() > 3);
    // The lift, the way back and the way down.
    const std::string& up = *(posted.lines.end() - 3);
    const std::string& back = *(posted.lines.end() - 2);
    const std::string& down = *(posted.lines.end() - 1);
    const std::string three = up + "\n" + back + "\n" + down + "\n";
    const auto at = posted.gcode.find(three);
    REQUIRE(at != std::string::npos);
    // The same program with other moves in their place.
    const auto with = [&](const std::string& moves) {
        HaasPosted changed = posted;
        changed.gcode.replace(at, three.size(), moves);
        return difference(changed, m);
    };
    CHECK(with(three) == "");
    CHECK(with("X0. A0. Z30. F100.\n" + down + "\n") != "");     // the lift and the way back
    CHECK(with(up + "\nX0. A0. Z25. F100.\n") != "");            // the way back and the way down
    CHECK(with("X0. A0. Z25. F100.\n") != "");                   // all three
    CHECK(with(up + "\nX0. A360. F100.\n" + down + "\n") != ""); // a turn short
}

TEST_CASE("verify: an arc in place of joined rapids is refused", "[post][multiaxis][haas]") {
    const machine::Machine& m = machine::genericMill4A();
    toolpath::Toolpath tp = wrappedGroove();
    const Vec3 u = tp.moves.back().axis;
    for (const double x : {30.0, 35.0, 40.0}) { // the lift, then along X without a turn
        tp.moves.push_back(move(toolpath::MoveKind::Rapid, Vec3(x, 0, 0) + 30.0 * u, u, 0));
    }
    HaasPosted posted = haasPosted(m, tp);
    REQUIRE(difference(posted, m) == "");
    const std::string along = posted.lines.back();
    REQUIRE(along.starts_with("X40. F"));
    // The same ends, but round a half circle.
    posted.gcode.replace(posted.gcode.find(along), along.size(), "G94 G2 X40. Y0. I5. J0. F100.");
    CHECK(difference(posted, m) != "");
}

TEST_CASE("Haas-style post: positioning moves on a 5-axis trunnion", "[post][multiaxis][haas]") {
    const machine::Machine& m = machine::genericMill5TableAC();
    const auto at = [](double polar, double azimuth) {
        return Vec3(std::sin(polar) * std::cos(azimuth), std::sin(polar) * std::sin(azimuth),
                    std::cos(polar));
    };
    const double polar = degToRad(40.0);
    toolpath::Toolpath tp;
    tp.toolNumber = 5;
    tp.spindleSpeed = 200.0;
    tp.start = 60.0 * at(polar, 0);
    tp.moves.push_back(move(toolpath::MoveKind::Linear, 50.0 * at(polar, 0), at(polar, 0), 5.0));
    tp.moves.push_back(move(toolpath::MoveKind::Rapid, 60.0 * at(polar, 0), at(polar, 0), 0));

    SECTION("a turn of the platter alone is one move, timed by the tip's circle") {
        for (int k = 1; k <= 90; ++k) {
            const Vec3 u = at(polar, degToRad(k));
            tp.moves.push_back(move(toolpath::MoveKind::Rapid, 60.0 * u, u, 0));
        }
        const HaasPosted posted = haasPosted(m, tp, {{"positioningFeed", 1000}});
        INFO(posted.gcode);
        const std::string& turn = posted.lines.back();
        CHECK(turn.starts_with("C"));
        const double arc = 60.0 * std::sin(polar) * kPi / 2.0;
        CHECK_THAT(feedOf(turn), Catch::Matchers::WithinRel(1000.0 / arc, 1e-3));
        CHECK(difference(posted, m) == "");
    }
    SECTION("moves that are not on one line in the machine's axes stay as they are") {
        // Straight over the part while the table tilts and turns.
        const Vec3 from = 60.0 * at(polar, 0);
        const Vec3 to = 60.0 * at(degToRad(70.0), degToRad(50.0));
        for (int k = 1; k <= 20; ++k) {
            const double t = k / 20.0;
            const Vec3 p = (1.0 - t) * from + t * to;
            tp.moves.push_back(move(toolpath::MoveKind::Rapid, p, p.normalized(), 0));
        }
        const HaasPosted posted = haasPosted(m, tp);
        INFO(posted.gcode);
        CHECK(std::ranges::count_if(posted.lines, [](const std::string& line) {
                  return line.find('C') != std::string::npos;
              }) == 20);
        CHECK(difference(posted, m) == "");
    }
}

TEST_CASE("Haas-style post: a trunnion's C axis as B", "[post][multiaxis][haas]") {
    const PostScript& haas = builtinPost("haas-classic-mill");
    const machine::Machine& m = machine::genericMill5TableAC();
    machine::SolveOptions opt;
    opt.tcp = false;
    const machine::SolveResult solved =
        machine::solve(m, tiltedRing(), Transform3::Identity(), opt);
    REQUIRE(solved.ok());
    PostJob job{"ring", solved.path, "ball 6", 1, std::nullopt, "", solved.rotary};
    NcProgram program = lower({job}, "ring", 1000, lowerOptionsFor(haas.manifest()));
    program.machine = ncMachine(m);
    CancelToken cancel;
    const std::string c = haas.run(program, haas.optionValues({}), cancel).text;
    const std::string b =
        haas.run(program, haas.optionValues({{"fifthAxisLetter", "B"}}), cancel).text;
    CHECK(c.find(" B") == std::string::npos);
    CHECK(b.find(" C") == std::string::npos);
    CHECK(b.find("\nC") == std::string::npos);
    // The same program with every C word a B word.
    std::string renamed = c;
    for (std::size_t at = 1; at < renamed.size(); ++at) {
        if (renamed[at] == 'C' && (renamed[at - 1] == ' ' || renamed[at - 1] == '\n')) {
            renamed[at] = 'B';
        }
    }
    CHECK(renamed == b);
}

namespace {

/// The wound groove on the 4-axis mill as machine positions: its feed moves are G93 moves, and
/// the control is still in G93 after its last rapid.
PostJob woundJob() {
    machine::SolveOptions opt;
    opt.tcp = false;
    const machine::SolveResult solved =
        machine::solve(machine::genericMill4A(), wrappedGroove(), Transform3::Identity(), opt);
    REQUIRE(solved.ok());
    REQUIRE(solved.rotary);
    PostJob job{"wound", solved.path, "ball 6", 1, std::nullopt, "", solved.rotary};
    job.tool = NcTool{solved.path.toolNumber, "ball 6"};
    job.tool->gaugeLength = 50.0;
    return job;
}

/// A 3-axis job with the same tool after it, the table turned back to 0: two drilled holes,
/// the first feed after the G93 moves being the drilling cycle's.
PostJob drillAfter() {
    toolpath::Toolpath path;
    path.toolNumber = 3;
    path.spindleSpeed = 8000.0 / 60.0;
    path.start = Vec3(5, 5, 30);
    toolpath::DrillCycle drill;
    drill.type = toolpath::CycleType::Drill;
    drill.bottomZ = 10.0;
    drill.retractZ = 22.0;
    drill.feedRate = 446.0 / 60.0;
    path.cycles.push_back(drill);
    for (const Vec3& at : {Vec3(5, 5, 22), Vec3(25, 5, 22)}) {
        toolpath::Move hole;
        hole.kind = toolpath::MoveKind::Cycle;
        hole.cycle = 0;
        hole.end = at;
        path.moves.push_back(hole);
    }
    return PostJob{"holes", path, "ball 6", 1, machine::IndexAngles{}, "A"};
}

/// A 3-axis job whose first feed move is an arc: a helix down on a circle of radius 6 in XY,
/// then a full circle at the bottom.
PostJob helixAfter() {
    toolpath::Toolpath path;
    path.toolNumber = 3;
    path.spindleSpeed = 8000.0 / 60.0;
    path.start = Vec3(16, 0, 30);
    path.moves.push_back(move(toolpath::MoveKind::Rapid, Vec3(16, 0, 21), Vec3::UnitZ(), 0));
    toolpath::Move down =
        move(toolpath::MoveKind::ArcCCW, Vec3(4, 0, 19), Vec3::UnitZ(), 1146.0 / 60.0);
    down.center = Vec3(10, 0, 21);
    path.moves.push_back(down);
    toolpath::Move half =
        move(toolpath::MoveKind::ArcCCW, Vec3(16, 0, 19), Vec3::UnitZ(), 1146.0 / 60.0);
    half.center = Vec3(10, 0, 19);
    path.moves.push_back(half);
    path.moves.push_back(move(toolpath::MoveKind::Rapid, Vec3(16, 0, 30), Vec3::UnitZ(), 0));
    return PostJob{"helix", path, "ball 6", 1, machine::IndexAngles{}, "A"};
}

/// The program of `jobs` from `post` on the 4-axis mill.
std::string postOn4Axis(const PostScript& post, const std::vector<PostJob>& jobs) {
    NcProgram program = lower(jobs, "after g93", 1000, lowerOptionsFor(post.manifest()));
    program.machine = ncMachine(machine::genericMill4A());
    CancelToken cancel;
    return post.run(program, post.optionValues({}), cancel).text;
}

/// The program from its last G93 to the end of the first block after it holding `code`: where
/// G94 must come once.
std::string afterLastG93(const std::string& gcode, const std::string& code) {
    const auto g93 = gcode.rfind("G93");
    REQUIRE(g93 != std::string::npos);
    const auto at = gcode.find(code, g93);
    REQUIRE(at != std::string::npos);
    return gcode.substr(g93, gcode.find('\n', at) - g93);
}

std::size_t countOf(const std::string& text, const std::string& word) {
    std::size_t n = 0;
    for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
        ++n;
    }
    return n;
}

/// A user's post on FanucMill for a 4-axis mill with machine positions, as the docs describe.
const PostScript& user4Axis() {
    static const PostScript post = millWith("", R"(
  machines: ["mill3", "mill4_a"], multiAxis: "machine",
  arcs: { maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true },
  cycles: ["drill", "peck", "tap"],)");
    return post;
}

} // namespace

TEST_CASE("a drilling cycle after inverse-time moves is written in G94 (#400)",
          "[post][multiaxis][inverse-time]") {
    const std::string gcode =
        postOn4Axis(builtinPost("fanuc-generic-mill-4axis"), {woundJob(), drillAfter()});
    const std::string between = afterLastG93(gcode, "G81");
    INFO(between.substr(between.size() > 600 ? between.size() - 600 : 0));
    CHECK(countOf(between, "G94") == 1);
    CHECK_THAT(gcode, ContainsSubstring("G94 G99 G81 X5. Y5. Z10. R22. F446.\n"));
    // Read back, the holes are fed at 446 mm/min, not 446 times a minute.
    BackplotOptions bo = readingOf(builtinPost("fanuc-generic-mill-4axis"));
    const machine::Machine& m4 = machine::genericMill4A();
    bo.machine = &m4;
    const toolpath::Toolpath back = backplot(gcode, bo).path;
    REQUIRE_FALSE(back.cycles.empty());
    CHECK_THAT(back.cycles.back().feedRate * 60.0, Catch::Matchers::WithinAbs(446.0, 1e-9));
}

TEST_CASE("an arc after inverse-time moves is written in G94 (#400)",
          "[post][multiaxis][inverse-time]") {
    const std::string gcode = postOn4Axis(user4Axis(), {woundJob(), helixAfter()});
    const std::string between = afterLastG93(gcode, "G3");
    INFO(between.substr(between.size() > 600 ? between.size() - 600 : 0));
    CHECK(countOf(between, "G94") == 1);
    CHECK_THAT(gcode, ContainsSubstring("G94 G3 X4. Y0. Z19. I-6. J0. F1146.\n"));
}

TEST_CASE("every machine-position post leaves G93 once before an arc or a cycle (#400)",
          "[post][multiaxis][inverse-time]") {
    for (const char* id : {"fanuc-generic-mill-4axis", "haas-classic-mill", "centroid-cnc12-mill",
                           "masso-g3-mill"}) {
        CAPTURE(id);
        const PostScript& post = builtinPost(id);
        const std::string drilled = postOn4Axis(post, {woundJob(), drillAfter()});
        const std::string toCycle = afterLastG93(drilled, "G81");
        INFO(toCycle.substr(toCycle.size() > 400 ? toCycle.size() - 400 : 0));
        CHECK(countOf(toCycle, "G94") == 1);
        const std::string helix = postOn4Axis(post, {woundJob(), helixAfter()});
        const std::string toArc = afterLastG93(helix, "G3");
        INFO(toArc.substr(toArc.size() > 400 ? toArc.size() - 400 : 0));
        CHECK(countOf(toArc, "G94") == 1);
    }
}
