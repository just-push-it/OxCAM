// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Display units in the GUI. Everything is stored in millimetres; widgets show and accept
// values in the project's display unit (or a tool's own unit in the tool editor). The default
// unit for new projects and tools is a user preference.

#pragma once

#include <ocam/foundation/Units.hpp>
#include <ocam/tooling/Formulas.hpp>

#include <QDoubleSpinBox>
#include <QString>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QCompleter;
class QStandardItemModel;

namespace ocam::gui {

namespace test {
class UnitSpinBoxProbe;
}

/// The preferred unit for new projects and tools (settings "defaultUnit", "mm" or "in").
LengthUnit preferredUnit();
void setPreferredUnit(LengthUnit unit);

/// " mm" or " in".
QString lengthSuffix(LengthUnit unit);
/// Decimals for lengths shown in a unit (3 for mm, 4 for inches).
int lengthDecimals(LengthUnit unit);
/// A length in mm formatted in `unit` with its suffix, e.g. "12.700 mm" / "0.5000 in".
QString formatLength(double mm, LengthUnit unit, bool suffix = true);
/// A length in `unit` followed by the other system in parentheses: "1.2500 in (31.750 mm)".
QString formatLengthBoth(double mm, LengthUnit unit);
/// An area [mm^2] in `unit` and, in parentheses, the other system.
QString formatAreaBoth(double mm2, LengthUnit unit);
/// An area [mm^2] or volume [mm^3] in `unit`.
QString formatArea(double mm2, LengthUnit unit);
QString formatVolume(double mm3, LengthUnit unit);
/// A feed [mm/s] as mm/min or in/min.
QString formatFeed(double mmPerSecond, LengthUnit unit);
/// Surface speed [mm/s] as m/min or ft/min (SFM), with the suffix.
double surfaceSpeedIn(double mmPerSecond, LengthUnit unit);
double surfaceSpeedToMmPerSecond(double value, LengthUnit unit);
QString surfaceSpeedSuffix(LengthUnit unit);

/// The unit a field of a quantity shows, as typed: "mm" / "in", "mm/min" / "in/min", "m/min" /
/// "ft/min" (surface speed), "mm²" / "in²", and the degree sign.
QString lengthUnitText(LengthUnit unit);
QString feedUnitText(LengthUnit unit);
QString surfaceSpeedUnitText(LengthUnit unit);
QString areaUnitText(LengthUnit unit);
QString degreeText();

/// What a field needs to take a formula (issue #191).
struct FieldFormula {
    QString formula; ///< The field's formula; empty: none.
    QString problem; ///< Why it cannot be evaluated; empty: it can.
    /// The variables a formula can use, with their current values (for the '#' list).
    std::function<std::vector<tooling::FormulaVariable>()> variables;
    /// The length unit the variables' values are in.
    LengthUnit unit = LengthUnit::Millimeter;
    /// Sets the field's formula, or removes it (nullopt). Called once the field's editing is
    /// done (Enter, or leaving it), from the event loop: the field may be rebuilt by it.
    std::function<void(std::optional<std::string>)> set;

    /// Project variables (issue #302). A variable of the formula entered with Enter that is not
    /// among `variables` is asked for, one at a time: its name and a value. All given, `create`
    /// makes them and sets the formula, as one edit; one cancelled, the formula is set as it is
    /// (and cannot be evaluated). Without `create` nothing is asked.
    using NewVariables = std::vector<std::pair<std::string, std::string>>; ///< name, value
    std::function<void(const std::string& formula, const NewVariables& variables)> create;
    /// Whether a variable of this name (lower case, without '#') can be made.
    std::function<bool(const std::string& name)> canCreate;
    /// Whether a value typed for a new variable reads as one.
    std::function<bool(const std::string& value)> readsAsValue;
};

/// A spin box for a value with a unit (issue #158). The unit is plain text in the field after the
/// number: a number alone is in the field's unit, and a number with another unit of the same
/// quantity ("12mm" in an inch field) is converted when it is entered (Enter, or leaving the
/// field) and shown in the field's unit, rounded to its decimals. That shown value is the value
/// (ADR-0004). Any other text is refused. Focusing the field selects the number alone.
class UnitSpinBox : public QDoubleSpinBox {
    Q_OBJECT
    friend class test::UnitSpinBoxProbe;

public:
    /// `unit` is one of `quantity`'s spellings (Units.cpp in the foundation library).
    UnitSpinBox(Quantity quantity, const QString& unit, QWidget* parent = nullptr);

    Quantity quantity() const { return quantity_; }
    /// The field's unit, as shown after the number.
    const QString& unitText() const { return unit_; }
    /// The unit as it follows the number: " mm", or the degree sign alone.
    QString unitSuffix() const;
    /// Shows the value in `unit`, as a suffix: the number stays as it is.
    void setUnitText(const QString& unit);
    /// Whether the unit follows the number (it does unless set otherwise). Hidden, a value typed
    /// with another unit is still converted to the field's.
    void setUnitShown(bool shown);

    /// Lets the field hold a formula (issue #191). Unfocused, it shows its value, marked as
    /// computed, with the formula in its tooltip; focused, the formula to edit. Text that is not
    /// a value is a formula, set when it is entered; a number typed replaces the formula (the
    /// owner's value change removes it; the same value as shown removes it here). Typing '#'
    /// lists the variables with their values.
    void enableFormulas(FieldFormula formula);
    bool hasFormula() const { return !formula_.formula.isEmpty(); }
    /// Shows the value without zeros after its last digit ("0.2" with 6 decimals), as a plain
    /// number reads.
    void setTrailingZeros(bool shown) { trailingZeros_ = shown; }
    /// Takes what is typed in the field now, as leaving it does (a formula from the event loop).
    void commitTyped();
    const FieldFormula& fieldFormula() const { return formula_; }

    QValidator::State validate(QString& text, int& pos) const override;
    double valueFromText(const QString& text) const override;
    QString textFromValue(double value) const override;
    void fixup(QString& input) const override;

signals:
    /// A number was entered (Enter, leaving the field, commitTyped), whether or not it changed
    /// the value: valueChanged() tells only a change.
    void numberEntered(double value);

protected:
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    TypedValue read(const QString& text) const;
    /// The field's editing is done: a formula typed is set, a value typed with the formula's
    /// value removes it. True when the text was a formula (the base class must not read it).
    /// `now`: sets the formula before returning, not from the event loop (before a save).
    bool finishFormula(bool now = false);
    /// Enter on a formula with variables that do not exist: asks for them (FieldFormula::create).
    /// False when there is nothing to ask.
    bool askForVariables();
    void askVariable(const QString& formula, std::vector<std::string> names,
                     FieldFormula::NewVariables given);
    /// Shows the '#' list for the word being typed, if it is a variable's start.
    void completeVariable();
    void insertVariable(const QString& name);
    void showFormulaMark();
    /// Selects the number in the field (all of a special value's text).
    void selectNumber();

    Quantity quantity_;
    QString unit_;
    /// Focused with a click: the number is selected when the button is released.
    bool selectOnRelease_ = false;
    bool formulas_ = false;
    bool trailingZeros_ = true;
    bool unitShown_ = true;
    FieldFormula formula_;
    bool asking_ = false; ///< A new variable's value is being asked for.
    /// A formula was entered and its value shown, not typed in since: leaving keeps it.
    bool entered_ = false;
    QCompleter* completer_ = nullptr;
    QStandardItemModel* variableModel_ = nullptr;
};

/// A spin box editing a length stored in mm, shown in `unit`; mmChanged() reports mm.
class LengthSpinBox : public UnitSpinBox {
    Q_OBJECT

public:
    LengthSpinBox(double mm, LengthUnit unit, double minMm = -100000.0, double maxMm = 100000.0,
                  QWidget* parent = nullptr);
    double mm() const { return value() * factor_; }
    /// Shows `mm` (emits mmChanged unless signals are blocked).
    void setMm(double mm) { setValue(mm / factor_); }
    /// Shows the same length in `unit` (no signal: the length does not change).
    void setUnit(LengthUnit unit);

signals:
    void mmChanged(double mm);

private:
    double factor_ = 1.0;
    double minMm_ = 0.0;
    double maxMm_ = 0.0;
};

} // namespace ocam::gui
