// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "FormulaFieldsCheck.hpp"

#include "Focus.hpp"
#include "ParamEditors.hpp"
#include "Units.hpp"

#include <ocam/strategies/Common.hpp>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCompleter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QVBoxLayout>
#include <QWidget>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {
namespace {

class Check {
public:
    void expect(bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed_ += ok ? 0 : 1;
    }
    int failed() const { return failed_; }

private:
    int failed_ = 0;
};

void press(QWidget* widget, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
           const QString& text = QString()) {
    QKeyEvent down(QEvent::KeyPress, key, modifiers, text);
    QCoreApplication::sendEvent(widget, &down);
    QKeyEvent up(QEvent::KeyRelease, key, modifiers, text);
    QCoreApplication::sendEvent(widget, &up);
}

/// Selects all of the field's text and types `text` over it key by key.
void type(UnitSpinBox* field, const QString& text) {
    press(field, Qt::Key_A, Qt::ControlModifier);
    for (const QChar c : text) {
        press(field, c.toUpper().unicode(), Qt::NoModifier, QString(c));
    }
}

void settle() {
    for (int i = 0; i < 5; ++i) {
        QApplication::processEvents();
    }
}

/// A length field in mm with a formula, as the operation editor makes it, beside another field
/// to move the focus to; what it stores and the formulas it sets are kept.
struct Editor {
    std::unique_ptr<QWidget> window;
    UnitSpinBox* field = nullptr;
    QLineEdit* other = nullptr;
    double stored = -1.0;
    std::vector<std::optional<std::string>> set;
};

FieldFormula formulaOf(Editor* e, const QString& text) {
    FieldFormula f;
    f.formula = text;
    f.unit = LengthUnit::Millimeter;
    f.variables = [] {
        tooling::FormulaVariable diameter;
        diameter.name = "tool_diameter";
        diameter.description = "Diameter of the tool";
        diameter.quantity = tooling::FieldQuantity::Length;
        diameter.value = 20.0;
        tooling::FormulaVariable rpm;
        rpm.name = "spindle_rpm";
        rpm.description = "Spindle speed";
        rpm.quantity = tooling::FieldQuantity::SpindleSpeed;
        rpm.value = 12000.0;
        return std::vector<tooling::FormulaVariable>{diameter, rpm};
    };
    f.set = [e](const std::optional<std::string>& formula) {
        e->set.push_back(formula);
    };
    return f;
}

std::unique_ptr<Editor> editor() {
    auto e = std::make_unique<Editor>();
    strategies::ParamDef def;
    def.key = "value";
    def.label = "Value";
    def.kind = strategies::ParamKind::Length;
    def.defaultValue = 10.0;
    def.min = 0.0;
    def.max = 1000.0;
    Editor* raw = e.get();
    const FieldFormula formula = formulaOf(raw, QStringLiteral("#tool_diameter * 0.5"));
    e->window = std::make_unique<QWidget>();
    auto* layout = new QVBoxLayout(e->window.get());
    QWidget* param = createParamEditor(
        def, nullptr, LengthUnit::Millimeter,
        [raw](const Json& v) { raw->stored = v.get<double>(); }, nullptr, &formula);
    layout->addWidget(param);
    e->other = new QLineEdit;
    layout->addWidget(e->other);
    e->field = qobject_cast<UnitSpinBox*>(param);
    if (e->field) {
        e->field->setLocale(QLocale::c()); // the texts below have a decimal point
    }
    e->window->show();
    e->window->activateWindow();
    settle();
    return e;
}

bool hasMark(UnitSpinBox* field) {
    for (const QAction* a : field->findChild<QLineEdit*>()->actions()) {
        if (a->objectName() == QStringLiteral("formulaMark")) {
            return true;
        }
    }
    return false;
}

QString markTip(UnitSpinBox* field) {
    for (const QAction* a : field->findChild<QLineEdit*>()->actions()) {
        if (a->objectName() == QStringLiteral("formulaMark")) {
            return a->toolTip();
        }
    }
    return {};
}

} // namespace

int checkFormulaFields() {
    Check check;
    const auto e = editor();
    check.expect(e->field != nullptr, QStringLiteral("a length with a formula is a UnitSpinBox"));
    if (!e->field) {
        return 1;
    }
    QLineEdit* edit = e->field->findChild<QLineEdit*>();
    test::takeFocus(e->other, Qt::TabFocusReason); // shown, the window focused the field
    settle();
    const QString valueText = e->field->textFromValue(e->field->value());

    // Unfocused: the value, marked as computed, the formula in the mark's tooltip.
    check.expect(edit->text() == valueText,
                 QStringLiteral("unfocused, the field shows its value (%1)").arg(edit->text()));
    check.expect(hasMark(e->field), QStringLiteral("the value is marked as a formula's"));
    check.expect(markTip(e->field).contains(QStringLiteral("#tool_diameter * 0.5")),
                 QStringLiteral("the mark's tooltip has the formula (%1)").arg(markTip(e->field)));

    // Focused: the formula to edit; left: the value again, nothing set.
    test::takeFocus(e->field, Qt::TabFocusReason);
    settle();
    check.expect(e->field->hasFocus(), QStringLiteral("the field takes the focus"));
    check.expect(edit->text() == QStringLiteral("#tool_diameter * 0.5"),
                 QStringLiteral("focused, the field shows its formula (%1)").arg(edit->text()));
    test::takeFocus(e->other, Qt::TabFocusReason);
    settle();
    check.expect(edit->text() == valueText,
                 QStringLiteral("left, it shows its value again (%1)").arg(edit->text()));
    check.expect(e->set.empty() && e->stored < 0.0,
                 QStringLiteral("leaving it unchanged sets nothing"));

    // '#' lists the variables with their values; "#to" those it starts.
    test::takeFocus(e->field, Qt::TabFocusReason);
    settle();
    auto* completer = e->field->findChild<QCompleter*>();
    check.expect(completer != nullptr, QStringLiteral("the field completes variables"));
    if (completer) {
        type(e->field, QStringLiteral("#"));
        settle();
        QAbstractItemView* list = completer->popup();
        check.expect(list->objectName() == QStringLiteral("formulaVariables") && list->isVisible(),
                     QStringLiteral("typing # shows the list of variables"));
        QStringList rows;
        for (int r = 0; r < completer->completionModel()->rowCount(); ++r) {
            rows << completer->completionModel()->index(r, 0).data().toString();
        }
        check.expect(
            rows.size() == 2 &&
                rows.join(QLatin1Char('|')).contains(QStringLiteral("#tool_diameter  = 20 mm")),
            QStringLiteral("it lists them with their values (%1)")
                .arg(rows.join(QStringLiteral(", "))));
        press(e->field, Qt::Key_T, Qt::NoModifier, QStringLiteral("t"));
        settle();
        check.expect(completer->completionCount() == 1,
                     QStringLiteral("#t lists the one variable it starts (%1)")
                         .arg(completer->completionCount()));
        // Chosen from the list, the variable is written out.
        emit completer->activated(completer->completionModel()->index(0, 0));
        check.expect(edit->text() == QStringLiteral("#tool_diameter"),
                     QStringLiteral("choosing it writes its name (%1)").arg(edit->text()));
    }

    // A formula typed is set when it is entered; the field shows its value meanwhile.
    type(e->field, QStringLiteral("#tool_diameter / 4"));
    press(e->field, Qt::Key_Return);
    settle();
    check.expect(e->set.size() == 1 && e->set.back() == std::string("#tool_diameter / 4"),
                 QStringLiteral("Enter sets the formula typed"));
    check.expect(!completer || !completer->popup()->isVisible(),
                 QStringLiteral("and closes the list of variables"));
    check.expect(
        edit->text() == valueText && e->stored < 0.0,
        QStringLiteral("the field shows the value, stored by the document (%1)").arg(edit->text()));

    // A number typed replaces the formula: another value is the owner's change (which removes
    // the formula), the value shown removes it here.
    e->field->enableFormulas(formulaOf(e.get(), QStringLiteral("#tool_diameter * 0.5")));
    e->set.clear();
    test::takeFocus(e->field, Qt::TabFocusReason);
    settle();
    type(e->field, QStringLiteral("12"));
    press(e->field, Qt::Key_Return);
    settle();
    check.expect(
        e->stored == 12.0 && e->set.empty(),
        QStringLiteral("a number typed is stored as the field's value (%1)").arg(e->stored));
    test::takeFocus(e->field, Qt::TabFocusReason);
    settle();
    type(e->field, QString::number(e->field->value())); // its formula is shown: not the value
    press(e->field, Qt::Key_Return);
    settle();
    check.expect(e->set.size() == 1 && !e->set.back().has_value() && !e->field->hasFormula() &&
                     !hasMark(e->field),
                 QStringLiteral("the value shown typed removes the formula"));

    // A formula typed over the number alone leaves the unit after it: not part of the formula.
    e->set.clear();
    test::takeFocus(e->field, Qt::TabFocusReason);
    settle();
    edit->setText(QStringLiteral("#tool_diameter / 2 mm"));
    press(e->field, Qt::Key_Return);
    settle();
    check.expect(e->set.size() == 1 && e->set.back() == std::string("#tool_diameter / 2"),
                 QStringLiteral("the unit after a formula is left out of it (%1)")
                     .arg(e->set.empty() || !e->set.back()
                              ? QStringLiteral("none")
                              : QString::fromStdString(*e->set.back())));

    std::printf("formula fields check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    return check.failed();
}

} // namespace ocam::gui
