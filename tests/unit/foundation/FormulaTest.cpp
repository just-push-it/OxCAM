// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/Formula.hpp>
#include <ocam/foundation/Math.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <map>
#include <string>

using namespace ocam;
using Catch::Matchers::WithinAbs;

namespace {

double calc(std::string_view text) {
    return evaluateFormula(text, {});
}

/// The place (byte offset) of the error a formula gives, or -1 when it evaluates.
long errorAt(std::string_view text, const VariableLookup& lookup = {}) {
    try {
        (void)evaluateFormula(text, lookup);
    } catch (const FormulaError& e) {
        return static_cast<long>(e.position());
    }
    return -1;
}

std::string errorOf(std::string_view text, const VariableLookup& lookup = {}) {
    try {
        (void)evaluateFormula(text, lookup);
    } catch (const FormulaError& e) {
        return e.what();
    }
    return {};
}

} // namespace

TEST_CASE("formula precedence and associativity", "[formula]") {
    CHECK(calc("1 + 2 * 3") == 7.0);
    CHECK(calc("(1 + 2) * 3") == 9.0);
    CHECK(calc("10 - 4 - 3") == 3.0);
    CHECK(calc("12 / 3 / 2") == 2.0);
    CHECK(calc("2 ^ 3 ^ 2") == 512.0); // right-associative
    CHECK(calc("-2 ^ 2") == -4.0);     // the power binds tighter than the minus
    CHECK(calc("2 ^ -1") == 0.5);
    CHECK(calc("--3") == 3.0);
    CHECK(calc("+3 - -3") == 6.0);
    CHECK(calc("= 60 / 2") == 30.0); // a leading "=" as a spreadsheet's
    CHECK(calc(".5 + 1.") == 1.5);
    CHECK(calc("1e-3 * 2E2") == 0.2);
}

TEST_CASE("formula functions", "[formula]") {
    CHECK(calc("min(3, 1, 2)") == 1.0);
    CHECK(calc("max(3, 1, 2)") == 3.0);
    CHECK(calc("abs(-2.5)") == 2.5);
    CHECK(calc("sqrt(16)") == 4.0);
    CHECK(calc("round(2.5)") == 3.0);
    CHECK(calc("round(-2.5)") == -3.0);
    CHECK(calc("round(1.23456, 2)") == 1.23);
    CHECK(calc("floor(-1.5)") == -2.0);
    CHECK(calc("ceil(1.2)") == 2.0);
    CHECK_THAT(calc("sin(30)"), WithinAbs(0.5, 1e-12));
    CHECK_THAT(calc("cos(60)"), WithinAbs(0.5, 1e-12));
    CHECK_THAT(calc("tan(45)"), WithinAbs(1.0, 1e-12));
    CHECK_THAT(calc("atan(1)"), WithinAbs(45.0, 1e-12));
    CHECK_THAT(calc("pi"), WithinAbs(kPi, 0.0));
    CHECK_THAT(calc("2 * PI"), WithinAbs(2 * kPi, 0.0)); // names ignore case
    CHECK(calc("MAX(1, 2)") == 2.0);
}

TEST_CASE("formula variables", "[formula]") {
    const std::map<std::string, double> values{{"spindle_rpm", 1200.0}, {"tool_diameter", 6.0}};
    const VariableLookup lookup = [&](std::string_view name) {
        const auto it = values.find(std::string(name));
        if (it == values.end()) {
            throw Error(ErrorCode::InvalidArgument, "unknown variable #" + std::string(name));
        }
        return it->second;
    };
    CHECK(evaluateFormula("60 / #spindle_rpm", lookup) == 0.05);
    CHECK(evaluateFormula("#tool_diameter * 0.5", lookup) == 3.0);
    CHECK(evaluateFormula("#Tool_Diameter/2", lookup) == 3.0);

    const Formula f("#tool_diameter * 2 + #spindle_rpm - #tool_diameter");
    CHECK(f.variables() == std::vector<std::string>{"tool_diameter", "spindle_rpm"});

    // An unknown one is reported at its place, with the lookup's message.
    CHECK(errorAt("1 + #nope", lookup) == 4);
    CHECK(errorOf("1 + #nope", lookup) == "unknown variable #nope");
    // Without a lookup, every variable is unknown.
    CHECK(errorAt("#a") == 0);
}

TEST_CASE("formula errors and their places", "[formula]") {
    CHECK(errorAt("") == 0);
    CHECK(errorAt("   ") == 3);
    CHECK(errorAt("1 +") == 3);
    CHECK(errorAt("1 + * 2") == 4);
    CHECK(errorAt("(1 + 2") == 0); // the "(" that is not closed
    CHECK(errorAt("1 + 2)") == 5);
    CHECK(errorAt("2 3") == 2);
    CHECK(errorAt("# 3") == 0);
    CHECK(errorAt("foo(1)") == 0);
    CHECK(errorOf("foo(1)") == "unknown function 'foo'");
    CHECK(errorAt("x + 1") == 0);
    CHECK(errorAt("sqrt 4") == 5);
    CHECK(errorAt("sqrt(1, 2)") == 0);
    CHECK(errorAt("min()") == 0);
    CHECK(errorAt("1.2.3") == 3);
    CHECK(errorAt("1 / (2 - 2)") == 2);
    CHECK(errorOf("1 / 0") == "division by zero");
    CHECK(errorAt("2 * sqrt(-1)") == 4);
    CHECK(errorAt("round(1, 0.5)") == 0);
    CHECK(errorAt("10 ^ 400") == 3); // not a finite number
    CHECK(errorAt("tan(90)") == 0);
    CHECK(errorAt("$") == 0);
}

TEST_CASE("formula numbers with units", "[formula]") {
    const UnitConstant inMm = [](double v, std::string_view unit) -> std::optional<double> {
        if (unit == "in" || unit == "\"") {
            return v * 25.4;
        }
        if (unit == "mm") {
            return v;
        }
        return std::nullopt;
    };
    CHECK_THAT(evaluateFormula("0.01in + 1", {}, inMm), WithinAbs(1.254, 1e-12));
    CHECK_THAT(evaluateFormula("1\" - 25mm", {}, inMm), WithinAbs(0.4, 1e-12));
    // A unit the field does not take, or none at all.
    try {
        (void)evaluateFormula("2 + 3kg", {}, inMm);
        FAIL("a kg length");
    } catch (const FormulaError& e) {
        CHECK(e.position() == 5);
    }
    CHECK(errorAt("3in") == 1);
    // An exponent is not a unit.
    CHECK(evaluateFormula("1e2", {}, inMm) == 100.0);
}

TEST_CASE("rounding to a field's decimals", "[formula]") {
    CHECK(roundToDecimals(0.123456, 3) == 0.123);
    CHECK(roundToDecimals(1234.5, 0) == 1235.0); // as the text shows it
    CHECK(roundToDecimals(-0.0001, 2) == 0.0);   // no -0
    CHECK(roundToDecimals(2.675, 2) == 2.67);    // 2.67499999... as written in binary
    CHECK(roundToDecimals(0.05, 2) == 0.05);
}
