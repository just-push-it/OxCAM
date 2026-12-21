// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Back-plot dialects (#261): a post declares how its programs are read back, and the built-in
// posts are the files of <data>/posts.

#include "RunPost.hpp"

#include <ocam/foundation/DataDirectory.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/machine/Kinematics.hpp>
#include <ocam/machine/Machine.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>
#include <ocam/post/PostFolder.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <string>

using namespace ocam;
using namespace ocam::post;
using namespace ocam::post::testing;
using Catch::Matchers::ContainsSubstring;

namespace {

/// A square at Z-1, 600 mm/min at 1200 rpm.
PostJob square() {
    toolpath::Toolpath path;
    path.toolNumber = 1;
    path.spindleSpeed = 20.0;
    path.start = Vec3(0.0, 0.0, 5.0);
    const auto move = [&](toolpath::MoveKind kind, Vec3 end) {
        toolpath::Move m;
        m.kind = kind;
        m.feedClass = kind == toolpath::MoveKind::Rapid ? toolpath::FeedClass::Rapid
                                                        : toolpath::FeedClass::Cut;
        m.feedRate = kind == toolpath::MoveKind::Rapid ? 0.0 : 10.0; // [mm/s]
        m.end = end;
        path.moves.push_back(m);
    };
    move(toolpath::MoveKind::Linear, Vec3(0.0, 0.0, -1.0));
    move(toolpath::MoveKind::Linear, Vec3(20.0, 0.0, -1.0));
    move(toolpath::MoveKind::Linear, Vec3(20.0, 20.0, -1.0));
    move(toolpath::MoveKind::Linear, Vec3(0.0, 20.0, -1.0));
    move(toolpath::MoveKind::Linear, Vec3(0.0, 0.0, -1.0));
    move(toolpath::MoveKind::Rapid, Vec3(0.0, 0.0, 5.0));
    PostJob job;
    job.name = "Square";
    job.path = path;
    return job;
}

/// A made-up control whose feed modes are the other way round: G95 per minute, G94 per
/// revolution. Its post says so in the safe start, and declares it for the back-plot.
PostScript swappedFeedModes() {
    CancelToken cancel;
    return PostScript::load(R"js(
import { FanucMill, millVerify, verifyDialect } from "oxcam:fanuc";
export const manifest = {
  id: "swapped-feeds", name: "Swapped feed modes", version: "1", engine: 1, machines: ["mill3"],
  verify: verifyDialect(millVerify, { codes: { "94": "feed_per_rev", "95": "feed_per_minute" } }),
};
export const options = [];
export default class extends FanucMill {
  constructor(context) {
    super(context);
    this.safeStart = "G17 G21 G40 G49 G80 G90 G95";
  }
}
)js",
                            "swapped-feeds.js", cancel);
}

/// A new, empty folder of this test run's own, removed when the test ends however it ends.
struct TempFolder {
    std::filesystem::path path;
    explicit TempFolder(const char* name) {
        std::random_device random;
        for (;;) {
            path = std::filesystem::temp_directory_path() /
                   fmt::format("{}-{:08x}{:08x}", name, random(), random());
            if (std::filesystem::create_directory(path)) {
                return; // made here, so no other run has it
            }
        }
    }
    ~TempFolder() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    TempFolder(const TempFolder&) = delete;
    TempFolder& operator=(const TempFolder&) = delete;
};

void write(const std::filesystem::path& file, const std::string& text) {
    std::ofstream out(file, std::ios::binary);
    out << text;
}

} // namespace

TEST_CASE("a made-up dialect that swaps the feed modes verifies its post's program",
          "[post][dialect]") {
    const PostScript post = swappedFeedModes();
    const PostJob job = square();
    const std::string gcode = postJobs({job}, post, "square", 1000);
    INFO(gcode);
    REQUIRE_THAT(gcode, ContainsSubstring("G95"));
    REQUIRE_THAT(gcode, ContainsSubstring("F600."));
    // Read as the post declares: G95 is per minute, and every feed is as programmed.
    const BackplotResult plotted = backplot(gcode, readingOf(post));
    CHECK(plotted.warnings.empty());
    CHECK(compareBackplot({job.path}, plotted.path, 1e-3).value_or("") == "");
    // Read as a Fanuc-style mill, G95 is per revolution: 600 per revolution at 1200 rpm.
    const auto wrong = compareBackplot({job.path}, backplot(gcode).path, 1e-3);
    REQUIRE(wrong);
    CHECK_THAT(*wrong, ContainsSubstring("feed"));
}

TEST_CASE("a code the dialect has not is ignored with a warning; one it names a meaning has",
          "[post][dialect]") {
    BackplotOptions options;
    options.dialect = backplotDialectFromJson(
        parseJson(R"({"codes": {"0": "rapid", "1": "linear", "90": "absolute",
                                "7": {"with": "Z", "then": "linear", "else": "rapid"}}})",
                  "test"),
        "test");
    const BackplotResult r = backplot("G90 G0 X1 Y2\nG17\nG1 X3 F100\nG7 X4\nG7 X5 Z1\n", options);
    REQUIRE(r.warnings.size() == 1);
    CHECK_THAT(r.warnings[0], ContainsSubstring("G17 ignored"));
    REQUIRE(r.path.moves.size() == 4);
    CHECK(r.path.moves[0].kind == toolpath::MoveKind::Rapid);
    CHECK(r.path.moves[1].kind == toolpath::MoveKind::Linear);
    CHECK(r.path.moves[2].kind == toolpath::MoveKind::Rapid);  // G7 without a Z
    CHECK(r.path.moves[3].kind == toolpath::MoveKind::Linear); // with one
    // Diameter programming is the dialect's too.
    options.dialect.diameter = true;
    CHECK(backplot("G0 X10 Z0\n", options).path.moves.at(0).end.x() == 5.0);
}

TEST_CASE("macro lines are read past and counted, the moves around them drawn (#488)",
          "[post][dialect]") {
    BackplotOptions options;
    options.dialect = backplotDialectFromJson(
        parseJson(R"({"codes": {"0": "rapid", "1": "linear", "90": "absolute"}})", "test"), "test");
    const BackplotResult r = backplot("G90 G0 X1 Y2\n"
                                      "#100=1 (a variable)\n"
                                      "N20 IF [#100 EQ 1] GOTO 40\n"
                                      "WHILE [#100 LT 3] DO1\n"
                                      "G1 X#100 F100\n"
                                      "END1\n"
                                      "N 40 GOTO 50\n"
                                      "N40 G1 X3 F100\n",
                                      options);
    REQUIRE(r.path.moves.size() == 2);
    CHECK(r.path.moves[1].end.x() == 3.0);
    REQUIRE(r.warnings.size() == 1);
    CHECK(r.warnings[0] ==
          "6 macro lines not read (lines 2, 3, 4, 5, 6, 7): what they do is not drawn");
    // One line, said so.
    CHECK(backplot("G0 X1\n#1=2\n", options).warnings ==
          std::vector<std::string>{"1 macro line not read (line 2): what it does is not drawn"});
}

TEST_CASE("verify takes an arc written as lines on it, not lines off it (#487)", "[post][verify]") {
    // A half circle of radius 10 about the origin, CCW from (10, 0) to (-10, 0), going down 2 mm
    // (a helix), at 600 mm/min; then a full circle back to (-10, 0) at that depth.
    toolpath::Toolpath expected;
    expected.start = Vec3(10, 0, 0);
    toolpath::Move arc;
    arc.kind = toolpath::MoveKind::ArcCCW;
    arc.center = Vec3::Zero();
    arc.end = Vec3(-10, 0, -2);
    arc.feedRate = 10.0;
    expected.moves.push_back(arc);
    toolpath::Move circle = arc;
    circle.end = Vec3(-10, 0, -2);
    expected.moves.push_back(circle);
    // The program's lines: ends on the arcs every `step` degrees, `bulge` mm off the radius and
    // `sign` the way round.
    const auto lines = [&](double step, double bulge, double sign) {
        toolpath::Toolpath plotted;
        plotted.start = expected.start;
        const auto add = [&](double degrees, double z) {
            const double a = sign * degToRad(degrees);
            const double r = 10.0 + bulge;
            toolpath::Move m;
            m.kind = toolpath::MoveKind::Linear;
            m.end = Vec3(r * std::cos(a), r * std::sin(a), z);
            m.feedRate = 10.0;
            plotted.moves.push_back(m);
        };
        for (double d = step; d <= 180.0 + 1e-9; d += step) {
            add(d, -2.0 * d / 180.0);
        }
        for (double d = 180.0 + step; d <= 540.0 + 1e-9; d += step) {
            add(d, -2.0);
        }
        plotted.moves.back().end = Vec3(-10, 0, -2); // the arc's end, as the program rounds it
        return plotted;
    };
    // Every degree, the lines stay within 0.0004 mm of the arcs.
    CHECK(compareBackplot({expected}, lines(1.0, 0.0, 1.0), 1e-3).value_or("") == "");
    const auto off = compareBackplot({expected}, lines(1.0, 0.01, 1.0), 1e-3);
    REQUIRE(off);
    CHECK_THAT(*off, ContainsSubstring("a line's end on the arc"));
    // The same points the other way round (CW) are not the arc.
    CHECK(compareBackplot({expected}, lines(1.0, 0.0, -1.0), 1e-3).has_value());
    // Every 10 degrees, the lines' middles are 0.038 mm inside: not within 0.001, but within the
    // post's own 0.05.
    const auto coarse = compareBackplot({expected}, lines(10.0, 0.0, 1.0), 1e-3);
    REQUIRE(coarse);
    CHECK_THAT(*coarse, ContainsSubstring("a line between its ends and the arc"));
    CHECK(compareBackplot({expected}, lines(10.0, 0.0, 1.0), 1e-3, nullptr, true, 0.05)
              .value_or("") == "");

    toolpath::Move line;
    line.kind = toolpath::MoveKind::Linear;
    line.feedRate = 10.0;
    // One line across the half circle, through its centre: its ends are the arc's.
    {
        toolpath::Toolpath half;
        half.start = Vec3(10, 0, 0);
        toolpath::Move flat = arc;
        flat.end = Vec3(-10, 0, 0);
        half.moves.push_back(flat);
        toolpath::Toolpath across;
        across.start = half.start;
        line.end = flat.end;
        across.moves.push_back(line);
        const auto through = compareBackplot({half}, across, 1.5e-3);
        REQUIRE(through);
        CHECK_THAT(*through, ContainsSubstring("a line between its ends and the arc differs by "
                                               "10.000000"));
    }
    // A full circle is not a step out along it and back to its start.
    {
        toolpath::Toolpath full;
        full.start = Vec3(10, 0, 0);
        toolpath::Move round = arc;
        round.end = full.start;
        full.moves.push_back(round);
        toolpath::Toolpath outAndBack;
        outAndBack.start = full.start;
        line.end = Vec3(10 * std::cos(0.01), 10 * std::sin(0.01), 0);
        outAndBack.moves.push_back(line);
        line.end = full.start;
        outAndBack.moves.push_back(line);
        const auto back = compareBackplot({full}, outAndBack, 1.5e-3);
        REQUIRE(back);
        CHECK_THAT(*back, ContainsSubstring("the lines' direction along the arc"));
    }
}

TEST_CASE("a dialect round-trips through JSON, and bad ones name the code", "[post][dialect]") {
    const BackplotDialect lathe = *builtinPost("haas-lathe").manifest().verify;
    CHECK(lathe.diameter);
    CHECK(lathe.toolWord);
    CHECK(lathe.codes.at(950).withWord == 'Z');
    CHECK(backplotDialectFromJson(toJson(lathe), "round trip") == lathe);
    // The Haas lathe is the Fanuc-style lathe with Haas's codes over it; the generic lathe reads
    // them too, the codes its options are often set to.
    const BackplotDialect fanuc = *builtinPost("fanuc-generic-lathe").manifest().verify;
    CHECK(fanuc.codes.at(950) == lathe.codes.at(950));
    CHECK(fanuc.codes.at(1120) == lathe.codes.at(1120));
    CHECK(fanuc.codes.at(990) == lathe.codes.at(990));

    CHECK_THROWS_WITH(
        backplotDialectFromJson(parseJson(R"({"codes": {"1": "fly"}})", "test"), "p.js"),
        ContainsSubstring("unknown meaning 'fly'"));
    CHECK_THROWS_WITH(
        backplotDialectFromJson(parseJson(R"({"codes": {"X1": "linear"}})", "test"), "p.js"),
        ContainsSubstring("not a G code number"));
    CHECK_THROWS_WITH(
        backplotDialectFromJson(parseJson(R"({"codes": {"95": {"with": "Z"}}})", "test"), "p.js"),
        ContainsSubstring("'with' needs 'then'"));
    // The engine checks a post's dialect against the schema when it loads.
    CancelToken cancel;
    CHECK_THROWS_AS(PostScript::load(R"js(
export const manifest = { id: "bad", name: "Bad", version: "1", engine: 1, machines: ["mill3"],
  verify: { codes: { "1": "fly" } } };
export const options = [];
export default class {}
)js",
                                     "bad.js", cancel),
                    Error);
}

TEST_CASE("a dialect's rotary letters by kinematics (#398)", "[post][dialect][verify]") {
    // MASSO writes a trunnion's C as the letter the machine does not use.
    const BackplotDialect masso = *builtinPost("masso-g3-mill").manifest().verify;
    CHECK(masso.axes.at("mill5_table_ac") == std::map<char, char>{{'B', 'C'}});
    CHECK(masso.axes.at("mill5_table_bc") == std::map<char, char>{{'A', 'C'}});
    CHECK(backplotDialectFromJson(toJson(masso), "round trip") == masso);
    CHECK(builtinPost("fanuc-generic-mill").manifest().verify->axes.empty());

    // Read so only on a machine of that kinematics.
    BackplotOptions options;
    options.dialect = masso;
    const std::string program = "G90 G94\nG0 A90 B90\nG1 X0 Y0 Z0 F100\n";
    machine::Machine bc = machine::genericMill5TableAC();
    bc.kinematics = machine::Kinematics::Mill5TableBC;
    for (const machine::Machine* m :
         {&machine::genericMill5TableAC(), static_cast<const machine::Machine*>(&bc)}) {
        options.machine = m;
        const Vec3 axis = backplot(program, options).path.moves.back().axis;
        machine::IndexAngles as;
        as.a = degToRad(m == &bc ? 0.0 : 90.0);
        as.b = degToRad(m == &bc ? 90.0 : 0.0);
        as.c = degToRad(90.0);
        CHECK((axis - machine::toolAxis(*m, as)).norm() < 1e-12);
    }
    // Another machine reads the letters as they are.
    options.machine = &machine::genericMill5HeadTableBC();
    machine::IndexAngles ab;
    ab.a = ab.b = degToRad(90.0);
    CHECK((backplot(program, options).path.moves.back().axis -
           machine::toolAxis(machine::genericMill5HeadTableBC(), ab))
              .norm() < 1e-12);

    CHECK_THROWS_WITH(
        backplotDialectFromJson(parseJson(R"({"axes": {"mill6": {"B": "C"}}})", "test"), "p.js"),
        ContainsSubstring("not a machine's kinematics"));
    CHECK_THROWS_WITH(backplotDialectFromJson(
                          parseJson(R"({"axes": {"mill5_table_ac": {"B": "X"}}})", "test"), "p.js"),
                      ContainsSubstring("a rotary word A, B or C"));
}

TEST_CASE("a dialect's rules: words anywhere in the block, codes in range, polar radius",
          "[post][dialect]") {
    BackplotOptions options;
    options.dialect = backplotDialectFromJson(
        parseJson(R"({"codes": {"0": "rapid", "1": "linear", "90": "absolute", "17": "plane_xy",
                                "7": {"with": "M", "then": "linear", "else": "rapid"},
                                "112": ["polar", "polar_x_radius"], "113": "polar_off"}})",
                  "test"),
        "test");
    // `with` sees an M word as well as an axis word.
    const BackplotResult m = backplot("G90 G0 X0 Y0\nG7 M8 X5\nG7 X6\n", options);
    REQUIRE(m.path.moves.size() == 3);
    CHECK(m.path.moves[1].kind == toolpath::MoveKind::Linear);
    CHECK(m.path.moves[2].kind == toolpath::MoveKind::Rapid);

    // A code too large for the table is not one: it cannot stand for G1.
    CHECK_THROWS_WITH(backplotDialectFromJson(
                          parseJson(R"({"codes": {"429496730.6": "linear"}})", "test"), "p.js"),
                      ContainsSubstring("not a G code number"));
    const BackplotResult big = backplot("G90 G0 X0 Y0\nG429496730.6 X5\n", options);
    REQUIRE(big.warnings.size() == 1);
    CHECK_THAT(big.warnings[0], ContainsSubstring("ignored"));
    CHECK(big.path.moves.back().kind == toolpath::MoveKind::Rapid);
    // Nor is a code of more than one decimal: G1.01 is not G1, while G01.0 is.
    const BackplotResult fine = backplot("G90 G0 X0 Y0\nG1.01 X5 F60\nG01.0 X6\n", options);
    REQUIRE(fine.warnings.size() == 1);
    CHECK_THAT(fine.warnings[0], ContainsSubstring("G1.01 ignored"));
    REQUIRE(fine.path.moves.size() == 3);
    CHECK(fine.path.moves[1].kind == toolpath::MoveKind::Rapid);
    CHECK(fine.path.moves[2].kind == toolpath::MoveKind::Linear);

    // In polar interpolation that reads X as a radius, X5 is 5 from the centre, whether the
    // dialect's X is otherwise a diameter or not.
    for (const bool diameter : {false, true}) {
        CAPTURE(diameter);
        options.dialect.diameter = diameter;
        options.lathe = true;
        const BackplotResult polar = backplot("G90 G0 X20 Z0\nG112\nG1 X5 Y0\nG113\n", options);
        CAPTURE(polar.warnings);
        REQUIRE(polar.path.moves.size() >= 2);
        CHECK(std::abs(polar.path.moves[1].end.x() - 5.0) < 1e-9);
    }
}

TEST_CASE("verifyDialect takes G1, 1 and 01 for the same code", "[post][dialect]") {
    CancelToken cancel;
    const PostScript post = PostScript::load(R"js(
import { millVerify, verifyDialect } from "oxcam:fanuc";
export const manifest = { id: "keys", name: "Keys", version: "1", engine: 1, machines: ["mill3"],
  verify: verifyDialect(millVerify, { codes: { G1: null, "00": "linear", "g12.10": "rapid" } }) };
export const options = [];
export default class {}
)js",
                                             "keys.js", cancel);
    const BackplotDialect& d = *post.manifest().verify;
    CHECK_FALSE(d.codes.contains(10));
    CHECK(d.codes.at(0).meanings == std::vector<GMeaning>{GMeaning::Linear});
    CHECK(d.codes.at(121).meanings == std::vector<GMeaning>{GMeaning::Rapid});
}

TEST_CASE("without a machine, a post reads as a lathe when it is only for lathes",
          "[post][dialect]") {
    PostManifest manifest;
    manifest.verify = BackplotDialect{}; // X a radius: not what makes it a lathe
    manifest.machines = {"lathe2"};
    CHECK(backplotOptionsFor(manifest, nullptr)->lathe);
    manifest.machines = {"mill3"};
    CHECK_FALSE(backplotOptionsFor(manifest, nullptr)->lathe);
    manifest.machines = {"mill3", "lathe2"};
    CHECK_FALSE(backplotOptionsFor(manifest, nullptr)->lathe);
    manifest.verify.reset();
    CHECK_FALSE(backplotOptionsFor(manifest, nullptr));
}

TEST_CASE("the built-in posts are the files of the data folder", "[post][builtin][data]") {
    const std::filesystem::path posts = dataDirectory() / "posts";
    REQUIRE(std::filesystem::is_directory(posts));
    for (const std::string& id : builtinPostIds()) {
        CAPTURE(id);
        CHECK(std::filesystem::is_regular_file(posts / (id + ".js")));
    }
}

TEST_CASE("a post folder lists every post in it, with no change to the program",
          "[post][builtin][data]") {
    const TempFolder temp("oxcam-test-post-folder");
    const std::filesystem::path& dir = temp.path;
    // The built-in posts, and a throwaway one.
    for (const auto& item : std::filesystem::directory_iterator(dataDirectory() / "posts")) {
        std::filesystem::copy_file(item.path(), dir / item.path().filename());
    }
    write(dir / "throwaway.js", R"js(
import { FanucMill, millVerify } from "oxcam:fanuc";
export const manifest = { id: "throwaway", name: "Throwaway", version: "1", engine: 1,
  machines: ["mill3"], verify: millVerify };
export const options = [];
export default class extends FanucMill {}
)js");
    write(dir / "notes.txt", "not a post");
    std::vector<std::string> problems;
    const std::vector<PostFile> loaded = loadPostFolder(dir, &problems);
    CHECK(problems.empty());
    std::vector<std::string> ids;
    for (const PostFile& f : loaded) {
        ids.push_back(f.post.manifest().id);
    }
    std::vector<std::string> expected = builtinPostIds();
    expected.push_back("throwaway");
    std::ranges::sort(expected);
    CHECK(ids == expected);
    // It posts like any other.
    const auto it = std::ranges::find(ids, "throwaway");
    REQUIRE(it != ids.end());
    const PostScript& throwaway = loaded[static_cast<std::size_t>(it - ids.begin())].post;
    const PostJob job = square();
    CHECK(compareBackplot(
              {job.path},
              backplot(postJobs({job}, throwaway, "t", 1000), readingOf(throwaway)).path, 1e-3)
              .value_or("") == "");

    SECTION("a post that does not load, or has an id another file has, is a problem named so") {
        write(dir / "broken.js", "export const manifest = {");
        write(dir / "zz-again.js", R"js(
export const manifest = { id: "throwaway", name: "Again", version: "1", engine: 1,
  machines: ["mill3"] };
export const options = [];
export default class {}
)js");
        problems.clear();
        const auto again = loadPostFolder(dir, &problems);
        CHECK(again.size() == loaded.size());
        REQUIRE(problems.size() == 2);
        CHECK_THAT(problems[0], ContainsSubstring("broken.js"));
        CHECK_THAT(problems[1], ContainsSubstring("zz-again.js"));
        CHECK_THAT(problems[1], ContainsSubstring("'throwaway' is also throwaway.js's"));
        // Without a list for problems, the first one is an error.
        CHECK_THROWS_WITH(loadPostFolder(dir), ContainsSubstring("broken.js"));
    }
    SECTION("a user's post with a built-in post's id is not loaded: built-in ids are reserved") {
        std::vector<PostFile> mine = loadPostFolder(dir);
        problems.clear();
        dropBuiltinIds(mine, &problems);
        REQUIRE(mine.size() == 1);
        CHECK(mine[0].post.manifest().id == "throwaway");
        CHECK(problems.size() == builtinPostIds().size());
        CHECK_THAT(problems.at(0), ContainsSubstring("is a built-in post's"));
    }
    SECTION("a missing folder is an error naming it") {
        CHECK_THROWS_WITH(loadPostFolder(dir / "nowhere"), ContainsSubstring("nowhere"));
    }
}

TEST_CASE("your defaults for a post's options are a file of its library folder (#315)",
          "[post][data]") {
    const TempFolder temp("oxcam-test-post-defaults");
    const std::filesystem::path dir = temp.path / "posts";
    CHECK(postDefaultsFile(dir, "my-post") == dir / "my-post.defaults.json");
    // None saved: an empty object, a folder of none too.
    CHECK(readPostDefaults(dir, "my-post") == Json::object());
    CHECK(readPostDefaults({}, "my-post") == Json::object());
    // Saved (the folder made), read back, and not taken for a post.
    const Json values = {{"lineNumbers", true}, {"units", "inch"}};
    writePostDefaults(dir, "my-post", values);
    CHECK(readPostDefaults(dir, "my-post") == values);
    CHECK(readPostDefaults(dir, "other") == Json::object());
    CHECK(loadPostFolder(dir).empty());
    // Not an object, or not JSON: as if none were saved.
    write(postDefaultsFile(dir, "list"), "[1, 2]");
    write(postDefaultsFile(dir, "broken"), "{");
    CHECK(readPostDefaults(dir, "list") == Json::object());
    CHECK(readPostDefaults(dir, "broken") == Json::object());
    // ... and the user is told, naming the file (#486); none saved says nothing.
    std::vector<std::string> problems;
    CHECK(readPostDefaults(dir, "broken", &problems) == Json::object());
    CHECK(readPostDefaults(dir, "list", &problems) == Json::object());
    CHECK(readPostDefaults(dir, "other", &problems) == Json::object());
    REQUIRE(problems.size() == 2);
    const std::u8string broken = postDefaultsFile(dir, "broken").u8string();
    CHECK(problems[0] == std::string(broken.begin(), broken.end()) +
                             " is not valid JSON: post 'broken' was reset to its own defaults; "
                             "save your defaults for it again");
    CHECK_THAT(problems[1], ContainsSubstring("list.defaults.json is not a JSON object: post "
                                              "'list' was reset to its own defaults"));
    // Empty values remove the file.
    writePostDefaults(dir, "my-post", Json::object());
    CHECK_FALSE(std::filesystem::exists(postDefaultsFile(dir, "my-post")));
    writePostDefaults(dir, "my-post", Json::object()); // none to remove: fine
}
