// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Units.hpp"

#include <QFocusEvent>
#include <QLineEdit>
#include <QLocale>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimer>
#include <cmath>

namespace ocam::gui {
namespace {

constexpr double kMmPerInch = 25.4;
constexpr double kMmPerFoot = 304.8;

double factor(LengthUnit unit) {
    return unit == LengthUnit::Inch ? kMmPerInch : 1.0;
}

} // namespace

LengthUnit preferredUnit() {
    return QSettings().value(QStringLiteral("defaultUnit"), QStringLiteral("mm")).toString() ==
                   QStringLiteral("in")
               ? LengthUnit::Inch
               : LengthUnit::Millimeter;
}

void setPreferredUnit(LengthUnit unit) {
    QSettings().setValue(QStringLiteral("defaultUnit"),
                         unit == LengthUnit::Inch ? QStringLiteral("in") : QStringLiteral("mm"));
}

QString lengthSuffix(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral(" in") : QStringLiteral(" mm");
}

int lengthDecimals(LengthUnit unit) {
    return unit == LengthUnit::Inch ? 4 : 3;
}

QString formatLength(double mm, LengthUnit unit, bool suffix) {
    const QString number = QString::number(mm / factor(unit), 'f', lengthDecimals(unit));
    return suffix ? number + lengthSuffix(unit) : number;
}

namespace {
LengthUnit otherUnit(LengthUnit unit) {
    return unit == LengthUnit::Inch ? LengthUnit::Millimeter : LengthUnit::Inch;
}
} // namespace

QString formatLengthBoth(double mm, LengthUnit unit) {
    return QStringLiteral("%1 (%2)").arg(formatLength(mm, unit), formatLength(mm, otherUnit(unit)));
}

QString formatAreaBoth(double mm2, LengthUnit unit) {
    return QStringLiteral("%1 (%2)").arg(formatArea(mm2, unit), formatArea(mm2, otherUnit(unit)));
}

QString formatArea(double mm2, LengthUnit unit) {
    const double f = factor(unit);
    return unit == LengthUnit::Inch ? QStringLiteral("%1 in²").arg(mm2 / (f * f), 0, 'f', 4)
                                    : QStringLiteral("%1 mm²").arg(mm2, 0, 'f', 3);
}

QString formatVolume(double mm3, LengthUnit unit) {
    const double f = factor(unit);
    return unit == LengthUnit::Inch ? QStringLiteral("%1 in³").arg(mm3 / (f * f * f), 0, 'f', 3)
                                    : QStringLiteral("%1 mm³").arg(mm3, 0, 'f', 1);
}

QString formatFeed(double mmPerSecond, LengthUnit unit) {
    const double perMinute = mmPerSecond * 60.0 / factor(unit);
    return unit == LengthUnit::Inch ? QStringLiteral("%1 in/min").arg(perMinute, 0, 'f', 1)
                                    : QStringLiteral("%1 mm/min").arg(perMinute, 0, 'f', 0);
}

double surfaceSpeedIn(double mmPerSecond, LengthUnit unit) {
    return unit == LengthUnit::Inch ? mmPerSecond * 60.0 / kMmPerFoot : mmPerSecond * 0.06;
}

double surfaceSpeedToMmPerSecond(double value, LengthUnit unit) {
    return unit == LengthUnit::Inch ? value * kMmPerFoot / 60.0 : value / 0.06;
}

QString surfaceSpeedSuffix(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral(" ft/min") : QStringLiteral(" m/min");
}

QString lengthUnitText(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral("in") : QStringLiteral("mm");
}

QString feedUnitText(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral("in/min") : QStringLiteral("mm/min");
}

QString surfaceSpeedUnitText(LengthUnit unit) {
    return unit == LengthUnit::Inch ? QStringLiteral("ft/min") : QStringLiteral("m/min");
}

QString degreeText() {
    return QString(QChar(0x00B0));
}

UnitSpinBox::UnitSpinBox(Quantity quantity, const QString& unit, QWidget* parent)
    : QDoubleSpinBox(parent), quantity_(quantity), unit_(unit) {
    // A value is read when it is entered: while it is typed, "12 m" on the way to "12 mm" is a
    // value already.
    setKeyboardTracking(false);
    lineEdit()->installEventFilter(this);
}

void UnitSpinBox::setUnitText(const QString& unit) {
    if (unit == unit_) {
        return;
    }
    unit_ = unit;
    // Setting the (empty) suffix shows the text again, in the new unit, and sizes the field anew.
    setSuffix(suffix());
}

TypedValue UnitSpinBox::read(const QString& text) const {
    const QString point = locale().decimalPoint();
    const char decimalPoint = point.size() == 1 && point.at(0).unicode() < 0x80
                                  ? static_cast<char>(point.at(0).unicode())
                                  : '.';
    return readTypedValue(text.toStdString(), quantity_, unit_.toStdString(), decimals(),
                          decimalPoint);
}

QValidator::State UnitSpinBox::validate(QString& text, int& /*pos*/) const {
    if (!specialValueText().isEmpty() && text == specialValueText()) {
        return QValidator::Acceptable;
    }
    const TypedValue typed = read(text);
    switch (typed.state) {
    case TypedState::Acceptable:
        // Out of range: refused when entered, but it may be on the way to a value in another
        // unit ("1000" before " mm" in an inch field).
        return typed.value < minimum() || typed.value > maximum() ? QValidator::Intermediate
                                                                  : QValidator::Acceptable;
    case TypedState::Intermediate:
    case TypedState::Invalid:
        break;
    }
    // Not a value: refused when it is entered, so the field keeps its value. Taking keys away as
    // they are typed would turn "12 mm/min" in a length field into 12 mm.
    return QValidator::Intermediate;
}

double UnitSpinBox::valueFromText(const QString& text) const {
    if (!specialValueText().isEmpty() && text == specialValueText()) {
        return minimum();
    }
    const TypedValue typed = read(text);
    return typed.state == TypedState::Acceptable ? typed.value : value();
}

QString UnitSpinBox::unitSuffix() const {
    // The degree sign follows the number; other units after a space.
    return unit_ == degreeText() || unit_.isEmpty() ? unit_ : QStringLiteral(" ") + unit_;
}

QString UnitSpinBox::textFromValue(double value) const {
    return QDoubleSpinBox::textFromValue(value) + unitSuffix();
}

void UnitSpinBox::fixup(QString& input) const {
    input = input.trimmed();
}

void UnitSpinBox::focusInEvent(QFocusEvent* event) {
    QDoubleSpinBox::focusInEvent(event);
    switch (event->reason()) {
    case Qt::TabFocusReason:
    case Qt::BacktabFocusReason:
    case Qt::ShortcutFocusReason:
        selectNumber();
        break;
    case Qt::MouseFocusReason:
        // The click places the cursor after this: select when it is done, unless it dragged a
        // selection of its own.
        selectOnRelease_ = true;
        break;
    default:
        break;
    }
}

bool UnitSpinBox::eventFilter(QObject* watched, QEvent* event) {
    if (watched == lineEdit() && event->type() == QEvent::MouseButtonRelease && selectOnRelease_) {
        selectOnRelease_ = false;
        // After the line edit has had the release.
        QTimer::singleShot(0, this, [this] {
            if (hasFocus() && !lineEdit()->hasSelectedText()) {
                selectNumber();
            }
        });
    }
    if (watched == lineEdit() && event->type() == QEvent::FocusOut) {
        selectOnRelease_ = false;
    }
    return QDoubleSpinBox::eventFilter(watched, event);
}

void UnitSpinBox::selectNumber() {
    QLineEdit* edit = lineEdit();
    const QString text = edit->text();
    if (!specialValueText().isEmpty() && text == specialValueText()) {
        edit->selectAll();
        return;
    }
    const QString point = locale().decimalPoint();
    const std::string utf8 = text.toStdString();
    const char decimalPoint = point.size() == 1 && point.at(0).unicode() < 0x80
                                  ? static_cast<char>(point.at(0).unicode())
                                  : '.';
    // The number is ASCII, so its bytes are its characters.
    const auto length = static_cast<int>(numberLength(utf8, decimalPoint));
    edit->setSelection(0, length);
}

LengthSpinBox::LengthSpinBox(double mm, LengthUnit unit, double minMm, double maxMm,
                             QWidget* parent)
    : UnitSpinBox(Quantity::Length, lengthUnitText(unit), parent), factor_(factor(unit)),
      minMm_(minMm), maxMm_(maxMm) {
    setDecimals(lengthDecimals(unit) + 1);
    setRange(minMm / factor_, maxMm / factor_);
    setSingleStep(unit == LengthUnit::Inch ? 0.01 : 0.1);
    setValue(mm / factor_);
    connect(this, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { emit mmChanged(v * factor_); });
}

void LengthSpinBox::setUnit(LengthUnit unit) {
    const double length = mm();
    const QSignalBlocker block(this);
    factor_ = factor(unit);
    setDecimals(lengthDecimals(unit) + 1);
    setRange(minMm_ / factor_, maxMm_ / factor_);
    setSingleStep(unit == LengthUnit::Inch ? 0.01 : 0.1);
    setUnitText(lengthUnitText(unit));
    setValue(length / factor_);
}

} // namespace ocam::gui
