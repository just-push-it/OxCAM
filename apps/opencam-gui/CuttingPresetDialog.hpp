// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Editor for one tool's cutting presets: the list of presets beside a form with the cutting
// data in the tool's unit, and what they give for this tool (spindle speed, feed rate, removal
// rate). The spindle speed and the feed rate can be typed too; the cutting speed and the feed
// per tooth follow.

#pragma once

#include <ocam/tooling/Tool.hpp>

#include <QDialog>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace ocam::gui {

class UnitSpinBox;

namespace test {
class CuttingPresetDialogProbe;
}

class CuttingPresetDialog : public QDialog {
    Q_OBJECT
    friend class test::CuttingPresetDialogProbe;

public:
    /// Edits a copy of `tool`'s presets, showing preset `index` first (the first when out of
    /// range).
    CuttingPresetDialog(const tooling::Tool& tool, int index, QWidget* parent = nullptr);

    const std::vector<tooling::CuttingPreset>& presets() const noexcept { return tool_.presets; }

    /// Adds a preset (the tool type's typical values) and shows it.
    void addPreset();

private:
    void rebuildList();
    void select(int row);
    void load();
    /// Shows the derived values; `all` also the field that has the focus.
    void refreshResults(bool all);
    void refreshItem();
    tooling::CuttingPreset* current();
    /// Lets the fields take the current preset's formulas (issue #191), in the tool's unit.
    void showFormulas();
    /// Sets the current preset's formula of field `key` (a tooling::PresetField's), or removes
    /// it; the presets' values are computed again.
    void setFormula(const std::string& key, const std::optional<std::string>& formula);
    double lengthFactor() const;
    bool partsOff() const;    ///< The tool takes a part-off, so its presets have an end feed.
    bool leadsPerRev() const; ///< The tool turns with lead moves, set per revolution.

    tooling::Tool tool_;
    int current_ = -1;
    bool loading_ = false;
    bool turning_ = false;

    QListWidget* list_ = nullptr;
    QPushButton* duplicate_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* up_ = nullptr;
    QPushButton* down_ = nullptr;
    QWidget* form_ = nullptr;
    QFormLayout* speedForm_ = nullptr;
    QFormLayout* depthForm_ = nullptr;
    QLineEdit* name_ = nullptr;
    QComboBox* material_ = nullptr;
    std::vector<std::pair<tooling::Coolant, QCheckBox*>> coolants_; ///< DL-0116
    QLabel* coolantShown_ = nullptr;
    UnitSpinBox* surfaceSpeed_ = nullptr;
    UnitSpinBox* spindle_ = nullptr;
    UnitSpinBox* feedPerTooth_ = nullptr;
    UnitSpinBox* feedRate_ = nullptr;
    UnitSpinBox* plungeFeed_ = nullptr;
    UnitSpinBox* rampFeed_ = nullptr;
    UnitSpinBox* leadFeed_ = nullptr;
    UnitSpinBox* linkFeed_ = nullptr; ///< 3D roughing's links at depth (#331).
    UnitSpinBox* pullFeed_ = nullptr; ///< Bar pullers (DL-0091).
    UnitSpinBox* leadFeedPerRev_ = nullptr;
    QLabel* leadPerRevShare_ = nullptr;
    UnitSpinBox* partOffEndFeed_ = nullptr;
    QLabel* partOffShare_ = nullptr;
    UnitSpinBox* rampAngle_ = nullptr;
    UnitSpinBox* axialDepth_ = nullptr;
    UnitSpinBox* radialDepth_ = nullptr;
    QLabel* axialRatio_ = nullptr;
    QLabel* radialRatio_ = nullptr;
    QLabel* plungeShare_ = nullptr;
    QLabel* rampShare_ = nullptr;
    QLabel* leadShare_ = nullptr;
    QLabel* linkShare_ = nullptr;
    QLabel* removalRate_ = nullptr;
    QLabel* problems_ = nullptr;
};

} // namespace ocam::gui
