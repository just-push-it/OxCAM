// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ProjectVariablesCheck.hpp"

#include "Focus.hpp"
#include "MainWindow.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "Units.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Project.hpp>

#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QWidget>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {
namespace {

class Check {
public:
    void expect(bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed_ += ok ? 0 : 1;
    }
    int failed() const { return failed_; }

private:
    int failed_ = 0;
};

void settle() {
    for (int i = 0; i < 10; ++i) {
        QApplication::processEvents();
    }
}

void press(QWidget* widget, int key, const QString& text = QString()) {
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(widget, &down);
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier, text);
    QCoreApplication::sendEvent(widget, &up);
}

/// The fields of the page shown that can make variables, lengths first.
std::vector<UnitSpinBox*> formulaFields(PropertyPanel& panel) {
    std::vector<UnitSpinBox*> out;
    for (UnitSpinBox* box : panel.findChildren<UnitSpinBox*>()) {
        if (box->isVisible() && box->fieldFormula().create) {
            out.push_back(box);
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const UnitSpinBox* a, const UnitSpinBox* b) {
        return (a->quantity() == Quantity::Length) > (b->quantity() == Quantity::Length);
    });
    return out;
}

/// The question for a new variable's value, open now, or nullptr.
QDialog* question() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w->objectName() == QStringLiteral("newVariable") && w->isVisible()) {
            return qobject_cast<QDialog*>(w);
        }
    }
    return nullptr;
}

void submit(QDialog* dialog, const QString& value) {
    dialog->findChild<QLineEdit*>(QStringLiteral("newVariableValue"))->setText(value);
    dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    settle();
}

/// Types `text` into the field over what it has, as the keyboard does.
void typeFormula(UnitSpinBox* field, const QString& text) {
    test::takeFocus(field, Qt::TabFocusReason);
    settle();
    field->findChild<QLineEdit*>()->selectAll();
    for (const QChar c : text) {
        press(field, c.toUpper().unicode(), QString(c));
    }
}

} // namespace

int checkProjectVariables(MainWindow& window, const QString& screenshots) {
    using test::MainWindowProbe;
    Check check;
    MainWindowProbe probe(window);
    PropertyPanel* panel = probe.propertyPanel();
    const document::Document* doc = probe.document();
    if (!panel || !doc || doc->project().setups.empty() ||
        doc->project().setups.front().operations.empty()) {
        std::fprintf(stderr, "no property panel, document or operation\n");
        return 1;
    }
    const Uuid opId = doc->project().setups.front().operations.front().id;
    const auto op = [&]() -> const document::Operation& {
        return *doc->project().findOperation(opId);
    };
    const auto variables = [&] {
        std::vector<std::string> names;
        for (const document::ProjectVariable& v : doc->project().variables) {
            names.push_back(v.name + "=" + v.value);
        }
        return names;
    };
    probe.selectOperationById(opId);
    settle();
    const auto field = [&]() -> UnitSpinBox* {
        const std::vector<UnitSpinBox*> fields = formulaFields(*panel);
        return fields.empty() ? nullptr : fields.front();
    };
    if (!field()) {
        std::fprintf(stderr, "the operation's page has no field that takes a formula\n");
        return 1;
    }
    // The field's key: the formula Cancel sets is its.
    std::string key;
    const auto broken = [&] {
        for (const tooling::FormulaProblem& p :
             document::operationFormulaProblems(doc->project(), op(), false)) {
            if (p.field == key) {
                return true;
            }
        }
        return false;
    };
    const auto value = [&]() -> std::optional<double> {
        const auto f = document::findOperationField(doc->project(), op(), key);
        return f ? document::operationFieldValue(doc->project(), op(), *f) : std::nullopt;
    };
    const auto formula = [&]() -> std::string {
        const auto it = op().formulas.find(key);
        return it == op().formulas.end() ? std::string() : it->second;
    };

    // Enter asks; Cancel: the formula is set and cannot be evaluated, no variable.
    {
        const auto before = op().formulas;
        typeFormula(field(), QStringLiteral("#wall * 2"));
        press(field(), Qt::Key_Return);
        settle();
        QDialog* asked = question();
        check.expect(asked != nullptr, QStringLiteral("Enter on an unknown variable asks for it"));
        if (!asked) {
            return 1;
        }
        check.expect(
            !asked->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->isEnabled(),
            QStringLiteral("Submit waits for a value"));
        asked->findChild<QLineEdit*>(QStringLiteral("newVariableValue"))
            ->setText(QStringLiteral("abc"));
        check.expect(
            !asked->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->isEnabled(),
            QStringLiteral("Submit takes no value that is not a number"));
        asked->reject();
        settle();
        for (const auto& [k, text] : op().formulas) {
            if (text == "#wall * 2" && (!before.contains(k) || before.at(k) != text)) {
                key = k;
            }
        }
        check.expect(
            !key.empty(),
            QStringLiteral("Cancel sets the formula (%1)").arg(QString::fromStdString(key)));
        check.expect(broken(), QStringLiteral("which cannot be evaluated"));
        check.expect(doc->project().variables.empty(), QStringLiteral("and makes no variable"));
    }

    // Enter again asks again; Submit makes the variable, the field gets its value, one undo step.
    {
        typeFormula(field(), QStringLiteral("#wall * 2"));
        press(field(), Qt::Key_Return);
        settle();
        QDialog* asked = question();
        check.expect(asked != nullptr, QStringLiteral("Enter on it again asks again"));
        if (!asked) {
            return 1;
        }
        if (!screenshots.isEmpty()) {
            asked->findChild<QLineEdit*>(QStringLiteral("newVariableValue"))
                ->setText(QStringLiteral("1.5"));
            settle();
            asked->grab().save(QDir(screenshots).filePath(QStringLiteral("variable_question.png")));
        }
        submit(asked, QStringLiteral("1.5"));
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=1.5"},
                     QStringLiteral("Submit makes #wall = 1.5"));
        check.expect(formula() == "#wall * 2" && !broken() && value() == 3.0,
                     QStringLiteral("and the field gets 3 (%1)").arg(value().value_or(-1)));
        check.expect(
            field() && field()->value() == 3.0,
            QStringLiteral("which the field shows (%1)").arg(field() ? field()->value() : -1.0));
        probe.undo();
        settle();
        check.expect(doc->project().variables.empty() && broken(),
                     QStringLiteral("one undo takes the variable away with the formula's change"));
        probe.redo();
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=1.5"} && value() == 3.0,
                     QStringLiteral("redo makes it again"));
    }

    // Leaving the field asks nothing: the formula is set as it is.
    {
        typeFormula(field(), QStringLiteral("#other + 1"));
        test::takeFocus(probe.tree(), Qt::TabFocusReason);
        settle();
        check.expect(question() == nullptr, QStringLiteral("leaving the field asks nothing"));
        check.expect(formula() == "#other + 1" && broken() &&
                         variables() == std::vector<std::string>{"wall=1.5"},
                     QStringLiteral("the formula left is set and cannot be evaluated"));
    }

    // Two unknown variables, one after the other: one cancelled makes neither.
    {
        typeFormula(field(), QStringLiteral("#a + #b"));
        press(field(), Qt::Key_Return);
        settle();
        QDialog* first = question();
        check.expect(first != nullptr, QStringLiteral("two unknown variables: the first asked"));
        if (!first) {
            return 1;
        }
        submit(first, QStringLiteral("1"));
        QDialog* second = question();
        check.expect(second != nullptr && second != first, QStringLiteral("then the second"));
        if (!second) {
            return 1;
        }
        second->reject();
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=1.5"} &&
                         formula() == "#a + #b" && broken(),
                     QStringLiteral("cancelling the second makes neither; the field errors"));

        typeFormula(field(), QStringLiteral("#a + #b"));
        press(field(), Qt::Key_Return);
        settle();
        if (QDialog* a = question()) {
            submit(a, QStringLiteral("1"));
        }
        if (QDialog* b = question()) {
            submit(b, QStringLiteral("2"));
        }
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=1.5", "a=1", "b=2"} &&
                         !broken() && value() == 3.0,
                     QStringLiteral("submitting both makes both, the field gets 3"));
        probe.undo();
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=1.5"},
                     QStringLiteral("one undo takes both away"));
    }

    // The project's page: the list of variables.
    probe.modify("Set formula",
                 [&](document::Project& p) { p.findOperation(opId)->formulas[key] = "#wall * 2"; });
    settle();
    probe.selectProject();
    settle();
    auto* table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    // A made row's value is a field that takes a formula (DL-0126).
    const auto valueField = [&](int row) {
        table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
        return table ? qobject_cast<UnitSpinBox*>(table->cellWidget(row, 1)) : nullptr;
    };
    check.expect(table != nullptr && table->rowCount() == 1 &&
                     table->item(0, 0)->text() == "wall" && valueField(0) &&
                     valueField(0)->value() == 1.5,
                 QStringLiteral("the project's page lists the variables"));
    if (!table) {
        return 1;
    }
    if (!screenshots.isEmpty()) {
        panel->grab().save(QDir(screenshots).filePath(QStringLiteral("variable_list.png")));
    }
    valueField(0)->setValue(2.5);
    settle();
    check.expect(variables() == std::vector<std::string>{"wall=2.5"} && value() == 5.0 &&
                     formula() == "#wall * 2",
                 QStringLiteral("a value changed in the list recomputes the field (%1)")
                     .arg(value().value_or(-1)));

    table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    table->item(0, 0)->setText(QStringLiteral("thick"));
    settle();
    check.expect(variables() == std::vector<std::string>{"thick=2.5"} && formula() == "#wall * 2" &&
                     broken() && value() == 5.0,
                 QStringLiteral("a rename leaves the formula as it was, unable to be evaluated"));

    table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    table->setCurrentCell(0, 0);
    panel->findChild<QPushButton*>(QStringLiteral("deleteVariable"))->click();
    settle();
    check.expect(doc->project().variables.empty() && formula() == "#wall * 2" && broken(),
                 QStringLiteral("a delete leaves the formula as it was, unable to be evaluated"));

    table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
    settle();
    check.expect(table->rowCount() == 1 && doc->project().variables.empty(),
                 QStringLiteral("Add gives a row, a variable once it has a name and a value"));
    table->item(0, 0)->setText(QStringLiteral("wall"));
    settle();
    check.expect(doc->project().variables.empty(), QStringLiteral("a name alone makes none"));
    valueField(0)->setValue(4.0);
    settle();
    check.expect(variables() == std::vector<std::string>{"wall=4"} && !broken() && value() == 8.0,
                 QStringLiteral("a row with both makes it, and the formula follows (%1)")
                     .arg(value().value_or(-1)));

    // Add again while a row is not made yet: that row, not a second one (making a variable
    // shows the page again, which would lose it).
    table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
    panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
    settle();
    check.expect(table->rowCount() == 2, QStringLiteral("one row not made yet at a time"));
    // Its value takes a formula, as a made row's (DL-0126); the variable is made with its name.
    if (UnitSpinBox* cell = valueField(1)) {
        typeFormula(cell, QStringLiteral("#wall + 1"));
        press(cell, Qt::Key_Return);
        settle();
        table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
        table->item(1, 0)->setText(QStringLiteral("rim"));
        settle();
        check.expect(doc->project().variables.size() == 2 &&
                         doc->project().variables.back().formula == "#wall + 1" &&
                         doc->project().variables.back().value == "5",
                     QStringLiteral("a new row's value takes a formula"));
        probe.undo();
        settle();
    } else {
        check.expect(false, QStringLiteral("a new row's value is a field"));
    }
    // A variable its formula's prompt makes before the row has a name is made with the row.
    table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
    settle();
    if (UnitSpinBox* cell = valueField(table->rowCount() - 1)) {
        const int row = table->rowCount() - 1;
        typeFormula(cell, QStringLiteral("#lip * 2"));
        press(cell, Qt::Key_Return);
        settle();
        QDialog* asked = question();
        check.expect(asked != nullptr, QStringLiteral("a new row's formula asks for #lip"));
        if (asked) {
            submit(asked, QStringLiteral("3"));
        }
        check.expect(doc->project().variables.size() == 1,
                     QStringLiteral("nothing is made before the row has a name"));
        table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
        table->item(row, 0)->setText(QStringLiteral("rim"));
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=4", "lip=3", "rim=6"} &&
                         doc->project().variables.back().formula == "#lip * 2",
                     QStringLiteral("named, the row is made with the variable its prompt made"));
        probe.undo();
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=4"},
                     QStringLiteral("one undo takes both away"));
    } else {
        check.expect(false, QStringLiteral("a new row's value is a field"));
    }
    // A draft row deleted takes what it had with it; a new row's 0, entered, is its value.
    table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
    settle();
    {
        const int row = table->rowCount() - 1;
        if (UnitSpinBox* cell = valueField(row)) {
            cell->setValue(7.0);
        }
        table->setCurrentCell(row, 0);
        panel->findChild<QPushButton*>(QStringLiteral("deleteVariable"))->click();
        settle();
        panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
        settle();
        table->item(row, 0)->setText(QStringLiteral("zed"));
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=4"},
                     QStringLiteral("a deleted draft's value is not the next row's"));
        if (UnitSpinBox* cell = valueField(row)) {
            test::takeFocus(cell, Qt::TabFocusReason);
            settle();
            press(cell, Qt::Key_Return);
            settle();
        }
        check.expect(variables() == std::vector<std::string>{"wall=4", "zed=0"},
                     QStringLiteral("a new row's 0 entered as it is makes it"));
        probe.undo();
        settle();
    }
    // A 0 that replaces a new row's formula, left with a click (no Return), is its value.
    table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
    panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
    settle();
    {
        const int row = table->rowCount() - 1;
        if (UnitSpinBox* cell = valueField(row)) {
            typeFormula(cell, QStringLiteral("#wall + 1"));
            press(cell, Qt::Key_Return);
            settle();
            typeFormula(cell, QStringLiteral("0"));
            // A click elsewhere (out of the list: the field is in it).
            test::takeFocus(panel->findChild<QPushButton*>(QStringLiteral("deleteVariable")),
                            Qt::MouseFocusReason);
            settle();
        }
        table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
        table->item(row, 0)->setText(QStringLiteral("zed"));
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=4", "zed=0"} &&
                         doc->project().variables.back().formula.empty(),
                     QStringLiteral("a 0 over a new row's formula makes it"));
        probe.undo();
        settle();
    }
    // A length typed in another unit is the project's unit's (mm here), as a value read is.
    if (UnitSpinBox* cell = valueField(0)) {
        typeFormula(cell, QStringLiteral("1 in"));
        press(cell, Qt::Key_Return);
        settle();
        check.expect(variables() == std::vector<std::string>{"wall=25.4"},
                     QStringLiteral("a value typed in inches is converted"));
        probe.undo();
        settle();
    }

    // A name or value being typed in the list is in the file Save (Ctrl+S) writes. Saved to a
    // copy, read back.
    QTemporaryDir dir;
    const std::filesystem::path copy =
        std::filesystem::path(dir.path().toStdString()) / "variables.ocam";
    probe.saveAs(copy);
    settle(); // the page shown again
    const auto typeAndSave = [&](int column, const QString& text) {
        table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
        bool focused = false;
        if (UnitSpinBox* cell = column == 1 ? valueField(0) : nullptr) {
            focused = test::takeFocus(cell, Qt::OtherFocusReason);
            cell->findChild<QLineEdit*>()->setText(text);
        } else {
            table->setCurrentCell(0, column);
            table->editItem(table->item(0, column));
            settle();
            QLineEdit* editor = nullptr; // the cell's editor (one closed before may linger)
            for (QLineEdit* e : table->viewport()->findChildren<QLineEdit*>()) {
                editor = e->isVisible() ? e : editor;
            }
            focused = editor && test::takeFocus(editor, Qt::OtherFocusReason);
            if (editor) {
                editor->setText(text);
            }
        }
        const bool wrote = probe.save();
        settle();
        std::vector<std::string> inFile;
        const document::Document reread = document::Document::open(copy);
        for (const document::ProjectVariable& v : reread.project().variables) {
            inFile.push_back(v.name + "=" + v.value + (v.formula.empty() ? "" : " " + v.formula));
        }
        return focused && wrote ? inFile : std::vector<std::string>{};
    };
    check.expect(typeAndSave(1, QStringLiteral("3")) == std::vector<std::string>{"wall=3"} &&
                     value() == 6.0,
                 QStringLiteral("a value being typed is saved (%1)").arg(value().value_or(-1)));
    check.expect(typeAndSave(1, QStringLiteral("1.5 * 2")) ==
                     std::vector<std::string>{"wall=3 1.5 * 2"},
                 QStringLiteral("a formula being typed is saved"));
    probe.undo(); // the value again
    settle();
    check.expect(typeAndSave(0, QStringLiteral("thick")) == std::vector<std::string>{"thick=3"} &&
                     broken(),
                 QStringLiteral("a name being typed is saved"));
    // A new row's 0 being typed when its name is given already: in the file too.
    panel->findChild<QPushButton*>(QStringLiteral("addVariable"))->click();
    settle();
    {
        table = panel->findChild<QTableWidget*>(QStringLiteral("projectVariables"));
        const int row = table->rowCount() - 1;
        table->item(row, 0)->setText(QStringLiteral("zed"));
        settle();
        bool focused = false;
        if (UnitSpinBox* cell = valueField(row)) {
            focused = test::takeFocus(cell, Qt::OtherFocusReason);
            cell->findChild<QLineEdit*>()->setText(QStringLiteral("0"));
        }
        const bool wrote = probe.save();
        settle();
        const document::Document reread = document::Document::open(copy);
        const auto& vars = reread.project().variables;
        check.expect(focused && wrote && !vars.empty() && vars.back().name == "zed" &&
                         vars.back().value == "0",
                     QStringLiteral("a new row's 0 being typed is saved"));
    }

    // Formulas by scope (issue #311, DL-0126): '#' in a setup's field lists the part and the
    // project's variables, not an operation's; in a variable's value, the project scope's.
    const auto listedIn = [&](UnitSpinBox* box) {
        QStringList names;
        for (const tooling::FormulaVariable& v : box->fieldFormula().variables()) {
            names << QString::fromStdString(v.name);
        }
        return names;
    };
    probe.selectFirstSetup();
    settle();
    const std::vector<UnitSpinBox*> setupFields = formulaFields(*panel);
    check.expect(!setupFields.empty(), QStringLiteral("a setup's fields take formulas"));
    if (!setupFields.empty()) {
        const QStringList names = listedIn(setupFields.front());
        check.expect(names.contains(QStringLiteral("part_size_x")) &&
                         names.contains(QStringLiteral("thick")) &&
                         !names.contains(QStringLiteral("tool_diameter")),
                     QStringLiteral("a setup's field lists its scope (%1)")
                         .arg(names.join(QStringLiteral(", "))));
        const Uuid setupId = doc->project().setups.front().id;
        typeFormula(setupFields.front(), QStringLiteral("#thick * 2"));
        press(setupFields.front(), Qt::Key_Return);
        settle();
        const document::Setup& s = *doc->project().findSetup(setupId);
        check.expect(s.formulas.size() == 1 && s.formulas.begin()->second == "#thick * 2",
                     QStringLiteral("a setup's field keeps its formula"));
        if (!screenshots.isEmpty()) {
            panel->grab().save(QDir(screenshots).filePath(QStringLiteral("setup_formula.png")));
        }
    }
    probe.selectProject();
    settle();
    if (UnitSpinBox* cell = valueField(0)) {
        const QStringList names = listedIn(cell);
        check.expect(names.contains(QStringLiteral("part_size_x")) &&
                         !names.contains(QStringLiteral("thick")) &&
                         !names.contains(QStringLiteral("stock_length")),
                     QStringLiteral("a variable's value lists the project scope but itself (%1)")
                         .arg(names.join(QStringLiteral(", "))));
        typeFormula(cell, QStringLiteral("#part_size_x / 10"));
        press(cell, Qt::Key_Return);
        settle();
        check.expect(!doc->project().variables.empty() &&
                         doc->project().variables.front().formula == "#part_size_x / 10",
                     QStringLiteral("a variable's value takes a formula"));
    } else {
        check.expect(false, QStringLiteral("a variable's value is a field"));
    }

    std::printf("project variables check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    return check.failed();
}

} // namespace ocam::gui
