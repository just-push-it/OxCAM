// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Internal units are millimetres, radians and seconds everywhere in the libraries. Convert only
// at I/O and UI boundaries, using the helpers below.

#pragma once

#include "ocam/foundation/Math.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace ocam {

enum class LengthUnit { Millimeter, Inch };

inline constexpr double kMmPerInch = 25.4;
inline constexpr double kSecondsPerMinute = 60.0;

/// Converts a length expressed in `unit` to millimetres.
constexpr double toMm(double value, LengthUnit unit) noexcept {
    return unit == LengthUnit::Inch ? value * kMmPerInch : value;
}

/// Converts a length in millimetres to `unit`.
constexpr double fromMm(double mm, LengthUnit unit) noexcept {
    return unit == LengthUnit::Inch ? mm / kMmPerInch : mm;
}

/// Converts a feed rate in `unit` per minute (the usual G-code convention) to mm/s.
constexpr double feedPerMinToMmPerSec(double value, LengthUnit unit) noexcept {
    return toMm(value, unit) / kSecondsPerMinute;
}

/// Converts a feed rate in mm/s to `unit` per minute.
constexpr double mmPerSecToFeedPerMin(double mmPerSec, LengthUnit unit) noexcept {
    return fromMm(mmPerSec * kSecondsPerMinute, unit);
}

constexpr double degToRad(double degrees) noexcept {
    return degrees * kPi / 180.0;
}
constexpr double radToDeg(double radians) noexcept {
    return radians * 180.0 / kPi;
}

/// Parses "mm", "millimeter(s)", "in", "inch(es)" (case-insensitive).
std::optional<LengthUnit> parseLengthUnit(std::string_view text) noexcept;

/// Canonical short name: "mm" or "in".
std::string_view toString(LengthUnit unit) noexcept;

/// A length [mm] as messages give it, in `unit` with its name: "0.648 mm", "0.026 in" (three
/// decimals, no "-0.000").
std::string lengthText(double mm, LengthUnit unit);
/// The number alone, as lengthText gives it ("0.026").
std::string lengthNumber(double mm, LengthUnit unit);

/// What a field's value measures. A value typed in a field may be in any unit of its quantity
/// (issue #158): the units each takes are listed in Units.cpp.
enum class Quantity { Length, Feed, SurfaceSpeed, Angle, Time, Area };

/// How much one `unit` is in its quantity's base unit (mm; mm/min for feeds and surface speeds;
/// degrees; seconds; mm² for areas), when `unit` is one of the quantity's spellings. A spelling
/// matches exactly, ignoring case ("MM/min"); anything else ("mm" for a feed, "millimeter") is
/// none.
std::optional<double> unitScale(Quantity quantity, std::string_view unit) noexcept;

/// How text typed in a field reads: as a spin box's validator states.
enum class TypedState { Invalid, Intermediate, Acceptable };

struct TypedValue {
    TypedState state = TypedState::Invalid;
    /// When Acceptable: the value in the field's unit, rounded to the field's decimals.
    double value = 0.0;
};

/// The number at the start of `text` (a sign, digits and one `decimalPoint`): its length, 0 when
/// there is none.
std::size_t numberLength(std::string_view text, char decimalPoint = '.') noexcept;

/// Reads `text` typed in a field of `quantity` shown in `fieldUnit` with `decimals` decimals: a
/// number alone is in the field's unit; a number and one of the quantity's units (an optional
/// space between them) is converted to the field's unit. The value is rounded to `decimals`, as
/// the field shows it. A start of a number or of a unit is Intermediate; anything else Invalid.
TypedValue readTypedValue(std::string_view text, Quantity quantity, std::string_view fieldUnit,
                          int decimals, char decimalPoint = '.') noexcept;

} // namespace ocam
