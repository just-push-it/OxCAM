// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostOptionsForm.hpp"

#include "PostChoices.hpp"

#include <ocam/foundation/Error.hpp>

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <algorithm>
#include <cmath>

namespace ocam::gui {

PostOptionsForm::PostOptionsForm(QWidget* parent) : QWidget(parent) {
    form_ = new QFormLayout(this);
    form_->setContentsMargins(0, 0, 0, 0);
}

void PostOptionsForm::show(const post::PostScript* post, const std::vector<Layer>& layers,
                           std::optional<double> maxFeed) {
    while (form_->rowCount() > 0) {
        form_->removeRow(0);
    }
    sources_.clear();
    values_ = Json::object();
    operationOptions_ = false;
    if (!post) {
        return;
    }
    if (maxFeed) {
        // To the decimals its field shows (4), so that the field at the max feed is not above it.
        constexpr double kDecimals = 1e4;
        maxFeed = std::floor(*maxFeed * kDecimals + 0.01) / kDecimals;
    }
    // A value the post would refuse (another type, out of range, an option it no longer has) is
    // not used.
    auto usable = [&](const Json& values, const std::string& id) {
        if (!values.is_object() || !values.contains(id)) {
            return false;
        }
        try {
            (void)post->optionValues(Json{{id, values.at(id)}});
            return true;
        } catch (const Error&) {
            return false;
        }
    };
    for (const post::PostOption& option : post->options()) {
        if (option.scope != post::PostOption::Scope::Program) {
            operationOptions_ = true;
            continue;
        }
        const std::string id = option.id;
        QString source = tr("post default");
        QString tip = tr("The post's own default");
        values_[id] = option.defaultValue;
        const bool limited = option.limitedByMaxFeed && maxFeed;
        bool setBack = false; // a saved value was above the machine's max feed
        if (limited) {
            values_[id] = std::min(option.defaultValue.get<double>(), *maxFeed);
        }
        for (const Layer& layer : layers) {
            if (usable(layer.values, id)) {
                values_[id] = layer.values.at(id);
                if (limited && values_[id].get<double>() > *maxFeed) {
                    values_[id] = *maxFeed;
                    setBack = true;
                }
                source = layer.name;
                tip = layer.tip;
                break;
            }
        }
        auto* row = new QWidget;
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        QWidget* editor = postOptionEditor(option, values_[id], [this, id](const Json& v) {
            values_[id] = v;
            setSource(id, tr("changed"), tr("Changed here, not saved yet"));
            emit changed();
        });
        rowLayout->addWidget(editor, 1);
        auto* label = new QLabel;
        label->setStyleSheet(QStringLiteral("color: gray;"));
        label->setMinimumWidth(90);
        rowLayout->addWidget(label);
        sources_[id] = label;
        form_->addRow(QString::fromStdString(option.label), row);
        if (auto* spin = qobject_cast<QDoubleSpinBox*>(editor); spin && limited) {
            limitToMaxFeed(spin, *maxFeed, setBack);
        }
        setSource(id, source, tip);
    }
    if (form_->rowCount() == 0) {
        form_->addRow(new QLabel(tr("This post has no program options.")));
    }
}

void PostOptionsForm::limitToMaxFeed(QDoubleSpinBox* spin, double maxFeed, bool setBack) {
    auto* why = new QLabel(tr("Set back to the machine's max feed, %1 mm/min")
                               .arg(QLocale().toString(maxFeed, 'g', 10)));
    why->setObjectName(QStringLiteral("postOptionSetBack"));
    why->setWordWrap(true);
    why->setStyleSheet(QStringLiteral("color: #c0392b;"));
    form_->addRow(QString(), why);
    form_->setRowVisible(why, setBack);
    // As it is typed, so that it is seen before a button is pressed.
    connect(spin, &QDoubleSpinBox::valueChanged, why, [this, spin, why, maxFeed](double value) {
        const bool above = value > maxFeed;
        if (above) {
            const QSignalBlocker block(spin); // its own change does not take the line away
            spin->setValue(maxFeed);
        }
        if (form_->isRowVisible(why) != above) {
            form_->setRowVisible(why, above);
            emit heightChanged();
        }
    });
}

void PostOptionsForm::wrapLongRows() {
    form_->setRowWrapPolicy(QFormLayout::WrapLongRows);
}

void PostOptionsForm::markAll(const Layer& layer) {
    for (const auto& [id, label] : sources_) {
        label->setText(layer.name);
        label->setToolTip(layer.tip);
    }
}

void PostOptionsForm::setSource(const std::string& id, const QString& name, const QString& tip) {
    if (const auto it = sources_.find(id); it != sources_.end()) {
        it->second->setText(name);
        it->second->setToolTip(tip);
    }
}

} // namespace ocam::gui
