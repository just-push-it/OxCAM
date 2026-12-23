// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// G-code inserts (issue #247, DL-0122): stops, dwells, comments and raw G-code between
// operations, as the NC program has them and as every built-in post writes them; the state the
// next operation states again after a stop or raw code; a post without a handler refuses.

#include "RunPost.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace ocam;
using namespace ocam::post;
using namespace ocam::post::testing;
using Catch::Matchers::ContainsSubstring;

namespace {

/// A short cut with tool `tool` at 2000 rev/min and 600 mm/min, flood coolant. On a lathe X is
/// the radius.
PostJob cut(const std::string& name, int tool, bool lathe) {
    toolpath::Toolpath tp;
    tp.strategy = lathe ? "turn_finish" : "contour2d";
    tp.toolNumber = tool;
    tp.spindleSpeed = 2000.0 / 60.0;
    tp.coolant = tooling::Coolant::Flood;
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
    job.toolName = "T" + std::to_string(tool);
    job.workOffset = 1;
    return job;
}

PostJob insert(const std::string& name, NcOp op, const std::string& text = {},
               bool optional = false, double seconds = 0.0) {
    PostJob job;
    job.name = name;
    NcInstr i;
    i.op = op;
    i.text = text;
    i.optionalStop = optional;
    i.dwell = seconds;
    job.insert = i;
    return job;
}

/// A program of every kind: cut, optional stop, cut, stop, dwell, comment, raw code, cut, and raw
/// code after the last cut.
std::vector<PostJob> everyKind(bool lathe) {
    return {cut("ROUGH", 1, lathe),
            insert("Check", NcOp::Stop, "CHECK THE PART", true),
            cut("FINISH", 2, lathe),
            insert("Stop", NcOp::Stop, "TURN THE PART", false),
            insert("Wait", NcOp::Dwell, {}, false, 2.5),
            insert("Note", NcOp::Comment, "SECOND SIDE"),
            insert("Macro", NcOp::Raw, "M31\nG65 P9832 A1.\n\n"),
            cut("FINISH AGAIN", 2, lathe),
            insert("Pallet", NcOp::Raw, "M60")};
}

std::size_t at(const std::string& text, const std::string& what, std::size_t from = 0) {
    const std::size_t found = text.find(what, from);
    INFO("looking for '" << what << "' from " << from << " in\n" << text);
    REQUIRE(found != std::string::npos);
    return found;
}

std::vector<NcOp> opsOf(const NcProgram& program) {
    std::vector<NcOp> ops;
    for (const NcInstr& i : program.instrs) {
        ops.push_back(i.op);
    }
    return ops;
}

/// The ops between the first instruction of op `from` and the next linear move.
std::vector<NcOp> after(const NcProgram& program, NcOp from) {
    std::vector<NcOp> ops;
    bool in = false;
    for (const NcInstr& i : program.instrs) {
        if (in && i.op == NcOp::Linear) {
            break;
        }
        if (in) {
            ops.push_back(i.op);
        }
        in = in || i.op == from;
    }
    return ops;
}

bool has(const std::vector<NcOp>& ops, NcOp op) {
    return std::find(ops.begin(), ops.end(), op) != ops.end();
}

} // namespace

TEST_CASE("inserts are instructions in their place, named for messages", "[post][inserts]") {
    const NcProgram program = lower(everyKind(false), "P", 1000);
    // The inserts are not operations: three cuts.
    CHECK(program.operations.size() == 3);
    std::vector<std::string> inserts;
    for (const NcInstr& i : program.instrs) {
        if (!i.insert.empty()) {
            inserts.push_back(i.insert);
        }
    }
    CHECK(inserts == std::vector<std::string>{"Check", "Stop", "Wait", "Note", "Macro", "Pallet"});
    // Between an operation's end and the next one's begin.
    const auto ops = opsOf(program);
    const auto stop = std::find(ops.begin(), ops.end(), NcOp::Stop);
    REQUIRE(stop != ops.end());
    CHECK(*(stop - 1) == NcOp::OperationEnd);
    CHECK(*(stop + 1) == NcOp::OperationBegin);

    SECTION("after a stop the spindle and coolant are stated again, nothing else") {
        const std::vector<NcOp> next = after(program, NcOp::Stop);
        // The second operation changes tool anyway; the stop of the third (with the same tool):
        CHECK(has(next, NcOp::Spindle));
        CHECK(has(next, NcOp::Coolant));
    }
    SECTION("after raw code everything is stated again, Z homed first") {
        const std::vector<NcOp> next = after(program, NcOp::Raw);
        // Raw code may have changed the tool: the operation loads its own again, Z home first
        // (after the coolant and spindle stop of a tool change).
        const auto home = std::find(next.begin(), next.end(), NcOp::HomeZ);
        const auto change = std::find(next.begin(), next.end(), NcOp::ToolChange);
        REQUIRE(home != next.end());
        REQUIRE(change != next.end());
        CHECK(home < change);
        CHECK(std::find(next.begin(), home, NcOp::Rapid) == home); // nothing moves before
        CHECK(has(next, NcOp::WorkOffset));
        CHECK(has(next, NcOp::ToolLength));
        CHECK(has(next, NcOp::Spindle));
        CHECK(has(next, NcOp::Coolant));
    }
    SECTION("raw code after the last cut comes after the coolant and spindle stop") {
        const auto raw = std::find_if(program.instrs.rbegin(), program.instrs.rend(),
                                      [](const NcInstr& i) { return i.op == NcOp::Raw; });
        REQUIRE(raw != program.instrs.rend());
        CHECK(raw->text == "M60");
        bool coolantOff = false;
        bool spindleOff = false;
        for (auto it = raw + 1; it != program.instrs.rend() && it->op != NcOp::OperationEnd; ++it) {
            coolantOff = coolantOff || (it->op == NcOp::Coolant && it->coolant.off());
            spindleOff = spindleOff || (it->op == NcOp::Spindle && it->spindle == 0.0);
        }
        CHECK(coolantOff);
        CHECK(spindleOff);
    }
    SECTION("no feed or speed changes") {
        for (const NcInstr& i : program.instrs) {
            if (i.op == NcOp::Linear) {
                CHECK(i.feed == 10.0);
            }
            if (i.op == NcOp::Spindle && i.spindle > 0.0) {
                CHECK(i.spindle == 2000.0 / 60.0);
            }
        }
    }
}

TEST_CASE("inserts in the NC program's JSON", "[post][inserts]") {
    const NcProgram program = lower(everyKind(false), "P", 1000);
    const Json doc = toJson(program);
    CHECK(doc.at("version") == 12);
    bool stop = false;
    bool raw = false;
    for (const Json& i : doc.at("instructions")) {
        if (i.at("op") == "stop" && i.at("insert") == "Check") {
            stop = true;
            CHECK(i.at("optional") == true);
            CHECK(i.at("message") == "CHECK THE PART");
        }
        if (i.at("op") == "raw" && i.at("insert") == "Macro") {
            raw = true;
            CHECK(i.at("text") == "M31\nG65 P9832 A1.\n\n");
        }
    }
    CHECK(stop);
    CHECK(raw);
    const NcProgram back = ncProgramFromJson(doc);
    REQUIRE(back.instrs.size() == program.instrs.size());
    for (std::size_t k = 0; k < back.instrs.size(); ++k) {
        CHECK(back.instrs[k].op == program.instrs[k].op);
        CHECK(back.instrs[k].insert == program.instrs[k].insert);
        CHECK(back.instrs[k].text == program.instrs[k].text);
        CHECK(back.instrs[k].optionalStop == program.instrs[k].optionalStop);
    }
}

TEST_CASE("every built-in mill post writes every kind of insert", "[post][inserts]") {
    for (const char* id : {"fanuc-generic-mill", "fanuc-generic-mill-4axis", "haas-classic-mill"}) {
        INFO(id);
        const PostScript& post = builtinPost(id);
        const std::string text = postJobs(everyKind(false), post, "P", 1000);
        const bool haas = std::string(id) == "haas-classic-mill";
        std::size_t p = at(text, "(CHECK THE PART)");
        p = at(text, "M01", p);
        // The next cut starts the spindle and coolant again.
        const std::size_t finish = at(text, "(FINISH)", p);
        at(text, "M03", finish);
        at(text, "M08", finish);
        p = at(text, "(TURN THE PART)", finish);
        p = at(text, "M00", p);
        p = at(text, haas ? "G4 P2.5" : "G4 P2500", p);
        p = at(text, "(SECOND SIDE)", p);
        const std::size_t raw = at(text, "M31", p);
        const std::size_t macro = at(text, "G65 P9832 A1.", raw);
        // Then the safe start, Z home, the tool again (raw code may have changed it), the work
        // offset, the tool length, the spindle and coolant again before the next cut.
        const std::size_t safe = at(
            text, haas ? "G00 G17 G21 G40 G49 G80 G90 G94" : "G17 G21 G40 G49 G80 G90 G94", macro);
        const std::size_t again = at(text, "(FINISH AGAIN)", safe);
        const std::size_t home = at(text, haas ? "G28 Z0." : "G91 G28 Z0.", again);
        const std::size_t tool = at(text, "T2 M06", home);
        const std::size_t offset = at(text, "G54", tool);
        const std::size_t length = at(text, "G43 H2", offset);
        at(text, "M03", home);
        const std::size_t coolant = at(text, "M08", home);
        // Any coolant may be on after raw code: off before it is turned on again.
        CHECK(text.rfind("M09", coolant) > macro);
        const std::size_t firstCut = at(text, "G1", std::max(length, coolant));
        CHECK(firstCut > length);
        // The raw code after the last cut: after the coolant and spindle stop.
        const std::size_t pallet = at(text, "M60", firstCut);
        CHECK(text.rfind("M09", pallet) > firstCut);
        CHECK(text.rfind("M05", pallet) > firstCut);
        at(text, "M30", pallet);
    }
}

TEST_CASE("every built-in lathe post writes every kind of insert", "[post][inserts]") {
    for (const char* id : {"fanuc-generic-lathe", "haas-lathe"}) {
        INFO(id);
        const PostScript& post = builtinPost(id);
        const std::string text = postJobs(everyKind(true), post, "P", 1000);
        std::size_t p = at(text, "(CHECK THE PART)");
        p = at(text, "M01", p);
        const std::size_t finish = at(text, "(FINISH)", p);
        at(text, "M03", finish);
        at(text, "M08", finish);
        p = at(text, "M00", finish);
        p = at(text, "G4", p);
        p = at(text, "(SECOND SIDE)", p);
        const std::size_t macro = at(text, "G65 P9832 A1.", at(text, "M31", p));
        // Safe start (G18 ... G99), the turret home, the work offset, spindle and coolant again.
        const std::size_t safe = at(text, "G18 G21 G40 G80 G99", macro);
        const std::size_t again = at(text, "(FINISH AGAIN)", safe);
        const std::size_t home = at(text, "G28 U0.", again);
        const std::size_t offset = at(text, "G54", home);
        const std::size_t spindle = at(text, "M03", home);
        const std::size_t coolant = at(text, "M08", home);
        CHECK(at(text, "G1", std::max({offset, spindle, coolant})) > offset);
        const std::size_t pallet = at(text, "M60", coolant);
        CHECK(text.rfind("M09", pallet) > coolant);
        CHECK(text.rfind("M05", pallet) > coolant);
    }
}

TEST_CASE("polar and cylindrical interpolation are off after raw code on a lathe",
          "[post][inserts]") {
    // Raw code that leaves G112 on: X would be a radius in the next cut, and the turret's home
    // move an alarm. The post's own off blocks come before the safe start and the home move.
    const std::vector<std::pair<const char*, std::vector<const char*>>> posts = {
        {"haas-lathe", {"G113", "G107"}}, {"fanuc-generic-lathe", {"G13.1", "G7.1 C0"}}};
    for (const auto& [id, offs] : posts) {
        INFO(id);
        const PostScript& post = builtinPost(id);
        const std::string text = postJobs(
            {cut("A", 1, true), insert("Polar", NcOp::Raw, "G17\nG112"), cut("B", 1, true)}, post,
            "P", 1000);
        const std::size_t raw = at(text, "G112\n", at(text, "(A)"));
        const std::size_t safe = at(text, "G18 G21 G40 G80 G99", raw);
        for (const char* off : offs) {
            CHECK(at(text, std::string(off) + "\n", raw) < safe);
        }
        CHECK(safe < at(text, "G28 U0.", safe));
        // B turns with X a diameter again: 30, as in A (no G112 in between).
        CHECK(at(text, "X30.", at(text, "(B)", safe)) > safe);
    }
}

TEST_CASE("a stopped spindle feeds per minute after raw code on a lathe", "[post][inserts]") {
    // A move with the spindle stopped (a bar pull) selects G98; raw code's safe start is G99, so
    // the next one selects G98 again, or it would feed per revolution with the spindle stopped.
    for (const char* id : {"fanuc-generic-lathe", "haas-lathe"}) {
        INFO(id);
        PostJob pull = cut("PULL", 1, true);
        pull.path.spindleSpeed = 0.0;
        pull.path.coolant = tooling::Coolant::Off;
        PostJob again = pull;
        again.name = "PULL AGAIN";
        const std::string text =
            postJobs({pull, insert("Raw", NcOp::Raw, "M31"), again}, builtinPost(id), "P", 1000);
        CHECK(at(text, "G98\n", at(text, "(PULL)")) < at(text, "G1 ", at(text, "(PULL)")));
        const std::size_t second = at(text, "(PULL AGAIN)", at(text, "G99\n", at(text, "M31\n")));
        CHECK(at(text, "G98\n", second) < at(text, "G1 ", second));
    }
}

TEST_CASE("a coolant left on by a stop or raw code is turned off when not wanted",
          "[post][inserts]") {
    PostJob dry = cut("DRY", 1, false);
    dry.path.coolant = tooling::Coolant::Off;
    PostJob mist = cut("MIST", 1, false);
    mist.path.coolant = tooling::Coolant::Mist;
    for (const char* id : {"fanuc-generic-mill", "haas-classic-mill"}) {
        INFO(id);
        const PostScript& post = builtinPost(id);
        // M01 with the switch off leaves the flood on: the dry cut turns it off.
        std::string text = postJobs(
            {cut("WET", 1, false), insert("Check", NcOp::Stop, "", true), dry}, post, "P", 1000);
        std::size_t stop = at(text, "M01");
        CHECK(text.find("M09", stop) < at(text, "G1", at(text, "(DRY)", stop)));
        // Raw code may turn on any coolant: off before the dry cut too.
        text =
            postJobs({cut("WET", 1, false), insert("Raw", NcOp::Raw, "M8"), dry}, post, "P", 1000);
        const std::size_t raw = at(text, "M8\n", at(text, "(WET)"));
        CHECK(text.find("M09", raw) < at(text, "G1", at(text, "(DRY)", raw)));
        if (std::string(id) != "haas-classic-mill") {
            // Mist after raw code: flood (which it may have turned on) off first, then mist.
            text = postJobs({cut("WET", 1, false), insert("Raw", NcOp::Raw, "M8"), mist}, post, "P",
                            1000);
            const std::size_t m07 = at(text, "M07", at(text, "(MIST)"));
            CHECK(text.rfind("M09", m07) > at(text, "(MIST)"));
        }
    }
}

TEST_CASE("raw code is written as typed, one block per line, numbered as the post's own",
          "[post][inserts]") {
    const PostScript post = millWith("this.lineNumbers = { start: 10, step: 10, max: 99999 };");
    const std::string text =
        postJobs({cut("A", 1, false), insert("R", NcOp::Raw, "M31\r\n/M01\n  #100=#100+1  \n"),
                  cut("B", 1, false)},
                 post, "P", 1000);
    CHECK_THAT(text, ContainsSubstring(" M31\n"));
    CHECK_THAT(text, ContainsSubstring("/N"));
    CHECK_THAT(text, ContainsSubstring(" M01\n"));
    CHECK_THAT(text, ContainsSubstring(" #100=#100+1\n"));
}

TEST_CASE("the raw range is the user's code, not the post's safe start after it",
          "[post][inserts]") {
    const PostScript& post = mill();
    const NcProgram program =
        lower({cut("A", 1, false), insert("R", NcOp::Raw, "M31\n#100=1"), cut("B", 1, false)}, "P",
              1000, lowerOptionsFor(post.manifest()));
    CancelToken cancel;
    const PostResult result = post.run(program, post.optionValues({}), cancel);
    REQUIRE(result.rawText.size() == 1);
    const auto [from, to] = result.rawText.front();
    const std::string skipped = result.text.substr(from, to - from);
    CHECK_THAT(skipped, ContainsSubstring("M31") && ContainsSubstring("#100=1"));
    CHECK(skipped.find("G94") == std::string::npos);
    // The safe start (G94 among it) comes after: the back-plot reads it.
    CHECK(result.text.find("G17 G21 G40 G49 G80 G90 G94", to) != std::string::npos);
}

TEST_CASE("a post without a handler for an insert refuses, naming it", "[post][inserts]") {
    const auto refusal = [](const PostScript& post, const PostJob& job) {
        try {
            (void)postJobs({cut("A", 1, false), job, cut("B", 1, false)}, post, "P", 1000);
        } catch (const Error& e) {
            return std::string(e.what());
        }
        return std::string("posted");
    };
    const PostScript noStop = millWith("this.stop = undefined;");
    CHECK_THAT(refusal(noStop, insert("Look at it", NcOp::Stop, "", true)),
               ContainsSubstring("no handler 'stop'") &&
                   ContainsSubstring("optional stop of the G-code insert 'Look at it'"));
    const PostScript noRaw = millWith("this.raw = undefined;");
    CHECK_THAT(refusal(noRaw, insert("Conveyor", NcOp::Raw, "M31")),
               ContainsSubstring("no handler 'raw'") &&
                   ContainsSubstring("raw G-code of the G-code insert 'Conveyor'"));
    // Without the insert, it posts.
    CHECK(refusal(noRaw, insert("Wait", NcOp::Dwell, {}, false, 1.0)) == "posted");
}
