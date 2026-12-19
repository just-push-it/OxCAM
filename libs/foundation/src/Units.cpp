// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/foundation/Units.hpp"

#include "ocam/foundation/Parse.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>

namespace ocam {
namespace {

bool equalsIgnoreCase(std::string_view a, std::string_view b) noexcept {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

/// The units a field of each quantity takes (issue #158), spelled exactly as they may be typed
/// (case aside), with what one is in the quantity's base unit: mm, mm/min, degrees, seconds.
struct UnitSpelling {
    Quantity quantity;
    std::string_view text;
    double scale;
};

constexpr double kMmPerFoot = 304.8;
constexpr std::string_view kDegree = "\xC2\xB0"; // the degree sign, UTF-8

constexpr std::array kUnits{
    UnitSpelling{Quantity::Length, "mm", 1.0},
    UnitSpelling{Quantity::Length, "cm", 10.0},
    UnitSpelling{Quantity::Length, "m", 1000.0},
    UnitSpelling{Quantity::Length, "in", kMmPerInch},
    UnitSpelling{Quantity::Length, "\"", kMmPerInch},
    UnitSpelling{Quantity::Length, "ft", kMmPerFoot},
    UnitSpelling{Quantity::Length, "'", kMmPerFoot},
    UnitSpelling{Quantity::Feed, "mm/min", 1.0},
    UnitSpelling{Quantity::Feed, "in/min", kMmPerInch},
    UnitSpelling{Quantity::Feed, "m/min", 1000.0},
    UnitSpelling{Quantity::Feed, "ft/min", kMmPerFoot},
    UnitSpelling{Quantity::Feed, "mm/s", kSecondsPerMinute},
    UnitSpelling{Quantity::Feed, "in/s", kMmPerInch* kSecondsPerMinute},
    UnitSpelling{Quantity::Feed, "ipm", kMmPerInch},
    UnitSpelling{Quantity::Feed, "mmpm", 1.0},
    UnitSpelling{Quantity::SurfaceSpeed, "m/min", 1000.0},
    UnitSpelling{Quantity::SurfaceSpeed, "ft/min", kMmPerFoot},
    UnitSpelling{Quantity::SurfaceSpeed, "sfm", kMmPerFoot},
    UnitSpelling{Quantity::SurfaceSpeed, "mpm", 1000.0},
    UnitSpelling{Quantity::Angle, kDegree, 1.0},
    UnitSpelling{Quantity::Angle, "deg", 1.0},
    UnitSpelling{Quantity::Angle, "rad", 180.0 / kPi},
    UnitSpelling{Quantity::Time, "s", 1.0},
    UnitSpelling{Quantity::Time, "ms", 0.001},
    UnitSpelling{Quantity::Time, "min", kSecondsPerMinute},
    UnitSpelling{Quantity::Area, "mm\xC2\xB2", 1.0},
    UnitSpelling{Quantity::Area, "mm2", 1.0},
    UnitSpelling{Quantity::Area, "in\xC2\xB2", kMmPerInch* kMmPerInch},
    UnitSpelling{Quantity::Area, "in2", kMmPerInch* kMmPerInch},
};

char lower(char c) noexcept {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

/// `start` is the beginning of `whole`, ignoring (ASCII) case.
bool startsIgnoreCase(std::string_view whole, std::string_view start) noexcept {
    return start.size() <= whole.size() &&
           std::equal(start.begin(), start.end(), whole.begin(),
                      [](char x, char y) { return lower(x) == lower(y); });
}

bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t';
}

std::string_view trimmed(std::string_view text) noexcept {
    while (!text.empty() && isSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

bool isDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

} // namespace

std::optional<double> unitScale(Quantity quantity, std::string_view unit) noexcept {
    for (const UnitSpelling& u : kUnits) {
        if (u.quantity == quantity && u.text.size() == unit.size() &&
            startsIgnoreCase(u.text, unit)) {
            return u.scale;
        }
    }
    return std::nullopt;
}

std::size_t numberLength(std::string_view text, char decimalPoint) noexcept {
    std::size_t i = 0;
    if (i < text.size() && (text[i] == '-' || text[i] == '+')) {
        ++i;
    }
    bool digits = false;
    bool point = false;
    for (; i < text.size(); ++i) {
        if (isDigit(text[i])) {
            digits = true;
        } else if (text[i] == decimalPoint && !point) {
            point = true;
        } else {
            break;
        }
    }
    return digits ? i : 0;
}

TypedValue readTypedValue(std::string_view text, Quantity quantity, std::string_view fieldUnit,
                          int decimals, char decimalPoint) noexcept {
    text = trimmed(text);
    const std::size_t length = numberLength(text, decimalPoint);
    // A start of a unit of this quantity (a feed's "mm" on the way to "mm/min").
    const auto startsAUnit = [quantity](std::string_view unit) {
        return std::any_of(kUnits.begin(), kUnits.end(), [&](const UnitSpelling& u) {
            return u.quantity == quantity && startsIgnoreCase(u.text, unit);
        });
    };
    if (length == 0) {
        // Nothing yet, a sign or a point: the start of a number, maybe before the unit it had.
        std::size_t start = 0;
        if (start < text.size() && (text[start] == '-' || text[start] == '+')) {
            ++start;
        }
        if (start < text.size() && text[start] == decimalPoint) {
            ++start;
        }
        return {startsAUnit(trimmed(text.substr(start))) ? TypedState::Intermediate
                                                         : TypedState::Invalid};
    }
    const std::string_view unit = trimmed(text.substr(length));
    std::string number(text.substr(0, length));
    std::replace(number.begin(), number.end(), decimalPoint, '.');
    if (number.front() == '+') {
        number.erase(0, 1);
    }
    double value = 0.0;
    if (!parseFiniteDouble(number, value)) {
        return {};
    }
    if (!unit.empty()) {
        const std::optional<double> typed = unitScale(quantity, unit);
        if (!typed) {
            return {startsAUnit(unit) ? TypedState::Intermediate : TypedState::Invalid};
        }
        const std::optional<double> shown = unitScale(quantity, fieldUnit);
        if (!shown) {
            return {};
        }
        value = value * *typed / *shown;
    }
    const double scale = std::pow(10.0, decimals);
    value = std::round(value * scale) / scale;
    return {TypedState::Acceptable, value == 0.0 ? 0.0 : value};
}

std::optional<LengthUnit> parseLengthUnit(std::string_view text) noexcept {
    constexpr std::array<std::string_view, 5> mm{"mm", "millimeter", "millimeters", "millimetre",
                                                 "millimetres"};
    constexpr std::array<std::string_view, 3> in{"in", "inch", "inches"};

    if (std::any_of(mm.begin(), mm.end(), [&](auto s) { return equalsIgnoreCase(text, s); })) {
        return LengthUnit::Millimeter;
    }
    if (std::any_of(in.begin(), in.end(), [&](auto s) { return equalsIgnoreCase(text, s); })) {
        return LengthUnit::Inch;
    }
    return std::nullopt;
}

std::string_view toString(LengthUnit unit) noexcept {
    return unit == LengthUnit::Inch ? "in" : "mm";
}

std::string lengthNumber(double mm, LengthUnit unit) {
    const double v = fromMm(mm, unit);
    return fmt::format("{:.3f}", std::abs(v) < 0.0005 ? 0.0 : v);
}

std::string lengthText(double mm, LengthUnit unit) {
    return fmt::format("{} {}", lengthNumber(mm, unit), toString(unit));
}

} // namespace ocam
