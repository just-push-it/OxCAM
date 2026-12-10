// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Formulas in numeric fields (issue #191): a small arithmetic language of its own, read and
// evaluated here, with no scripting engine. A formula is the user's own rule for a field's value:
// what it computes is rounded to the field's decimals and stored as the field's value, which is
// what everything else reads (ADR-0004).
//
// Syntax: numbers ("0.5", "1e-3"), a number with a unit right after it ("0.01in", see
// UnitConstant), variables ("#spindle_rpm"), + - * / ^ (power, right-associative, binding
// tighter than a unary minus: -2^2 is -4), parentheses, and the functions min, max, abs, sqrt,
// round (to a whole number, or to n decimals: round(x, n)), floor, ceil, sin, cos, tan, atan
// (degrees) and the constant pi. A leading "=" is allowed and ignored. The decimal point is ".".

#pragma once

#include "ocam/foundation/Error.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam {

/// A formula that cannot be read or evaluated: what is wrong, and where (a byte offset into the
/// formula's text).
class FormulaError : public Error {
public:
    FormulaError(const std::string& message, std::size_t position)
        : Error(ErrorCode::InvalidArgument, message), position_(position) {}

    std::size_t position() const noexcept { return position_; }

private:
    std::size_t position_;
};

/// The value of a variable, by its name without the "#". Throws ocam::Error with a message for one
/// that does not exist or has no value (the evaluator reports it at the variable's place).
using VariableLookup = std::function<double(std::string_view name)>;

/// The value of a number with a unit right after it ("0.01in"): `value` in the formula's units,
/// or nullopt for a unit it does not take (an error at the unit's place). Empty: no units.
using UnitConstant = std::function<std::optional<double>(double value, std::string_view unit)>;

/// A formula read once, evaluated as often as needed.
class Formula {
public:
    /// Reads `text`. Throws FormulaError for a syntax error, at its place.
    explicit Formula(std::string_view text);
    ~Formula();
    Formula(Formula&&) noexcept;
    Formula& operator=(Formula&&) noexcept;

    const std::string& text() const noexcept { return text_; }
    /// The names of the variables it uses (without "#"), each once, in order of first use.
    const std::vector<std::string>& variables() const noexcept { return variables_; }

    /// Its value. Throws FormulaError at the place of what fails: an unknown variable or one
    /// without a value (from `lookup`), a division by zero, a function outside its domain (the
    /// square root of a negative number), a unit `units` does not take, a result that is not a
    /// finite number.
    double evaluate(const VariableLookup& lookup, const UnitConstant& units = {}) const;

    struct Node;

private:
    std::string text_;
    std::vector<std::string> variables_;
    std::vector<Node> nodes_; ///< The tree, its root last.
};

/// Reads and evaluates `text` (see Formula).
double evaluateFormula(std::string_view text, const VariableLookup& lookup,
                       const UnitConstant& units = {});

/// The functions a formula can call, as their names are typed (for completion and help).
const std::vector<std::string>& formulaFunctions();

/// `value` rounded to `decimals` decimals, as a field with that many shows it (half away from
/// zero; no "-0").
double roundToDecimals(double value, int decimals) noexcept;

} // namespace ocam
