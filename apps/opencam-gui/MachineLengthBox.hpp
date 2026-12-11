// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The machine editor's length and rate fields (MachineLibraryDialog): kept in mm, shown in the
// machine's unit.

#pragma once

#include "Units.hpp"

#include <QSignalBlocker>
#include <QString>

namespace ocam::gui {

/// A length or a rate per minute kept in mm, shown and entered in a unit. It keeps the value in
/// mm as it is until another number is entered, so showing it in another unit changes nothing.
/// A value may be typed in any unit of its quantity (UnitSpinBox).
class MachineLengthBox : public UnitSpinBox {
public:
    MachineLengthBox(double minMm, double maxMm, bool rate)
        : UnitSpinBox(rate ? Quantity::Feed : Quantity::Length, QString()), minMm_(minMm),
          maxMm_(maxMm), rate_(rate) {
        setUnit(LengthUnit::Millimeter);
        connect(this, &QDoubleSpinBox::valueChanged, this,
                [this](double v) { mm_ = toMm(v, unit_); }); // typed in (setMm blocks it)
    }

    double mm() const { return mm_; }
    /// Shows `mm` without telling anyone.
    void setMm(double mm) {
        mm_ = mm;
        const QSignalBlocker block(this);
        setValue(fromMm(mm, unit_));
    }
    void setUnit(LengthUnit unit) {
        const QSignalBlocker block(this);
        unit_ = unit;
        const bool inch = unit == LengthUnit::Inch;
        setDecimals(rate_ ? (inch ? 1 : 0) : lengthDecimals(unit));
        setRange(fromMm(minMm_, unit), fromMm(maxMm_, unit));
        setSingleStep(rate_ ? (inch ? 10.0 : 100.0) : (inch ? 0.01 : 0.1));
        setUnitText(rate_ ? feedUnitText(unit) : lengthUnitText(unit));
        setValue(fromMm(mm_, unit));
    }

private:
    double minMm_;
    double maxMm_;
    bool rate_;
    double mm_ = 0.0;
    LengthUnit unit_ = LengthUnit::Millimeter;
};

} // namespace ocam::gui
