// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup sheet generators (ADR-0012, DL-0124): loading, the manifest, running, the read-only
// data, oxcam:sheet, errors with the file and line, and folders of generators.

#include <ocam/foundation/DataDirectory.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/post/SheetGenerator.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>
#include <fmt/format.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

using namespace ocam;
using namespace ocam::post;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;

namespace {

constexpr const char* kManifest = R"js(
export const manifest = { id: "test-sheet", name: "Test sheet", version: "1.0.0", engine: 1 };
)js";

std::string sheetSource(const std::string& body) {
    return std::string(kManifest) + body;
}

SheetGenerator load(const std::string& source) {
    CancelToken cancel;
    return SheetGenerator::load(source, "sheet.js", cancel);
}

SheetResult run(const SheetGenerator& generator, const Json& data, const PictureCheck& check = {}) {
    CancelToken cancel;
    return generator.run(data, cancel, check);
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
                return;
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

TEST_CASE("a generator loads and its manifest is read", "[sheet]") {
    const SheetGenerator g = load(R"js(
export const manifest = { id: "shop-sheet", name: "Shop sheet", version: "2.1.0", engine: 1,
  description: "Ours", page: { size: "letter", orientation: "landscape", margin: 8 } };
export default function (sheet) { return "<p>hi</p>"; }
)js");
    CHECK(g.name() == "sheet.js");
    CHECK(g.manifest().id == "shop-sheet");
    CHECK(g.manifest().name == "Shop sheet");
    CHECK(g.manifest().version == "2.1.0");
    CHECK(g.manifest().description == "Ours");
    CHECK(g.manifest().pageSize == "letter");
    CHECK(g.manifest().landscape);
    CHECK(g.manifest().margin == 8.0);

    const SheetGenerator plain = load(sheetSource("export default () => '';"));
    CHECK(plain.manifest().pageSize.empty());
    CHECK_FALSE(plain.manifest().landscape);
    CHECK(plain.manifest().margin == 12.0);
}

TEST_CASE("a generator without a manifest, a valid one, or a function is refused", "[sheet]") {
    CHECK_THROWS_WITH(load("export default () => '';"), ContainsSubstring("'manifest'"));
    CHECK_THROWS_WITH(load(R"js(
export const manifest = { id: "x", name: "X", version: "1", engine: 1, colour: "red" };
export default () => "";
)js"),
                      ContainsSubstring("colour"));
    CHECK_THROWS_WITH(load(R"js(
export const manifest = { id: "Bad Id", name: "X", version: "1", engine: 1 };
export default () => "";
)js"),
                      ContainsSubstring("id"));
    CHECK_THROWS_WITH(load(sheetSource("export default 3;")),
                      ContainsSubstring("must be a function"));
    CHECK_THROWS_WITH(load(R"js(
export const manifest = { id: "x", name: "X", version: "1", engine: 99 };
export default () => "";
)js"),
                      ContainsSubstring("version 99"));
    CHECK_THROWS_WITH(load(sheetSource("export default () => ''; let x = ;")),
                      StartsWith("sheet.js:"));
}

TEST_CASE("a generator's function gets the data and returns the HTML", "[sheet]") {
    const SheetGenerator g = load(sheetSource(R"js(
export default function (sheet) {
  return `<h1>${sheet.project.name}</h1><p>${sheet.setups.length} ${sheet.setups[0].tools[0]}</p>`;
}
)js"));
    const Json data{{"project", {{"name", "Bracket"}}},
                    {"setups", Json::array({{{"tools", Json::array({7})}}})}};
    const SheetResult result = run(g, data);
    CHECK(result.html == "<h1>Bracket</h1><p>1 7</p>");
    CHECK(result.pictures.empty());
    CHECK(result.warnings.empty());

    SECTION("a result that is not text is an error") {
        CHECK_THROWS_WITH(run(load(sheetSource("export default () => 42;")), data),
                          ContainsSubstring("HTML as text"));
    }
    SECTION("each run starts afresh") {
        const SheetGenerator counting = load(sheetSource(R"js(
let runs = 0;
export default () => `${++runs}`;
)js"));
        CHECK(run(counting, data).html == "1");
        CHECK(run(counting, data).html == "1");
    }
}

TEST_CASE("the data is read-only to the generator", "[sheet]") {
    const Json data{{"project", {{"name", "Bracket"}}}, {"setups", Json::array({{{"n", 1}}})}};
    for (const char* change : {"sheet.project.name = 'x'", "sheet.setups[0].n = 2",
                               "sheet.setups.push(3)", "sheet.extra = 1"}) {
        const SheetGenerator g = load(sheetSource(
            fmt::format("export default function (sheet) {{ {}; return 'changed'; }}\n", change)));
        CHECK_THROWS_WITH(run(g, data), ContainsSubstring("TypeError"));
    }
}

TEST_CASE("a generator's errors name its file and line", "[sheet]") {
    const Json data = Json::object();
    CHECK_THROWS_WITH(run(load(sheetSource(R"js(
export default function (sheet) {
  return sheet.project.name;
}
)js")),
                          data),
                      StartsWith("sheet.js:4:") && ContainsSubstring("TypeError"));
    CHECK_THROWS_WITH(run(load(sheetSource(R"js(import { error } from "oxcam:sheet";
export default function () { error("no setups"); }
)js")),
                          data),
                      Catch::Matchers::Equals("sheet.js: no setups"));
}

TEST_CASE("a generator can import only oxcam:sheet", "[sheet]") {
    CHECK_THROWS_WITH(load(sheetSource("import { out } from \"oxcam:post\";\nexport default () "
                                       "=> '';")),
                      ContainsSubstring("can import only oxcam:sheet"));
    CHECK_THROWS_WITH(load(sheetSource("import x from \"./other.js\";\nexport default () => '';")),
                      ContainsSubstring("can import only oxcam:sheet"));
    const SheetGenerator g = load(sheetSource(R"js(
export default function () {
  try { Math.random(); return "random"; } catch (e) { return e.message; }
}
)js"));
    CHECK_THAT(run(g, Json::object()).html, ContainsSubstring("Math.random is not available"));
    CHECK(run(load(sheetSource("export default () => typeof Date;")), Json::object()).html ==
          "undefined");
}

TEST_CASE("picture() numbers the requests and checks them", "[sheet]") {
    const SheetGenerator g = load(sheetSource(R"js(
import { picture } from "oxcam:sheet";
export default function (sheet) {
  const a = picture({ setup: "Op 1", view: "iso" });
  const b = picture({ setup: "Op 1", view: "top", width: 600 });
  const again = picture({ setup: "Op 1", view: "iso" });
  return [a, b, again].join(" ");
}
)js"));
    std::vector<Json> checked;
    const SheetResult result = run(g, Json::object(), [&](const Json& r) { checked.push_back(r); });
    CHECK(result.html == "oxcam-picture:0 oxcam-picture:1 oxcam-picture:0");
    REQUIRE(result.pictures.size() == 2);
    CHECK(result.pictures[0] == Json{{"setup", "Op 1"}, {"view", "iso"}});
    CHECK(result.pictures[1] == Json{{"setup", "Op 1"}, {"view", "top"}, {"width", 600}});
    CHECK(checked == result.pictures);

    SECTION("a request the check refuses stops the generator at its line") {
        CHECK_THROWS_WITH(run(g, Json::object(),
                              [](const Json& r) {
                                  if (r.value("view", "") == "top") {
                                      throw Error(ErrorCode::InvalidArgument, "no such view");
                                  }
                              }),
                          StartsWith("sheet.js:7:") && ContainsSubstring("no such view"));
    }
    SECTION("a request must be an object") {
        CHECK_THROWS_WITH(run(load(sheetSource(R"js(
import { picture } from "oxcam:sheet";
export default () => picture("iso");
)js")),
                              Json::object()),
                          ContainsSubstring("picture: expected a request"));
    }
}

TEST_CASE("escape() writes the five HTML characters as entities", "[sheet]") {
    const SheetGenerator g = load(sheetSource(R"js(
import { escape } from "oxcam:sheet";
export default (sheet) => escape(sheet.text);
)js"));
    CHECK(run(g, Json{{"text", "a<b & \"c\" > 'd' Ø"}}).html ==
          "a&lt;b &amp; &quot;c&quot; &gt; &#39;d&#39; Ø");
    CHECK_THROWS_WITH(run(g, Json::object()), ContainsSubstring("escape: expected text"));
}

TEST_CASE("warning() collects warnings for after the export", "[sheet]") {
    const SheetGenerator g = load(sheetSource(R"js(
import { warning } from "oxcam:sheet";
export default () => { warning("no pictures"); warning("second"); return ""; };
)js"));
    CHECK(run(g, Json::object()).warnings == std::vector<std::string>{"no pictures", "second"});
}

TEST_CASE("warnings and picture requests count against the memory limit", "[sheet]") {
    // Kept outside the JavaScript heap, they still count, each one at least its own storage: an
    // empty warning repeated cannot grow without bound.
    CancelToken cancel;
    const EngineLimits limits{.memory = std::size_t{8} << 20};
    const SheetGenerator warnings = SheetGenerator::load(sheetSource(R"js(
import { warning } from "oxcam:sheet";
export default () => { for (let i = 0; i < 1000000; ++i) warning(); return ""; };
)js"),
                                                         "sheet.js", cancel, limits);
    CHECK_THROWS_WITH(warnings.run(Json::object(), cancel), ContainsSubstring("out of memory"));
    const SheetGenerator pictures = SheetGenerator::load(sheetSource(R"js(
import { picture } from "oxcam:sheet";
export default () => { for (let i = 0; i < 1000000; ++i) picture({ n: i, pad: "x".repeat(1000) }); return ""; };
)js"),
                                                         "sheet.js", cancel, limits);
    CHECK_THROWS_WITH(pictures.run(Json::object(), cancel), ContainsSubstring("out of memory"));
}

TEST_CASE("a folder of generators loads; built-in ids are reserved", "[sheet]") {
    const std::vector<std::string> builtin = builtinSheetGeneratorIds();
    REQUIRE(std::ranges::find(builtin, std::string(kDefaultSheetGenerator)) != builtin.end());
    CHECK(builtinSheetGenerator(kDefaultSheetGenerator).manifest().id == kDefaultSheetGenerator);
    CHECK_THROWS_WITH(builtinSheetGenerator("nothing"), ContainsSubstring("nothing"));

    TempFolder folder("oxcam-sheets");
    const std::filesystem::path& dir = folder.path;
    write(dir / "mine.js", R"js(
export const manifest = { id: "mine", name: "Mine", version: "1", engine: 1 };
export default () => "";
)js");
    write(dir / "notes.txt", "not a generator");
    std::vector<std::string> problems;
    std::vector<SheetFile> loaded = loadSheetFolder(dir, &problems);
    CHECK(problems.empty());
    REQUIRE(loaded.size() == 1);
    CHECK(loaded[0].generator.manifest().id == "mine");
    CHECK(loaded[0].file == dir / "mine.js");

    SECTION("a file that does not load, or has another file's id, is a problem named so") {
        write(dir / "broken.js", "export const manifest = {");
        write(dir / "zz-again.js", R"js(
export const manifest = { id: "mine", name: "Again", version: "1", engine: 1 };
export default () => "";
)js");
        problems.clear();
        CHECK(loadSheetFolder(dir, &problems).size() == 1);
        REQUIRE(problems.size() == 2);
        CHECK_THAT(problems[0], ContainsSubstring("broken.js"));
        CHECK_THAT(problems[1], ContainsSubstring("zz-again.js"));
        CHECK_THROWS_WITH(loadSheetFolder(dir), ContainsSubstring("broken.js"));
    }
    SECTION("a user's generator with a built-in id is not loaded") {
        write(dir / "copy.js", fmt::format(R"js(
export const manifest = {{ id: "{}", name: "Copy", version: "1", engine: 1 }};
export default () => "";
)js",
                                           kDefaultSheetGenerator));
        loaded = loadSheetFolder(dir);
        REQUIRE(loaded.size() == 2);
        problems.clear();
        dropBuiltinSheetIds(loaded, &problems);
        REQUIRE(loaded.size() == 1);
        CHECK(loaded[0].generator.manifest().id == "mine");
        REQUIRE(problems.size() == 1);
        CHECK_THAT(problems[0], ContainsSubstring("copy.js"));
    }
    SECTION("a cancelled load stops as cancelled, not as a problem of a file") {
        CancelToken cancel;
        cancel.requestCancel();
        problems.clear();
        CHECK_THROWS_AS(loadSheetFolder(dir, &problems, &cancel), OperationCancelled);
        CHECK(problems.empty());
    }
    SECTION("a missing folder is an error naming it") {
        CHECK_THROWS_WITH(loadSheetFolder(dir / "nowhere"), ContainsSubstring("nowhere"));
    }
}
