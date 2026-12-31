// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Properties panel's operation page: its preset overrides, post options and toolpath
// issues.

#include "ComboLists.hpp"
#include "FoldSection.hpp"
#include "LatheFittingsDialog.hpp"
#include "MachineLibrary.hpp"
#include "OperationGroups.hpp"
#include "ParamEditors.hpp"
#include "PostChoices.hpp"
#include "PostLibrary.hpp"
#include "PropertyPanel.hpp"
#include "PropertyPanelInternal.hpp"
#include "ToolLibraries.hpp"
#include "ToolTips.hpp"
#include "Translations.hpp"
#include "Units.hpp"
#include "ViewColors.hpp"
#include "WorkholdingLibrary.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/FixtureHits.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/LatheMachine.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Units.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Probing.hpp>
#include <ocam/strategies/Strategies.hpp>
#include <ocam/strategies/Turning.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace ocam::gui {

namespace {

/// Shows a list's current entry in full under the list while the list shows it cut short (a
/// long machine or tool name in a narrow dock), and nothing while it fits.
class FullNameBelow final : public QObject {
public:
    FullNameBelow(QComboBox* combo, QLabel* below) : QObject(combo), combo_(combo), below_(below) {
        combo->installEventFilter(this);
        connect(combo, &QComboBox::currentTextChanged, this, [this] { update(); });
        update();
    }
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == combo_ &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Show)) {
            // Once the row is laid out: showing the name changes the page's height.
            QMetaObject::invokeMethod(this, [this] { update(); }, Qt::QueuedConnection);
        }
        return false;
    }

private:
    void update() {
        const bool cut = comboElided(combo_);
        if (cut) {
            below_->setText(combo_->currentText());
        }
        below_->setVisible(cut);
    }
    QComboBox* combo_;
    QLabel* below_;
};

/// `combo` as a row's field, with `button` to its right, and its current entry in full under it
/// while it is cut short.
QWidget* withFullName(QComboBox* combo, QToolButton* button) {
    auto* holder = new QWidget;
    holder->setProperty("rowInput", QVariant::fromValue<QWidget*>(combo)); // see compactPage
    auto* layout = new QVBoxLayout(holder);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    auto* line = fieldRow();
    line->addWidget(combo, 1);
    line->addWidget(button);
    layout->addLayout(line);
    QLabel* below = mutedCaption(QString());
    below->setObjectName(combo->objectName() + QStringLiteral("FullName"));
    below->setTextFormat(Qt::PlainText);
    below->setWordWrap(true);
    below->hide();
    layout->addWidget(below);
    new FullNameBelow(combo, below);
    return holder;
}

/// The formula fields of the operation (document::operationFormulaFields) that set an override:
/// those of one value share it (the cutting speed and the spindle speed, say).
std::vector<std::string>
overrideFormulaKeys(std::optional<double> document::PresetOverrides::*field) {
    using O = document::PresetOverrides;
    const std::string prefix = "preset_overrides.";
    if (field == &O::surfaceSpeed) {
        return {prefix + "surface_speed", prefix + "spindle_rpm"};
    }
    if (field == &O::feedPerTooth) {
        return {prefix + "feed_per_tooth", prefix + "feed_per_rev", prefix + "feed_rate"};
    }
    const std::pair<std::optional<double> O::*, const char*> others[] = {
        {&O::plungeFeed, "plunge_feed"},
        {&O::rampFeed, "ramp_feed"},
        {&O::leadFeed, "lead_feed"},
        {&O::linkFeed, "link_feed"},
        {&O::pullFeed, "pull_feed"},
        {&O::leadFeedPerRev, "lead_feed_per_rev"},
        {&O::partOffEndFeed, "part_off_end_feed"},
        {&O::axialDepth, "axial_depth"},
        {&O::radialDepth, "radial_depth"}};
    for (const auto& [member, key] : others) {
        if (field == member) {
            return {prefix + key};
        }
    }
    return {};
}

// Operation types offered in the editor: every registered strategy.
QList<QPair<QString, QString>> operationTypes() {
    QList<QPair<QString, QString>> types;
    for (const auto& info : strategies::strategies()) {
        types.append({QString::fromStdString(info.id), trStrategy(info.label)});
    }
    return types;
}

} // namespace

void PropertyPanel::buildPresetOverrides(QFormLayout* form, const document::Operation& op,
                                         const tooling::CuttingPreset& preset,
                                         const tooling::Tool& tool) {
    const Uuid id = op.id;
    const document::PresetOverrides& po = op.presetOverrides;
    const tooling::CuttingPreset effective = po.appliedTo(preset);
    const bool turning = tooling::isTurningTool(tool.type);
    // Drilling cycles feed straight down at the cutting feed (fz z n): they are set as a feed per
    // revolution and a plunge feed rate. Taps feed at the pitch.
    const bool tapping = tool.type == tooling::ToolType::Tap;
    const bool drilling = op.type == "drill" || tapping ||
                          (op.type == "bore" && (tool.type == tooling::ToolType::Reamer ||
                                                 tool.type == tooling::ToolType::BoringBar));
    const double d = tool.mill.diameter;
    // The flutes generation multiplies by (none is no feed), and one to divide an entered
    // value by.
    const int flutes = std::max(0, tool.mill.flutes);
    const int divisor = std::max(1, flutes);
    const bool inch = unit_ == LengthUnit::Inch;
    // Values the operation sets for itself; one equal to the preset's is not stored. A value
    // typed replaces the formulas that set it (issue #191).
    auto store = [this, id](std::optional<double> document::PresetOverrides::*field,
                            double presetValue, double v) {
        commit("Change speeds and feeds", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                o->presetOverrides.*field =
                    std::abs(v - presetValue) <= 1e-9 * std::max(1.0, std::abs(presetValue))
                        ? std::nullopt
                        : std::optional(v);
                for (const std::string& key : overrideFormulaKeys(field)) {
                    o->formulas.erase(key);
                }
            }
        });
    };
    // A field that may be a formula's: `key` after "preset_overrides.", one of `field`'s.
    auto formulaOf = [this, &op](UnitSpinBox* box,
                                 std::optional<double> document::PresetOverrides::*field,
                                 const char* key) {
        const std::string own = std::string("preset_overrides.") + key;
        std::vector<std::string> siblings = overrideFormulaKeys(field);
        std::erase(siblings, own);
        enableOperationFormula(box, op, own, std::move(siblings));
    };
    auto setUp = [](QDoubleSpinBox* s, double value, double min, double max, int decimals) {
        s->setDecimals(decimals);
        s->setRange(min, max);
        s->setKeyboardTracking(false);
        s->setValue(value);
        return s;
    };
    // A feed or a speed: a value may be typed in any unit of its quantity.
    auto spin = [setUp](double value, double min, double max, int decimals, Quantity quantity,
                        const QString& unit) {
        return static_cast<UnitSpinBox*>(
            setUp(new UnitSpinBox(quantity, unit), value, min, max, decimals));
    };
    // The spindle speed (rpm is not a unit fields convert).
    auto rpmSpin = [setUp](double value, double min, double max) {
        return static_cast<UnitSpinBox*>(
            setUp(new UnitSpinBox(Quantity::Length, tr("rpm")), value, min, max, 0));
    };

    const auto addReset = [&] {
        if (po.empty()) {
            return; // Nothing to reset: no button that cannot be pressed, and no caption.
        }
        auto* reset = new QPushButton(tr("Reset to preset"));
        reset->setObjectName(QStringLiteral("presetReset"));
        reset->setToolTip(tr("Values changed here apply to this operation only; the tool's preset "
                             "stays as it is"));
        connect(reset, &QPushButton::clicked, this, [this, id] {
            commit("Reset speeds and feeds", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->presetOverrides = {};
                    // And the formulas that set them: they would set them again.
                    std::erase_if(o->formulas, [](const auto& f) {
                        return f.first.starts_with("preset_overrides.");
                    });
                }
            });
        });
        form->addRow(QString(), reset);
    };
    if (tool.type == tooling::ToolType::BarPuller) {
        // A bar pull (DL-0091): the spindle stands still, and its two feeds are the puller's.
        const double perMinute = inch ? 60.0 / 25.4 : 60.0;
        const QString feedUnit = feedUnitText(unit_);
        form->addRow(tr("Spindle"), new QLabel(tr("Stopped (chuck opens)")));
        auto* onto = spin(effective.plungeFeed * perMinute, 0.0, 1.0e6, inch ? 2 : 0,
                          Quantity::Feed, feedUnit);
        onto->setToolTip(tr("Feed of the puller onto the bar and off it again (the preset's "
                            "plunge feed)"));
        connect(onto, &QDoubleSpinBox::valueChanged, this, [store, preset, perMinute](double v) {
            store(&document::PresetOverrides::plungeFeed, preset.plungeFeed, v / perMinute);
        });
        formulaOf(onto, &document::PresetOverrides::plungeFeed, "plunge_feed");
        form->addRow(tr("Feed onto the bar"), onto);
        auto* pull = spin(effective.pullFeed * perMinute, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                          feedUnit);
        pull->setToolTip(tr("Feed of the pull, the chuck open"));
        connect(pull, &QDoubleSpinBox::valueChanged, this, [store, preset, perMinute](double v) {
            store(&document::PresetOverrides::pullFeed, preset.pullFeed, v / perMinute);
        });
        formulaOf(pull, &document::PresetOverrides::pullFeed, "pull_feed");
        form->addRow(tr("Pull feed"), pull);
        addReset();
        return;
    }

    // Cutting speed and spindle speed are one value: n = vc / (pi D).
    auto* vc = spin(surfaceSpeedIn(effective.surfaceSpeed, unit_), 0.1, 100000.0, 1,
                    Quantity::SurfaceSpeed, surfaceSpeedUnitText(unit_));
    connect(vc, &QDoubleSpinBox::valueChanged, this, [store, preset, unit = unit_](double v) {
        store(&document::PresetOverrides::surfaceSpeed, preset.surfaceSpeed,
              surfaceSpeedToMmPerSecond(v, unit));
    });
    vc->setToolTip(tr("Surface speed of the cutting edge (vc); the spindle speed follows from "
                      "it and the tool diameter"));
    formulaOf(vc, &document::PresetOverrides::surfaceSpeed, "surface_speed");
    vc->setObjectName(QStringLiteral("cuttingSpeed")); // a turning op's spindle rows follow it
    form->addRow(tr("Cutting speed"), vc);
    if (!turning && d > 0.0) {
        auto* rpm = rpmSpin(effective.spindleSpeed(d) * 60.0, 1.0, 200000.0);
        connect(rpm, &QDoubleSpinBox::valueChanged, this, [store, preset, d](double v) {
            store(&document::PresetOverrides::surfaceSpeed, preset.surfaceSpeed,
                  v / 60.0 * kPi * d); // rev/min -> mm/s at the cutting diameter
        });
        rpm->setObjectName(QStringLiteral("spindleRpm"));
        formulaOf(rpm, &document::PresetOverrides::surfaceSpeed, "spindle_rpm");
        // On a lathe a live tool's speed is its own: the part stands still.
        const Setup* owner = nullptr;
        doc_->project().findOperation(op.id, &owner);
        const machine::Machine* onMachine =
            owner ? document::findMachineFor(doc_->project(), *owner) : nullptr;
        const bool live =
            onMachine && onMachine->isLathe() && document::liveDrive(doc_->project(), op);
        rpm->setToolTip(live
                            ? tr("The live tool's speed: the cutting speed at the tool's diameter. "
                                 "The part stands still at its C angle.")
                            : tr("Spindle speed: the cutting speed at the tool's diameter"));
        form->addRow(live ? tr("Live tool speed") : tr("Spindle speed"), rpm);
    }

    const double n = !turning && d > 0.0 ? effective.spindleSpeed(d) : 0.0; // rev/s
    const double factor = inch ? 60.0 / 25.4 : 60.0; // mm/s -> in/min or mm/min
    const QString rateSuffix = inch ? tr(" in/min") : tr(" mm/min");
    if (tapping) {
        // The feed the cycle's F is: the tap's pitch times the spindle speed, computed as
        // generation computes it (ADR-0004). Nothing stands in for a missing pitch or speed.
        const strategies::Feeds f = strategies::feedsFor(tool, &effective);
        const double feed = strategies::tappingFeed(tool, f.spindle);
        const double pitch = tool.mill.threadPitch;
        QString text;
        if (pitch <= 0.0) {
            text = tr("None: the tap has no thread pitch. Set its Thread pitch in the tool "
                      "library.");
        } else if (d <= 0.0) {
            text = tr("None: the tap has no diameter, so no spindle speed. Set its Diameter in "
                      "the tool library.");
        } else if (feed <= 0.0) {
            text = tr("None: no spindle speed. Set the Cutting speed here or in the preset.");
        } else {
            // The pitch as set, without trailing zeros; the feed rounded as the spin boxes and
            // the posts show feeds (whole mm/min, hundredths of in/min).
            QString pitchText =
                QString::number(pitch / (inch ? 25.4 : 1.0), 'f', lengthDecimals(unit_));
            while (pitchText.contains(QLatin1Char('.')) && pitchText.endsWith(QLatin1Char('0'))) {
                pitchText.chop(1);
            }
            if (pitchText.endsWith(QLatin1Char('.'))) {
                pitchText.chop(1);
            }
            text =
                tr("%1%2 (%3%4 pitch × %5 rpm)")
                    .arg(QString::number(feed * factor, 'f', inch ? 2 : 0), rateSuffix, pitchText,
                         lengthSuffix(unit_), QString::number(f.spindle * 60.0, 'f', 0));
        }
        auto* feedLabel = new QLabel(text);
        feedLabel->setObjectName(QStringLiteral("tappingFeed"));
        feedLabel->setWordWrap(true);
        feedLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        feedLabel->setToolTip(tr("The tapping feed: the tap's thread pitch × the spindle speed. "
                                 "The pitch is the tap's, in the tool library."));
        form->addRow(tr("Feed"), feedLabel);
    } else if (drilling && d > 0.0) {
        // Feed per revolution (fz z) and the plunge feed rate it gives at this spindle speed.
        auto* fr = new LengthSpinBox(effective.feedPerTooth * flutes, unit_, 0.0);
        connect(fr, &LengthSpinBox::mmChanged, this, [store, preset, divisor](double v) {
            store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth, v / divisor);
        });
        fr->setToolTip(tr("How far the tool advances per spindle revolution"));
        formulaOf(fr, &document::PresetOverrides::feedPerTooth, "feed_per_rev");
        form->addRow(tr("Feed per revolution"), fr);
        auto* vf = spin(effective.feedRate(d, flutes) * factor, 0.0, 1.0e6, inch ? 2 : 0,
                        Quantity::Feed, feedUnitText(unit_));
        connect(vf, &QDoubleSpinBox::valueChanged, this,
                [store, preset, n, divisor, factor](double v) {
                    if (n > 0.0) {
                        store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth,
                              v / factor / (divisor * n));
                    }
                });
        vf->setToolTip(tr("The feed into the hole: feed per revolution × spindle speed"));
        formulaOf(vf, &document::PresetOverrides::feedPerTooth, "feed_rate");
        form->addRow(tr("Plunge feed rate"), vf);
    } else {
        // Chip load and feed rate are one value at that spindle speed: vf = fz z n.
        auto* fz = new LengthSpinBox(effective.feedPerTooth, unit_, 0.0);
        connect(fz, &LengthSpinBox::mmChanged, this, [store, preset](double v) {
            store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth, v);
        });
        fz->setToolTip(turning ? tr("How far the insert advances per spindle revolution")
                               : tr("Chip load: how far the tool advances per tooth (fz); the "
                                    "feed rate follows from it"));
        formulaOf(fz, &document::PresetOverrides::feedPerTooth, "feed_per_tooth");
        form->addRow(turning ? tr("Feed per revolution") : tr("Feed per tooth"), fz);
        if (tool.type == tooling::ToolType::TurningInsert) {
            auto* lead = new LengthSpinBox(effective.leadFeedPerRev, unit_, 0.0);
            connect(lead, &LengthSpinBox::mmChanged, this, [store, preset](double v) {
                store(&document::PresetOverrides::leadFeedPerRev, preset.leadFeedPerRev, v);
            });
            lead->setToolTip(tr("Feed per revolution of the lead-in and lead-out moves on and off "
                                "the cut"));
            formulaOf(lead, &document::PresetOverrides::leadFeedPerRev, "lead_feed_per_rev");
            form->addRow(tr("Lead feed per revolution"), lead);
        }
        if (op.type == "turn_partoff") {
            auto* end = new LengthSpinBox(effective.partOffEndFeed, unit_, 0.0);
            end->setObjectName(QStringLiteral("partOffEndFeed"));
            connect(end, &LengthSpinBox::mmChanged, this, [store, preset](double v) {
                store(&document::PresetOverrides::partOffEndFeed, preset.partOffEndFeed, v);
            });
            end->setToolTip(tr("Feed per revolution over the end of the cut, as the part comes "
                               "off; \"End feed distance\" sets over how much"));
            formulaOf(end, &document::PresetOverrides::partOffEndFeed, "part_off_end_feed");
            form->addRow(tr("Part-off end feed"), end);
        }
        if (!turning && d > 0.0) {
            auto* vf = spin(effective.feedRate(d, flutes) * factor, 0.0, 1.0e6, inch ? 2 : 0,
                            Quantity::Feed, feedUnitText(unit_));
            connect(vf, &QDoubleSpinBox::valueChanged, this,
                    [store, preset, n, divisor, factor](double v) {
                        if (n > 0.0) {
                            store(&document::PresetOverrides::feedPerTooth, preset.feedPerTooth,
                                  v / factor / (divisor * n));
                        }
                    });
            vf->setToolTip(tr("Cutting feed: feed per tooth × flutes × spindle speed"));
            formulaOf(vf, &document::PresetOverrides::feedPerTooth, "feed_rate");
            form->addRow(tr("Feed rate"), vf);
        }
    }

    if (!turning && !drilling) {
        // Plunges into material feed at their own rate.
        auto* plunge = spin(effective.plungeFeed * factor, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                            feedUnitText(unit_));
        plunge->setToolTip(tr("Feed for plunges straight down into the material"));
        formulaOf(plunge, &document::PresetOverrides::plungeFeed, "plunge_feed");
        connect(plunge, &QDoubleSpinBox::valueChanged, this, [store, preset, factor](double v) {
            store(&document::PresetOverrides::plungeFeed, preset.plungeFeed, v / factor);
        });
        form->addRow(tr("Plunge feed rate"), plunge);
        // Ramps and helixes into the material, too.
        auto* ramp = spin(effective.rampFeed * factor, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                          feedUnitText(unit_));
        ramp->setToolTip(tr("Feed for ramps and helixes into the material"));
        formulaOf(ramp, &document::PresetOverrides::rampFeed, "ramp_feed");
        connect(ramp, &QDoubleSpinBox::valueChanged, this, [store, preset, factor](double v) {
            store(&document::PresetOverrides::rampFeed, preset.rampFeed, v / factor);
        });
        form->addRow(tr("Ramp feed rate"), ramp);
        auto* lead = spin(effective.leadFeed * factor, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                          feedUnitText(unit_));
        lead->setToolTip(tr("Feed for the lead-in and lead-out moves on and off the wall"));
        formulaOf(lead, &document::PresetOverrides::leadFeed, "lead_feed");
        connect(lead, &QDoubleSpinBox::valueChanged, this, [store, preset, factor](double v) {
            store(&document::PresetOverrides::leadFeed, preset.leadFeed, v / factor);
        });
        form->addRow(tr("Lead feed rate"), lead);
        // 3D roughing's links at depth that cut nothing (#331).
        if (op.type == "zlevel_rough") {
            auto* link = spin(effective.linkFeed * factor, 0.0, 1.0e6, inch ? 2 : 0, Quantity::Feed,
                              feedUnitText(unit_));
            formulaOf(link, &document::PresetOverrides::linkFeed, "link_feed");
            connect(link, &QDoubleSpinBox::valueChanged, this, [store, preset, factor](double v) {
                store(&document::PresetOverrides::linkFeed, preset.linkFeed, v / factor);
            });
            form->addRow(tr("Link feed rate"), link);
        }
    }
    if (!drilling) {
        // The step down and stepover of every strategy are the preset's depths of cut, after
        // the feeds (#372).
        auto addLength = [&](const QString& label, const QString& tip,
                             std::optional<double> document::PresetOverrides::*field,
                             double presetValue, const char* key) {
            auto* s = operationLength((po.*field).value_or(presetValue), unit_, 0.0);
            s->setToolTip(tip);
            formulaOf(s, field, key);
            connect(s, &LengthSpinBox::mmChanged, this,
                    [store, field, presetValue](double v) { store(field, presetValue, v); });
            form->addRow(label, s);
        };
        // The 2D operations show their step down under "Multiple step downs", only when it is on.
        const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
        if (!info || !info->find(strategies::kMultipleStepDownsKey)) {
            addLength(turning ? tr("Depth of cut (ap)") : tr("Axial depth (ap)"),
                      tr("The step down: the depth of each level or pass, from the tool's "
                         "cutting preset"),
                      &document::PresetOverrides::axialDepth, preset.axialDepth, "axial_depth");
        }
        // 3D roughing's stepover is its Load limit, on the Settings tab (#440).
        if (!turning && op.type != "zlevel_rough") {
            addLength(tr("Radial depth (ae)"),
                      tr("The stepover: the width of each pass, from the tool's cutting preset"),
                      &document::PresetOverrides::radialDepth, preset.radialDepth, "radial_depth");
        }
    }

    // The coolant (DL-0116): one of the machine's options, a group shown by its name. A coolant
    // the machine does not have stays shown, with the reason generation refuses it.
    {
        const Setup* owner = nullptr;
        doc_->project().findOperation(op.id, &owner);
        const machine::Machine* onMachine =
            owner ? document::findMachineFor(doc_->project(), *owner) : nullptr;
        std::vector<tooling::CoolantSet> options;
        if (onMachine) {
            options = onMachine->coolantOptions();
        } else {
            options.emplace_back(tooling::Coolant::Off);
            for (const tooling::Coolant c : tooling::basicCoolants()) {
                options.emplace_back(c);
            }
        }
        auto* coolant = new QComboBox;
        coolant->setObjectName(QStringLiteral("operationCoolant"));
        for (const tooling::CoolantSet c : options) {
            coolant->addItem(QString::fromStdString(onMachine ? onMachine->coolantName(c)
                                                              : tooling::displayName(c)),
                             QString::fromStdString(tooling::toString(c)));
        }
        const QString current = QString::fromStdString(tooling::toString(effective.coolant));
        int index = coolant->findData(current);
        QString problem;
        if (index < 0) {
            coolant->addItem(
                tr("%1 (not on this machine)")
                    .arg(QString::fromStdString(tooling::displayName(effective.coolant))),
                current);
            index = coolant->count() - 1;
            if (onMachine) {
                try {
                    document::checkCoolant(*onMachine, op, effective.coolant);
                } catch (const Error& e) {
                    problem = QString::fromUtf8(e.what());
                }
            }
        }
        coolant->setCurrentIndex(index);
        coolant->setToolTip(tr("Coolant for this operation: the tool's preset gives it, a value "
                               "chosen here applies to this operation only. The list is the "
                               "machine's coolants and coolant groups."));
        connect(coolant, &QComboBox::currentIndexChanged, this, [this, id, preset, coolant](int) {
            const std::optional<tooling::CoolantSet> c =
                tooling::parseCoolantSet(coolant->currentData().toString().toStdString());
            if (!c) {
                return;
            }
            commit("Change coolant", [&](Project& pr) {
                if (document::Operation* o = pr.findOperation(id)) {
                    o->presetOverrides.coolant =
                        *c == preset.coolant ? std::nullopt : std::optional(*c);
                }
            });
        });
        form->addRow(tr("Coolant"), coolant);
        if (!problem.isEmpty()) {
            auto* warn = new QLabel(problem);
            warn->setObjectName(QStringLiteral("operationCoolantProblem"));
            warn->setWordWrap(true);
            warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
            form->addRow(QString(), warn);
        }
    }
    addReset();
}

void PropertyPanel::buildPost(QFormLayout* form, const Setup& setup,
                              const machine::Machine& machine) {
    const Project& project = doc_->project();
    const Uuid setupId = setup.id;
    QStringList problems;

    // The choices (PostChoices): the machine's default, the posts for its kinematics, a post
    // file (copied into the project).
    constexpr int kAddFile = -1;
    const std::vector<PostEntry> entries = postEntries(project, setup, machine, &problems);
    auto* box = new QComboBox;
    box->setToolTip(tr("The post processor that writes the setup's program for its machine's "
                       "control (Setup > Post Process shows it with its options)"));
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i == 0 || entries[i].kind != entries[i - 1].kind) {
            if (const QString heading = postKindHeading(entries[i].kind); !heading.isEmpty()) {
                addListHeading(box, heading);
            } else if (i > 0) {
                box->insertSeparator(box->count());
            }
        }
        box->addItem(entries[i].label, static_cast<int>(i));
    }
    box->insertSeparator(box->count());
    box->addItem(tr("Add a post file..."), kAddFile);
    const int current = box->findData(currentPostEntry(entries, setup));
    box->setCurrentIndex(current);

    // The post the setup uses now: option values belong to it, and are dropped with it.
    std::string currentId;
    try {
        currentId = document::postFor(project, setup, machine).manifest().id;
    } catch (const Error&) {
        // shown below with the options
    }
    // Stores a choice (a project copy of a library post or file first, replacing one with the
    // same id).
    auto choose = [this, setupId,
                   currentId](std::optional<document::PostChoice> choice, const std::string& postId,
                              std::optional<document::ProjectPost> copy, const std::string& label) {
        commit(label, [&](Project& p) {
            if (copy) {
                addProjectPost(p, *copy);
            }
            if (Setup* s = p.findSetup(setupId)) {
                s->post = choice;
                if (postId != currentId) {
                    s->postOptions = Json::object();
                }
            }
        });
    };
    connect(box, &QComboBox::currentIndexChanged, this,
            [this, box, current, entries, choose](int row) {
                const int index = box->itemData(row).toInt();
                if (index != kAddFile) {
                    const PostEntry& entry = entries.at(static_cast<std::size_t>(index));
                    std::optional<document::ProjectPost> copy;
                    if (entry.library) {
                        copy = projectCopy(*entry.library);
                    }
                    choose(postChoiceOf(entry), entry.id, copy, "Change post");
                    return;
                }
                // A post file: checked by loading it, then copied into the project.
                const QSignalBlocker block(box);
                box->setCurrentIndex(current);
                const QString path = QFileDialog::getOpenFileName(
                    this, tr("Add a post file"), QString(), tr("Post processors (*.js)"));
                if (path.isEmpty()) {
                    return;
                }
                try {
                    const std::filesystem::path file(path.toStdU16String());
                    const std::u8string name = file.filename().u8string();
                    document::ProjectPost copy{std::string(name.begin(), name.end()),
                                               readFileBytes(file)};
                    CancelToken cancel;
                    const post::PostScript loaded =
                        post::PostScript::load(copy.source, copy.file, cancel);
                    choose(document::PostChoice{loaded.manifest().id, true}, loaded.manifest().id,
                           copy, "Add post " + loaded.manifest().name);
                } catch (const Error& e) {
                    QMessageBox::warning(this, tr("Add a post file"),
                                         tr("The post was not added:\n\n%1").arg(qs(e.what())));
                }
            });
    auto* configure = new QPushButton(tr("Configure..."));
    configure->setToolTip(tr("Choose the post and set its options for this setup"));
    connect(configure, &QPushButton::clicked, this,
            [this, setupId] { emit postSettingsRequested(setupId); });
    // Under the list, as wide as it (as Place on machine): beside it, the two did not fit a
    // narrow dock with a scroll bar.
    form->addRow(tr("Post"), box);
    form->addRow(QString(), configure);

    // A project copy the library has a newer version of.
    if (setup.post && setup.post->inProject) {
        for (const auto& entry : PostLibrary::load()) {
            if (entry.post.manifest().id != setup.post->id) {
                continue;
            }
            const document::ProjectPost copy = projectCopy(entry);
            if (std::ranges::find(project.posts, copy) == project.posts.end()) {
                auto* update = new QPushButton(tr("Update from library"));
                update->setToolTip(tr("Replace the project's copy of the post with the one in the "
                                      "post library (%1)")
                                       .arg(qs(entry.file.filename().string())));
                const std::string id = entry.post.manifest().id;
                connect(update, &QPushButton::clicked, this, [this, copy, id] {
                    commit("Update post " + id, [&](Project& p) { addProjectPost(p, copy); });
                });
                form->addRow(QString(), update);
            }
            break;
        }
    }

    // The post's options are set with Configure (the Post Process dialog); a post that cannot be
    // resolved says why here.
    if (currentId.empty()) {
        try {
            (void)document::postFor(project, setup, machine);
        } catch (const Error& e) {
            problems << qs(e.what());
        }
    }
    if (!problems.isEmpty()) {
        auto* warn = new QLabel(problems.join(QLatin1Char('\n')));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    }
}

void PropertyPanel::buildPostOptions(QFormLayout* form, const document::Operation& op,
                                     const Setup& setup) {
    const Project& project = doc_->project();
    std::optional<post::PostScript> chosen;
    try {
        chosen = document::postFor(project, setup, document::machineFor(project, setup));
    } catch (const Error&) {
        return; // the setup page says why
    }
    const std::string opId = op.id.toString();
    const Json none = Json::object();
    const Json& operations =
        setup.postOptions.is_object() && setup.postOptions.contains("operations")
            ? setup.postOptions.at("operations")
            : none;
    const Json& values =
        operations.is_object() && operations.contains(opId) ? operations.at(opId) : none;
    bool heading = false;
    for (const post::PostOption& option : chosen->options()) {
        if (option.scope != post::PostOption::Scope::Operation ||
            (!option.holeOperations && document::isHoleOperation(op.type))) {
            continue;
        }
        if (!heading) {
            addHeading(form, tr("%1 options").arg(qs(chosen->manifest().name)));
            heading = true;
        }
        const std::string optionId = option.id;
        const Uuid setupId = setup.id;
        QWidget* editor =
            postOptionEditor(option, postOptionValue(values, option),
                             [this, setupId, opId, optionId](const Json& v) {
                                 commit("Change post option " + optionId, [&](Project& p) {
                                     if (Setup* s = p.findSetup(setupId)) {
                                         s->postOptions["operations"][opId][optionId] = v;
                                     }
                                 });
                             });
        editor->setObjectName(QStringLiteral("postOption_") + qs(optionId));
        form->addRow(qs(option.label), editor);
    }
}

void PropertyPanel::buildOperation(const document::Operation& op, const Setup& setup) {
    const Project& p = doc_->project();
    const Uuid id = op.id;
    auto edit = [this, id](const std::string& label,
                           std::function<void(document::Operation&)> change) {
        commit(label, [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                change(*o);
            }
        });
    };

    QFormLayout* form = newForm(tr("Operation in %1").arg(qs(setup.name)));
    // At the top, where it cannot be missed: why the toolpath could not be generated, or its
    // warnings (refreshToolpathIssues).
    issuesBox_ = new QLabel;
    issuesBox_->setObjectName(QStringLiteral("toolpathIssues"));
    issuesBox_->setWordWrap(true);
    issuesBox_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    issuesBox_->setTextFormat(Qt::RichText);
    connect(issuesBox_, &QLabel::linkActivated, this, [this](const QString& link) {
        // "hit:<index>": a fixture hit, shown in the simulation.
        if (link.startsWith(QStringLiteral("hit:"))) {
            bool ok = false;
            const int index = link.mid(4).toInt(&ok);
            if (ok) {
                emit fixtureHitRequested(issuesOperation_, index);
            }
        }
    });
    pageLayout_->insertWidget(1, issuesBox_);
    issuesOperation_ = op.id;
    refreshToolpathIssues();
    auto* name = new QLineEdit(qs(op.name));
    connect(name, &QLineEdit::editingFinished, this, [edit, name] {
        edit("Rename operation", [&](document::Operation& o) { o.name = ss(name->text()); });
    });
    name->setToolTip(tr("The operation's name in the project tree; the posted program names "
                        "the operation with it in a comment"));
    form->addRow(tr("Name"), name);

    auto* comment = new QLineEdit(qs(op.comment));
    comment->setToolTip(tr("A note of your own about this operation, kept with the project"));
    connect(comment, &QLineEdit::editingFinished, this, [edit, comment] {
        edit("Edit comment", [&](document::Operation& o) { o.comment = ss(comment->text()); });
    });
    form->addRow(tr("Comment"), comment);

    // A G-code insert's page is its own (issue #247): no type to change into a cutting one.
    const bool insert = document::isNcInsert(op.type);
    auto* type = new QComboBox;
    for (const auto& [typeId, label] : operationTypes()) {
        if (document::isNcInsert(ss(typeId))) {
            continue;
        }
        type->addItem(label, typeId);
        if (const auto* s = strategies::findStrategy(ss(typeId))) {
            type->setItemData(type->count() - 1,
                              formatToolTip(trStrategy(s->description), trStrategy(s->label)),
                              Qt::ToolTipRole);
        }
    }
    if (type->findData(qs(op.type)) < 0) {
        type->addItem(qs(op.type), qs(op.type));
    }
    type->setCurrentIndex(type->findData(qs(op.type)));
    connect(type, &QComboBox::currentIndexChanged, this, [edit, type] {
        edit("Change operation type",
             [&](document::Operation& o) { o.type = ss(type->currentData().toString()); });
    });
    if (const auto* s = strategies::findStrategy(op.type)) {
        type->setToolTip(formatToolTip(trStrategy(s->description), trStrategy(s->label)));
    }
    if (insert) {
        delete type;
    } else {
        form->addRow(tr("Type"), type);
    }

    auto* enabled = new QCheckBox(tr("Enabled"));
    enabled->setChecked(op.enabled);
    enabled->setToolTip(tr("Disabled operations generate no toolpath and are left out of the "
                           "simulation and the posted program"));
    connect(enabled, &QCheckBox::toggled, this, [edit](bool on) {
        edit(on ? "Enable operation" : "Disable operation",
             [&](document::Operation& o) { o.enabled = on; });
    });
    form->addRow(QString(), enabled);
    if (insert) {
        buildInsert(form, op);
        return;
    }

    // The rest on tabs: what cuts and how fast, what is cut, the tool's axis, the heights and the
    // strategy's own parameters.
    addTabs(QStringLiteral("operation"));
    // A transfer to the sub-spindle has no tool (ADR-0007).
    const bool toolless = op.type == "spindle_transfer";
    QFormLayout* cutting =
        toolless ? addTab(QStringLiteral("cutting"), tr("Transfer"),
                          tr("Where the sub-spindle takes the part"))
                 : addTab(QStringLiteral("cutting"), tr("Cutting"),
                          tr("The tool, its cutting preset, and the speeds and feeds this "
                             "operation cuts at"));
    QFormLayout* geometry = addTab(QStringLiteral("geometry"), tr("Geometry"),
                                   tr("The faces and edges the operation cuts"));
    QFormLayout* orientation =
        addTab(QStringLiteral("orientation"), tr("Orientation"),
               tr("The tool axis, its origin and work offset, and the rotary positions"));
    QFormLayout* heights = addTab(QStringLiteral("heights"), tr("Heights"),
                                  tr("Clearance, retract and feed heights, top and bottom"));
    QFormLayout* settings = addTab(QStringLiteral("settings"), tr("Settings"),
                                   tr("The strategy's own parameters, and the post's options "
                                      "for the operation"));

    const bool probingOperation = strategies::isProbingStrategy(op.type);
    // The project's tools only, the operation's kind of tool (see toolSuitsOperation); the
    // first entry opens the tool library window, where a library's tool is copied into the
    // project for the operation.
    auto* tool = new QComboBox;
    tool->setObjectName(QStringLiteral("operationTool"));
    tool->addItem(tr("Select from library…"));
    tool->setItemData(0,
                      tr("Opens the tool library: a tool chosen there is copied into the "
                         "project, and the operation uses it"),
                      Qt::ToolTipRole);
    tool->insertSeparator(1);
    tool->addItem(tr("(none)"));
    const int noTool = tool->count() - 1;
    for (const auto& t : p.tools.tools) {
        if (toolSuitsOperation(op.type, t) || (op.toolId && t.id == *op.toolId)) {
            tool->addItem(QStringLiteral("T%1  %2").arg(t.number).arg(qs(t.name)),
                          qs(t.id.toString()));
        }
    }
    const int shownTool =
        op.toolId ? std::max(noTool, tool->findData(qs(op.toolId->toString()))) : noTool;
    tool->setCurrentIndex(shownTool);
    tool->setToolTip(tr("The tool that cuts this operation, among the project's tools. Select "
                        "from library… copies one from a tool library into the project"));
    connect(tool, &QComboBox::currentIndexChanged, this, [this, id, tool, shownTool](int index) {
        if (index == 0) {
            // The library window decides; the list shows the operation's tool meanwhile (once
            // it is done with its signal).
            {
                const QSignalBlocker block(tool);
                tool->setCurrentIndex(shownTool);
            }
            QMetaObject::invokeMethod(
                this, [this, id] { emit libraryToolRequested(id); }, Qt::QueuedConnection);
            return;
        }
        const auto tid = Uuid::parse(ss(tool->currentData().toString()));
        // The commit draws the page again: the list and this connection may be gone after it.
        PropertyPanel* const self = this;
        const Uuid opId = id;
        commit("Change tool", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(opId)) {
                // The tool's first preset until another is chosen.
                if (const tooling::Tool* t = tid ? pr.tools.findTool(*tid) : nullptr) {
                    document::assignTool(*o, pr.tools, *t);
                } else {
                    o->toolId = tid;
                    o->presetId.reset();
                }
            }
        });
        // A new hole operation's holes are picked next (#182).
        if (tid) {
            self->pickHolesAfterToolChoice(opId);
        }
    });
    if (toolless) {
        tool->deleteLater();
    } else {
        auto* editTool = new QToolButton;
        editTool->setObjectName(QStringLiteral("operationToolEdit"));
        editTool->setText(QStringLiteral("✎")); // a pencil
        editTool->setAutoRaise(true);
        QFont pencil = editTool->font();
        if (pencil.pointSizeF() > 0) {
            pencil.setPointSizeF(pencil.pointSizeF() * 1.4);
        }
        editTool->setFont(pencil);
        editTool->setToolTip(tr("Edit Tool"));
        editTool->setAccessibleName(tr("Edit Tool"));
        editTool->setEnabled(op.toolId && p.tools.findTool(*op.toolId));
        // Queued: the window's edits draw this page again, the button with it.
        connect(
            editTool, &QToolButton::clicked, this, [this, id] { emit editToolRequested(id); },
            Qt::QueuedConnection);
        cutting->addRow(tr("Tool"), withFullName(tool, editTool));
    }

    auto* preset = new QComboBox;
    preset->setPlaceholderText(tr("Choose a preset"));
    const tooling::Tool* selectedTool = op.toolId ? p.tools.findTool(*op.toolId) : nullptr;
    // A probe cuts nothing: its feeds are the operation's parameters, below.
    if (selectedTool && !probingOperation) {
        for (const auto& pr : selectedTool->presets) {
            preset->addItem(qs(pr.name), qs(pr.id.toString()));
        }
    }
    preset->setCurrentIndex(op.presetId ? preset->findData(qs(op.presetId->toString())) : -1);
    preset->setEnabled(selectedTool != nullptr);
    preset->setToolTip(tr("The tool's cutting data for a material or process: speeds and feeds, "
                          "and the depths of cut every strategy steps by. The values below "
                          "change it for this operation only"));
    connect(preset, &QComboBox::currentIndexChanged, this, [edit, preset] {
        const auto pid = Uuid::parse(ss(preset->currentData().toString()));
        edit("Change cutting preset", [&](document::Operation& o) { o.presetId = pid; });
    });
    if (toolless) {
        preset->deleteLater();
        buildTransferPickOff(cutting, op, setup);
    } else if (probingOperation) {
        delete preset; // never shown
    } else {
        cutting->addRow(tr("Cutting preset"), preset);
    }
    if (selectedTool && op.presetId && !probingOperation) {
        if (const auto* toolPreset = selectedTool->findPreset(*op.presetId)) {
            buildPresetOverrides(cutting, op, *toolPreset, *selectedTool);
        }
    }

    const strategies::StrategyInfo* info = strategies::findStrategy(op.type);
    // A lathe's spindle drills on its axis, with nothing to select; a live tool goes to holes.
    const machine::Machine* onMachine = document::findMachineFor(p, setup);
    const bool onLathe = onMachine && onMachine->isLathe();
    const bool liveTool = onLathe && document::liveDrive(p, op);
    // A machining boundary's faces come under its kind, with the strategy's parameters below.
    const bool boundary = info && info->geometry == strategies::GeometryUse::Containment;
    if (info && !boundary && info->geometry != strategies::GeometryUse::None &&
        !(document::isHoleOperation(op.type) && onLathe && !liveTool)) {
        buildGeometry(geometry, op, info->geometry, setup);
    }
    if (op.type == "contour2d" || op.type == "trace2d") {
        buildStartPoint(geometry, op);
    }
    if (!onLathe || liveTool) {
        buildOrientation(orientation, op, setup);
    }
    buildHeights(heights, op, setup);

    // A turning operation's spindle settings go under the cutting speed (#266): Constant
    // surface speed with its Spindle limit, or the Spindle speed it turns at; without a preset,
    // at the end. At a constant rpm the cutting speed does not count, so it is not shown.
    int spindleRow = -1;
    for (int row = 0; row < cutting->rowCount(); ++row) {
        const QLayoutItem* field = cutting->itemAt(row, QFormLayout::FieldRole);
        if (field && field->widget() &&
            field->widget()->objectName() == QLatin1String("cuttingSpeed")) {
            spindleRow = row + 1;
        }
    }
    if (spindleRow > 0 && info && info->find("spindle_rpm") &&
        !strategies::constantSurfaceSpeed(op.type, op.parameters)) {
        cutting->setRowVisible(spindleRow - 1, false);
    }
    // At a constant rpm the cutting speed is the Spindle speed's at a diameter, shown with it
    // (#291): typing one sets the Spindle speed to the whole rpm it comes to, and the field shows
    // what that rpm gives back. Only the Spindle speed is stored, and it is what the output
    // turns at (ADR-0004).
    const auto constantRpmCuttingSpeed = [&](const strategies::ParamDef& rpmDef) -> QWidget* {
        int rpm = 0;
        double diameter = 0.0;
        QString problem;
        try {
            rpm = strategies::ParamReader(*info, op.parameters).integer("spindle_rpm");
            CancelToken never;
            diameter = document::constantRpmDiameter(*doc_, setup, op, never);
        } catch (const Error& e) {
            problem = QString::fromUtf8(e.what());
        }
        auto* speed = new UnitSpinBox(Quantity::SurfaceSpeed, surfaceSpeedUnitText(unit_));
        speed->setObjectName(QStringLiteral("turningCuttingSpeedValue"));
        speed->setDecimals(1);
        speed->setKeyboardTracking(false);
        QLabel* why = nullptr;
        if (problem.isEmpty()) {
            // mm/s at the diameter for an rpm, and back.
            const auto atRpm = [diameter](double n) {
                return n / 60.0 * kPi * diameter;
            };
            speed->setRange(0.0, surfaceSpeedIn(atRpm(rpmDef.max), unit_));
            speed->setValue(surfaceSpeedIn(atRpm(rpm), unit_));
            const int lowest = static_cast<int>(rpmDef.min);
            const int highest = static_cast<int>(rpmDef.max);
            const QPointer<UnitSpinBox> box(speed);
            connect(speed, &QDoubleSpinBox::valueChanged, this,
                    [this, box, diameter, lowest, highest, unit = unit_, id = op.id](double v) {
                        const double n =
                            surfaceSpeedToMmPerSecond(v, unit) * 60.0 / (kPi * diameter);
                        const int whole =
                            std::clamp(static_cast<int>(std::lround(n)), lowest, highest);
                        commit("Change spindle_rpm", [&](Project& pr) {
                            if (document::Operation* o = pr.findOperation(id)) {
                                o->parameters["spindle_rpm"] = whole;
                                o->formulas.erase("spindle_rpm"); // a value typed replaces it
                            }
                        });
                        // The page is drawn again; until then the field shows that rpm's speed.
                        if (box) {
                            const QSignalBlocker quiet(box);
                            box->setValue(surfaceSpeedIn(whole / 60.0 * kPi * diameter, unit));
                        }
                    });
        } else {
            speed->setEnabled(false);
            speed->setSpecialValueText(tr("None"));
            speed->setValue(speed->minimum());
            why = mutedCaption(problem);
            why->setObjectName(QStringLiteral("turningCuttingSpeedProblem"));
            why->setTextInteractionFlags(Qt::TextSelectableByMouse);
            why->setWordWrap(true);
        }
        speed->setToolTip(op.type == "turn_thread"
                              ? tr("The cutting speed at the thread's major diameter at the "
                                   "Spindle speed: cutting speed = π × diameter × rpm. Typing one "
                                   "sets the Spindle speed to the whole rpm it gives.")
                              : tr("The cutting speed at the stock's diameter at the Spindle "
                                   "speed: cutting speed = π × diameter × rpm. Typing one sets the "
                                   "Spindle speed to the whole rpm it gives."));
        auto* row = new QWidget;
        row->setObjectName(QStringLiteral("turningCuttingSpeed"));
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(kFieldSpacing);
        layout->addWidget(speed, 1);
        if (why) {
            layout->addWidget(why, 1); // why there is no cutting speed
        }
        return row;
    };

    // Rows that go under headings (#372), placed once they are all made: the Settings tab's in
    // the operation's groups (settingsGroups), the Heights tab's collision rows in their own.
    struct HeldRow {
        std::string key;
        QString label;
        QWidget* editor = nullptr;
    };
    std::vector<HeldRow> settingsRows;
    std::vector<HeldRow> collisionRows;

    // Strategy parameters, generated from the strategy's parameter descriptors: those that
    // matter with the others' values (a ramp angle only for ramp entries, say), on the tab they
    // belong to (a hole cycle with the speeds and feeds, a breakthrough with the heights).
    if (info) {
        for (const strategies::ParamDef& def : info->params) {
            if (!info->applies(def, op.parameters)) {
                continue;
            }
            if ((def.key == "live_axes" || def.key == "live_c") && !liveTool) {
                continue; // a mill's tool always turns, and it has its axes; a static tool none
            }
            if (def.key == strategies::kIncludeHoleSegmentsKey && onLathe && !liveTool) {
                continue; // the spindle drills on its axis: no hole is picked
            }
            // A breakthrough goes past through holes' bottoms only while the Bottom height is
            // measured from them (document::applyHoleBottom).
            if (def.key == "breakthrough" && document::usesHoleBottom(op.type) &&
                document::effectiveHeights(op).bottom.from != document::HeightRef::HoleBottom) {
                continue;
            }
            QFormLayout* tab = def.place == strategies::ParamPlace::Cutting    ? cutting
                               : def.place == strategies::ParamPlace::Heights  ? heights
                               : def.place == strategies::ParamPlace::Geometry ? geometry
                                                                               : settings;
            const std::string key = def.key;
            const Json* current = op.parameters.contains(key) ? &op.parameters.at(key) : nullptr;
            // A number may be a formula's (issue #191): a value typed replaces it.
            std::optional<FieldFormula> formula = operationFormula(op, key);
            std::function<void(const Json&)> changed = [edit, key](const Json& v) {
                edit("Change " + key, [&](document::Operation& o) {
                    o.parameters[key] = v;
                    o.formulas.erase(key);
                });
            };
            // A default that follows another setting (In control's lead radius).
            Json fromSettings;
            if (!current && def.toolDefaultWith && selectedTool) {
                fromSettings = def.valueFromTool(*selectedTool, op.parameters);
                current = &fromSettings;
            }
            // 3D roughing's Largest engagement and Load limit are one setting (#440): the width
            // is stored, and both show what is cut (the preset's radial depth while it is not
            // set). Typing either stores the width.
            Json engagement;
            if ((key == "max_engagement" || key == "load_limit") && op.type == "zlevel_rough" &&
                selectedTool) {
                const tooling::CuttingPreset* chosen =
                    op.presetId ? selectedTool->findPreset(*op.presetId) : nullptr;
                const std::optional<tooling::CuttingPreset> effective =
                    chosen ? std::optional(op.presetOverrides.appliedTo(*chosen)) : std::nullopt;
                double width = 0.0;
                try {
                    width = strategies::effectiveLoadLimit(op.parameters, *selectedTool,
                                                           effective ? &*effective : nullptr);
                } catch (const Error&) {
                    // a value out of range: shown as stored
                }
                // A Load limit formula's value is stored: its angle is shown from it.
                if (width > 0.0 &&
                    (key == "max_engagement" || !op.formulas.contains("load_limit"))) {
                    engagement =
                        key == "load_limit"
                            ? Json(width)
                            : Json(radToDeg(strategies::engagementOf(width, *selectedTool)));
                    current = &engagement;
                }
                const tooling::Tool engagedTool = *selectedTool;
                const bool angle = key == "max_engagement";
                if (angle) {
                    formula.reset(); // the width is stored: a formula goes on the Load limit
                }
                changed = [edit, key, engagedTool, angle](const Json& v) {
                    edit("Change " + key, [&](document::Operation& o) {
                        o.parameters["load_limit"] =
                            angle ? strategies::loadLimitOf(degToRad(v.get<double>()), engagedTool)
                                  : v.get<double>();
                        o.parameters.erase("max_engagement");
                        o.formulas.erase("load_limit");
                        o.formulas.erase("max_engagement");
                    });
                };
            }
            QWidget* editor =
                createParamEditor(info->withDefaults(def, op.parameters), current, unit_, changed,
                                  selectedTool, formula ? &*formula : nullptr);
            editor->setObjectName(QStringLiteral("param_") + QString::fromStdString(key));
            // A turning height's offset goes under its reference, as milling's (#449).
            const bool offset =
                op.type.rfind("turn_", 0) == 0 && tab == heights && key.ends_with("_offset");
            if (tab == cutting && key == "spindle_rpm") {
                QWidget* speed = constantRpmCuttingSpeed(def);
                if (spindleRow >= 0) {
                    cutting->insertRow(spindleRow++, tr("Cutting speed"), speed);
                } else {
                    cutting->addRow(tr("Cutting speed"), speed);
                }
            }
            int endFeedRow = -1; // part-off: its End feed distance under the end feed (#372)
            for (int row = 0; key == "slow_distance" && row < cutting->rowCount(); ++row) {
                const QLayoutItem* field = cutting->itemAt(row, QFormLayout::FieldRole);
                if (field && field->widget() &&
                    field->widget()->objectName() == QLatin1String("partOffEndFeed")) {
                    endFeedRow = row + 1;
                }
            }
            if (tab == cutting && spindleRow >= 0 &&
                (key == "css" || key == "max_rpm" || key == "spindle_rpm")) {
                cutting->insertRow(spindleRow++, trStrategy(def.label), editor);
            } else if (tab == cutting && endFeedRow >= 0) {
                cutting->insertRow(endFeedRow, trStrategy(def.label), editor);
            } else if (tab == settings) {
                settingsRows.push_back({key, trStrategy(def.label), editor});
            } else if (tab == heights && isCollisionParam(key)) {
                collisionRows.push_back({key, trStrategy(def.label), editor});
            } else {
                tab->addRow(offset ? QString() : trStrategy(def.label), editor);
            }
            if (boundary && key == strategies::kBoundaryKey &&
                strategies::selectsGeometry(*info, op.parameters)) {
                buildGeometry(geometry, op, strategies::geometryUseOf(*info, op.parameters), setup);
            }
            if (boundary && key == strategies::kBoundaryKey &&
                strategies::ParamReader(*info, op.parameters).choice(key) == "sketch") {
                // Which sketch: its closed profiles are the boundary (DL-0105).
                auto* choose = new QComboBox();
                choose->setObjectName(QStringLiteral("boundarySketch"));
                choose->addItem(tr("(choose a sketch)"), QString());
                for (const document::Sketch& sk : p.sketches) {
                    choose->addItem(qs(sk.name), QString::fromStdString(sk.id.toString()));
                    if (op.boundarySketch == sk.id) {
                        choose->setCurrentIndex(choose->count() - 1);
                    }
                }
                choose->setToolTip(tr("The sketch whose closed profiles are the machining "
                                      "boundary. New Sketch (in the Setup menu, or the project "
                                      "tree's menu) draws one, on a face picked in the view."));
                connect(choose, &QComboBox::activated, this, [edit, choose](int) {
                    const auto sketchId =
                        Uuid::parse(choose->currentData().toString().toStdString());
                    edit("Choose boundary sketch",
                         [&](document::Operation& o) { o.boundarySketch = sketchId; });
                });
                geometry->addRow(tr("Sketch"), choose);
            }
        }
    }
    buildHeightProblems(heights, op, setup);
    buildLimits(heights, op, setup);
    if (!collisionRows.empty()) {
        QFormLayout* group = addFoldGroup(heights, QStringLiteral("collisions"), tr("Collisions"));
        for (const HeldRow& row : collisionRows) {
            group->addRow(row.label, row.editor);
        }
    }
    // The Settings tab: a lathe's live tool axes first, then the operation's groups in order,
    // then what no group names, in the strategy's order. Multiple step downs brings its Step down
    // under it while it is on.
    {
        std::vector<bool> placed(settingsRows.size(), false);
        const bool stepDowns =
            info && info->find(strategies::kMultipleStepDownsKey) &&
            strategies::ParamReader(*info, op.parameters).flag(strategies::kMultipleStepDownsKey);
        const auto place = [&](std::size_t i, QFormLayout* into) {
            into->addRow(settingsRows[i].label, settingsRows[i].editor);
            placed[i] = true;
            if (stepDowns && settingsRows[i].key == strategies::kMultipleStepDownsKey) {
                buildStepDown(into, op, selectedTool);
            }
        };
        const auto find = [&](std::string_view key) -> std::optional<std::size_t> {
            for (std::size_t i = 0; i < settingsRows.size(); ++i) {
                if (!placed[i] && settingsRows[i].key == key) {
                    return i;
                }
            }
            return std::nullopt;
        };
        for (const std::string_view key : {"live_axes", "live_c"}) {
            if (const auto i = find(key)) {
                place(*i, settings);
            }
        }
        for (const SettingsGroup& group : settingsGroups(op.type)) {
            std::vector<std::size_t> rows;
            for (const std::string_view key : group.keys) {
                if (const auto i = find(key)) {
                    rows.push_back(*i);
                }
            }
            if (rows.empty()) {
                continue; // nothing of it applies now
            }
            QFormLayout* into =
                group.id.empty()
                    ? settings
                    : addFoldGroup(
                          settings,
                          QString::fromLatin1(group.id.data(), static_cast<int>(group.id.size())),
                          tr(group.title));
            for (const std::size_t i : rows) {
                place(i, into);
            }
        }
        for (std::size_t i = 0; i < settingsRows.size(); ++i) {
            if (!placed[i]) {
                place(i, settings);
            }
        }
    }
    buildPostOptions(settings, op, setup);
    if (tabs_) {
        // The limits' rings and the heights' planes show with the Heights tab (#195).
        connect(tabs_, &QTabWidget::currentChanged, this, [this] { showHeightsOverlay(); });
    }

    finishTabs();
}

void PropertyPanel::buildStepDown(QFormLayout* form, const document::Operation& op,
                                  const tooling::Tool* tool) {
    // The step down is the cutting preset's axial depth (ap) until the operation changes it.
    const tooling::CuttingPreset* preset =
        tool && op.presetId ? tool->findPreset(*op.presetId) : nullptr;
    if (!preset) {
        form->addRow(tr("Step down"), new QLabel(tr("Choose a cutting preset")));
        return;
    }
    const double presetValue = preset->axialDepth;
    auto* s = operationLength(op.presetOverrides.axialDepth.value_or(presetValue), unit_, 0.0);
    s->setObjectName(QStringLiteral("param_step_down"));
    s->setToolTip(tr("Depth of each level, from the cutting preset's axial depth (ap) until "
                     "changed here for this operation"));
    const Uuid id = op.id;
    connect(s, &LengthSpinBox::mmChanged, this, [this, id, presetValue](double v) {
        commit("Change step down", [&](Project& pr) {
            if (document::Operation* o = pr.findOperation(id)) {
                o->presetOverrides.axialDepth =
                    std::abs(v - presetValue) <= 1e-9 * std::max(1.0, std::abs(presetValue))
                        ? std::nullopt
                        : std::optional(v);
                o->formulas.erase("preset_overrides.axial_depth"); // a value typed replaces it
            }
        });
    });
    enableOperationFormula(s, op, "preset_overrides.axial_depth");
    form->addRow(tr("Step down"), s);
}

void PropertyPanel::buildTransferPickOff(QFormLayout* form, const document::Operation& op,
                                         const Setup& setup) {
    // Where Z2 takes the part, and by how much of it: what the grip and the setups give.
    const Project& p = doc_->project();
    QString text;
    try {
        const machine::Machine& machine = document::machineFor(p, setup);
        const Setup* target = document::transferTarget(p, setup);
        if (!machine.lathe || !machine.lathe->subSpindle) {
            text = tr("The machine has no sub-spindle");
        } else if (!target) {
            text = tr("No setup on the sub-spindle takes its stock from this one");
        } else {
            CancelToken cancel;
            const double grip = document::transferGrip(op, machine);
            const auto z2 = document::pickOffZ2(*doc_, setup, *target, machine, cancel);
            const QString gripText =
                tr("grip %1%2")
                    .arg(formatLength(grip, unit_))
                    .arg(strategies::ParamReader(*strategies::findStrategy(op.type), op.parameters)
                                     .number("grip") > 0.0
                             ? QString()
                             : tr(", the machine's"));
            text = z2 ? tr("Z2 %1 (%2), for setup '%3'")
                            .arg(formatLength(*z2, unit_), gripText, qs(target->name))
                      : tr("The part does not line up with setup '%1'").arg(qs(target->name));
        }
    } catch (const Error& e) {
        text = qs(e.what());
    }
    auto* label = new QLabel(text);
    label->setWordWrap(true);
    label->setObjectName(QStringLiteral("transferPickOff"));
    label->setToolTip(tr("Where the sub-spindle takes the part: Z2 in the machine's own, from the "
                         "grip and where the two setups put the part"));
    form->addRow(tr("Takes the part at"), label);
}

void PropertyPanel::refreshToolpathIssues() {
    if (heightsFromToolpath_ && doc_) {
        // A spindle's rings follow its toolpath: built again with it.
        const Setup* owner = nullptr;
        if (const document::Operation* op = doc_->project().findOperation(issuesOperation_, &owner);
            op && owner) {
            try {
                buildHeightPlanes(*op, *owner, document::operationHeights(*doc_, *owner, *op));
            } catch (const Error&) {
                heightPlanes_.clear();
            }
            showHeightsOverlay();
        }
    }
    if (!issuesBox_) {
        return;
    }
    const ToolpathIssues issues =
        toolpathIssues_ ? toolpathIssues_(issuesOperation_) : ToolpathIssues{};
    const bool error = !issues.error.isEmpty();
    const bool contact = std::any_of(issues.fixtureHits.begin(), issues.fixtureHits.end(),
                                     [](const toolpath::FixtureHit& h) { return h.contact; });
    if (!error && issues.warnings.isEmpty() && issues.fixtureHits.empty()) {
        issuesBox_->hide();
        return;
    }
    QString text;
    if (error) {
        text = QStringLiteral("<b>%1</b><br>%2")
                   .arg(tr("No toolpath").toHtmlEscaped(), issues.error.toHtmlEscaped());
    } else {
        if (!issues.fixtureHits.empty()) {
            // Where it reaches the fixtures or workholding (DL-0106): what to do about it, then
            // each place, a link that takes the simulation there.
            const QString bodies =
                QString::fromStdString(document::fixtureHitBodies(issues.fixtureHits, contact));
            text += QStringLiteral("<b>%1</b>")
                        .arg((contact ? tr("Runs into %1: not posted").arg(bodies)
                                      : tr("Closer to %1 than its clearance").arg(bodies))
                                 .toHtmlEscaped());
            for (const std::string& m : document::fixtureHitMessages(issues.fixtureHits, unit_)) {
                text += QStringLiteral("<br>") + QString::fromStdString(m).toHtmlEscaped();
            }
            constexpr std::size_t kListed = 20;
            const std::size_t n = issues.fixtureHits.size();
            for (std::size_t i = 0; i < std::min(n, kListed); ++i) {
                text += QStringLiteral("<br>• <a href=\"hit:%1\">%2</a>")
                            .arg(i)
                            .arg(QString::fromStdString(
                                     document::fixtureHitLine(issues.fixtureHits[i], unit_))
                                     .toHtmlEscaped());
            }
            if (n > kListed) {
                text += QStringLiteral("<br>") +
                        tr("and %n more", nullptr, static_cast<int>(n - kListed)).toHtmlEscaped();
            }
            text += QStringLiteral("<br><i>%1</i>")
                        .arg(tr("Click a place to see it in the simulation.").toHtmlEscaped());
        }
        if (!issues.warnings.isEmpty()) {
            if (!text.isEmpty()) {
                text += QStringLiteral("<br><br>");
            }
            text += QStringLiteral("<b>%1</b>")
                        .arg(tr("%n warning(s)", nullptr, static_cast<int>(issues.warnings.size()))
                                 .toHtmlEscaped());
            for (const QString& w : issues.warnings) {
                text += QStringLiteral("<br>• ") + w.toHtmlEscaped();
            }
        }
    }
    issuesBox_->setText(text);
    issuesBox_->setProperty("severity",
                            error || contact ? QStringLiteral("error") : QStringLiteral("warning"));
    // Light and dark themes alike: a tinted box with a strong border, text in the theme's colour.
    issuesBox_->setStyleSheet(
        error || contact
            ? QStringLiteral("QLabel { background: rgba(215, 60, 50, 40); border: 1px solid "
                             "rgb(215, 60, 50); border-radius: 4px; padding: 6px; }")
            : QStringLiteral("QLabel { background: rgba(240, 170, 40, 45); border: 1px solid "
                             "rgb(225, 150, 20); border-radius: 4px; padding: 6px; }"));
    issuesBox_->show();
}

bool PropertyPanel::toolSuitsOperation(const std::string& operationType, const tooling::Tool& t) {
    // Turning operations take turning tools, the others milling tools; probing operations
    // probes, and only they do (DL-0090); a bar pull a puller, and only it (DL-0091).
    const bool turningOperation = operationType.rfind("turn_", 0) == 0;
    const bool probingOperation = strategies::isProbingStrategy(operationType);
    const bool puller = t.type == tooling::ToolType::BarPuller;
    return operationType == "bar_pull"
               ? puller
               : !puller && tooling::isTurningTool(t.type) == turningOperation &&
                     (t.type == tooling::ToolType::Probe) == probingOperation;
}

} // namespace ocam::gui
