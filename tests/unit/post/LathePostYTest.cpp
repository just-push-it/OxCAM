// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Y word of the lathe posts (#387): written only once the tool leaves the spindle's centre
// at the program's resolution, and never for a machine without a Y axis.

#include "RunPost.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/machine/Kinematics.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <regex>
#include <string>
#include <vector>

using namespace ocam;
using namespace ocam::post;
using namespace ocam::post::testing;
using Catch::Matchers::ContainsSubstring;

namespace {

/// The lathe posts that take live tools, with the codes the generic ones leave to the user.
const Json kLiveCodes = {{"liveToolOn", "M133 P{rpm}"},
                         {"liveToolOff", "M135"},
                         {"cAxisOn", "M154"},
                         {"cAxisOff", "M155"}};

toolpath::Move move(toolpath::MoveKind kind, const Vec3& end, const Vec3& axis, double feed = 0.0) {
    toolpath::Move m;
    m.kind = kind;
    m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                    : toolpath::FeedClass::Plunge;
    m.end = end;
    m.axis = axis;
    m.feedRate = feed;
    return m;
}

/// A radial live drill at `degrees` around the part, as the operation's rotation leaves it in
/// the WCS (with its rounding), then `offsetY` off the centre at the bottom.
toolpath::Toolpath crossHole(double degrees, double offsetY = 0.0) {
    const double c = degrees * kPi / 180.0;
    const Mat3 turn = Eigen::AngleAxisd(c, Vec3::UnitZ()).toRotationMatrix();
    const Vec3 axis = turn * Vec3::UnitX();
    toolpath::Toolpath tp;
    tp.strategy = "drill";
    tp.toolNumber = 3;
    tp.live = true;
    tp.spindleSpeed = 2400.0 / 60.0;
    tp.start = turn * Vec3(42.66, 0.0, -35.0);
    tp.moves = {move(toolpath::MoveKind::Rapid, turn * Vec3(22.0, 0.0, -35.0), axis),
                move(toolpath::MoveKind::Linear, turn * Vec3(14.0, offsetY, -35.0), axis, 6.0),
                move(toolpath::MoveKind::Rapid, turn * Vec3(22.0, 0.0, -35.0), axis),
                move(toolpath::MoveKind::Rapid, turn * Vec3(42.66, 0.0, -35.0), axis)};
    return tp;
}

/// A turning pass, X a radius, its Y `y` (a rounding error at most).
toolpath::Toolpath turning(double y) {
    toolpath::Toolpath tp;
    tp.strategy = "turn_finish";
    tp.toolNumber = 1;
    tp.tipQuadrant = 3;
    tp.spindleSpeed = 1500.0 / 60.0;
    tp.start = Vec3(40.0, 0.0, 5.0);
    tp.moves = {move(toolpath::MoveKind::Rapid, Vec3(20.0, y, 2.0), Vec3::UnitZ()),
                move(toolpath::MoveKind::Linear, Vec3(20.0, y, -20.0), Vec3::UnitZ(), 3.0),
                move(toolpath::MoveKind::Rapid, Vec3(40.0, y, 5.0), Vec3::UnitZ())};
    return tp;
}

/// Solves the toolpaths for `machine`, lowers them for `postId` and posts them for `postedFor`
/// (the machine's own by default). Throws what the post refuses.
std::string postOn(const std::vector<toolpath::Toolpath>& paths, const machine::Machine& machine,
                   const char* postId, const machine::Machine* postedFor = nullptr,
                   const Json& options = kLiveCodes) {
    const PostScript& post = builtinPost(postId);
    std::vector<PostJob> jobs;
    for (const toolpath::Toolpath& tp : paths) {
        const machine::SolveResult solved =
            machine::solve(machine, tp, Transform3::Identity(), machine::SolveOptions{});
        INFO((solved.errors.empty() ? std::string() : solved.errors.front()));
        REQUIRE(solved.errors.empty());
        PostJob job{tp.strategy, solved.path, "tool", 1};
        job.rotary = solved.rotary;
        jobs.push_back(std::move(job));
    }
    NcProgram program = lower(jobs, "P", 1000, lowerOptionsFor(post.manifest()));
    program.machine = ncMachine(postedFor ? *postedFor : machine);
    CancelToken cancel;
    return post.run(program, post.optionValues(options), cancel).text;
}

/// The blocks with a Y word.
std::vector<std::string> yBlocks(const std::string& gcode) {
    std::vector<std::string> found;
    static const std::regex y(R"((^|\s)Y-?[0-9.])");
    std::size_t from = 0;
    while (from < gcode.size()) {
        const std::size_t end = std::min(gcode.find('\n', from), gcode.size());
        const std::string line = gcode.substr(from, end - from);
        if (std::regex_search(line, y)) {
            found.push_back(line);
        }
        from = end + 1;
    }
    return found;
}

} // namespace

TEST_CASE("a lathe post writes no Y for a rounding error (#387)", "[post][lathe][live]") {
    // The adapter's cross hole: -8.88e-16 in Y from the operation's rotation, then turning.
    toolpath::Toolpath adapter = crossHole(0.0);
    for (toolpath::Move& m : adapter.moves) {
        m.end.y() = -8.881784197001252e-16;
    }
    // A radial hole at another C angle: its Y is what turning the WCS back leaves.
    const toolpath::Toolpath at120 = crossHole(120.0);
    for (const char* postId : {"fanuc-generic-lathe", "haas-lathe", "centroid-cnc12-lathe"}) {
        for (const machine::Machine* m :
             {&machine::genericLatheLive(), &machine::genericLatheLiveY()}) {
            INFO(postId << " on " << m->name);
            const std::string adapterOut = postOn({adapter, turning(0.0)}, *m, postId);
            CHECK(yBlocks(adapterOut).empty());
            CHECK_THAT(adapterOut, ContainsSubstring("X28."));
            const std::string at120Out = postOn({at120, turning(0.0)}, *m, postId);
            CHECK(yBlocks(at120Out).empty());
            CHECK_THAT(at120Out, ContainsSubstring("C120."));
        }
    }
    // A turning move's rounding error alone, on every lathe post (MASSO's takes no live tool).
    for (const char* postId :
         {"fanuc-generic-lathe", "haas-lathe", "centroid-cnc12-lathe", "masso-g3-lathe"}) {
        INFO(postId);
        CHECK(yBlocks(postOn({turning(1e-12), turning(0.0)}, machine::genericLathe2(), postId,
                             nullptr, Json::object()))
                  .empty());
    }
}

TEST_CASE("a lathe post writes Y only where the machine has one (#387)", "[post][lathe][live]") {
    // 2 mm off the centre at the bottom of the hole.
    const toolpath::Toolpath off = crossHole(0.0, 2.0);
    for (const char* postId : {"fanuc-generic-lathe", "haas-lathe", "centroid-cnc12-lathe"}) {
        INFO(postId);
        const std::string withY = postOn({off}, machine::genericLatheLiveY(), postId);
        CHECK_FALSE(yBlocks(withY).empty());
        CHECK_THAT(withY, ContainsSubstring("Y2."));
        // Posted for a machine without one, it is refused rather than written or left out.
        CHECK_THROWS_WITH(
            postOn({off}, machine::genericLatheLiveY(), postId, &machine::genericLatheLive()),
            ContainsSubstring("has no Y axis"));
    }
}
