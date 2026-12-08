// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "UnitFieldsCheck.hpp"

#include "ParamEditors.hpp"
#include "Units.hpp"
#include "probes/Probes.hpp"

#include <ocam/strategies/Common.hpp>

#include <QCoreApplication>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QWidget>
#include <cstdio>
#include <memory>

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

/// Selects all of the field's text, types `text` over it key by key and presses Enter.
void typeAndEnter(UnitSpinBox* field, const QString& text) {
    press(field, Qt::Key_A, Qt::ControlModifier);
    for (const QChar c : text) {
        press(field, c.toUpper().unicode(), Qt::NoModifier, QString(c));
    }
    press(field, Qt::Key_Return);
}

/// The editor createParamEditor makes for a parameter of `kind`, shown in inches, and where what
/// it stores goes.
struct Editor {
    std::unique_ptr<QWidget> widget;
    UnitSpinBox* field = nullptr;
    double stored = -1.0;
};

std::unique_ptr<Editor> inchEditor(strategies::ParamKind kind, double value) {
    auto editor = std::make_unique<Editor>();
    strategies::ParamDef def;
    def.key = "value";
    def.label = "Value";
    def.kind = kind;
    def.defaultValue = value;
    def.min = 0.0;
    def.max = 100000.0;
    Editor* e = editor.get();
    editor->widget.reset(createParamEditor(def, nullptr, LengthUnit::Inch,
                                           [e](const Json& v) { e->stored = v.get<double>(); }));
    editor->field = qobject_cast<UnitSpinBox*>(editor->widget.get());
    if (!editor->field) {
        editor->field = editor->widget->findChild<UnitSpinBox*>();
    }
    if (editor->field) {
        // The texts below are written with a decimal point, whatever the system's locale.
        editor->field->setLocale(QLocale::c());
    }
    return editor;
}

} // namespace

int checkUnitFields() {
    Check check;

    // A length field in inches: 12 mm converts to 0.4724 in (4 decimals), and 0.4724 in is what
    // is stored (in mm), not 12 mm (ADR-0004).
    const auto length = inchEditor(strategies::ParamKind::Length, 25.4);
    check.expect(length->field != nullptr, QStringLiteral("a length is a field with a unit"));
    if (!length->field) {
        return 1;
    }
    check.expect(length->field->text() == QStringLiteral("1.0000 in"),
                 QStringLiteral("the length shows 1.0000 in (%1)").arg(length->field->text()));
    typeAndEnter(length->field, QStringLiteral("12mm"));
    check.expect(
        length->field->text() == QStringLiteral("0.4724 in"),
        QStringLiteral("12mm in an inch field shows 0.4724 in (%1)").arg(length->field->text()));
    check.expect(
        length->stored == 0.4724 * 25.4,
        QStringLiteral("and stores 0.4724 in, as shown (%1 mm)").arg(length->stored, 0, 'g', 17));
    typeAndEnter(length->field, QStringLiteral("2"));
    check.expect(
        length->field->text() == QStringLiteral("2.0000 in"),
        QStringLiteral("a bare number is in the field's unit (%1)").arg(length->field->text()));
    typeAndEnter(length->field, QStringLiteral("12 mm/min"));
    check.expect(
        length->field->value() == 2.0 && length->field->text() == QStringLiteral("2.0000 in"),
        QStringLiteral("12 mm/min is refused in a length field (%1)").arg(length->field->text()));

    // Focusing it with Tab selects the number alone; Ctrl+A selects all of it.
    QFocusEvent tab(QEvent::FocusIn, Qt::TabFocusReason);
    QCoreApplication::sendEvent(length->field, &tab);
    test::UnitSpinBoxProbe lengthProbe(*length->field);
    check.expect(lengthProbe.selectedText() == QStringLiteral("2.0000"),
                 QStringLiteral("Tab into the field selects the number (\"%1\")")
                     .arg(lengthProbe.selectedText()));
    press(length->field, Qt::Key_A, Qt::ControlModifier);
    check.expect(
        lengthProbe.selectedText() == QStringLiteral("2.0000 in"),
        QStringLiteral("Ctrl+A selects all of it (\"%1\")").arg(lengthProbe.selectedText()));
    // A double-click selects all of it, not the word under the pointer.
    QLineEdit* lengthEdit = length->field->findChild<QLineEdit*>();
    lengthEdit->setSelection(0, 0);
    const QPointF onUnit(lengthEdit->width() - 4.0, lengthEdit->height() / 2.0);
    QMouseEvent doubleClick(QEvent::MouseButtonDblClick, onUnit, lengthEdit->mapToGlobal(onUnit),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(lengthEdit, &doubleClick);
    check.expect(lengthProbe.selectedText() == QStringLiteral("2.0000 in"),
                 QStringLiteral("a double-click selects all of it (\"%1\")")
                     .arg(lengthProbe.selectedText()));
    // Arrows step in the field's unit.
    QFocusEvent tabAgain(QEvent::FocusIn, Qt::TabFocusReason);
    QCoreApplication::sendEvent(length->field, &tabAgain);
    press(length->field, Qt::Key_Up);
    check.expect(length->field->value() == 2.0 + length->field->singleStep(),
                 QStringLiteral("the up arrow steps in inches (%1)").arg(length->field->text()));

    // A feed field in in/min (2 decimals): 100 mm/min converts to 3.94 in/min; 100 mm (a length)
    // is refused and the field keeps its value.
    const auto feed = inchEditor(strategies::ParamKind::Feed, 254.0);
    check.expect(feed->field != nullptr, QStringLiteral("a feed is a field with a unit"));
    if (!feed->field) {
        return check.failed() + 1;
    }
    check.expect(feed->field->text() == QStringLiteral("10.00 in/min"),
                 QStringLiteral("the feed shows 10.00 in/min (%1)").arg(feed->field->text()));
    typeAndEnter(feed->field, QStringLiteral("100 mm/min"));
    check.expect(feed->field->text() == QStringLiteral("3.94 in/min"),
                 QStringLiteral("100 mm/min in an in/min field shows 3.94 in/min (%1)")
                     .arg(feed->field->text()));
    check.expect(feed->stored == 3.94 * 25.4,
                 QStringLiteral("and stores 3.94 in/min, as shown (%1 mm/min)")
                     .arg(feed->stored, 0, 'g', 17));
    const double before = feed->stored;
    typeAndEnter(feed->field, QStringLiteral("100 mm"));
    check.expect(feed->field->value() == 3.94 &&
                     feed->field->text() == QStringLiteral("3.94 in/min") && feed->stored == before,
                 QStringLiteral("100 mm is refused in a feed field (%1)").arg(feed->field->text()));
    typeAndEnter(feed->field, QStringLiteral("20 IPM"));
    check.expect(feed->field->text() == QStringLiteral("20.00 in/min"),
                 QStringLiteral("20 IPM is 20.00 in/min (%1)").arg(feed->field->text()));
    // Trailing junk and an unknown unit are refused.
    typeAndEnter(feed->field, QStringLiteral("5x"));
    check.expect(feed->field->text() == QStringLiteral("20.00 in/min"),
                 QStringLiteral("5x is refused (%1)").arg(feed->field->text()));
    typeAndEnter(feed->field, QStringLiteral("5 furlongs/min"));
    check.expect(feed->field->text() == QStringLiteral("20.00 in/min"),
                 QStringLiteral("5 furlongs/min is refused (%1)").arg(feed->field->text()));

    // In a locale whose signs or digits are not ASCII (Swedish writes a minus as U+2212), Tab
    // selects the number shown, and a number typed as the locale writes it is read.
    UnitSpinBox angle(Quantity::Angle, degreeText());
    const QLocale swedish(QLocale::Swedish, QLocale::Sweden);
    angle.setLocale(swedish);
    angle.setRange(-360.0, 360.0);
    angle.setDecimals(2);
    angle.setValue(-10.0);
    const QString shownNumber = swedish.toString(-10.0, 'f', 2);
    QFocusEvent tabAngle(QEvent::FocusIn, Qt::TabFocusReason);
    QCoreApplication::sendEvent(&angle, &tabAngle);
    test::UnitSpinBoxProbe angleProbe(angle);
    check.expect(angleProbe.selectedText() == shownNumber,
                 QStringLiteral("Tab selects a Swedish number (\"%1\" in \"%2\")")
                     .arg(angleProbe.selectedText(), angle.text()));
    typeAndEnter(&angle, swedish.toString(-5.5, 'f', 1));
    check.expect(
        angle.value() == -5.5,
        QStringLiteral("a number typed as Swedish writes it is read (%1)").arg(angle.text()));

    std::printf("unit fields check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    return check.failed();
}

} // namespace ocam::gui
