// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Lengths in the workholding library and its wizard: kept in mm, shown in the default unit (#571).

#pragma once

#include "Units.hpp"

#include <limits>

namespace ocam::gui {

/// The mm in one `unit`.
double mmPer(LengthUnit unit);

/// A length kept in mm and shown in `unit`: a value may be typed in any unit of length. What it is
/// given stays exactly that until another value is entered, however many digits it shows.
class LengthField : public UnitSpinBox {
public:
    LengthField(LengthUnit unit, double minMm, double maxMm, int mmDecimals, int inchDecimals);
    void setMm(double mm);
    double mm() const { return value() == shown_ ? exact_ : value() * factor_; }

private:
    double factor_;
    double shown_ = std::numeric_limits<double>::quiet_NaN();
    double exact_ = 0.0;
};

/// For a field that is a LengthField.
void setMm(QDoubleSpinBox* field, double mm);
double mmOf(const QDoubleSpinBox* field);

/// The workholding's own messages give lengths in mm to three decimals: the same in `unit`.
QString inUnit(const QString& message, LengthUnit unit);

/// The opening beside its slider.
QString openingText(double mm, LengthUnit unit);

} // namespace ocam::gui
