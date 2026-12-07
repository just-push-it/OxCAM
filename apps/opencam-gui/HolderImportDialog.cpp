// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "HolderImportDialog.hpp"

#include "ToolProfileView.hpp"
#include "Units.hpp"

#include <ocam/foundation/Error.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace ocam::gui {

HolderImportDialog::HolderImportDialog(cad::Model model, const QString& name, QWidget* parent)
    : QDialog(parent), model_(std::move(model)), name_(name) {
    setWindowTitle(tr("Import holder - %1").arg(name));
    resize(620, 520);
    auto* root = new QHBoxLayout(this);
    auto* left = new QVBoxLayout;
    root->addLayout(left, 1);
    auto* form = new QFormLayout;
    left->addLayout(form);

    axis_ = new QComboBox;
    axis_->addItem(tr("Automatic"), static_cast<int>(cad::RevolveAxis::Auto));
    axis_->addItem(tr("Model X"), static_cast<int>(cad::RevolveAxis::X));
    axis_->addItem(tr("Model Y"), static_cast<int>(cad::RevolveAxis::Y));
    axis_->addItem(tr("Model Z"), static_cast<int>(cad::RevolveAxis::Z));
    axis_->setToolTip(tr("The model axis the holder turns about"));
    form->addRow(tr("Axis"), axis_);

    toolEnd_ = new QComboBox;
    toolEnd_->addItem(tr("Automatic"), static_cast<int>(cad::ToolEnd::Auto));
    toolEnd_->addItem(tr("Low end"), static_cast<int>(cad::ToolEnd::Low));
    toolEnd_->addItem(tr("High end"), static_cast<int>(cad::ToolEnd::High));
    toolEnd_->setToolTip(tr("The end of the model along the axis that the tool comes out of. "
                            "Automatic takes the end farther from the flange."));
    form->addRow(tr("Tool end"), toolEnd_);

    unit_ = new QComboBox;
    unit_->setObjectName(QStringLiteral("holderImportUnit"));
    unit_->addItem(tr("Millimetres"));
    unit_->addItem(tr("Inches"));
    unit_->setCurrentIndex(preferredUnit() == LengthUnit::Inch ? 1 : 0);
    unit_->setToolTip(tr("The unit the holder's dimensions are shown and entered in"));
    form->addRow(tr("Units"), unit_);

    length_ = new LengthSpinBox(0.0, unit(), 0.0, 10000.0);
    length_->setToolTip(tr("From the tool end to the gauge line (the spindle face): the taper "
                           "above it sits in the spindle"));
    auto* lengthRow = new QHBoxLayout;
    lengthRow->addWidget(length_, 1);
    auto* suggested = new QPushButton(tr("Top of flange"));
    suggested->setToolTip(tr("The usual gauge line: where the widest part ends"));
    auto* whole = new QPushButton(tr("Whole model"));
    lengthRow->addWidget(suggested);
    lengthRow->addWidget(whole);
    form->addRow(tr("Gauge length"), lengthRow);
    keepTaper_ = new QCheckBox(tr("Keep the taper above the gauge line"));
    keepTaper_->setObjectName(QStringLiteral("holderImportKeepTaper"));
    keepTaper_->setToolTip(tr("Keep the whole model's outline, the part in the spindle drawn "
                              "lighter and never checked for collisions; otherwise the outline "
                              "stops at the gauge line"));
    form->addRow(QString(), keepTaper_);

    info_ = new QLabel;
    info_->setWordWrap(true);
    left->addWidget(info_);
    left->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    left->addWidget(buttons);

    preview_ = new ToolProfileView;
    root->addWidget(preview_, 1);

    connect(axis_, &QComboBox::currentIndexChanged, this, [this] { recompute(false); });
    connect(toolEnd_, &QComboBox::currentIndexChanged, this, [this] { recompute(false); });
    connect(unit_, &QComboBox::currentIndexChanged, this, [this] {
        length_->setUnit(unit());
        recompute(true);
    });
    connect(length_, &LengthSpinBox::mmChanged, this, [this] {
        if (!loading_) {
            recompute(true);
        }
    });
    connect(keepTaper_, &QCheckBox::toggled, this, [this] { recompute(true); });
    connect(suggested, &QPushButton::clicked, this, [this] { recompute(false); });
    connect(whole, &QPushButton::clicked, this, [this] {
        const QSignalBlocker block(length_);
        length_->setMm(outline_.fullLength);
        recompute(true);
    });
    recompute(false);
}

void HolderImportDialog::recompute(bool keepLength) {
    cad::HolderOutlineOptions options;
    options.axis = static_cast<cad::RevolveAxis>(axis_->currentData().toInt());
    options.toolEnd = static_cast<cad::ToolEnd>(toolEnd_->currentData().toInt());
    options.length = keepLength ? length_->mm() : 0.0;
    options.keepAbove = keepTaper_->isChecked();
    try {
        outline_ = cad::holderOutline(model_, options);
    } catch (const Error& e) {
        info_->setText(QString::fromUtf8(e.what()));
        return;
    }
    if (!keepLength) {
        loading_ = true;
        length_->setMm(outline_.length);
        loading_ = false;
    }
    const LengthUnit unit = this->unit();
    const char* axisName = outline_.axis == cad::RevolveAxis::X   ? "X"
                           : outline_.axis == cad::RevolveAxis::Y ? "Y"
                                                                  : "Z";
    const tooling::Holder h = holder();
    QString text =
        tr("The model is %1 long along its %2 axis; the tool comes out of its %3 end. The "
           "outline is %4 long (the top of the flange is at %5), up to Ø%6.")
            .arg(formatLength(outline_.fullLength, unit), QLatin1String(axisName),
                 outline_.toolEnd == cad::ToolEnd::Low ? tr("low") : tr("high"),
                 formatLength(h.length(), unit), formatLength(outline_.suggestedLength, unit),
                 formatLength(2.0 * h.maxRadius(), unit));
    if (h.gaugeLine) {
        text += QLatin1Char(' ') + tr("The gauge line is at %1; the outline above it sits in "
                                      "the spindle.")
                                       .arg(formatLength(*h.gaugeLine, unit));
    }
    if (outline_.asymmetry > 0.02) {
        text += QStringLiteral("<br><span style=\"color:#c0392b\">") +
                tr("The model is not round about this axis (its sides differ by %1%): choose "
                   "another axis.")
                    .arg(100.0 * outline_.asymmetry, 0, 'f', 0) +
                QStringLiteral("</span>");
    }
    info_->setText(text);
    preview_->setHolder(h);
}

LengthUnit HolderImportDialog::unit() const {
    return unit_->currentIndex() == 1 ? LengthUnit::Inch : LengthUnit::Millimeter;
}

tooling::Holder HolderImportDialog::holder() const {
    tooling::Holder h;
    h.unit = unit();
    h.name = name_.toStdString();
    h.comment = "Imported from " + name_.toStdString();
    h.profile = outline_.profile;
    // With the taper kept the outline runs on above the gauge line.
    if (keepTaper_->isChecked() && outline_.length < h.length() - 1e-9) {
        h.gaugeLine = outline_.length;
    }
    return h;
}

} // namespace ocam::gui
