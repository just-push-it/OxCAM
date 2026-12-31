// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The inspection plan's page in the Properties panel (issue #307, DL-0124): its characteristics
// (Plan) and the parts measured against it (Parts), with the PDF and CSV exports. Its own file:
// PropertyPanel.cpp is to be split by page (#304).

#include "InspectionDefaults.hpp"
#include "InspectionPartDialog.hpp"
#include "InspectionReport.hpp"
#include "PropertyPanel.hpp"
#include "Units.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Inspection.hpp>

#include <QAbstractItemView>
#include <QColor>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QToolButton>
#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace ocam::gui {

namespace {

using document::Characteristic;
using document::InspectedPart;
using document::MeasurementType;
using document::Project;
using document::ToleranceForm;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

/// A table of a few rows that takes the height of its rows (up to `most`), not the tab's.
QTableWidget* listTable(int rows, const QStringList& headers, const QString& name, int most = 10) {
    auto* table = new QTableWidget(rows, static_cast<int>(headers.size()));
    table->setObjectName(name);
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setStretchLastSection(true);
    table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    const int shown = std::clamp(rows, 3, most);
    table->setFixedHeight(table->horizontalHeader()->sizeHint().height() +
                          shown * table->verticalHeader()->defaultSectionSize() +
                          2 * table->frameWidth());
    return table;
}

QTableWidgetItem* rowItem(const QString& text, bool right = false) {
    auto* item = new QTableWidgetItem(text);
    if (right) {
        item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    }
    return item;
}

/// A row of buttons across a form, of one width (compactPage lets buttons take the width they
/// are given).
QWidget* buttonRow(const std::vector<QPushButton*>& buttons) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    for (QPushButton* b : buttons) {
        layout->addWidget(b, 1);
    }
    return row;
}

/// A picked feature as the editor keeps it: the face, edge or vertex alone.
document::ShapeRef plainFeature(document::ShapeRef ref) {
    ref.side = document::GeometrySide::Default;
    ref.contour = 0;
    ref.reverse = false;
    ref.extendStart = 0.0;
    ref.extendEnd = 0.0;
    return ref;
}

} // namespace

void PropertyPanel::setDimensions(const std::vector<view::Dimension>& dimensions) {
    if (dimensions == dimensions_) {
        return;
    }
    dimensions_ = dimensions;
    emit dimensionsShown(isVisible() ? dimensions : std::vector<view::Dimension>{});
}

void PropertyPanel::pickInspectionFeature(const Uuid& id, std::size_t at) {
    withPick(QStringLiteral("inspectionFeature%1").arg(at + 1), std::nullopt, QString(),
             [this, id, at](const document::ShapeRef& ref) {
                 bool more = false;
                 commit("Pick feature", [&](Project& pr) {
                     for (Characteristic& c : pr.inspection.characteristics) {
                         if (c.id != id || at > c.features.size()) {
                             continue;
                         }
                         if (at < c.features.size()) {
                             c.features[at] = plainFeature(ref);
                         } else {
                             c.features.push_back(plainFeature(ref));
                         }
                         // The nominal is the model's, where it gives one.
                         if (const auto nominal =
                                 document::modelNominal(*doc_, c.type, c.features)) {
                             c.nominal = *nominal;
                         }
                         more = at + 1 < static_cast<std::size_t>(document::maxFeatures(c.type));
                     }
                     document::dropUnfitValues(pr.inspection, id);
                 });
                 if (more) {
                     pickInspectionFeature(id, at + 1); // the next feature, from the same Pick
                 }
             });
}

void PropertyPanel::buildInspection() {
    const Project& p = doc_->project();
    const document::Inspection& inspection = p.inspection;
    newForm(tr("Inspection"));
    addTabs(QStringLiteral("inspection"));

    // -- Plan: the characteristics, and the fields of the one selected.
    QFormLayout* plan = addTab(QStringLiteral("inspectionPlan"), tr("Plan"), QString());
    const std::vector<const Characteristic*> byNumber =
        document::characteristicsByNumber(inspection);
    if (inspectionRow_ && !inspection.findCharacteristic(*inspectionRow_)) {
        inspectionRow_.reset();
    }
    auto* table = listTable(static_cast<int>(byNumber.size()),
                            {tr("No."), tr("Type"), tr("Nominal"), tr("Tolerance"), tr("Method")},
                            QStringLiteral("inspectionPlanTable"));
    for (int row = 0; row < static_cast<int>(byNumber.size()); ++row) {
        const Characteristic& c = *byNumber[static_cast<std::size_t>(row)];
        const bool note = document::isNote(c.type);
        table->setItem(row, 0, rowItem(QString::number(c.number), true));
        table->setItem(row, 1, rowItem(measurementTypeText(c.type)));
        table->setItem(
            row, 2,
            rowItem(note ? QString() : qs(document::valueText(c.type, c.nominal, unit_)), true));
        table->setItem(row, 3,
                       rowItem(note ? QString() : qs(document::toleranceText(c, unit_)), true));
        table->setItem(row, 4, rowItem(qs(c.method)));
        if (inspectionRow_ == c.id) {
            table->selectRow(row);
        }
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setStretchLastSection(true);
    std::vector<Uuid> rowIds;
    for (const Characteristic* c : byNumber) {
        rowIds.push_back(c->id);
    }
    connect(table, &QTableWidget::currentCellChanged, this, [this, rowIds](int row) {
        if (row < 0 || row >= static_cast<int>(rowIds.size()) ||
            inspectionRow_ == rowIds[static_cast<std::size_t>(row)]) {
            return;
        }
        // A feature pick waiting is for the characteristic shown: it does not go to another.
        cancelPick();
        inspectionRow_ = rowIds[static_cast<std::size_t>(row)];
        newCharacteristic_.reset();
        refreshLater();
    });
    plan->addRow(table);

    auto* add = new QPushButton(tr("Add"));
    add->setObjectName(QStringLiteral("inspectionAdd"));
    connect(add, &QPushButton::clicked, this, [this] {
        cancelPick();
        Characteristic c;
        c.number = document::nextCharacteristicNumber(doc_->project().inspection);
        c.tolerance = startingTolerance(c.type);
        inspectionRow_ = c.id;
        newCharacteristic_ = NewCharacteristic{c.id, {{c.type, c.tolerance}}};
        commit("Add characteristic",
               [&](Project& pr) { pr.inspection.characteristics.push_back(c); });
    });
    add->setEnabled(document::nextCharacteristicNumber(inspection) <=
                    document::mostCharacteristicNumber());
    auto* remove = new QPushButton(tr("Delete"));
    remove->setObjectName(QStringLiteral("inspectionDelete"));
    remove->setEnabled(inspectionRow_.has_value());
    connect(remove, &QPushButton::clicked, this, [this] {
        if (!inspectionRow_) {
            return;
        }
        const Uuid id = *inspectionRow_;
        cancelPick();
        inspectionRow_.reset();
        // Its values go with it, as characteristic.remove takes them.
        commit("Delete characteristic", [&](Project& pr) {
            std::erase_if(pr.inspection.characteristics,
                          [&](const Characteristic& c) { return c.id == id; });
            for (InspectedPart& part : pr.inspection.parts) {
                std::erase_if(part.values, [&](const document::MeasuredValue& v) {
                    return v.characteristic == id;
                });
            }
        });
    });
    plan->addRow(buttonRow({add, remove}));

    if (const Characteristic* shown =
            inspectionRow_ ? inspection.findCharacteristic(*inspectionRow_) : nullptr) {
        const Characteristic c = *shown;
        const Uuid id = c.id;
        // Its features highlighted, and it drawn as a dimension with its nominal, while shown.
        setChipHighlight(c.features);
        if (const auto geometry = document::measurementDimension(*doc_, c)) {
            // OCCT puts the diameter's Ø, the radius's R and the angle's ° to it.
            setDimensions({{*geometry, document::valueText(c.type, c.nominal, unit_)}});
        }
        // One change of the characteristic, as one undo step. The parts' values its type no
        // longer takes go in the same step, as characteristic.set drops them.
        const auto edit = [this, id](const std::string& label,
                                     const std::function<void(Characteristic&)>& change) {
            commit(label, [&](Project& pr) {
                for (Characteristic& each : pr.inspection.characteristics) {
                    if (each.id == id) {
                        change(each);
                    }
                }
                document::dropUnfitValues(pr.inspection, id);
            });
        };
        // The features or the type changed: the nominal is the model's, where it gives one.
        const auto fromModel = [this](Characteristic& changed) {
            if (const auto nominal =
                    document::modelNominal(*doc_, changed.type, changed.features)) {
                changed.nominal = *nominal;
            }
        };

        auto* number = new QSpinBox;
        number->setObjectName(QStringLiteral("inspectionNumber"));
        number->setRange(1, document::mostCharacteristicNumber());
        number->setValue(c.number);
        number->setKeyboardTracking(false);
        connect(number, &QSpinBox::valueChanged, this, [this, id](int value) {
            // A number another characteristic has: the two swap theirs.
            commit("Renumber characteristic", [&](Project& pr) {
                int was = 0;
                for (const Characteristic& each : pr.inspection.characteristics) {
                    if (each.id == id) {
                        was = each.number;
                    }
                }
                for (Characteristic& each : pr.inspection.characteristics) {
                    if (each.id == id) {
                        each.number = value;
                    } else if (each.number == value) {
                        each.number = was;
                    }
                }
            });
        });
        plan->addRow(tr("No."), number);

        auto* type = new QComboBox;
        type->setObjectName(QStringLiteral("inspectionType"));
        for (MeasurementType t : document::measurementTypes()) {
            type->addItem(measurementTypeText(t), static_cast<int>(t));
            if (t == c.type) {
                type->setCurrentIndex(type->count() - 1);
            }
        }
        connect(type, &QComboBox::activated, this, [this, id, edit, fromModel, type](int index) {
            const auto t = static_cast<MeasurementType>(type->itemData(index).toInt());
            cancelPick(); // the type may take fewer features than the one waiting
            // A new one whose tolerance is still the one it started with takes the type's.
            std::optional<document::CharacteristicTolerance> startsWith;
            const Characteristic* now = doc_->project().inspection.findCharacteristic(id);
            if (now && now->type != t && newCharacteristic_ && newCharacteristic_->id == id) {
                auto& started = newCharacteristic_->started;
                const auto was = started.find(now->type);
                if (was != started.end() && was->second == now->tolerance) {
                    startsWith = startingTolerance(t);
                    started[t] = *startsWith;
                }
            }
            edit("Edit characteristic", [&](Characteristic& changed) {
                changed.type = t;
                const auto most = static_cast<std::size_t>(document::maxFeatures(t));
                if (changed.features.size() > most) {
                    changed.features.resize(most);
                }
                fromModel(changed);
                if (startsWith) {
                    changed.tolerance = *startsWith;
                }
            });
        });
        plan->addRow(tr("Type"), type);

        // A pick button for each feature the type takes, and one to take it off.
        for (int i = 0; i < document::maxFeatures(c.type); ++i) {
            const auto at = static_cast<std::size_t>(i);
            const QString pickId = QStringLiteral("inspectionFeature%1").arg(i + 1);
            const bool has = at < c.features.size();
            auto* pick = pickButton(pickId, has ? featureText(p, c.features[at]) : tr("Pick"));
            pick->setObjectName(pickId);
            pick->setEnabled(at <= c.features.size()); // the second after the first
            connect(pick, &QPushButton::clicked, this,
                    [this, id, at] { pickInspectionFeature(id, at); });
            auto* clear = new QToolButton;
            clear->setObjectName(pickId + QStringLiteral("Clear"));
            clear->setText(QStringLiteral("✕"));
            clear->setAutoRaise(true);
            clear->setAccessibleName(tr("Remove"));
            clear->setVisible(has);
            connect(clear, &QToolButton::clicked, this, [this, edit, fromModel, at] {
                cancelPick(); // a pending pick would land in a slot that moved
                edit("Remove feature", [&](Characteristic& changed) {
                    if (at < changed.features.size()) {
                        changed.features.erase(changed.features.begin() +
                                               static_cast<std::ptrdiff_t>(at));
                        fromModel(changed);
                    }
                });
            });
            auto* row = new QWidget;
            auto* layout = new QHBoxLayout(row);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->addWidget(pick, 1);
            layout->addWidget(clear);
            plan->addRow(i == 0 ? tr("Feature") : tr("Feature 2"), row);
        }

        if (!document::isNote(c.type)) {
            // A value of the characteristic: a length in the project's unit, or an angle.
            // `wide`: a tolerance's value, which may lie past the nominal's range (a limit of
            // 370 degrees about a nominal of 350).
            const auto valueBox = [this, &c](const QString& name, double v, double lowest,
                                             bool wide = false) {
                const double most =
                    document::isAngle(c.type) ? (wide ? 1e5 : 360.0) : (wide ? 1e7 : 100000.0);
                // A value stored past that range (a limit converted from another form, one an
                // agent gave) is shown as it is, never clamped.
                const double low = std::min(lowest < 0 ? -most : 0.0, v);
                const double high = std::max(most, v);
                UnitSpinBox* box = nullptr;
                if (document::isAngle(c.type)) {
                    box = new UnitSpinBox(Quantity::Angle, degreeText());
                    box->setDecimals(4);
                    box->setRange(low, high);
                    box->setValue(v);
                } else {
                    box = new LengthSpinBox(v, unit_, low, high);
                }
                box->setObjectName(name);
                box->setKeyboardTracking(false);
                return box;
            };
            // The value of a box in mm (or degrees).
            const auto read = [](UnitSpinBox* box) {
                if (auto* length = qobject_cast<LengthSpinBox*>(box)) {
                    return length->mm();
                }
                return box->value();
            };
            auto* nominal = valueBox(QStringLiteral("inspectionNominal"), c.nominal, -1);
            connect(nominal, &QDoubleSpinBox::valueChanged, this, [edit, nominal, read] {
                const double v = read(nominal);
                edit("Edit nominal", [&](Characteristic& changed) { changed.nominal = v; });
            });
            plan->addRow(tr("Nominal"), nominal);

            auto* form = new QComboBox;
            form->setObjectName(QStringLiteral("inspectionToleranceForm"));
            for (ToleranceForm f :
                 {ToleranceForm::Symmetric, ToleranceForm::Deviations, ToleranceForm::Limits}) {
                form->addItem(toleranceFormText(f), static_cast<int>(f));
                if (f == c.tolerance.form) {
                    form->setCurrentIndex(form->count() - 1);
                }
                // A form that cannot give the same zone (a ± of a zone off the nominal) is
                // not offered: changing the form never changes which values pass.
                if (f != c.tolerance.form && !document::toleranceInForm(c, f)) {
                    if (auto* model = qobject_cast<QStandardItemModel*>(form->model())) {
                        model->item(form->count() - 1)->setEnabled(false);
                    }
                }
            }
            connect(form, &QComboBox::activated, this, [this, edit, form](int index) {
                newCharacteristic_.reset();
                const auto f = static_cast<ToleranceForm>(form->itemData(index).toInt());
                edit("Edit tolerance", [&](Characteristic& changed) {
                    if (const auto same = document::toleranceInForm(changed, f)) {
                        changed.tolerance = *same; // the same zone
                    }
                });
            });
            plan->addRow(tr("Tolerance"), form);
            const auto toleranceRow = [&](const QString& label, const QString& name, double v,
                                          double lowest,
                                          std::function<void(Characteristic&, double)> set) {
                auto* box = valueBox(name, v, lowest, true);
                connect(box, &QDoubleSpinBox::valueChanged, this, [this, edit, box, read, set] {
                    newCharacteristic_.reset();
                    const double typed = read(box);
                    edit("Edit tolerance", [&](Characteristic& changed) { set(changed, typed); });
                });
                plan->addRow(label, box);
            };
            if (c.tolerance.form == ToleranceForm::Symmetric) {
                toleranceRow(QStringLiteral("±"), QStringLiteral("inspectionPlus"),
                             c.tolerance.plus, 0,
                             [](Characteristic& changed, double v) { changed.tolerance.plus = v; });
            } else {
                // Upper first, as on a drawing; deviations and limits may be either sign.
                const double lowest = -1;
                toleranceRow(tr("Upper"), QStringLiteral("inspectionUpper"), c.tolerance.upper,
                             lowest, [](Characteristic& changed, double v) {
                                 changed.tolerance.upper = v;
                                 changed.tolerance.lower = std::min(changed.tolerance.lower, v);
                             });
                toleranceRow(tr("Lower"), QStringLiteral("inspectionLower"), c.tolerance.lower,
                             lowest, [](Characteristic& changed, double v) {
                                 changed.tolerance.lower = v;
                                 changed.tolerance.upper = std::max(changed.tolerance.upper, v);
                             });
            }
        }

        auto* method = new QLineEdit(qs(c.method));
        method->setObjectName(QStringLiteral("inspectionMethod"));
        connect(method, &QLineEdit::editingFinished, this, [edit, method] {
            const std::string text = method->text().toStdString();
            edit("Edit method", [&](Characteristic& changed) { changed.method = text; });
        });
        plan->addRow(tr("Method"), method);
    }

    // -- Parts: those recorded, recorded and edited in a dialog, and the exports.
    QFormLayout* parts = addTab(QStringLiteral("inspectionParts"), tr("Parts"), QString());
    auto* partTable = listTable(static_cast<int>(inspection.parts.size()),
                                {tr("Part"), tr("Date"), tr("Inspector"), tr("Result")},
                                QStringLiteral("inspectionPartsTable"));
    std::vector<Uuid> partIds;
    for (int row = 0; row < static_cast<int>(inspection.parts.size()); ++row) {
        const InspectedPart& part = inspection.parts[static_cast<std::size_t>(row)];
        partIds.push_back(part.id);
        partTable->setItem(row, 0, rowItem(qs(part.serial)));
        partTable->setItem(row, 1, rowItem(qs(part.date)));
        partTable->setItem(row, 2, rowItem(qs(part.inspector)));
        const document::Verdict verdict = document::judgePart(inspection, part);
        auto* result = rowItem(verdictText(verdict));
        if (verdict != document::Verdict::None) {
            result->setForeground(verdict == document::Verdict::Pass ? QColor(0x1b, 0x7f, 0x2a)
                                                                     : QColor(0xc0, 0x26, 0x2d));
            QFont bold = result->font();
            bold.setBold(true);
            result->setFont(bold);
        }
        partTable->setItem(row, 3, result);
        if (inspectionPart_ == part.id) {
            partTable->selectRow(row);
        }
    }
    partTable->resizeColumnsToContents();
    partTable->horizontalHeader()->setStretchLastSection(true);
    connect(partTable, &QTableWidget::currentCellChanged, this, [this, partIds](int row) {
        if (row >= 0 && row < static_cast<int>(partIds.size())) {
            inspectionPart_ = partIds[static_cast<std::size_t>(row)];
        }
    });
    // Records a part, or edits one recorded: one undo step.
    const auto openPart = [this](const std::optional<Uuid>& partId) {
        const Project& now = doc_->project();
        InspectedPart part;
        if (partId) {
            const auto it =
                std::find_if(now.inspection.parts.begin(), now.inspection.parts.end(),
                             [&](const InspectedPart& each) { return each.id == *partId; });
            if (it == now.inspection.parts.end()) {
                return;
            }
            part = *it;
        } else if (!now.inspection.parts.empty()) {
            part.inspector = now.inspection.parts.back().inspector; // the last one's
        }
        InspectionPartDialog dialog(now, part, partId.has_value(), this);
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
        const InspectedPart recorded = dialog.part();
        inspectionPart_ = recorded.id;
        commit(partId ? "Edit part" : "Record part", [&](Project& pr) {
            auto& list = pr.inspection.parts;
            const auto it = std::find_if(list.begin(), list.end(), [&](const InspectedPart& each) {
                return each.id == recorded.id;
            });
            if (it != list.end()) {
                *it = recorded;
            } else {
                list.push_back(recorded);
            }
        });
    };
    connect(partTable, &QTableWidget::cellDoubleClicked, this, [openPart, partIds](int row) {
        if (row >= 0 && row < static_cast<int>(partIds.size())) {
            openPart(partIds[static_cast<std::size_t>(row)]);
        }
    });
    parts->addRow(partTable);
    auto* record = new QPushButton(tr("Record Part…"));
    record->setObjectName(QStringLiteral("inspectionRecord"));
    record->setEnabled(!inspection.characteristics.empty());
    connect(record, &QPushButton::clicked, this, [openPart] { openPart(std::nullopt); });
    auto* editPart = new QPushButton(tr("Edit…"));
    editPart->setObjectName(QStringLiteral("inspectionEditPart"));
    auto* deletePart = new QPushButton(tr("Delete"));
    deletePart->setObjectName(QStringLiteral("inspectionDeletePart"));
    const bool partShown =
        inspectionPart_ && std::any_of(partIds.begin(), partIds.end(),
                                       [&](const Uuid& each) { return each == *inspectionPart_; });
    editPart->setEnabled(partShown);
    deletePart->setEnabled(partShown);
    connect(partTable, &QTableWidget::currentCellChanged, editPart,
            [editPart, deletePart](int row) {
                editPart->setEnabled(row >= 0);
                deletePart->setEnabled(row >= 0);
            });
    connect(editPart, &QPushButton::clicked, this, [this, openPart] {
        if (inspectionPart_) {
            openPart(*inspectionPart_);
        }
    });
    connect(deletePart, &QPushButton::clicked, this, [this] {
        if (!inspectionPart_) {
            return;
        }
        const Uuid id = *inspectionPart_;
        inspectionPart_.reset();
        commit("Delete part", [&](Project& pr) {
            std::erase_if(pr.inspection.parts,
                          [&](const InspectedPart& each) { return each.id == id; });
        });
    });
    parts->addRow(buttonRow({record, editPart, deletePart}));

    auto* pdf = new QPushButton(tr("Export PDF…"));
    pdf->setObjectName(QStringLiteral("inspectionExportPdf"));
    connect(pdf, &QPushButton::clicked, this,
            [this] { exportInspectionPdf(this, doc_->project()); });
    auto* csv = new QPushButton(tr("Export CSV…"));
    csv->setObjectName(QStringLiteral("inspectionExportCsv"));
    csv->setEnabled(!inspection.parts.empty());
    connect(csv, &QPushButton::clicked, this,
            [this] { exportInspectionCsv(this, doc_->project()); });
    parts->addRow(buttonRow({pdf, csv}));
    (void)finishTabs();
}

} // namespace ocam::gui
