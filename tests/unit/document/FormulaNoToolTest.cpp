// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A formula on a cutting value the operation sets for itself waits for a tool (#408): with no
// tool the operation's problem is the missing tool, not the formula, and the formula gives its
// value again once a tool is chosen.

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

using namespace ocam;
using namespace ocam::document;
namespace cmd = ocam::document::commands;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinRel;

namespace {

/// A setup with two tools of `type` (T1 of `small`, T2 of `large` diameter) and an operation
/// "Op" of `opType` on T1.
Document project(const char* type, double small, double large, const char* opType) {
    Document doc{Project{}};
    (void)cmd::run(doc, "setup.add", Json{{"model", ""}});
    (void)cmd::run(doc, "tool.add", Json{{"type", type}, {"number", 1}, {"diameter", small}});
    (void)cmd::run(doc, "tool.add", Json{{"type", type}, {"number", 2}, {"diameter", large}});
    (void)cmd::run(doc, "operation.add",
                   Json{{"setup", doc.project().setups.front().id.toString()},
                        {"type", opType},
                        {"name", "Op"},
                        {"tool", "T1"}});
    return doc;
}

const Operation& op(const Document& doc) {
    return doc.project().setups.front().operations.front();
}

/// What generation refuses the operation with.
std::string refusal(const Document& doc) {
    CancelToken cancel;
    NullProgress progress;
    try {
        (void)generateToolpath(doc, doc.project().setups.front(), op(doc), cancel, progress);
    } catch (const Error& e) {
        return e.what();
    }
    FAIL("generation did not refuse");
    return {};
}

/// Clears the operation's tool, checks the formula waits for one, then chooses T2.
void checkWaitsForTool(Document& doc, const std::string& field) {
    const Json cleared = cmd::run(doc, "operation.set", Json{{"operation", "Op"}, {"tool", ""}});
    REQUIRE_FALSE(op(doc).toolId);
    // Kept, and not a problem: there is no preset to override until there is a tool.
    CHECK(op(doc).formulas.contains(field));
    CHECK_FALSE(cleared.contains("formula_problems"));
    CHECK(operationFormulaProblems(doc.project(), op(doc)).empty());
    const Json got = cmd::query(doc, "operation.get", Json{{"operation", "Op"}});
    CHECK_FALSE(got.contains("formula_problems"));
    // Generation stops at the missing tool, as without the formula.
    const std::string withFormula = refusal(doc);
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Op"}, {"formulas", {{field, nullptr}}}});
    REQUIRE(op(doc).formulas.empty());
    CHECK(withFormula == refusal(doc));
    CHECK_THAT(withFormula, ContainsSubstring("choose a tool"));
    doc.undo();
    REQUIRE(op(doc).formulas.contains(field));

    (void)cmd::run(doc, "operation.set", Json{{"operation", "Op"}, {"tool", "T2"}});
    REQUIRE(op(doc).toolId);
    CHECK(operationFormulaProblems(doc.project(), op(doc)).empty());
}

} // namespace

TEST_CASE("formulas waiting for a tool: a pocket's feed per tooth", "[document][formula]") {
    Document doc = project("flat_end_mill", 6.0, 10.0, "pocket2d");
    const std::string field = "preset_overrides.feed_per_tooth";
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Op"}, {"formulas", {{field, "#tool_diameter * 0.005"}}}});
    REQUIRE(op(doc).presetOverrides.feedPerTooth);
    CHECK_THAT(*op(doc).presetOverrides.feedPerTooth, WithinRel(0.03, 1e-9));

    checkWaitsForTool(doc, field);
    // The Ø10 tool's: the formula gave its value again.
    REQUIRE(op(doc).presetOverrides.feedPerTooth);
    CHECK_THAT(*op(doc).presetOverrides.feedPerTooth, WithinRel(0.05, 1e-9));
}

TEST_CASE("formulas waiting for a tool: a drill's plunge feed", "[document][formula]") {
    Document doc = project("drill", 6.0, 10.0, "drill");
    const std::string field = "preset_overrides.plunge_feed";
    (void)cmd::run(doc, "operation.set",
                   Json{{"operation", "Op"}, {"formulas", {{field, "#tool_diameter * 10"}}}});
    REQUIRE(op(doc).presetOverrides.plungeFeed);
    const double before = *op(doc).presetOverrides.plungeFeed;

    checkWaitsForTool(doc, field);
    REQUIRE(op(doc).presetOverrides.plungeFeed);
    CHECK_THAT(*op(doc).presetOverrides.plungeFeed, WithinRel(before * 10.0 / 6.0, 1e-9));
}
