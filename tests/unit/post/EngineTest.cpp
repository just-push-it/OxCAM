// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The JavaScript post engine (DL-0039): loading, manifests and options, running handlers, the
// sandbox, limits, cancellation and error reporting.

#include <ocam/foundation/Error.hpp>
#include <ocam/post/Engine.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <limits>
#include <string>
#include <thread>

using namespace ocam;
using namespace ocam::post;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;
using Catch::Matchers::WithinAbs;

namespace {

constexpr const char* kManifest = R"js(
export const manifest = {
  id: "test-post", name: "Test post", version: "1.0.0", engine: 1, machines: ["mill3"],
};
)js";

/// A post with the test manifest, no options, and `body` (which defines the default export).
std::string postSource(const std::string& body, const std::string& options = "[]") {
    return std::string(kManifest) + "export const options = " + options + ";\n" + body;
}

/// A post class that writes one line per handler call: "<handler> <op fields>".
const std::string kEchoPost = postSource(R"js(
import { out } from "oxcam:post";
export default class {
  constructor(context) { this.program = context.program; this.options = context.options; }
  programBegin(p) { out.line(`begin ${p.name} ${p.number}`); }
  programEnd(p) { out.line("end"); }
  comment(i) { out.line(`comment ${i.text}`); }
  toolChange(i) { out.line(`toolChange ${i.tool} ${i.tool_name}`); }
  rapid(i) { out.line(`rapid ${i.x} ${i.y} ${i.z}`); }
  linear(i) { out.line(`linear ${i.x} ${i.y} ${i.z} ${i.feed}`); }
}
)js");

PostScript load(const std::string& source, const EngineLimits& limits = {}) {
    CancelToken cancel;
    return PostScript::load(source, "post.js", cancel, limits);
}

NcProgram smallProgram() {
    NcProgram program;
    program.name = "PART SETUP 1";
    program.number = 1000;
    NcInstr comment;
    comment.op = NcOp::Comment;
    comment.text = "Face";
    NcInstr tool;
    tool.op = NcOp::ToolChange;
    tool.tool = 3;
    tool.toolName = "D10 end mill";
    NcInstr rapid;
    rapid.op = NcOp::Rapid;
    rapid.target = Vec3(10.0, 20.0, std::numeric_limits<double>::quiet_NaN());
    NcInstr linear;
    linear.op = NcOp::Linear;
    linear.target = Vec3(10.0, 20.0, -1.5);
    linear.feed = 10.0; // mm/s = 600 mm/min
    program.instrs = {comment, tool, rapid, linear};
    return program;
}

std::string runText(const PostScript& script, const NcProgram& program = smallProgram(),
                    const Json& options = Json::object()) {
    CancelToken cancel;
    return script.run(program, script.optionValues(options), cancel).text;
}

/// The message of the Error that `f` throws (fails when it throws none).
template <class F> std::string errorOf(F&& f) {
    try {
        f();
    } catch (const Error& e) {
        return e.what();
    }
    FAIL("no error thrown");
    return {};
}

} // namespace

TEST_CASE("a post loads with its manifest and the declarations' defaults") {
    const PostScript script = load(kEchoPost);
    const PostManifest& m = script.manifest();
    CHECK(script.name() == "post.js");
    CHECK(m.id == "test-post");
    CHECK(m.name == "Test post");
    CHECK(m.version == "1.0.0");
    CHECK(m.engine == 1);
    CHECK(m.machines == std::vector<std::string>{"mill3"});
    CHECK(m.extension == "nc");
    CHECK_THAT(m.maxArcSweep, WithinAbs(kPi, 1e-12));
    CHECK(m.arcPlanes == std::vector<std::string>{"xy", "zx", "yz"});
    CHECK(m.helicalArcs);
    CHECK(m.cycles.size() == 7);
    CHECK(m.tcp);
    CHECK_FALSE(m.verify);
    CHECK(m.encoding == "ascii");
    CHECK(script.options().empty());
}

TEST_CASE("manifest declarations are read") {
    const PostScript script = load(R"js(
export const manifest = {
  id: "lathe-post", name: "Lathe", version: "2.1", engine: 1, machines: ["lathe2"],
  extension: "tap", arcs: { maxSweep: 90, planes: ["zx"], helical: false }, tolerance: 0.01,
  cycles: ["drill"], multiAxis: "machine", verify: "fanuc-lathe",
};
export const options = [];
export default class {}
)js");
    const PostManifest& m = script.manifest();
    CHECK(m.extension == "tap");
    CHECK_THAT(m.maxArcSweep, WithinAbs(kPi / 2.0, 1e-12));
    CHECK(m.arcPlanes == std::vector<std::string>{"zx"});
    CHECK_FALSE(m.helicalArcs);
    CHECK_THAT(m.tolerance, WithinAbs(0.01, 1e-12));
    CHECK(m.cycles == std::vector<std::string>{"drill"});
    CHECK_FALSE(m.tcp);
    // The name of oxcam:fanuc's lathe dialect, from before posts declared their own.
    REQUIRE(m.verify);
    CHECK(m.verify->diameter);
    // The generic lathe's, with the live tooling codes the reader knew before (G95 with a Z),
    // and G94 feed per minute as the reader took it on a lathe (G-code system B).
    BackplotDialect generic = *builtinPost("fanuc-generic-lathe").manifest().verify;
    generic.codes[940] = GCodeRule{{GMeaning::FeedPerMinute}, 0, {}};
    CHECK(*m.verify == generic);
    CHECK(m.verify->codes.at(950).withWord == 'Z');
}

TEST_CASE("a post runs its handlers over the program in order") {
    const PostScript script = load(kEchoPost);
    CHECK(runText(script) == "begin PART SETUP 1 1000\n"
                             "comment Face\n"
                             "toolChange 3 D10 end mill\n"
                             "rapid 10 20 null\n"
                             "linear 10 20 -1.5 600\n"
                             "end\n");
}

TEST_CASE("posting twice gives the same text") {
    const PostScript script = load(kEchoPost);
    CHECK(runText(script) == runText(script));
}

TEST_CASE("a run starts from a fresh module, not from what the load or an earlier run left") {
    const PostScript script = load(postSource(R"js(
import { out } from "oxcam:post";
let runs = 0;
runs += 1;
export default class {
  programBegin() { out.line(`evaluations ${runs}`); }
  programEnd() {}
  comment() {} toolChange() {} rapid() {} linear() {}
}
)js"));
    CHECK(runText(script) == "evaluations 1\n");
    CHECK(runText(script) == "evaluations 1\n");
}

TEST_CASE("warnings are collected") {
    const PostScript script = load(postSource(R"js(
import { warning } from "oxcam:post";
export default class {
  programBegin() { warning("check the tool table"); }
  programEnd() {}
  comment() {} toolChange() {} rapid() {} linear() {}
}
)js"));
    CancelToken cancel;
    const PostResult result = script.run(smallProgram(), script.optionValues({}), cancel);
    CHECK(result.warnings == std::vector<std::string>{"check the tool table"});
}

TEST_CASE("options: definitions, defaults and values") {
    const PostScript script = load(postSource(R"js(
import { out } from "oxcam:post";
export default class {
  constructor(context) { this.options = context.options; }
  programBegin() { out.line(JSON.stringify(this.options)); }
  programEnd() {}
  comment() {} toolChange() {} rapid() {} linear() {}
}
)js",
                                              R"js([
  { id: "optionalStop", label: "Optional stop", type: "bool", default: false },
  { id: "safeZ", label: "Safe Z", type: "number", default: 50, min: 0, max: 500 },
  { id: "arcs", label: "Arcs", type: "choice", default: "ijk", choices: ["ijk", "r"] },
  { id: "header", label: "Header", type: "text", default: "" },
  { id: "smoothing", label: "Smoothing", type: "bool", default: true, scope: "operation",
    holes: false },
])js"));
    REQUIRE(script.options().size() == 5);
    CHECK(script.options()[1].type == PostOption::Type::Number);
    CHECK(script.options()[1].max == 500.0);
    CHECK(script.options()[4].scope == PostOption::Scope::Operation);
    // Not an option of the hole operations; the others are.
    CHECK_FALSE(script.options()[4].holeOperations);
    CHECK(script.options()[0].holeOperations);

    const Json defaults = script.optionValues({});
    CHECK(defaults ==
          Json{{"optionalStop", false}, {"safeZ", 50}, {"arcs", "ijk"}, {"header", ""}});
    CHECK(script.optionValues({{"arcs", "r"}, {"safeZ", 20.5}})["arcs"] == "r");
    CHECK_THAT(runText(script, smallProgram(), {{"optionalStop", true}}),
               StartsWith(R"({"arcs":"ijk","header":"","optionalStop":true,"safeZ":50})"));

    CHECK_THAT(errorOf([&] { (void)script.optionValues({{"nope", 1}}); }),
               ContainsSubstring("has no option 'nope'"));
    CHECK_THAT(errorOf([&] { (void)script.optionValues({{"safeZ", "high"}}); }),
               ContainsSubstring("option 'safeZ' must be a number"));
    CHECK_THAT(errorOf([&] { (void)script.optionValues({{"safeZ", 900}}); }),
               ContainsSubstring("must be at most 500"));
    CHECK_THAT(errorOf([&] { (void)script.optionValues({{"arcs", "polar"}}); }),
               ContainsSubstring("must be one of: ijk, r"));
    CHECK_THAT(errorOf([&] { (void)script.optionValues({{"smoothing", false}}); }),
               ContainsSubstring("is set per operation"));
}

TEST_CASE("invalid option definitions are refused when the post loads") {
    auto withOptions = [](const std::string& options) {
        return errorOf([&] { (void)load(postSource("export default class {}", options)); });
    };
    CHECK_THAT(withOptions(R"([{ id: "a", label: "A", type: "bool", default: 3 }])"),
               ContainsSubstring("option 'a': the default must be true or false"));
    CHECK_THAT(withOptions(R"([{ id: "a", label: "A", type: "choice", default: "x" }])"),
               ContainsSubstring("needs 'choices'"));
    CHECK_THAT(withOptions(R"([{ id: "a", label: "A", type: "number", default: 1, min: 5 }])"),
               ContainsSubstring("the default must be at least 5"));
    CHECK_THAT(withOptions(R"([{ id: "a", label: "A", type: "bool", default: true },
                                { id: "a", label: "B", type: "bool", default: true }])"),
               ContainsSubstring("defined twice"));
    CHECK_THAT(withOptions(R"([{ id: "a", label: "A", type: "bool", default: true, colour: 1 }])"),
               ContainsSubstring("post.js"));
    CHECK_THAT(
        withOptions(R"([{ id: "a", label: "A", type: "bool", default: true, holes: false }])"),
        ContainsSubstring("only operation options have 'holes'"));
    CHECK_THAT(
        withOptions(R"([{ id: "a", label: "A", type: "bool", default: true, limit: "max_feed" }])"),
        ContainsSubstring("only number options of the program have a 'limit'"));
}

TEST_CASE("invalid manifests and exports are refused when the post loads") {
    CHECK_THAT(
        errorOf([] { (void)load(R"js(export const options = []; export default class {})js"); }),
        ContainsSubstring("post.js: the post does not export 'manifest'"));
    CHECK_THAT(errorOf([] { (void)load(std::string(kManifest) + "export default class {}"); }),
               ContainsSubstring("does not export 'options'"));
    CHECK_THAT(errorOf([] { (void)load(postSource("export default 42;")); }),
               ContainsSubstring("the post's default export must be a class"));
    CHECK_THAT(errorOf([] { (void)load(postSource("")); }),
               ContainsSubstring("the post's default export must be a class"));

    // Unknown declarations are errors, so a misspelled one cannot silently do nothing.
    const std::string misspelled = R"js(
export const manifest = { id: "p", name: "P", version: "1", engine: 1, machines: ["mill3"],
                          arcs: { maxSweeep: 90 } };
export const options = [];
export default class {}
)js";
    CHECK_THAT(errorOf([&] { (void)load(misspelled); }), ContainsSubstring("post.js"));

    const std::string newer = R"js(
export const manifest = { id: "p", name: "P", version: "1", engine: 7, machines: ["mill3"] };
export const options = [];
export default class {}
)js";
    try {
        (void)load(newer);
        FAIL("a post for a newer engine loaded");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Unsupported);
        CHECK_THAT(e.what(), ContainsSubstring("needs post engine version 7; this OxCAM has "
                                               "version 1"));
    }
}

TEST_CASE("errors name the post's file, line and message") {
    // Syntax errors.
    try {
        (void)load(postSource("export default class {\n  programBegin( {\n}\n"));
        FAIL("a syntax error loaded");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::Parse);
        CHECK_THAT(e.what(), StartsWith("post.js:"));
        CHECK_THAT(e.what(), ContainsSubstring("SyntaxError"));
    }

    // An exception thrown by a handler: line 8 of the source below is the throw.
    const std::string throwing = postSource(R"js(export default class {
  programBegin() {}
  programEnd() {}
  comment() {}
  toolChange(i) {
    this.fail(i);
  }
  fail(i) { throw new RangeError(`no tool ${i.tool}`); }
  rapid() {} linear() {}
}
)js");
    const int throwLine =
        1 + static_cast<int>(std::count(
                throwing.begin(),
                throwing.begin() + static_cast<std::ptrdiff_t>(throwing.find("throw new")), '\n'));
    try {
        (void)runText(load(throwing));
        FAIL("the handler's exception was lost");
    } catch (const Error& e) {
        CHECK(e.code() == ErrorCode::InvalidArgument);
        CHECK_THAT(e.what(), StartsWith(fmt::format("post.js:{}:", throwLine)));
        CHECK_THAT(e.what(), ContainsSubstring("RangeError: no tool 3"));
    }

    // error() stops posting with the post's own message.
    const PostScript stopping = load(postSource(R"js(
import { error } from "oxcam:post";
export default class {
  programBegin() {} programEnd() {} comment() {} rapid() {} linear() {}
  toolChange(i) { error(`tool ${i.tool} is not in the magazine`); }
}
)js"));
    CHECK(errorOf([&] { (void)runText(stopping); }) == "post.js: tool 3 is not in the magazine");

    // Values that are not Error objects.
    CHECK_THAT(errorOf([] { (void)load(postSource("throw 'plain';\nexport default class {}")); }),
               ContainsSubstring("post.js: uncaught plain"));
}

TEST_CASE("a missing or async handler is an error naming it") {
    const PostScript missing = load(postSource(R"js(
export default class { programBegin() {} programEnd() {} comment() {} rapid() {} linear() {} }
)js"));
    CHECK(errorOf([&] { (void)runText(missing); }) ==
          "post.js: the post has no handler 'toolChange'");

    const PostScript async = load(postSource(R"js(
export default class {
  programBegin() {} programEnd() {} toolChange() {} rapid() {} linear() {}
  async comment() {}
}
)js"));
    CHECK_THAT(errorOf([&] { (void)runText(async); }),
               ContainsSubstring("handler 'comment' is async"));
}

TEST_CASE("sandbox: posts can import only oxcam: modules") {
    for (const char* module : {"std", "os", "./helpers.js", "../lib.js", "C:/posts/lib.js",
                               "https://example.com/lib.js"}) {
        CAPTURE(module);
        const std::string source = postSource(fmt::format("import * as m from \"{}\";\n"
                                                          "export default class {{}}",
                                                          module));
        CHECK_THAT(errorOf([&] { (void)load(source); }),
                   ContainsSubstring("posts can import only oxcam: modules"));
    }
    CHECK_THAT(errorOf([] {
                   (void)load(postSource("import * as m from \"oxcam:nothing\";\n"
                                         "export default class {}"));
               }),
               ContainsSubstring("there is no module 'oxcam:nothing'"));
    CHECK_THAT(
        errorOf([] { (void)load(postSource("await import('./x.js');\nexport default class {}")); }),
        ContainsSubstring("posts can import only oxcam: modules"));
}

TEST_CASE("sandbox: no clock, no randomness, no host objects") {
    const PostScript script = load(postSource(R"js(
import { out } from "oxcam:post";
export default class {
  programBegin() {
    out.line([typeof Date, typeof performance, typeof WeakRef, typeof std, typeof os,
              typeof require, typeof process, typeof print, typeof console].join(" "));
    try { Math.random(); out.line("random"); } catch (e) { out.line(e.message); }
  }
  programEnd() {} comment() {} toolChange() {} rapid() {} linear() {}
}
)js"));
    CHECK(runText(script) == "undefined undefined undefined undefined undefined undefined "
                             "undefined undefined undefined\n"
                             "Math.random is not available in posts: the same program must give "
                             "the same output\n");
}

TEST_CASE("sandbox: the memory limit stops a post that allocates without bound") {
    EngineLimits limits;
    limits.memory = std::size_t{32} << 20;
    CHECK_THAT(errorOf([&] {
                   (void)load(postSource("const a = []; for (;;) a.push(new Array(1000).fill(1));\n"
                                         "export default class {}"),
                              limits);
               }),
               ContainsSubstring("out of memory"));
}

TEST_CASE("sandbox: endless recursion ends in a RangeError, not a crash") {
    CHECK_THAT(errorOf([] {
                   (void)load(postSource("function f(n) { return f(n + 1) + 1; }\nf(0);\n"
                                         "export default class {}"));
               }),
               ContainsSubstring("RangeError"));
}

TEST_CASE("cancelling stops a post, even one that never returns") {
    const std::string endless = postSource("for (;;) {}\nexport default class {}");
    CancelToken cancel;
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        cancel.requestCancel();
    });
    CHECK_THROWS_AS(PostScript::load(endless, "post.js", cancel), OperationCancelled);
    canceller.join();

    const PostScript looping = load(postSource(R"js(
export default class {
  programBegin() {} programEnd() {} comment() {} rapid() {} linear() {}
  toolChange() { for (;;) {} }
}
)js"));
    CancelToken runCancel;
    std::thread runCanceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        runCancel.requestCancel();
    });
    CHECK_THROWS_AS(looping.run(smallProgram(), looping.optionValues({}), runCancel),
                    OperationCancelled);
    runCanceller.join();
}

TEST_CASE("a post whose top level never ends is stopped when it loads") {
    // Posts load on the window's thread (an agent's post.add among them): never for ever.
    const std::string endless = postSource("for (;;) {}\nexport default class {}");
    EngineLimits limits;
    limits.loadTime = std::chrono::milliseconds(200);
    CancelToken cancel;
    const auto started = std::chrono::steady_clock::now();
    CHECK_THAT(errorOf([&] { (void)PostScript::load(endless, "post.js", cancel, limits); }),
               ContainsSubstring("ran longer than 200 ms when it loaded"));
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(10));
    // Running a program has no such limit: the same limits run a post that takes longer.
    const PostScript slow = PostScript::load(postSource(R"js(
export default class {
  programBegin() { const end = 3e7; let x = 0; for (let i = 0; i < end; ++i) x += i; }
  programEnd() {} comment() {} toolChange() {} rapid() {} linear() {}
}
)js"),
                                             "slow.js", cancel, limits);
    CHECK_NOTHROW(slow.run(smallProgram(), slow.optionValues({}), cancel));
}

TEST_CASE("out.line refuses text with line breaks") {
    const PostScript script = load(postSource(R"js(
import { out } from "oxcam:post";
export default class {
  programBegin() { out.line("G0 X0\nM30"); }
  programEnd() {} comment() {} toolChange() {} rapid() {} linear() {}
}
)js"));
    CHECK_THAT(errorOf([&] { (void)runText(script); }),
               ContainsSubstring("out.line: the text has a line break"));
}

TEST_CASE("a manifest's description and control are read, and the source is kept",
          "[post][manifest]") {
    const std::string source = R"js(
export const manifest = {
  id: "described", name: "Described", version: "1.0.0", engine: 1, machines: ["mill3"],
  description: "For the shop's VMC", control: "Fanuc-style",
};
export const options = [];
export default class {}
)js";
    const PostScript post = load(source);
    CHECK(post.manifest().description == "For the shop's VMC");
    CHECK(post.manifest().control == "Fanuc-style");
    CHECK(post.source() == source);
    CHECK(load(postSource("export default class {}")).manifest().description.empty());
}

TEST_CASE("withIdAndName changes only the manifest's id and name", "[post][manifest]") {
    const std::string source = R"js(// id: "comment-id", name: "comment"
import { FanucMill } from "oxcam:fanuc";
const other = { id: "not-this", name: "Nor this" };
export const manifest = {
  // name: "a comment"
  workOffsets: [{ from: 1, to: 6, code: "G{}", start: 54, name: "Standard" }],
  id: 'old-id',
  version: "1.0.0", engine: 1, machines: ["mill3"],
  name:
    "Old \"name\"",
};
export const options = [{ id: "keep", label: "Keep", type: "bool", default: true }];
export default class extends FanucMill {}
)js";
    const std::string renamed = withIdAndName(source, "new-id", "New \"one\" \\ here");
    std::string expected = source;
    expected.replace(expected.find("'old-id'"), 8, "'new-id'");
    const std::string oldName = R"("Old \"name\"")";
    expected.replace(expected.find(oldName), oldName.size(), R"("New \"one\" \\ here")");
    CHECK(renamed == expected);
    const PostScript post = load(renamed);
    CHECK(post.manifest().id == "new-id");
    CHECK(post.manifest().name == "New \"one\" \\ here");
    CHECK(post.options().at(0).id == "keep");

    // Every built-in post can be copied this way.
    for (const std::string& id : builtinPostIds()) {
        const PostScript copy =
            load(withIdAndName(builtinPost(id).source(), id + "-copy", "My copy"));
        CHECK(copy.manifest().id == id + "-copy");
        CHECK(copy.manifest().name == "My copy");
    }

    CHECK_THROWS_WITH(withIdAndName("export default class {}", "a", "b"),
                      ContainsSubstring("export const manifest"));
    CHECK_THROWS_WITH(withIdAndName("export const manifest = { id: ID, name: \"x\" };", "a", "b"),
                      ContainsSubstring("no id:"));
    CHECK_THROWS_WITH(withIdAndName("export const manifest = { id: \"x\" };", "a", "b"),
                      ContainsSubstring("no name:"));
    // A value that only starts with a string is not one OxCAM can change.
    CHECK_THROWS_WITH(
        withIdAndName("export const manifest = { id: \"x\" + \"-y\", name: \"n\" };", "a", "b"),
        ContainsSubstring("no id:"));
    CHECK_THROWS_WITH(
        withIdAndName("export const manifest = { id: \"x\", name: \"n\".trim() };", "a", "b"),
        ContainsSubstring("no name:"));
    // A string followed by a comment is still the whole value.
    CHECK(withIdAndName("export const manifest = { id: \"x\" /* id */, name: \"n\" // name\n};",
                        "a", "b") ==
          "export const manifest = { id: \"a\" /* id */, name: \"b\" // name\n};");

    // The declaration in a comment or a string is not the manifest.
    const std::string commented =
        R"js(// export const manifest = { id: "example", name: "Example" };
/* export const manifest = { id: "block", name: "Block" }; */
const text = "export const manifest = { id: 'quoted', name: 'Quoted' }";
export   const manifest =
  { id: "real", name: "Real" };
)js";
    std::string commentedExpected = commented;
    commentedExpected.replace(commentedExpected.find("\"real\""), 6, "\"new\"");
    commentedExpected.replace(commentedExpected.find("\"Real\""), 6, "\"New\"");
    CHECK(withIdAndName(commented, "new", "New") == commentedExpected);
    CHECK_THROWS_WITH(
        withIdAndName("// export const manifest = { id: \"x\", name: \"n\" };\n", "a", "b"),
        ContainsSubstring("export const manifest"));

    // Nor is one in a regular expression; a division is still one.
    const std::string regex =
        R"js(const pattern = /export const manifest = { id: "decoy", name: "Decoy" }/g;
const half = 4 / 2, quarter = half / 2;
const inClass = /[/]export const manifest = { id: "class", name: "Class" }/;
export const manifest = { id: "real", name: "Real", match: /id: "x"/ };
)js";
    std::string regexExpected = regex;
    regexExpected.replace(regexExpected.find("\"real\""), 6, "\"new\"");
    regexExpected.replace(regexExpected.find("\"Real\""), 6, "\"New\"");
    CHECK(withIdAndName(regex, "new", "New") == regexExpected);

    // An id or name set more than once, or that a spread may set, is not changed.
    CHECK_THROWS_WITH(withIdAndName("export const manifest = { id: \"first\", name: \"n\", "
                                    "id: \"actual\" };",
                                    "a", "b"),
                      ContainsSubstring("sets its id more than once"));
    CHECK_THROWS_WITH(withIdAndName("export const manifest = { id: \"x\", name: \"n\", "
                                    "\"name\": \"actual\" };",
                                    "a", "b"),
                      ContainsSubstring("sets its name more than once"));
    CHECK_THROWS_WITH(withIdAndName("export const manifest = { id: \"x\", name: \"n\", "
                                    "...base };",
                                    "a", "b"),
                      ContainsSubstring("spread"));
    // A spread inside a property's value is no spread of the manifest's.
    CHECK(withIdAndName("export const manifest = { id: \"x\", name: \"n\", m: [...a] };", "a",
                        "b") == "export const manifest = { id: \"a\", name: \"b\", m: [...a] };");
}
