// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/foundation/Formula.hpp"

#include "ocam/foundation/Math.hpp"
#include "ocam/foundation/Parse.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <string>
#include <utility>

namespace ocam {

struct Formula::Node {
    enum class Kind { Number, UnitNumber, Variable, Pi, Negate, Binary, Call };
    Kind kind = Kind::Number;
    std::size_t position = 0;      ///< Where it is in the text (an operator's own place).
    double value = 0.0;            ///< Number, UnitNumber.
    std::string name;              ///< Variable, Call; UnitNumber: the unit.
    char op = 0;                   ///< Binary: + - * / ^.
    std::vector<std::size_t> args; ///< Indices into the node list.
};

namespace {

using Node = Formula::Node;

bool isDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}
bool isLetter(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}
std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

struct FunctionDef {
    std::string_view name;
    std::size_t minArgs;
    std::size_t maxArgs;
};

constexpr FunctionDef kFunctions[] = {
    {"min", 1, 64}, {"max", 1, 64}, {"abs", 1, 1}, {"sqrt", 1, 1}, {"round", 1, 2}, {"floor", 1, 1},
    {"ceil", 1, 1}, {"sin", 1, 1},  {"cos", 1, 1}, {"tan", 1, 1},  {"atan", 1, 1},
};

const FunctionDef* findFunction(std::string_view name) {
    for (const FunctionDef& f : kFunctions) {
        if (f.name == name) {
            return &f;
        }
    }
    return nullptr;
}

class Parser {
public:
    Parser(std::string_view text, std::vector<Node>& nodes, std::vector<std::string>& variables)
        : text_(text), nodes_(nodes), variables_(variables) {}

    void parse() {
        skipSpace();
        if (pos_ < text_.size() && text_[pos_] == '=') {
            ++pos_;
            skipSpace();
        }
        if (pos_ >= text_.size()) {
            throw FormulaError("the formula is empty", pos_);
        }
        (void)expression();
        skipSpace();
        if (pos_ < text_.size()) {
            throw FormulaError(text_[pos_] == ')' ? "a ')' without its '('"
                                                  : fmt::format("unexpected '{}'", text_[pos_]),
                               pos_);
        }
    }

private:
    std::size_t add(Node node) {
        nodes_.push_back(std::move(node));
        return nodes_.size() - 1;
    }

    void skipSpace() {
        while (pos_ < text_.size() && isSpace(text_[pos_])) {
            ++pos_;
        }
    }

    bool accept(char c) {
        skipSpace();
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    // expression := term (('+' | '-') term)*
    std::size_t expression() {
        std::size_t left = term();
        for (;;) {
            skipSpace();
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
                Node n{Node::Kind::Binary, pos_};
                n.op = text_[pos_++];
                const std::size_t right = term();
                n.args = {left, right};
                left = add(std::move(n));
            } else {
                return left;
            }
        }
    }

    // term := unary (('*' | '/') unary)*
    std::size_t term() {
        std::size_t left = unary();
        for (;;) {
            skipSpace();
            if (pos_ < text_.size() && (text_[pos_] == '*' || text_[pos_] == '/')) {
                Node n{Node::Kind::Binary, pos_};
                n.op = text_[pos_++];
                const std::size_t right = unary();
                n.args = {left, right};
                left = add(std::move(n));
            } else {
                return left;
            }
        }
    }

    // unary := ('-' | '+') unary | power
    std::size_t unary() {
        skipSpace();
        if (pos_ < text_.size() && (text_[pos_] == '-' || text_[pos_] == '+')) {
            const std::size_t at = pos_;
            const bool minus = text_[pos_++] == '-';
            const std::size_t operand = unary();
            if (!minus) {
                return operand;
            }
            Node n{Node::Kind::Negate, at};
            n.args = {operand};
            return add(std::move(n));
        }
        return power();
    }

    // power := primary ('^' unary)?   (right-associative: 2^3^2 = 2^9)
    std::size_t power() {
        const std::size_t base = primary();
        skipSpace();
        if (pos_ < text_.size() && text_[pos_] == '^') {
            Node n{Node::Kind::Binary, pos_};
            n.op = text_[pos_++];
            const std::size_t exponent = unary();
            n.args = {base, exponent};
            return add(std::move(n));
        }
        return base;
    }

    std::size_t primary() {
        skipSpace();
        if (pos_ >= text_.size()) {
            throw FormulaError("the formula ends where a value should follow", pos_);
        }
        const char c = text_[pos_];
        if (isDigit(c) || (c == '.' && pos_ + 1 < text_.size() && isDigit(text_[pos_ + 1]))) {
            return number();
        }
        if (c == '#') {
            const std::size_t at = pos_++;
            const std::size_t start = pos_;
            if (pos_ >= text_.size() || !isLetter(text_[pos_])) {
                throw FormulaError("a variable's name should follow '#'", at);
            }
            while (pos_ < text_.size() && (isLetter(text_[pos_]) || isDigit(text_[pos_]))) {
                ++pos_;
            }
            Node n{Node::Kind::Variable, at};
            n.name = lowered(text_.substr(start, pos_ - start));
            if (std::find(variables_.begin(), variables_.end(), n.name) == variables_.end()) {
                variables_.push_back(n.name);
            }
            return add(std::move(n));
        }
        if (isLetter(c)) {
            const std::size_t at = pos_;
            while (pos_ < text_.size() && (isLetter(text_[pos_]) || isDigit(text_[pos_]))) {
                ++pos_;
            }
            const std::string name = lowered(text_.substr(at, pos_ - at));
            skipSpace();
            const bool call = pos_ < text_.size() && text_[pos_] == '(';
            if (!call) {
                if (name == "pi") {
                    return add(Node{Node::Kind::Pi, at});
                }
                if (findFunction(name)) {
                    throw FormulaError(fmt::format("'{}' should be followed by '('", name), pos_);
                }
                throw FormulaError(
                    fmt::format("unknown name '{}' (variables start with '#')", name), at);
            }
            const FunctionDef* f = findFunction(name);
            if (!f) {
                throw FormulaError(fmt::format("unknown function '{}'", name), at);
            }
            ++pos_; // '('
            Node n{Node::Kind::Call, at};
            n.name = name;
            if (!accept(')')) {
                for (;;) {
                    n.args.push_back(expression());
                    if (accept(',')) {
                        continue;
                    }
                    if (accept(')')) {
                        break;
                    }
                    skipSpace();
                    throw FormulaError(pos_ < text_.size()
                                           ? fmt::format("expected ',' or ')' in {}(...), not '{}'",
                                                         name, text_[pos_])
                                           : fmt::format("{}( is not closed with ')'", name),
                                       pos_);
                }
            }
            if (n.args.size() < f->minArgs || n.args.size() > f->maxArgs) {
                const std::string count =
                    f->minArgs == f->maxArgs
                        ? fmt::format("{}", f->minArgs)
                        : (f->maxArgs > 8 ? fmt::format("at least {}", f->minArgs)
                                          : fmt::format("{} or {}", f->minArgs, f->maxArgs));
                throw FormulaError(fmt::format("{} takes {} value{}, not {}", name, count,
                                               f->maxArgs == 1 ? "" : "s", n.args.size()),
                                   at);
            }
            return add(std::move(n));
        }
        if (c == '(') {
            const std::size_t at = pos_++;
            const std::size_t inner = expression();
            if (!accept(')')) {
                skipSpace();
                throw FormulaError(pos_ < text_.size()
                                       ? fmt::format("expected ')', not '{}'", text_[pos_])
                                       : std::string("the '(' is not closed with ')'"),
                                   pos_ < text_.size() ? pos_ : at);
            }
            return inner;
        }
        throw FormulaError(c == ')' ? std::string("a value should come before ')'")
                                    : fmt::format("unexpected '{}'", c),
                           pos_);
    }

    std::size_t number() {
        const std::size_t at = pos_;
        while (pos_ < text_.size() && isDigit(text_[pos_])) {
            ++pos_;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            while (pos_ < text_.size() && isDigit(text_[pos_])) {
                ++pos_;
            }
        }
        // An exponent: e or E, a sign, digits (an "e" not followed by them is not one).
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            std::size_t e = pos_ + 1;
            if (e < text_.size() && (text_[e] == '+' || text_[e] == '-')) {
                ++e;
            }
            if (e < text_.size() && isDigit(text_[e])) {
                pos_ = e;
                while (pos_ < text_.size() && isDigit(text_[pos_])) {
                    ++pos_;
                }
            }
        }
        double value = 0.0;
        const std::string_view digits = text_.substr(at, pos_ - at);
        if (!parseFiniteDouble(digits, value)) {
            throw FormulaError(fmt::format("'{}' is not a number", digits), at);
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            throw FormulaError("a number has one decimal point", pos_);
        }
        // A unit right after it: letters, or the inch sign.
        if (pos_ < text_.size() && (isLetter(text_[pos_]) || text_[pos_] == '"')) {
            const std::size_t unitAt = pos_;
            if (text_[pos_] == '"') {
                ++pos_;
            } else {
                while (pos_ < text_.size() && isLetter(text_[pos_])) {
                    ++pos_;
                }
            }
            Node n{Node::Kind::UnitNumber, unitAt};
            n.value = value;
            n.name = std::string(text_.substr(unitAt, pos_ - unitAt));
            return add(std::move(n));
        }
        Node n{Node::Kind::Number, at};
        n.value = value;
        return add(std::move(n));
    }

    std::string_view text_;
    std::size_t pos_ = 0;
    std::vector<Node>& nodes_;
    std::vector<std::string>& variables_;
};

double checked(double v, std::size_t at) {
    if (!std::isfinite(v)) {
        throw FormulaError("the result is not a finite number", at);
    }
    return v;
}

double eval(const std::vector<Node>& nodes, std::size_t index, const VariableLookup& lookup,
            const UnitConstant& units) {
    const Node& n = nodes[index];
    const auto arg = [&](std::size_t i) {
        return eval(nodes, n.args[i], lookup, units);
    };
    switch (n.kind) {
    case Node::Kind::Number:
        return n.value;
    case Node::Kind::UnitNumber: {
        std::optional<double> v;
        if (units) {
            v = units(n.value, n.name);
        }
        if (!v) {
            throw FormulaError(fmt::format("'{}' is not a unit this field takes", n.name),
                               n.position);
        }
        return checked(*v, n.position);
    }
    case Node::Kind::Variable: {
        if (!lookup) {
            throw FormulaError(fmt::format("unknown variable #{}", n.name), n.position);
        }
        try {
            return checked(lookup(n.name), n.position);
        } catch (const FormulaError&) {
            throw;
        } catch (const OperationCancelled&) {
            throw;
        } catch (const Error& e) {
            throw FormulaError(e.what(), n.position);
        }
    }
    case Node::Kind::Pi:
        return kPi;
    case Node::Kind::Negate:
        return -arg(0);
    case Node::Kind::Binary: {
        const double a = arg(0);
        const double b = arg(1);
        switch (n.op) {
        case '+':
            return checked(a + b, n.position);
        case '-':
            return checked(a - b, n.position);
        case '*':
            return checked(a * b, n.position);
        case '/':
            if (b == 0.0) {
                throw FormulaError("division by zero", n.position);
            }
            return checked(a / b, n.position);
        default: // '^'
            return checked(std::pow(a, b), n.position);
        }
    }
    case Node::Kind::Call:
        break;
    }
    // A function.
    std::vector<double> v;
    v.reserve(n.args.size());
    for (std::size_t i = 0; i < n.args.size(); ++i) {
        v.push_back(arg(i));
    }
    const std::string& f = n.name;
    if (f == "min") {
        return *std::min_element(v.begin(), v.end());
    }
    if (f == "max") {
        return *std::max_element(v.begin(), v.end());
    }
    if (f == "abs") {
        return std::abs(v[0]);
    }
    if (f == "sqrt") {
        if (v[0] < 0.0) {
            throw FormulaError("the square root of a negative number", n.position);
        }
        return std::sqrt(v[0]);
    }
    if (f == "round") {
        if (v.size() == 1) {
            return roundToDecimals(v[0], 0);
        }
        if (v[1] != std::floor(v[1]) || v[1] < 0.0 || v[1] > 12.0) {
            throw FormulaError("round(x, n) rounds to n decimals: a whole number from 0 to 12",
                               n.position);
        }
        return roundToDecimals(v[0], static_cast<int>(v[1]));
    }
    if (f == "floor") {
        return std::floor(v[0]);
    }
    if (f == "ceil") {
        return std::ceil(v[0]);
    }
    if (f == "sin") {
        return std::sin(v[0] * kPi / 180.0);
    }
    if (f == "cos") {
        return std::cos(v[0] * kPi / 180.0);
    }
    if (f == "tan") {
        const double c = std::cos(v[0] * kPi / 180.0);
        if (std::abs(c) < 1e-12) {
            throw FormulaError("the tangent of 90 degrees is not a number", n.position);
        }
        return std::sin(v[0] * kPi / 180.0) / c;
    }
    // atan
    return std::atan(v[0]) * 180.0 / kPi;
}

} // namespace

Formula::Formula(std::string_view text) : text_(text) {
    Parser(text_, nodes_, variables_).parse();
}

Formula::~Formula() = default;
Formula::Formula(Formula&&) noexcept = default;
Formula& Formula::operator=(Formula&&) noexcept = default;

double Formula::evaluate(const VariableLookup& lookup, const UnitConstant& units) const {
    return checked(eval(nodes_, nodes_.size() - 1, lookup, units), 0);
}

double evaluateFormula(std::string_view text, const VariableLookup& lookup,
                       const UnitConstant& units) {
    return Formula(text).evaluate(lookup, units);
}

const std::vector<std::string>& formulaFunctions() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        for (const FunctionDef& f : kFunctions) {
            out.emplace_back(f.name);
        }
        out.emplace_back("pi");
        return out;
    }();
    return names;
}

double roundToDecimals(double value, int decimals) noexcept {
    // Half away from zero on the value's own decimal digits, as a field's text shows it: 2.675,
    // which is 2.67499999... in binary, shows as 2.67.
    if (!std::isfinite(value)) {
        return value;
    }
    decimals = std::clamp(decimals, 0, 15);
    try {
        std::string digits = fmt::format("{:.{}f}", std::abs(value), decimals + 20);
        const std::size_t dot = digits.find('.');
        const char next = digits[dot + 1 + static_cast<std::size_t>(decimals)];
        digits.resize(decimals == 0 ? dot : dot + 1 + static_cast<std::size_t>(decimals));
        if (next >= '5') {
            // Add one in the last place, carrying.
            std::size_t i = digits.size();
            for (;;) {
                if (i == 0) {
                    digits.insert(digits.begin(), '1');
                    break;
                }
                --i;
                if (digits[i] == '.') {
                    continue;
                }
                if (digits[i] == '9') {
                    digits[i] = '0';
                    continue;
                }
                ++digits[i];
                break;
            }
        }
        double r = 0.0;
        if (!parseFiniteDouble(digits, r)) {
            return value;
        }
        return r == 0.0 ? 0.0 : (value < 0.0 ? -r : r);
    } catch (const std::exception&) {
        return value;
    }
}

} // namespace ocam
