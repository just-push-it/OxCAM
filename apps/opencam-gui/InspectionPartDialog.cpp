// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InspectionPartDialog.hpp"

#include "InspectionReport.hpp"

#include <ocam/document/Inspection.hpp>

#include <QCalendarWidget>
#include <QColor>
#include <QComboBox>
#include <QDate>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QTableWidget>
#include <QVBoxLayout>
#include <optional>

namespace ocam::gui {

namespace {

using document::Characteristic;
using document::MeasuredValue;
using document::Verdict;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

enum Column { Number, Type, Nominal, Lower, Upper, Unit, Measured, Result, Columns };

/// A number typed in the user's locale or with a '.' point. Without group separators: in a
/// locale whose decimal point is ',', "1.234" is 1.234, not 1234.
std::optional<double> typedNumber(const QString& text) {
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        return std::nullopt;
    }
    bool ok = false;
    for (QLocale locale : {QLocale(), QLocale::c()}) {
        locale.setNumberOptions(locale.numberOptions() | QLocale::RejectGroupSeparator);
        const double v = locale.toDouble(t, &ok);
        if (ok) {
            return v;
        }
    }
    return std::nullopt;
}

QTableWidgetItem* fixedItem(const QString& text, bool right = false) {
    auto* item = new QTableWidgetItem(text);
    item->setFlags(Qt::ItemIsEnabled);
    if (right) {
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    return item;
}

} // namespace

InspectionPartDialog::InspectionPartDialog(const document::Project& project,
                                           document::InspectedPart part, bool recorded,
                                           QWidget* parent)
    : QDialog(parent), part_(std::move(part)), unit_(project.displayUnit) {
    setWindowTitle(recorded ? tr("Edit Part") : tr("Record Part"));
    setObjectName(QStringLiteral("inspectionPartDialog"));
    for (const Characteristic* c : document::characteristicsByNumber(project.inspection)) {
        plan_.push_back(*c);
    }

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    serial_ = new QLineEdit(qs(part_.serial));
    serial_->setObjectName(QStringLiteral("inspectionSerial"));
    form->addRow(tr("Part"), serial_);
    date_ = new QDateEdit;
    date_->setObjectName(QStringLiteral("inspectionDate"));
    date_->setCalendarPopup(true);
    date_->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));
    const QDate date = QDate::fromString(qs(part_.date), Qt::ISODate);
    // A recorded part without a date shows none (the field's lowest date, shown blank) and
    // keeps none unless a date is set; a new part is dated today.
    date_->setSpecialValueText(QStringLiteral(" "));
    if (date.isValid()) {
        date_->setDate(date);
    } else if (recorded) {
        date_->setDate(date_->minimumDate());
        const QDate today = QDate::currentDate();
        date_->calendarWidget()->setCurrentPage(today.year(), today.month());
    } else {
        date_->setDate(QDate::currentDate());
    }
    form->addRow(tr("Date"), date_);
    inspector_ = new QLineEdit(qs(part_.inspector));
    inspector_->setObjectName(QStringLiteral("inspectionInspector"));
    form->addRow(tr("Inspector"), inspector_);
    layout->addLayout(form);

    table_ = new QTableWidget(static_cast<int>(plan_.size()), Columns);
    table_->setObjectName(QStringLiteral("inspectionValues"));
    table_->setHorizontalHeaderLabels({tr("No."), tr("Type"), tr("Nominal"), tr("Lower"),
                                       tr("Upper"), tr("Unit"), tr("Measured"), tr("Result")});
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    for (int row = 0; row < static_cast<int>(plan_.size()); ++row) {
        const Characteristic& c = plan_[static_cast<std::size_t>(row)];
        const bool note = document::isNote(c.type);
        const document::ToleranceLimits limits = document::toleranceLimits(c);
        const auto text = [&](double v) {
            return qs(document::valueText(c.type, v, unit_));
        };
        table_->setItem(row, Number, fixedItem(QString::number(c.number), true));
        table_->setItem(row, Type, fixedItem(measurementTypeText(c.type)));
        table_->setItem(row, Nominal, fixedItem(note ? QString() : text(c.nominal), true));
        table_->setItem(row, Lower, fixedItem(note ? QString() : text(limits.lower), true));
        table_->setItem(row, Upper, fixedItem(note ? QString() : text(limits.upper), true));
        table_->setItem(row, Unit,
                        fixedItem(note ? QString()
                                  : document::isAngle(c.type)
                                      ? QStringLiteral("°")
                                      : qs(std::string(document::unitName(c.type, unit_)))));
        table_->setItem(row, Result, fixedItem(QString()));
        const MeasuredValue* had = document::findValue(part_, c.id);
        if (note) {
            auto* choice = new QComboBox;
            choice->setObjectName(QStringLiteral("inspectionAccepted_%1").arg(c.number));
            choice->addItem(QString());
            choice->addItem(verdictText(Verdict::Pass));
            choice->addItem(verdictText(Verdict::Fail));
            choice->setCurrentIndex(had && had->accepted ? (*had->accepted ? 1 : 2) : 0);
            connect(choice, &QComboBox::currentIndexChanged, this, [this, row] { judgeRow(row); });
            table_->setCellWidget(row, Measured, choice);
        } else {
            auto* edit = new QLineEdit(had && had->value ? text(*had->value) : QString());
            edit->setObjectName(QStringLiteral("inspectionMeasured_%1").arg(c.number));
            edit->setAlignment(Qt::AlignRight);
            connect(edit, &QLineEdit::textChanged, this, [this, row] { judgeRow(row); });
            table_->setCellWidget(row, Measured, edit);
        }
        judgeRow(row);
    }
    table_->resizeColumnsToContents();
    table_->horizontalHeader()->setSectionResizeMode(Measured, QHeaderView::Stretch);
    layout->addWidget(table_, 1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &InspectionPartDialog::acceptIfNumbers);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    resize(760, 420);
}

MeasuredValue InspectionPartDialog::rowValue(int row) const {
    const Characteristic& c = plan_[static_cast<std::size_t>(row)];
    MeasuredValue v;
    v.characteristic = c.id;
    if (auto* choice = qobject_cast<QComboBox*>(table_->cellWidget(row, Measured))) {
        if (choice->currentIndex() > 0) {
            v.accepted = choice->currentIndex() == 1;
        }
    } else if (auto* edit = qobject_cast<QLineEdit*>(table_->cellWidget(row, Measured))) {
        // A value recorded before and not edited is kept as it was, not as it is shown.
        const MeasuredValue* had = document::findValue(part_, c.id);
        if (!edit->isModified() && had && had->value) {
            v.value = had->value;
        } else if (const auto typed = typedNumber(edit->text())) {
            v.value = document::isAngle(c.type) ? *typed : toMm(*typed, unit_);
        }
    }
    return v;
}

void InspectionPartDialog::judgeRow(int row) {
    const MeasuredValue v = rowValue(row);
    const bool has = v.value || v.accepted;
    const Verdict verdict =
        document::judge(plan_[static_cast<std::size_t>(row)], has ? &v : nullptr);
    QTableWidgetItem* item = table_->item(row, Result);
    if (!item) {
        return;
    }
    item->setText(verdictText(verdict));
    item->setForeground(verdict == Verdict::Pass   ? QColor(0x1b, 0x7f, 0x2a)
                        : verdict == Verdict::Fail ? QColor(0xc0, 0x26, 0x2d)
                                                   : palette().color(QPalette::Text));
    QFont bold = item->font();
    bold.setBold(true);
    item->setFont(bold);
}

void InspectionPartDialog::acceptIfNumbers() {
    // A measurement that is not a number is not dropped: the dialog stays, at that field. An
    // empty one is no value.
    for (int row = 0; row < table_->rowCount(); ++row) {
        auto* edit = qobject_cast<QLineEdit*>(table_->cellWidget(row, Measured));
        if (edit && !edit->text().trimmed().isEmpty() && !typedNumber(edit->text())) {
            edit->setFocus();
            edit->selectAll();
            return;
        }
    }
    accept();
}

document::InspectedPart InspectionPartDialog::part() const {
    document::InspectedPart part = part_;
    part.serial = serial_->text().trimmed().toStdString();
    part.date = date_->date() == date_->minimumDate()
                    ? std::string()
                    : date_->date().toString(Qt::ISODate).toStdString();
    part.inspector = inspector_->text().trimmed().toStdString();
    // The plan's values as typed; a value for a characteristic no longer in it is not kept.
    part.values.clear();
    for (int row = 0; row < table_->rowCount(); ++row) {
        const MeasuredValue v = rowValue(row);
        if (v.value || v.accepted) {
            part.values.push_back(v);
        }
    }
    return part;
}

} // namespace ocam::gui
