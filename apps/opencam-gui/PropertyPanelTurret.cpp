// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Properties panel's turret of a lathe setup.

#include "ComboLists.hpp"
#include "FoldSection.hpp"
#include "LatheFittingsDialog.hpp"
#include "MachineLibrary.hpp"
#include "ParamEditors.hpp"
#include "PostChoices.hpp"
#include "PostLibrary.hpp"
#include "PropertyPanel.hpp"
#include "PropertyPanelInternal.hpp"
#include "ToolLibraries.hpp"
#include "Units.hpp"
#include "ViewColors.hpp"
#include "WorkholdingLibrary.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/LatheMachine.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>

#include <QButtonGroup>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <algorithm>
#include <functional>
#include <set>
#include <utility>
#include <vector>

namespace ocam::gui {

void PropertyPanel::setTurretStation(int station) {
    turretStation_ = station;
    if (QWidget* page = widget()) {
        if (auto* button =
                page->findChild<QToolButton*>(QStringLiteral("setupStationRow%1").arg(station))) {
            button->setChecked(true);
        }
    }
}

void PropertyPanel::selectTurretStation(int station) {
    setTurretStation(station);
    emit turretStationSelected(station);
}

void PropertyPanel::buildTurretSummary(QFormLayout* form, const Setup& setup,
                                       const machine::Machine& machine) {
    const document::TurretLoad load = document::turretLoad(*doc_, setup, machine);
    const document::Project& p = doc_->project();
    // A line a station that has something on it: its block, its tool.
    QStringList lines;
    std::set<int> numbers;
    for (const document::StationBlock& b : setup.turretBlocks) {
        numbers.insert(b.station);
    }
    for (const document::TurretStation& s : load.stations) {
        numbers.insert(s.station);
    }
    for (const int n : numbers) {
        QStringList what;
        for (const document::StationBlock& b : setup.turretBlocks) {
            if (b.station == n) {
                const document::LatheFitting* f = p.findFitting(b.block);
                what << (f ? qs(f->name) : tr("a block not in the project"));
            }
        }
        for (const document::TurretStation& s : load.stations) {
            if (s.station == n) {
                const tooling::Tool* t = p.tools.findTool(s.tool);
                what << (t ? QStringLiteral("T%1  %2").arg(t->number).arg(qs(t->name))
                           : qs(s.name));
            }
        }
        lines << tr("%1: %2").arg(n).arg(what.join(QStringLiteral(", ")));
    }
    auto* summary = new QLabel(lines.isEmpty() ? tr("Nothing on the stations yet.")
                                               : lines.join(QLatin1Char('\n')));
    summary->setObjectName(QStringLiteral("setupTurretSummary"));
    summary->setWordWrap(true);
    summary->setToolTip(tr("Station: its block, its tool. Set them up in the turret window."));
    form->addRow(summary);
    for (const std::string& problem : load.problems) {
        auto* warn = new QLabel(qs(problem));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(warn);
    }
    auto* open = new QPushButton(tr("Turret setup..."));
    open->setObjectName(QStringLiteral("setupTurretWindow"));
    open->setToolTip(tr("Choose each station's block and tool, and their stickout, in a window "
                        "of its own beside the turret preview: the machine with every block and "
                        "tool where the simulation puts them, the chosen station turned to the "
                        "work."));
    const Uuid id = setup.id;
    connect(open, &QPushButton::clicked, this,
            [this, id] { emit turretWindowRequested(id, turretStation_); });
    form->addRow(open);
}

void PropertyPanel::buildTurret(QFormLayout* form, const Setup& setup,
                                const machine::Machine& machine) {
    if (!turretOnly_) {
        buildTurretSummary(form, setup, machine);
        return;
    }
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label,
                           const std::function<void(document::Setup&)>& change) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                change(*s);
            }
        });
    };
    /// The setup's entry for a tool, added when it has none.
    auto entryOf = [](document::Setup& s, const Uuid& tool) -> document::TurretEntry& {
        const auto it =
            std::find_if(s.turret.begin(), s.turret.end(),
                         [&](const document::TurretEntry& e) { return e.tool == tool; });
        if (it != s.turret.end()) {
            return *it;
        }
        document::TurretEntry entry;
        entry.tool = tool;
        s.turret.push_back(entry);
        return s.turret.back();
    };
    const document::TurretLoad load = document::turretLoad(*doc_, setup, machine);

    // Two lines per tool: the panel is narrow.
    auto* table = new QWidget;
    table->setObjectName(QStringLiteral("setupTurretTable"));
    auto* grid = new QGridLayout(table);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(kFieldSpacing);
    grid->setVerticalSpacing(kRowSpacing);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    int row = 0;
    auto* stationHead = new QLabel(tr("Station"));
    stationHead->setToolTip(
        tr("Evenly spaced round the turret, as many as the machine has. A tool's "
           "number is its station: the program calls it by it (T0303 for 3)."));
    auto* blockHead = new QLabel(tr("Block on it"));
    blockHead->setToolTip(tr(
        "The tooling block on the station, from the library. It is drawn on "
        "the turret, checked for collisions, and its tool sits in it. With none, a tool sits where "
        "the machine's turret has such a tool."));
    auto* toolHead = new QLabel(tr("Tool in it"));
    toolHead->setToolTip(
        tr("The tool on the station. Choosing one gives it the station's number, everywhere in "
           "the project; a tool there before takes the chosen tool's old number. A tool no "
           "operation of this setup uses rides along: (no tool) takes it out."));
    grid->addWidget(stationHead, row, 0);
    grid->addWidget(blockHead, row, 1);
    grid->addWidget(toolHead, row, 2);
    ++row;
    const QString lies = tr("Across the spindle (a shank along X), or along it (a bar or a drill)");
    const QString toSpindle =
        tr("From the turret's centre towards the spindle, in the working position: what the "
           "machine's tool setter would say. It starts from the machine's turret sizes.");
    const QString alongZ = tr("From the turret's centre along Z, in the working position. Negative "
                              "is towards the chuck.");

    // What can go on a station: the project's blocks, then the library's. Only the blocks that
    // fit are offered; one already there stays, said.
    enum BlockSource { NoBlock, ProjectBlock, LibraryBlock, ManageBlocks };
    static constexpr int kSourceRole = Qt::UserRole + 1;
    std::vector<document::FittingPackage> library;
    for (document::FittingPackage& pkg : LatheFittingLibrary::load()) {
        const document::LatheFitting* own = doc_->project().findFitting(pkg.fitting.id);
        if (pkg.fitting.kind == document::LatheFitting::Kind::Block &&
            (!own || *own != pkg.fitting)) {
            library.push_back(std::move(pkg));
        }
    }
    using Fits = std::function<bool(const document::LatheFitting&)>;
    using Chosen = std::function<void(document::Setup&, const std::optional<Uuid>&)>;
    const auto fittingBox = [&](int station, const Fits& fits, const std::optional<Uuid>& current,
                                const QString& none, const QString& misfit,
                                const std::function<QString(int)>& leftOut, const QString& label,
                                const Chosen& chosen) {
        auto* box = new QComboBox;
        box->setToolTip(blockHead->toolTip());
        box->addItem(none);
        box->setItemData(0, static_cast<int>(NoBlock), kSourceRole);
        int notFitting = 0;
        for (const document::LatheFitting& f : doc_->project().fittings) {
            if (f.kind != document::LatheFitting::Kind::Block) {
                continue;
            }
            const bool ok = fits(f);
            notFitting += ok ? 0 : 1;
            if (ok || (current && *current == f.id)) {
                box->addItem(ok ? qs(f.name) : misfit.arg(qs(f.name)), qs(f.id.toString()));
                box->setItemData(box->count() - 1, static_cast<int>(ProjectBlock), kSourceRole);
            }
        }
        bool fromLibrary = false;
        for (const document::FittingPackage& pkg : library) {
            if (!fits(pkg.fitting)) {
                ++notFitting;
                continue;
            }
            if (!std::exchange(fromLibrary, true)) {
                // Where the rest come from, said once: each name comes first.
                addListHeading(box, tr("In your library"));
            }
            box->addItem(qs(pkg.fitting.name), qs(pkg.fitting.id.toString()));
            box->setItemData(box->count() - 1, static_cast<int>(LibraryBlock), kSourceRole);
            box->setItemData(box->count() - 1,
                             tr("%1\nIn your library: copied into the project when chosen")
                                 .arg(qs(pkg.fitting.name)),
                             Qt::ToolTipRole);
        }
        if (notFitting > 0) {
            box->insertSeparator(box->count());
            box->addItem(tr("(%n more that do not fit)", nullptr, notFitting));
            box->setItemData(box->count() - 1, static_cast<int>(NoBlock), kSourceRole);
            box->setItemData(box->count() - 1, leftOut(notFitting), Qt::ToolTipRole);
            box->setItemData(box->count() - 1, 0, Qt::UserRole - 1); // disabled
        }
        box->insertSeparator(box->count());
        box->addItem(tr("Manage blocks..."));
        box->setItemData(box->count() - 1, static_cast<int>(ManageBlocks), kSourceRole);
        for (int i = 0; current && i < box->count(); ++i) {
            if (box->itemData(i, kSourceRole).toInt() == ProjectBlock &&
                box->itemData(i).toString() == qs(current->toString())) {
                box->setCurrentIndex(i);
            }
        }
        // Its row is the one chosen, for the turret preview (connected first: called first).
        connect(box, &QComboBox::activated, this,
                [this, station] { selectTurretStation(station); });
        connect(box, &QComboBox::activated, this, [this, id, box, library, label, chosen](int i) {
            const auto source = static_cast<BlockSource>(box->itemData(i, kSourceRole).toInt());
            const auto blockId = Uuid::parse(ss(box->itemData(i).toString()));
            if (source == ManageBlocks) {
                // Once the list is done with its signal: the library rebuilds this page.
                QTimer::singleShot(0, this, [this] { emit manageFittingsRequested(); });
                return;
            }
            std::optional<document::LatheFitting> taken;
            if (source == LibraryBlock && blockId) {
                const auto it = std::find_if(library.begin(), library.end(),
                                             [&](const document::FittingPackage& pkg) {
                                                 return pkg.fitting.id == *blockId;
                                             });
                try {
                    doc_->keepFittingFile(*it);
                } catch (const Error& e) {
                    QMessageBox::warning(this, tr("Turret"), QString::fromUtf8(e.what()));
                    return;
                }
                taken = it->fitting;
            }
            commit(ss(label), [&](Project& p) {
                putFitting(p, taken);
                if (Setup* st = p.findSetup(id)) {
                    chosen(*st, source != NoBlock ? blockId : std::nullopt);
                }
            });
        });
        return box;
    };
    const auto entryAt = [](document::Setup& st, int number) {
        return std::find_if(st.turretBlocks.begin(), st.turretBlocks.end(),
                            [&](const document::StationBlock& b) { return b.station == number; });
    };
    const auto blockBox = [&](int number) {
        QStringList takes;
        for (const std::string& name : machine.lathe->turret.blockMountsAt(number)) {
            takes << qs(name);
        }
        const auto here =
            std::find_if(setup.turretBlocks.begin(), setup.turretBlocks.end(),
                         [&](const document::StationBlock& b) { return b.station == number; });
        auto* box = fittingBox(
            number,
            [&machine, number](const document::LatheFitting& f) {
                return !document::mountMismatch(f, machine, number);
            },
            here != setup.turretBlocks.end() ? std::optional<Uuid>(here->block) : std::nullopt,
            tr("(no block)"), tr("%1 (does not fit this station)"),
            [takes](int n) {
                return tr("%n more blocks that the station does not take: it takes %1", nullptr, n)
                    .arg(takes.join(QStringLiteral(", ")));
            },
            tr("Change a station's block"),
            [entryAt, number](document::Setup& st, const std::optional<Uuid>& blockId) {
                const auto it = entryAt(st, number);
                if (it != st.turretBlocks.end()) {
                    st.turretBlocks.erase(it);
                }
                if (blockId) {
                    st.turretBlocks.push_back({number, *blockId});
                }
            });
        box->setObjectName(QStringLiteral("setupStationBlock%1").arg(number));
        return box;
    };
    // A station's tool: any of the project's tools. Choosing one gives it the station's number;
    // a tool there before takes its old one.
    std::set<Uuid> usedTools;
    for (const document::TurretStation& s : load.stations) {
        if (s.used) {
            usedTools.insert(s.tool);
        }
    }
    const auto toolBox = [&](int number) {
        auto* box = new QComboBox;
        box->setObjectName(QStringLiteral("setupStationTool%1").arg(number));
        box->setToolTip(toolHead->toolTip());
        const auto here =
            std::find_if(load.stations.begin(), load.stations.end(),
                         [&](const document::TurretStation& s) { return s.station == number; });
        const bool holds = here != load.stations.end();
        box->addItem(tr("(no tool)"));
        if (holds && here->used) {
            // An operation of the setup uses it: it goes to another station, not out.
            box->setItemData(0, 0, Qt::UserRole - 1); // disabled
        }
        // A block on the station takes the tools of its kind: live tools in a driven holder,
        // static ones in a static holder (#278). The tool there stays, its problem said.
        const auto blockHere =
            std::find_if(setup.turretBlocks.begin(), setup.turretBlocks.end(),
                         [&](const document::StationBlock& b) { return b.station == number; });
        const document::LatheFitting* block = blockHere != setup.turretBlocks.end()
                                                  ? doc_->project().findFitting(blockHere->block)
                                                  : nullptr;
        int otherKind = 0;
        for (const tooling::Tool& t : doc_->project().tools.tools) {
            const bool there = holds && here->tool == t.id;
            if (block && !there && tooling::isLive(t) != block->driven) {
                ++otherKind;
                continue;
            }
            box->addItem(there && !here->used
                             ? tr("T%1  %2 (not used here)").arg(t.number).arg(qs(t.name))
                             : QStringLiteral("T%1  %2").arg(t.number).arg(qs(t.name)),
                         qs(t.id.toString()));
            if (there) {
                box->setCurrentIndex(box->count() - 1);
            }
        }
        if (otherKind > 0) {
            box->insertSeparator(box->count());
            box->addItem(
                block->driven
                    ? tr("(%n static tools: the block is a driven holder)", nullptr, otherKind)
                    : tr("(%n live tools: the block is a static holder)", nullptr, otherKind));
            box->setItemData(box->count() - 1, 0, Qt::UserRole - 1); // disabled
        }
        const std::optional<Uuid> current = holds ? std::optional<Uuid>(here->tool) : std::nullopt;
        connect(box, &QComboBox::activated, this,
                [this, id, edit, entryOf, box, number, current, usedTools](int i) {
                    selectTurretStation(number);
                    const auto chosen = Uuid::parse(ss(box->itemData(i).toString()));
                    if (!chosen) {
                        if (current && !usedTools.contains(*current)) {
                            edit("Take a tool out of the turret", [&](document::Setup& st) {
                                std::erase_if(st.turret, [&](const document::TurretEntry& e) {
                                    return e.tool == *current;
                                });
                            });
                        }
                        return;
                    }
                    if (current && *current == *chosen) {
                        return;
                    }
                    commit("Put a tool on a station", [&](Project& pr) {
                        tooling::Tool* tool = pr.tools.findTool(*chosen);
                        if (!tool) {
                            return;
                        }
                        const int from = tool->number;
                        for (tooling::Tool& other : pr.tools.tools) {
                            if (other.id != *chosen && other.number == number) {
                                other.number = from;
                            }
                        }
                        tool->number = number;
                        if (!usedTools.contains(*chosen)) {
                            if (Setup* s = pr.findSetup(id)) {
                                (void)entryOf(*s, *chosen); // rides along
                            }
                        }
                    });
                });
        return box;
    };
    const int lastStation =
        std::max(machine.toolCapacity, load.stations.empty() ? 0 : load.stations.back().station);
    auto* rows = new QButtonGroup(table);
    rows->setExclusive(true);
    for (int number = 1; number <= lastStation; ++number) {
        // The station's number chooses its row: the turret preview shows it.
        auto* label = new QToolButton;
        label->setObjectName(QStringLiteral("setupStationRow%1").arg(number));
        label->setText(QString::number(number));
        label->setCheckable(true);
        label->setAutoRaise(true);
        label->setChecked(number == turretStation_);
        label->setToolTip(stationHead->toolTip() + QStringLiteral("\n\n") +
                          tr("Click to see the station in the turret preview."));
        rows->addButton(label, number);
        connect(label, &QToolButton::clicked, this,
                [this, number] { selectTurretStation(number); });
        grid->addWidget(label, row, 0);
        if (number <= machine.toolCapacity) {
            grid->addWidget(blockBox(number), row, 1);
        }
        grid->addWidget(toolBox(number), row, 2);
        ++row;
        for (const document::TurretStation& s : load.stations) {
            if (s.station != number) {
                continue;
            }
            const Uuid tool = s.tool;
            if (s.block) {
                // Through its block: how far it sticks out, and where that leaves the tip.
                // The tool's stickout: from the block's tool mount (on a holder, its mouth: the
                // front face the tool comes out of) to the tip, along the tool.
                const QString stickoutTip =
                    tr("How far the tool's tip stands out beyond the block's tool mount, along "
                       "the tool: for a turning holder, from the face its shank comes out of to "
                       "the tip. The block holds the tool %1 the spindle.")
                        .arg(s.across ? tr("across") : tr("along"));
                auto* stickoutLabel = new QLabel(tr("Stickout"));
                stickoutLabel->setToolTip(stickoutTip);
                grid->addWidget(stickoutLabel, row, 0);
                auto* overhang = new LengthSpinBox(s.overhang, unit_, 0.0, 5000.0);
                overhang->setObjectName(QStringLiteral("setupTurretOverhang"));
                overhang->setToolTip(stickoutTip);
                connect(overhang, &LengthSpinBox::mmChanged, this, [edit, entryOf, tool](double v) {
                    edit("Change a tool's stickout",
                         [&](document::Setup& st) { entryOf(st, tool).overhang = v; });
                });
                // A formula (DL-0126) sets the stickout the setup's own, from the block's.
                enableSetupFormula(overhang, setup, "turret." + tool.toString() + ".overhang",
                                   [entryOf, tool, now = s.overhang](document::Setup& st) {
                                       document::TurretEntry& e = entryOf(st, tool);
                                       e.overhang = e.overhang.value_or(now);
                                   });
                grid->addWidget(overhang, row, 1);
                auto* tip = new QLabel(
                    tr("Tip %1, %2")
                        .arg(formatLength(s.tip.x(), unit_), formatLength(s.tip.y(), unit_)));
                tip->setToolTip(tr("From the turret's centre: towards the spindle, and along Z. "
                                   "From the block."));
                grid->addWidget(tip, row, 2);
            } else {
                auto* liesBox = new QComboBox;
                liesBox->addItem(tr("Across"));
                liesBox->addItem(tr("Along"));
                liesBox->setCurrentIndex(s.across ? 0 : 1);
                liesBox->setToolTip(lies);
                connect(liesBox, &QComboBox::activated, this, [edit, entryOf, tool](int index) {
                    edit("Change how a tool lies in the turret",
                         [&](document::Setup& st) { entryOf(st, tool).across = index == 0; });
                });
                grid->addWidget(liesBox, row, 0);
                auto tipBox = [&](int column, double value, bool towardsSpindle,
                                  const QString& tip) {
                    auto* box = new LengthSpinBox(value, unit_, -5000.0, 5000.0);
                    box->setToolTip(tip);
                    const Vec2 from = s.tip;
                    connect(box, &LengthSpinBox::mmChanged, this,
                            [edit, entryOf, tool, from, towardsSpindle](double v) {
                                edit("Change a tool's tip in the turret", [&](document::Setup& st) {
                                    document::TurretEntry& e = entryOf(st, tool);
                                    Vec2 now = e.tip.value_or(from);
                                    (towardsSpindle ? now.x() : now.y()) = v;
                                    e.tip = now;
                                });
                            });
                    enableSetupFormula(box, setup,
                                       "turret." + tool.toString() +
                                           (towardsSpindle ? ".tip_x" : ".tip_z"),
                                       [entryOf, tool, from](document::Setup& st) {
                                           document::TurretEntry& e = entryOf(st, tool);
                                           e.tip = e.tip.value_or(from);
                                       });
                    grid->addWidget(box, row, column);
                };
                tipBox(1, s.tip.x(), true, toSpindle);
                tipBox(2, s.tip.y(), false, alongZ);
            }
            ++row;
            if (s.used && (s.tipSet || s.acrossSet)) {
                auto* reset = new QPushButton(tr("Reset"));
                reset->setObjectName(QStringLiteral("setupTurretReset"));
                reset->setToolTip(tr("Back to where the machine's turret or its block has such a "
                                     "tool"));
                connect(reset, &QPushButton::clicked, this, [edit, tool] {
                    edit("Change a tool's place in the turret", [&](document::Setup& st) {
                        std::erase_if(st.turret, [&](const document::TurretEntry& e) {
                            return e.tool == tool;
                        });
                    });
                });
                grid->addWidget(reset, row, 2);
                ++row;
            }
        }
    }
    form->addRow(table);
    for (const std::string& problem : load.problems) {
        auto* warn = new QLabel(qs(problem));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    }
    // A tool that rides along: in the turret, without an operation here.
    auto* add = new QComboBox;
    add->setObjectName(QStringLiteral("setupTurretAdd"));
    add->addItem(tr("Put another tool in the turret..."));
    for (const tooling::Tool& t : doc_->project().tools.tools) {
        const bool inTurret =
            std::any_of(load.stations.begin(), load.stations.end(),
                        [&](const document::TurretStation& s) { return s.tool == t.id; });
        if (!inTurret) {
            add->addItem(QStringLiteral("T%1  %2").arg(t.number).arg(qs(t.name)),
                         qs(t.id.toString()));
        }
    }
    add->setToolTip(tr("A tool that stays in the turret while this setup runs although none of "
                       "its operations uses it, such as a long boring bar or a drill: it is drawn "
                       "on the turret and checked for collisions as the turret moves and "
                       "indexes. Take it out again with its Take out button."));
    connect(add, &QComboBox::activated, this, [edit, entryOf, add](int index) {
        if (index > 0) {
            const auto tool = Uuid::parse(ss(add->itemData(index).toString()));
            if (tool) {
                edit("Add a tool to the turret",
                     [&](document::Setup& st) { (void)entryOf(st, *tool); });
            }
        }
    });
    form->addRow(QString(), add);

    if (machine.lathe->subSpindle) {
        auto* spindle = new QComboBox;
        spindle->setObjectName(QStringLiteral("setupSpindle"));
        spindle->addItem(tr("Main spindle"));
        spindle->addItem(tr("Sub-spindle"));
        spindle->setCurrentIndex(document::onSubSpindle(setup) ? 1 : 0);
        spindle->setToolTip(
            tr("Which spindle holds the work. On the sub-spindle the setup's Z runs "
               "towards the main spindle: set its WCS turned round. Simulated and "
               "checked; no post writes it yet, so posting it is refused."));
        connect(spindle, &QComboBox::activated, this, [edit](int index) {
            edit("Change spindle", [&](document::Setup& st) {
                document::SetupPlacement p = st.placement.value_or(document::SetupPlacement{});
                p.carrier = index == 1 ? "C2" : "C";
                st.placement = p;
            });
        });
        form->addRow(tr("Spindle"), spindle);
    }
    auto* along = new LengthSpinBox(setup.placement ? setup.placement->offset.z() : 0.0, unit_,
                                    -5000.0, 5000.0);
    along->setObjectName(QStringLiteral("setupWorkAlong"));
    along->setToolTip(tr("Moves the work along the spindle from where its chuck holds it: its held "
                         "end at the nose with a chuck of the setup's own, or in the machine's "
                         "chuck by its grip"));
    connect(along, &LengthSpinBox::mmChanged, this, [edit](double v) {
        edit("Move the work along the spindle", [&](document::Setup& st) {
            document::SetupPlacement p = st.placement.value_or(document::SetupPlacement{});
            if (p.carrier.empty()) {
                p.carrier = "C";
            }
            p.offset.z() = v;
            st.placement = p;
        });
    });
    enableSetupFormula(along, setup, "placement_offset_z", [](document::Setup& st) {
        document::SetupPlacement p = st.placement.value_or(document::SetupPlacement{});
        if (p.carrier.empty()) {
            p.carrier = "C";
        }
        st.placement = p;
    });
    form->addRow(tr("Work along the spindle"), along);
}

} // namespace ocam::gui
