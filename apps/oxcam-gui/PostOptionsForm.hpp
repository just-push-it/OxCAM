// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The program options of a post as editors, each with where its value comes from (the setup,
// the machine, the user's defaults, the post). Used by the Post Process dialog and the machine
// library.

#pragma once

#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>

#include <QString>
#include <QWidget>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QDoubleSpinBox;
class QFormLayout;
class QLabel;

namespace ocam::gui {

class PostOptionsForm : public QWidget {
    Q_OBJECT

public:
    /// A source of values ({id: value}) and how the form names it ("this setup").
    struct Layer {
        QString name;
        QString tip;
        Json values;
    };

    explicit PostOptionsForm(QWidget* parent = nullptr);

    /// Shows the program options of `post` (none: empty), each with its value from the first
    /// layer that has one the post takes, else the post's default. An option the machine's max
    /// feed limits is no more than `maxFeed` [mm/min], when given: a value above it is set back to
    /// it, and a line under the field says so.
    void show(const post::PostScript* post, const std::vector<Layer>& layers,
              std::optional<double> maxFeed = std::nullopt);

    /// The values shown, every program option ({id: value}).
    const Json& values() const { return values_; }

    /// Marks every value as coming from `layer` (after the values were saved there).
    void markAll(const Layer& layer);

    /// Puts the editor under its label when the label is too long for both on one line.
    void wrapLongRows();

    /// Whether the post shown has per-operation options too.
    bool hasOperationOptions() const { return operationOptions_; }

signals:
    void changed();
    /// A line came or went, so the form is of another height.
    void heightChanged();

private:
    void setSource(const std::string& id, const QString& name, const QString& tip);
    /// Keeps `spin` at or below `maxFeed` as it is edited, with the line under it that says so;
    /// `setBack`: it was above, and is said from the start.
    void limitToMaxFeed(QDoubleSpinBox* spin, double maxFeed, bool setBack);

    QFormLayout* form_ = nullptr;
    Json values_ = Json::object();
    std::map<std::string, QLabel*> sources_;
    bool operationOptions_ = false;
};

} // namespace ocam::gui
