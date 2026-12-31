// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Lengths in the workholding library and its wizard: kept in mm, shown in the default unit (#571).

#pragma once

#include "Units.hpp"

#include <QString>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace ocam::gui {

/// The mm in one `unit`.
double mmPer(LengthUnit unit);

/// A length kept in mm and shown in `unit`: a value may be typed in any unit of length. What it is
/// given stays exactly that, however many digits it shows, until the value is edited.
class LengthField : public UnitSpinBox {
public:
    LengthField(LengthUnit unit, double minMm, double maxMm, int mmDecimals, int inchDecimals);
    void setMm(double mm);
    double mm() const { return exact_ ? *exact_ : value() * factor_; }

private:
    double factor_;
    double shown_ = std::numeric_limits<double>::quiet_NaN();
    std::optional<double> exact_; ///< Until the value is edited.
};

/// For a field that is a LengthField.
void setMm(QDoubleSpinBox* field, double mm);
double mmOf(const QDoubleSpinBox* field);

/// The workholding's own messages give lengths in mm to three decimals: the same in `unit`.
QString inUnit(const QString& message, LengthUnit unit);

/// A length as a table shows it: in `unit`, without its name.
QString tableLength(double mm, LengthUnit unit);
/// A length [mm] as typed, a number in `unit` or with its own; nullopt when it is not one.
std::optional<double> typedLength(const QString& text, LengthUnit unit);

/// One of the lengths typed in a text with commas between them: a parallel's thickness, or a slot
/// position ("along" or "along:across").
struct LengthEntry {
    QString text;
    std::optional<std::pair<double, double>> mm; ///< The second is 0 where one is typed.

    bool operator==(const LengthEntry&) const = default;
};
LengthEntry slotEntry(double along, double across, LengthUnit unit);
bool isThickness(const LengthEntry& entry);
QString entriesText(const std::vector<LengthEntry>& entries);
/// The entries of `text`, edited from that of `before`: those before and after the edit are the
/// ones they were, with their exact lengths, and what is between is read as typed.
std::vector<LengthEntry> readEntries(const std::vector<LengthEntry>& before, const QString& text,
                                     LengthUnit unit);

/// The opening beside its slider.
QString openingText(double mm, LengthUnit unit);

} // namespace ocam::gui
