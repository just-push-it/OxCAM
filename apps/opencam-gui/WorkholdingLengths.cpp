// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WorkholdingLengths.hpp"

#include <QRegularExpression>
#include <algorithm>

namespace ocam::gui {

double mmPer(LengthUnit unit) {
    return toMm(1.0, unit);
}

LengthField::LengthField(LengthUnit unit, double minMm, double maxMm, int mmDecimals,
                         int inchDecimals)
    : UnitSpinBox(Quantity::Length, lengthUnitText(unit)), factor_(mmPer(unit)) {
    const bool inch = unit == LengthUnit::Inch;
    setRange(minMm / factor_, maxMm / factor_);
    setDecimals(inch ? inchDecimals : mmDecimals);
    setKeyboardTracking(false);
    setSingleStep(inch ? 0.01 : 1.0);
    setTrailingZeros(!inch);
}

void LengthField::setMm(double mm) {
    exact_ = mm;
    // As the field rounds it: its own signal reads mm() already.
    shown_ =
        std::clamp(QString::number(mm / factor_, 'f', decimals()).toDouble(), minimum(), maximum());
    setValue(shown_);
}

void setMm(QDoubleSpinBox* field, double mm) {
    static_cast<LengthField*>(field)->setMm(mm);
}

double mmOf(const QDoubleSpinBox* field) {
    return static_cast<const LengthField*>(field)->mm();
}

QString inUnit(const QString& message, LengthUnit unit) {
    if (unit == LengthUnit::Millimeter) {
        return message;
    }
    static const QRegularExpression lengths(
        QStringLiteral("(-?\\d+\\.\\d{3})(?: to (-?\\d+\\.\\d{3}))? mm\\b"));
    QString out;
    qsizetype done = 0;
    for (auto it = lengths.globalMatch(message); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += message.mid(done, m.capturedStart() - done);
        if (m.capturedLength(2) > 0) {
            out += formatLength(m.captured(1).toDouble(), unit, false) + QStringLiteral(" to ") +
                   formatLength(m.captured(2).toDouble(), unit);
        } else {
            out += formatLength(m.captured(1).toDouble(), unit);
        }
        done = m.capturedEnd();
    }
    return out + message.mid(done);
}

QString openingText(double mm, LengthUnit unit) {
    return QString::number(mm / mmPer(unit), 'f', unit == LengthUnit::Inch ? 3 : 1) +
           lengthSuffix(unit);
}

} // namespace ocam::gui
