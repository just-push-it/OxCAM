// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/Units.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using namespace ocam;
using Catch::Matchers::WithinAbs;

TEST_CASE("length conversion round-trips", "[units]") {
    STATIC_REQUIRE(toMm(1.0, LengthUnit::Inch) == 25.4);
    STATIC_REQUIRE(toMm(12.5, LengthUnit::Millimeter) == 12.5);
    REQUIRE_THAT(fromMm(toMm(0.375, LengthUnit::Inch), LengthUnit::Inch), WithinAbs(0.375, 1e-15));
}

TEST_CASE("feed conversion uses per-minute at the boundary", "[units]") {
    // 60 in/min = 1524 mm/min = 25.4 mm/s
    REQUIRE_THAT(feedPerMinToMmPerSec(60.0, LengthUnit::Inch), WithinAbs(25.4, 1e-12));
    REQUIRE_THAT(mmPerSecToFeedPerMin(25.4, LengthUnit::Millimeter), WithinAbs(1524.0, 1e-9));
}

TEST_CASE("angle conversion", "[units]") {
    REQUIRE_THAT(degToRad(180.0), WithinAbs(kPi, 1e-15));
    REQUIRE_THAT(radToDeg(kPi / 2.0), WithinAbs(90.0, 1e-12));
}

TEST_CASE("length unit parsing", "[units]") {
    CHECK(parseLengthUnit("mm") == LengthUnit::Millimeter);
    CHECK(parseLengthUnit("Millimetres") == LengthUnit::Millimeter);
    CHECK(parseLengthUnit("IN") == LengthUnit::Inch);
    CHECK(parseLengthUnit("inches") == LengthUnit::Inch);
    CHECK_FALSE(parseLengthUnit("").has_value());
    CHECK_FALSE(parseLengthUnit("cm").has_value());
    CHECK(toString(LengthUnit::Inch) == "in");
    CHECK(toString(LengthUnit::Millimeter) == "mm");
}

namespace {

// The degree sign, UTF-8 (as a QString gives it).
const std::string kDegree = "\xC2\xB0";

TypedValue typed(std::string_view text, Quantity quantity, std::string_view fieldUnit,
                 int decimals = 4) {
    return readTypedValue(text, quantity, fieldUnit, decimals);
}

bool acceptable(std::string_view text, Quantity quantity, std::string_view fieldUnit) {
    return typed(text, quantity, fieldUnit).state == TypedState::Acceptable;
}

bool refused(std::string_view text, Quantity quantity, std::string_view fieldUnit) {
    return typed(text, quantity, fieldUnit).state != TypedState::Acceptable;
}

} // namespace

TEST_CASE("every listed unit spelling has its scale", "[units][typed]") {
    using Q = Quantity;
    CHECK(unitScale(Q::Length, "mm") == 1.0);
    CHECK(unitScale(Q::Length, "cm") == 10.0);
    CHECK(unitScale(Q::Length, "m") == 1000.0);
    CHECK(unitScale(Q::Length, "in") == 25.4);
    CHECK(unitScale(Q::Length, "\"") == 25.4);
    CHECK(unitScale(Q::Length, "ft") == 304.8);
    CHECK(unitScale(Q::Length, "'") == 304.8);
    CHECK(unitScale(Q::Feed, "mm/min") == 1.0);
    CHECK(unitScale(Q::Feed, "in/min") == 25.4);
    CHECK(unitScale(Q::Feed, "m/min") == 1000.0);
    CHECK(unitScale(Q::Feed, "ft/min") == 304.8);
    CHECK(unitScale(Q::Feed, "mm/s") == 60.0);
    CHECK(unitScale(Q::Feed, "in/s") == 25.4 * 60.0);
    CHECK(unitScale(Q::Feed, "ipm") == 25.4);
    CHECK(unitScale(Q::Feed, "mmpm") == 1.0);
    CHECK(unitScale(Q::SurfaceSpeed, "m/min") == 1000.0);
    CHECK(unitScale(Q::SurfaceSpeed, "ft/min") == 304.8);
    CHECK(unitScale(Q::SurfaceSpeed, "sfm") == 304.8);
    CHECK(unitScale(Q::SurfaceSpeed, "mpm") == 1000.0);
    CHECK(unitScale(Q::Angle, kDegree) == 1.0);
    CHECK(unitScale(Q::Angle, "deg") == 1.0);
    REQUIRE(unitScale(Q::Angle, "rad").has_value());
    CHECK_THAT(*unitScale(Q::Angle, "rad"), WithinAbs(180.0 / kPi, 1e-12));
    CHECK(unitScale(Q::Time, "s") == 1.0);
    CHECK(unitScale(Q::Time, "ms") == 0.001);
    CHECK(unitScale(Q::Time, "min") == 60.0);
}

TEST_CASE("unit spellings are exact, case aside", "[units][typed]") {
    CHECK(unitScale(Quantity::Length, "MM") == 1.0);
    CHECK(unitScale(Quantity::Feed, "In/Min") == 25.4);
    CHECK(unitScale(Quantity::SurfaceSpeed, "SFM") == 304.8);
    CHECK_FALSE(unitScale(Quantity::Length, "millimeter").has_value());
    CHECK_FALSE(unitScale(Quantity::Length, "inch").has_value());
    CHECK_FALSE(unitScale(Quantity::Length, "mm/min").has_value());
    CHECK_FALSE(unitScale(Quantity::Feed, "mm").has_value());
    CHECK_FALSE(unitScale(Quantity::Feed, "sfm").has_value());
    CHECK_FALSE(unitScale(Quantity::SurfaceSpeed, "mm/min").has_value());
    CHECK_FALSE(unitScale(Quantity::SurfaceSpeed, "ipm").has_value());
    CHECK_FALSE(unitScale(Quantity::Angle, "degrees").has_value());
    CHECK_FALSE(unitScale(Quantity::Time, "sec").has_value());
    CHECK_FALSE(unitScale(Quantity::Length, "").has_value());
}

TEST_CASE("a bare number is in the field's unit", "[units][typed]") {
    const TypedValue v = typed("12", Quantity::Length, "in");
    CHECK(v.state == TypedState::Acceptable);
    CHECK(v.value == 12.0);
    CHECK(typed(" 0.25 ", Quantity::Length, "in").value == 0.25);
    CHECK(typed("-3.5", Quantity::Angle, kDegree, 2).value == -3.5);
    CHECK(typed("+7", Quantity::Time, "s", 2).value == 7.0);
    CHECK(typed(".5", Quantity::Length, "mm", 3).value == 0.5);
    CHECK(typed("1.", Quantity::Length, "mm", 3).value == 1.0);
    // Its own unit, typed or kept from the field's text, is the same.
    CHECK(typed("12 in", Quantity::Length, "in").value == 12.0);
    CHECK(typed("300 mm/min", Quantity::Feed, "mm/min", 0).value == 300.0);
}

TEST_CASE("another unit of the quantity converts, rounded to the field's decimals",
          "[units][typed]") {
    // 12 mm in an inch field with 4 decimals: 0.47244... shown and kept as 0.4724.
    CHECK(typed("12mm", Quantity::Length, "in").value == 0.4724);
    CHECK(typed("12 mm", Quantity::Length, "in").value == 0.4724);
    CHECK(typed("12 MM", Quantity::Length, "in").value == 0.4724);
    CHECK(typed("1in", Quantity::Length, "mm", 3).value == 25.4);
    CHECK(typed("1\"", Quantity::Length, "mm", 3).value == 25.4);
    CHECK(typed("2 cm", Quantity::Length, "mm", 3).value == 20.0);
    CHECK(typed("0.5m", Quantity::Length, "mm", 3).value == 500.0);
    CHECK(typed("1 ft", Quantity::Length, "in").value == 12.0);
    CHECK(typed("1'", Quantity::Length, "in").value == 12.0);
    // 100 mm/min in in/min with 2 decimals: 3.937... is 3.94.
    CHECK(typed("100 mm/min", Quantity::Feed, "in/min", 2).value == 3.94);
    CHECK(typed("100mmpm", Quantity::Feed, "in/min", 2).value == 3.94);
    CHECK(typed("10 ipm", Quantity::Feed, "mm/min", 0).value == 254.0);
    CHECK(typed("10 IPM", Quantity::Feed, "mm/min", 0).value == 254.0);
    CHECK(typed("1 in/min", Quantity::Feed, "mm/min", 1).value == 25.4);
    CHECK(typed("2 m/min", Quantity::Feed, "mm/min", 0).value == 2000.0);
    CHECK(typed("1 ft/min", Quantity::Feed, "mm/min", 1).value == 304.8);
    CHECK(typed("10 mm/s", Quantity::Feed, "mm/min", 0).value == 600.0);
    CHECK(typed("1 in/s", Quantity::Feed, "in/min", 1).value == 60.0);
    CHECK(typed("100 m/min", Quantity::SurfaceSpeed, "ft/min", 0).value == 328.0);
    CHECK(typed("100 mpm", Quantity::SurfaceSpeed, "ft/min", 0).value == 328.0);
    CHECK(typed("328 sfm", Quantity::SurfaceSpeed, "m/min", 1).value == 100.0);
    CHECK(typed("328 ft/min", Quantity::SurfaceSpeed, "m/min", 1).value == 100.0);
    CHECK(typed("90deg", Quantity::Angle, kDegree, 2).value == 90.0);
    CHECK(typed("90" + kDegree, Quantity::Angle, kDegree, 2).value == 90.0);
    CHECK(typed("1 rad", Quantity::Angle, kDegree, 2).value == 57.3);
    CHECK(typed("1500 ms", Quantity::Time, "s", 2).value == 1.5);
    CHECK(typed("0.5 min", Quantity::Time, "s", 2).value == 30.0);
    CHECK(typed("2 s", Quantity::Time, "s", 2).value == 2.0);
}

TEST_CASE("units of another quantity, unknown units and junk are refused", "[units][typed]") {
    CHECK(refused("100 mm", Quantity::Feed, "in/min"));
    CHECK(refused("100 in", Quantity::Feed, "mm/min"));
    CHECK(refused("12 mm/min", Quantity::Length, "in"));
    CHECK(refused("12 sfm", Quantity::Feed, "mm/min"));
    CHECK(refused("12 ipm", Quantity::SurfaceSpeed, "m/min"));
    CHECK(refused("12 s", Quantity::Length, "mm"));
    CHECK(refused("12 mm", Quantity::Angle, kDegree));
    CHECK(refused("12 furlongs", Quantity::Length, "mm"));
    CHECK(refused("12 millimeters", Quantity::Length, "mm"));
    CHECK(refused("12mmx", Quantity::Length, "in"));
    CHECK(refused("12 mm 3", Quantity::Length, "in"));
    CHECK(refused("12..5", Quantity::Length, "in"));
    CHECK(refused("1e3", Quantity::Length, "mm"));
    CHECK(refused("abc", Quantity::Length, "mm"));
    // A start of a unit can still become one (Intermediate); no start of one is Invalid.
    CHECK(typed("100 mm", Quantity::Feed, "in/min").state == TypedState::Intermediate);
    CHECK(typed("100 mm/m", Quantity::Feed, "in/min").state == TypedState::Intermediate);
    CHECK(typed("12 mmx", Quantity::Length, "in").state == TypedState::Invalid);
    CHECK(typed("12 mm/min", Quantity::Length, "in").state == TypedState::Invalid);
}

TEST_CASE("the start of a number is not a value yet", "[units][typed]") {
    CHECK(typed("", Quantity::Length, "mm").state == TypedState::Intermediate);
    CHECK(typed("-", Quantity::Length, "mm").state == TypedState::Intermediate);
    CHECK(typed(".", Quantity::Length, "mm").state == TypedState::Intermediate);
    // The number cleared from "0.25 in": the unit is still there.
    CHECK(typed(" in", Quantity::Length, "in").state == TypedState::Intermediate);
    CHECK(typed("x", Quantity::Length, "mm").state == TypedState::Invalid);
    CHECK(acceptable("0", Quantity::Length, "mm"));
}

TEST_CASE("numbers with a decimal comma", "[units][typed]") {
    CHECK(numberLength("12,5 mm", ',') == 4);
    CHECK(numberLength("12.5 mm", '.') == 4);
    CHECK(numberLength("-.5in", '.') == 3);
    CHECK(numberLength("mm", '.') == 0);
    CHECK(numberLength("-", '.') == 0);
    CHECK(readTypedValue("12,5 mm", Quantity::Length, "mm", 3, ',').value == 12.5);
}
