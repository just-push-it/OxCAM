// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Records a part's measured values against the inspection plan (issue #307, DL-0124): its serial,
// date and inspector, and a value for each characteristic, judged as it is typed.

#pragma once

#include <ocam/document/Project.hpp>

#include <QDialog>
#include <vector>

class QDateEdit;
class QLineEdit;
class QTableWidget;

namespace ocam::gui {

class InspectionPartDialog : public QDialog {
    Q_OBJECT

public:
    /// `part` as recorded so far (a new one: no values); the plan is `project`'s, its lengths in
    /// the project's display unit. `recorded`: a part already in the project, whose date stays as
    /// it is (none included) unless it is changed; a new one is dated today.
    InspectionPartDialog(const document::Project& project, document::InspectedPart part,
                         bool recorded, QWidget* parent = nullptr);

    /// The part as the dialog has it now.
    document::InspectedPart part() const;

private:
    /// The value typed or chosen on a row, as a MeasuredValue (no value: none).
    document::MeasuredValue rowValue(int row) const;
    /// Shows the row's pass or fail.
    void judgeRow(int row);
    /// OK: accepts unless a measurement typed is not a number.
    void acceptIfNumbers();

    document::InspectedPart part_;
    LengthUnit unit_ = LengthUnit::Millimeter;
    std::vector<document::Characteristic> plan_; ///< By number.
    QLineEdit* serial_ = nullptr;
    QDateEdit* date_ = nullptr;
    bool dateChanged_ = false; ///< The date was changed in the dialog.
    QLineEdit* inspector_ = nullptr;
    QTableWidget* table_ = nullptr;
};

} // namespace ocam::gui
