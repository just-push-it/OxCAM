// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Properties panel's setup page: the stock, the lathe's supports, the workholding, the
// stock's axes and the WCS.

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
#include <ocam/document/Generate.hpp>
#include <ocam/document/LatheMachine.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Probing.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <algorithm>
#include <functional>
#include <numbers>
#include <utility>
#include <vector>

namespace ocam::gui {

void PropertyPanel::buildSetup(const Setup& setup) {
    const Project& p = doc_->project();
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label, std::function<void(Setup&)> change) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                change(*s);
            }
        });
    };

    QFormLayout* form = newForm(tr("Setup"));
    auto* name = new QLineEdit(qs(setup.name));
    connect(name, &QLineEdit::editingFinished, this,
            [edit, name] { edit("Rename setup", [&](Setup& s) { s.name = ss(name->text()); }); });
    form->addRow(tr("Name"), name);

    auto* model = new QComboBox;
    model->setObjectName(QStringLiteral("setupModel"));
    model->addItem(tr("(none)"));
    for (const auto& m : p.models) {
        // A stock model is never the part (it is what the part is machined out of).
        if (m.id != setup.modelId && document::isStockModel(p, m.id)) {
            continue;
        }
        model->addItem(qs(m.name), qs(m.id.toString()));
    }
    model->setCurrentIndex(
        setup.modelId ? std::max(0, model->findData(qs(setup.modelId->toString()))) : 0);
    connect(model, &QComboBox::currentIndexChanged, this, [edit, model] {
        const auto mid = Uuid::parse(ss(model->currentData().toString()));
        edit("Change setup model", [&](Setup& s) { s.modelId = mid; });
    });
    form->addRow(tr("Model"), model);

    // Machine: the project's own machines, then the user's machine library (choosing one of
    // those copies it into the project), then Manage machine library.... The built-in examples
    // are not listed: they are in the library window (Show built-ins), where Use for the setup
    // takes one. A setup already on a built-in shows it, labelled so, until another is chosen.
    enum Source { BuiltIn, InProject, InLibrary, Manage, Missing };
    constexpr int kSourceRole = Qt::UserRole + 1;
    auto* machineBox = new QComboBox;
    machineBox->setObjectName(QStringLiteral("setupMachine"));
    const document::Project& project = doc_->project();
    const machine::Machine* current = document::findMachineFor(project, setup);
    std::vector<machine::Machine> library;
    // The library's machine of the same id as the project's copy the setup uses, when it is
    // newer: a higher revision, or the same one with other contents (a file changed outside the
    // library, which does not count). A copy of a higher revision than the library's is left.
    std::optional<machine::Machine> newer;
    for (auto& entry : MachineLibrary::load()) {
        if (const machine::Machine* own = project.findMachine(entry.machine.id)) {
            if (own == current && entry.machine.revision >= own->revision &&
                *own != entry.machine) {
                newer = std::move(entry.machine);
            }
        } else {
            library.push_back(std::move(entry.machine));
        }
    }
    // Where a machine comes from is the heading over its group, so its name comes first.
    auto addMachine = [&](const QString& text, const machine::Machine& m, Source source,
                          const QString& from) {
        machineBox->addItem(text, qs(m.id));
        machineBox->setItemData(machineBox->count() - 1, static_cast<int>(source), kSourceRole);
        machineBox->setItemData(
            machineBox->count() - 1,
            QStringLiteral("%1\n%2 (%3, %4)")
                .arg(qs(m.name), from, qs(m.id), qs(std::string(machine::toString(m.kinematics)))),
            Qt::ToolTipRole);
    };
    if (current && !project.findMachine(current->id)) {
        // A built-in the setup names (by id, no copy in the project): first, as it is, until
        // another is chosen.
        addMachine(tr("%1 (built-in)").arg(qs(current->name)), *current, BuiltIn,
                   tr("Built in: the others are in Manage machine library..."));
    }
    if (!project.machines.empty()) {
        addListHeading(machineBox, tr("In this project"));
        for (const auto& m : project.machines) {
            addMachine(qs(m.name), m, InProject, tr("In this project"));
        }
    }
    if (!library.empty()) {
        addListHeading(machineBox, tr("In your library"));
        for (const auto& m : library) {
            addMachine(qs(m.name), m, InLibrary,
                       tr("In your library: copied into the project when chosen"));
        }
    }
    machineBox->insertSeparator(machineBox->count());
    machineBox->addItem(tr("Manage machine library..."));
    machineBox->setItemData(machineBox->count() - 1, static_cast<int>(Manage), kSourceRole);
    machineBox->setItemData(machineBox->count() - 1,
                            tr("Your machine library, and OxCAM's built-in machines under Show "
                               "built-ins: choose one there and Use it for this setup"),
                            Qt::ToolTipRole);
    if (!current) {
        // What the setup names shows as it is, until another is chosen: nothing stands in for it.
        machineBox->insertItem(0, tr("Not found: %1").arg(qs(setup.machine)), qs(setup.machine));
        machineBox->setItemData(0, static_cast<int>(Missing), kSourceRole);
    }
    int mi = 0;
    for (int i = 0; current && i < machineBox->count(); ++i) {
        if (machineBox->itemData(i).toString() == qs(current->id) &&
            machineBox->itemData(i, kSourceRole).toInt() != InLibrary) {
            mi = i;
        }
    }
    machineBox->setCurrentIndex(mi);
    connect(machineBox, &QComboBox::currentIndexChanged, this,
            [this, edit, machineBox, mi, library, setupId = setup.id](int i) {
                const auto source =
                    static_cast<Source>(machineBox->itemData(i, kSourceRole).toInt());
                const std::string machineId = machineBox->itemData(i).toString().toStdString();
                if (source == Missing) {
                    return;
                }
                if (source == Manage) {
                    {
                        const QSignalBlocker block(machineBox);
                        machineBox->setCurrentIndex(mi);
                    }
                    // Once the list is done with its signal: the library rebuilds this page,
                    // the list with it.
                    QTimer::singleShot(0, this, [this] { emit manageMachinesRequested(); });
                    return;
                }
                if (source == InLibrary) {
                    const auto it =
                        std::find_if(library.begin(), library.end(),
                                     [&](const machine::Machine& m) { return m.id == machineId; });
                    if (it == library.end()) {
                        return;
                    }
                    const machine::Machine chosen = *it;
                    commit("Use machine " + chosen.name, [&](document::Project& edited) {
                        edited.machines.push_back(chosen);
                        if (Setup* s = edited.findSetup(setupId)) {
                            s->machine = chosen.id;
                        }
                    });
                    return;
                }
                edit("Change machine", [&](Setup& s) { s.machine = machineId; });
            });
    if (!newer) {
        form->addRow(tr("Machine"), machineBox);
    } else {
        // The project keeps its copy (so it opens anywhere) until the user takes the library's:
        // Update, beside the list.
        const machine::Machine* own = project.findMachine(newer->id);
        const int had = own ? own->revision : 0;
        auto* row = new QWidget;
        auto* rowLayout = fieldRow(row);
        rowLayout->addWidget(machineBox, 1);
        auto* update = new QPushButton(tr("Update"));
        update->setObjectName(QStringLiteral("setupMachineUpdate"));
        update->setToolTip(tr("Replace this project's copy of %1 with the machine library's, "
                              "for every setup of the project that uses it (Undo puts it back)")
                               .arg(qs(newer->name)));
        rowLayout->addWidget(update);
        form->addRow(tr("Machine"), row);
        auto* hint = new QLabel(
            newer->revision > had
                ? tr("The machine library has a newer %1: revision %2, this project's is %3.")
                      .arg(qs(newer->name))
                      .arg(newer->revision)
                      .arg(had)
                : tr("The machine library's %1 differs from this project's copy (both revision "
                     "%2): its file was changed outside the library.")
                      .arg(qs(newer->name))
                      .arg(had));
        hint->setObjectName(QStringLiteral("setupMachineNewer"));
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: #c08000"));
        form->addRow(QString(), hint);
        connect(update, &QPushButton::clicked, this, [this, chosen = *newer] {
            commit("Update machine " + chosen.name + " from the library",
                   [&](document::Project& edited) {
                       for (machine::Machine& m : edited.machines) {
                           if (m.id == chosen.id) {
                               m = chosen;
                           }
                       }
                   });
        });
    }
    if (!current) {
        auto* warn = new QLabel(qs(document::machineProblem(project, setup)));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    } else if (const machine::Machine& m = *current; m.isLathe()) {
        // What operations here can ask of the turret: it follows the machine chosen above.
        auto* turret = new QLabel(
            (m.liveTooling
                 ? tr("Live tooling up to %1 rpm, C axis").arg(m.liveMaxSpindle * 60.0, 0, 'f', 0)
                 : tr("No live tooling")) +
            QStringLiteral(", ") + (m.hasYAxis() ? tr("Y axis") : tr("no Y axis")));
        turret->setObjectName(QStringLiteral("setupTurret"));
        turret->setWordWrap(true);
        turret->setToolTip(tr("From the machine (Machine Library). A hole operation with Live "
                              "tool checked needs live tooling, and a hole across the part that "
                              "does not cross its axis needs a Y axis."));
        form->addRow(tr("Turret"), turret);
    }
    if (current && !current->isLathe()) {
        // Where the work sits on the machine (DL-0037): solve, the post and the simulation use it.
        auto* place = new QPushButton(tr("Place on machine..."));
        place->setToolTip(tr("Mount the work on a face, edge or point of the machine (a "
                             "zero-point plate, a rotary table, a faceplate)"));
        connect(place, &QPushButton::clicked, this,
                [this, id] { emit placeOnMachineRequested(id); });
        form->addRow(tr("Placement"), place);
        if (const std::string problem = document::placementProblem(setup, *current);
            !problem.empty()) {
            auto* warn = new QLabel(qs(problem));
            warn->setWordWrap(true);
            warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
            form->addRow(QString(), warn);
        }
    }
    // The usual things first, open, in the order they hang on each other (DL-0103): the part in
    // its stock, the stock in what holds it, and the WCS, which turns without moving either. The
    // rest folds away.
    buildStock(addSection(QStringLiteral("stock"), tr("Stock"), true), setup);
    buildWorkholding(addSection(QStringLiteral("workholding"), tr("Workholding"), true), setup);
    buildWcs(addSection(QStringLiteral("wcs"), tr("WCS"), true), setup);
    if (current && current->isLathe()) {
        buildLatheSupports(
            addSection(QStringLiteral("supports"), tr("Tailstock and supports"), false), setup);
        if (current->lathe) {
            buildTurret(addSection(QStringLiteral("turret"), tr("Turret: tools and blocks"), false),
                        setup, *current);
        }
    }

    // Fixtures: models that hold the part. Milling toolpaths keep the tool and its holder clear
    // of them.
    form = addSection(QStringLiteral("fixtures"),
                      setup.fixtures.empty()
                          ? tr("Fixtures")
                          : tr("Fixtures (%1)").arg(static_cast<int>(setup.fixtures.size())),
                      false);
    const Setup* linkedSource = document::workholdingSource(p, setup);
    if (linkedSource) {
        form->addRow(QString(), linkedNote(*linkedSource));
    }
    for (const auto& m : p.models) {
        if (setup.modelId == m.id ||
            (setup.stock.kind == StockKind::Model && setup.stock.model == m.id)) {
            continue;
        }
        auto* box = new QCheckBox(qs(m.name));
        box->setChecked(std::find(setup.fixtures.begin(), setup.fixtures.end(), m.id) !=
                        setup.fixtures.end());
        box->setToolTip(
            tr("Toolpaths of this setup keep the tool, its shank and its holder clear of it"));
        box->setEnabled(!linkedSource); // the source setup's (DL-0101)
        const Uuid mid = m.id;
        connect(box, &QCheckBox::toggled, this, [edit, mid](bool on) {
            edit(on ? "Add fixture" : "Remove fixture", [&](Setup& s) {
                std::erase(s.fixtures, mid);
                if (on) {
                    s.fixtures.push_back(mid);
                }
            });
        });
        form->addRow(QString(), box);
    }
    auto* fixtureClearance = new LengthSpinBox(setup.fixtureClearance, unit_, 0.0, 1000.0);
    fixtureClearance->setToolTip(
        tr("How close the tool, its shank and its holder may come to the fixtures, the "
           "workholding and a lathe's chuck"));
    connect(fixtureClearance, &LengthSpinBox::mmChanged, this, [edit](double v) {
        edit("Change fixture clearance", [&](Setup& s) { s.fixtureClearance = v; });
    });
    enableSetupFormula(fixtureClearance, setup, "fixture_clearance");
    form->addRow(tr("Clearance"), fixtureClearance);

    if (current) {
        buildPost(addSection(QStringLiteral("post"), tr("Post"), false), setup, *current);
    }
}

namespace {

/// The axes as setup fields' keys end (DL-0126).
constexpr const char* kAxisKeys[] = {"x", "y", "z"};

/// The sides of the stock along its X, Y and Z axes: at −axis, at +axis.
constexpr const char* kStockSides[3][2] = {
    {QT_TRANSLATE_NOOP("PropertyPanel", "left"), QT_TRANSLATE_NOOP("PropertyPanel", "right")},
    {QT_TRANSLATE_NOOP("PropertyPanel", "front"), QT_TRANSLATE_NOOP("PropertyPanel", "back")},
    {QT_TRANSLATE_NOOP("PropertyPanel", "bottom"), QT_TRANSLATE_NOOP("PropertyPanel", "top")}};

} // namespace

void PropertyPanel::buildStock(QFormLayout* form, const Setup& setup) {
    using document::StockSize;
    const Project& p = doc_->project();
    const Uuid id = setup.id;
    const document::Stock& stock = setup.stock;
    const char* names[] = {"X", "Y", "Z"};
    // Stock of an earlier file placed in the project frame becomes fixed stock where it is on
    // its first edit, so the rows show (and edit) that.
    const bool legacy = stock.boxCorners || stock.cylinderPlacement;
    const document::Stock shown = legacy ? fixedStock(id, stock.kind).value_or(stock) : stock;
    auto edit = [this, id, legacy](const std::string& label,
                                   std::function<void(document::Stock&)> change) {
        const Setup* now = doc_->project().findSetup(id);
        const auto settled = legacy && now ? fixedStock(id, now->stock.kind) : std::nullopt;
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                if (settled) {
                    s->stock = *settled;
                }
                change(s->stock);
            }
        });
    };
    // A new shape or size: fixed stock starts as the stock now, where it is (the bore stays
    // as typed); stock from the part starts centred.
    auto reshape = [this, id](const std::string& label, StockKind kind, StockSize size) {
        const bool sized = kind != StockKind::FromSetup && kind != StockKind::Model;
        const auto seeded = size == StockSize::Fixed && sized ? fixedStock(id, kind) : std::nullopt;
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                const bool sizeChanged = s->stock.size != size;
                // Prepared for a dovetail holding: a box's, whatever its size comes from.
                const bool prepared = s->stock.prepared && kind == StockKind::Box;
                if (seeded) {
                    const double bore = s->stock.innerDiameter;
                    s->stock = *seeded;
                    s->stock.innerDiameter = bore;
                } else if (sizeChanged) {
                    // Placed from the part: no offsets (the sides stay for fixed stock again).
                    for (document::StockPosition& at : s->stock.position) {
                        at.offset = 0.0;
                    }
                }
                s->stock.kind = kind;
                s->stock.size = size;
                s->stock.prepared = prepared;
                s->stock.boxCorners.reset();
                s->stock.cylinderPlacement.reset();
            }
        });
    };

    buildStockAxes(form, setup);
    // What the stock's directions are named by: its own axes, or the WCS axes where it lies along
    // them (lathes).
    const QString axesName = setup.stockAxes ? tr("stock") : tr("WCS");
    addHeading(form, tr("Stock settings"));
    auto* shape = new QComboBox;
    shape->setObjectName(QStringLiteral("setupStockShape"));
    shape->addItem(tr("Box"), static_cast<int>(StockKind::Box));
    shape->addItem(tr("Cylinder"), static_cast<int>(StockKind::Cylinder));
    shape->addItem(tr("Tube"), static_cast<int>(StockKind::Tube));
    shape->addItem(tr("Hex bar"), static_cast<int>(StockKind::Hex));
    shape->setItemData(shape->count() - 1, tr("A hexagonal bar, sized across its flats"),
                       Qt::ToolTipRole);
    shape->addItem(tr("From earlier setup"), static_cast<int>(StockKind::FromSetup));
    shape->addItem(tr("From model"), static_cast<int>(StockKind::Model));
    shape->setItemData(shape->count() - 1,
                       tr("A model of the project is the stock (a casting, a forging, a blank), "
                          "where its placement puts it"),
                       Qt::ToolTipRole);
    shape->setCurrentIndex(shape->findData(static_cast<int>(stock.kind)));
    connect(shape, &QComboBox::currentIndexChanged, this, [reshape, shape, size = stock.size] {
        reshape("Change stock shape", static_cast<StockKind>(shape->currentData().toInt()), size);
    });
    form->addRow(tr("Shape"), shape);

    if (stock.kind == StockKind::FromSetup) {
        auto* source = new QComboBox;
        source->addItem(tr("(choose)"));
        for (const auto& other : p.setups) {
            if (other.id == id) {
                break; // only earlier setups
            }
            source->addItem(qs(other.name), qs(other.id.toString()));
        }
        source->setCurrentIndex(
            stock.sourceSetup ? std::max(0, source->findData(qs(stock.sourceSetup->toString())))
                              : 0);
        connect(source, &QComboBox::currentIndexChanged, this, [edit, source] {
            const auto sid = Uuid::parse(ss(source->currentData().toString()));
            edit("Change stock source", [&](document::Stock& st) { st.sourceSetup = sid; });
        });
        form->addRow(tr("Source setup"), source);
        // The clamped unit as the source setup left it (DL-0101): its workholding, jaws and
        // fixtures, where they closed there. The placement and machine stay this setup's.
        auto* same = new QCheckBox(tr("Workholding: same as source setup"));
        same->setObjectName(QStringLiteral("setupSameWorkholding"));
        same->setChecked(stock.workholdingFromSource);
        same->setEnabled(stock.sourceSetup.has_value());
        same->setToolTip(
            tr("Keep the source setup's workholding, jaws and fixtures exactly where they closed "
               "there: the stock, part and workholding stay one clamped unit. The placement and "
               "machine stay this setup's own (they start as the source's), so the unit can move "
               "onto a 4th axis, an angle plate or another angle. Turned off, this setup keeps a "
               "copy to edit"));
        connect(same, &QCheckBox::toggled, this, [edit](bool on) {
            edit(on ? "Keep the source setup's workholding" : "Give the setup its own workholding",
                 [&](document::Stock& st) { st.workholdingFromSource = on; });
        });
        form->addRow(QString(), same);
    } else if (stock.kind == StockKind::Model) {
        // Any model but the part and the fixtures; its placement (on the model's page) puts it.
        auto* model = new QComboBox;
        model->setObjectName(QStringLiteral("stockModel"));
        model->addItem(tr("(choose)"));
        for (const auto& m : p.models) {
            if (m.id == setup.modelId || std::find(setup.fixtures.begin(), setup.fixtures.end(),
                                                   m.id) != setup.fixtures.end()) {
                continue;
            }
            model->addItem(qs(m.name), qs(m.id.toString()));
        }
        model->setCurrentIndex(
            stock.model ? std::max(0, model->findData(qs(stock.model->toString()))) : 0);
        model->setToolTip(tr("The model that is the stock. It is not machined; place it against "
                             "the part on its model page"));
        connect(model, &QComboBox::currentIndexChanged, this, [edit, model] {
            const auto mid = Uuid::parse(ss(model->currentData().toString()));
            edit("Change stock model", [&](document::Stock& st) { st.model = mid; });
        });
        form->addRow(tr("Stock model"), model);
    } else {
        const bool round = stock.kind != StockKind::Box;
        auto* size = new QComboBox;
        size->setObjectName(QStringLiteral("setupStockSize"));
        size->addItem(tr("Fixed"), static_cast<int>(StockSize::Fixed));
        if (setup.modelId || stock.size != StockSize::Fixed) {
            size->addItem(tr("Offset from part"), static_cast<int>(StockSize::OffsetFromPart));
            size->addItem(tr("No additional stock"), static_cast<int>(StockSize::Part));
        }
        size->setCurrentIndex(size->findData(static_cast<int>(stock.size)));
        size->setToolTip(tr("Fixed: typed dimensions. Offset from part: the part's extent plus "
                            "the offsets. No additional stock: the part's extent"));
        connect(size, &QComboBox::currentIndexChanged, this, [reshape, size, kind = stock.kind] {
            reshape("Change stock size", kind, static_cast<StockSize>(size->currentData().toInt()));
        });
        form->addRow(tr("Size"), size);

        if (round) {
            auto* axis = new QComboBox;
            for (int a = 0; a < 3; ++a) {
                axis->addItem(tr("Along %1 %2").arg(axesName, QLatin1String(names[a])), a);
            }
            axis->setCurrentIndex(std::clamp(shown.axis, 0, 2));
            connect(axis, &QComboBox::currentIndexChanged, this, [edit, axis] {
                const int a = axis->currentData().toInt();
                edit("Change stock axis", [&](document::Stock& st) { st.axis = a; });
            });
            form->addRow(tr("Axis"), axis);
        }
        if (stock.kind == StockKind::Hex) {
            // A pair of flats faces one of the two axes across the bar.
            const int along = std::clamp(shown.axis, 0, 2);
            auto* flats = new QComboBox;
            flats->setObjectName(QStringLiteral("setupStockFlats"));
            for (int a = 0; a < 3; ++a) {
                if (a != along) {
                    flats->addItem(tr("Facing %1 %2").arg(axesName, QLatin1String(names[a])), a);
                }
            }
            flats->setCurrentIndex(flats->findData(document::hexFlatsAxis(shown)));
            flats->setToolTip(tr("The %1 axis a pair of the bar's flats faces (for example the "
                                 "direction a vise closes in)")
                                  .arg(axesName));
            connect(flats, &QComboBox::currentIndexChanged, this, [edit, flats] {
                const int a = flats->currentData().toInt();
                edit("Change stock flats", [&](document::Stock& st) { st.flats = a; });
            });
            form->addRow(tr("Flats"), flats);
        }

        auto stockLength = [&](const QString& label, double value, double min, auto setter,
                               const char* key) {
            auto* spin = new LengthSpinBox(value, unit_, min);
            connect(spin, &LengthSpinBox::mmChanged, this, [edit, setter](double v) {
                edit("Edit stock", [&](document::Stock& st) { setter(st, v); });
            });
            enableSetupFormula(spin, setup, key); // DL-0126
            form->addRow(label, spin);
            return spin;
        };
        if (stock.size == StockSize::Fixed && !round) {
            const char* sizeNames[] = {QT_TR_NOOP("Width (X)"), QT_TR_NOOP("Length (Y)"),
                                       QT_TR_NOOP("Height (Z)")};
            const char* sizeKeys[] = {"stock_width", "stock_length", "stock_height"};
            for (int a = 0; a < 3; ++a) {
                stockLength(
                    tr(sizeNames[a]), shown.boxSize[a], 0.0,
                    [a](document::Stock& st, double v) { st.boxSize[a] = v; }, sizeKeys[a])
                    ->setToolTip(
                        tr("The stock's size along %1 %2").arg(axesName, QLatin1String(names[a])));
            }
        } else if (stock.size == StockSize::Fixed) {
            const bool hex = stock.kind == StockKind::Hex;
            auto* across = stockLength(
                hex ? tr("Across flats") : tr("Diameter"), shown.diameter, 0.0,
                [](document::Stock& st, double v) { st.diameter = v; }, "stock_diameter");
            if (hex) {
                across->setToolTip(tr("The bar's size across its flats (its nominal size)"));
            }
            stockLength(
                tr("Length"), shown.length, 0.0,
                [](document::Stock& st, double v) { st.length = v; }, "stock_length")
                ->setToolTip(tr("The stock's length along its axis"));
        }
        if (stock.kind == StockKind::Tube) {
            stockLength(
                tr("Inner diameter"), shown.innerDiameter, 0.0,
                [](document::Stock& st, double v) { st.innerDiameter = v; }, "stock_inner_diameter")
                ->setToolTip(tr("The diameter of the tube's bore"));
        }
        if (stock.size == StockSize::OffsetFromPart) {
            // Across the stock, then at its ends: along Z (and for a box) top and bottom.
            const int along = round ? std::clamp(shown.axis, 0, 2) : 2;
            const QString axisName = QLatin1String(names[along]);
            stockLength(
                tr("Side offset"), stock.offsetSide, 0.0,
                [](document::Stock& st, double v) { st.offsetSide = v; }, "stock_offset_side")
                ->setToolTip(
                    stock.kind == StockKind::Hex
                        ? tr("Added to the part's extent from the stock's axis towards "
                             "each flat")
                    : round ? tr("Added to the part's radius about the stock's axis")
                            : tr("Added to the part in %1 X and Y on every side").arg(axesName));
            stockLength(
                along == 2 ? tr("Top offset") : tr("End offset +%1").arg(axisName), stock.offsetTop,
                0.0, [](document::Stock& st, double v) { st.offsetTop = v; }, "stock_offset_top")
                ->setToolTip(tr("Added to the part at its %2 +%1 end").arg(axisName, axesName));
            stockLength(
                along == 2 ? tr("Bottom offset") : tr("End offset −%1").arg(axisName),
                stock.offsetBottom, 0.0, [](document::Stock& st, double v) { st.offsetBottom = v; },
                "stock_offset_bottom")
                ->setToolTip(tr("Added to the part at its %2 −%1 end").arg(axisName, axesName));
            stockLength(
                tr("Round up to"), stock.roundTo, 0.0,
                [](document::Stock& st, double v) { st.roundTo = v; }, "stock_round_to")
                ->setToolTip(stock.kind == StockKind::Hex
                                 ? tr("Rounds the stock's size across flats and its length up "
                                      "to a multiple of this value; 0 = no rounding")
                             : round ? tr("Rounds the stock's diameter and length up to a multiple "
                                          "of this value; 0 = no rounding")
                                     : tr("Rounds the stock's sizes up to a multiple of this value "
                                          "(for example 1.11 to 1.25 with 0.25); the extra goes to "
                                          "both sides in X and Y and to the top. 0 = no rounding"));
        }
        // A box held by a dovetail: prepared for it, the tenon and slots already machined
        // (DL-0113). Shown while set whatever holds it, so it can be turned off.
        const document::WorkholdingTemplate* held =
            setup.workholding ? p.findWorkholding(setup.workholding->templateId) : nullptr;
        const document::StockHolding* holding =
            !held ? nullptr
            : setup.workholding->holding.empty()
                ? (held->holdings.empty() ? nullptr : &held->holdings.front())
                : held->findHolding(setup.workholding->holding);
        if (!round &&
            (stock.prepared || (holding && holding->kind == document::HoldingKind::Dovetail))) {
            auto* prepared = new QCheckBox(tr("Prepared for the dovetail"));
            prepared->setObjectName(QStringLiteral("setupStockPrepared"));
            prepared->setChecked(stock.prepared);
            prepared->setToolTip(
                tr("The stock comes with the tenon and the locating slots the setup's dovetail "
                   "holding asks for, already machined on the side the fixture is on. The "
                   "stock's size is the block's before that, the tenon included. The simulation "
                   "starts from this stock"));
            connect(prepared, &QCheckBox::toggled, this, [edit](bool on) {
                edit(on ? "Stock prepared for the dovetail" : "Stock not prepared",
                     [&](document::Stock& st) { st.prepared = on; });
            });
            form->addRow(QString(), prepared);
        }
        buildStockPosition(form, setup, shown, edit);
    }

    if (const auto resolved = doc_->stockShape(id)) {
        const Vec3 extent = resolved->kind == document::StockShape::Kind::Box
                                ? resolved->box.size()
                                : resolved->bounds().size();
        // What the settings above come to: figures, not fields.
        auto* result = new ResultBox(tr("Resulting stock"));
        auto* sizeLabel = new QLabel(QStringLiteral("%1 × %2 × %3")
                                         .arg(formatLength(extent.x(), unit_, false),
                                              formatLength(extent.y(), unit_, false),
                                              formatLength(extent.z(), unit_)));
        sizeLabel->setObjectName(QStringLiteral("setupStockSizeResult"));
        sizeLabel->setToolTip(tr("The stock's size along %1 X, Y and Z").arg(axesName));
        result->add(tr("Size"), sizeLabel);
        form->addRow(result);
        if (const auto& blank = resolved->prepared) {
            // What the dovetail holding asks of the stock, or why it cannot be made on it.
            const document::DovetailTenon& t = blank->tenon;
            const auto degrees = [](double a) {
                return QString::number(a * 180.0 / std::numbers::pi, 'g', 4) + QStringLiteral("°");
            };
            auto* tenon = new QLabel(blank->problem.empty()
                                         ? tr("%1 wide, %2 deep, %3 and %4; %n locating slot(s)",
                                              nullptr, static_cast<int>(t.slotOffsets.size()))
                                               .arg(formatLength(t.width, unit_),
                                                    formatLength(t.depth, unit_), degrees(t.angleA),
                                                    degrees(t.angleB))
                                         : tr("The stock cannot be prepared for the dovetail: %1.")
                                               .arg(qs(blank->problem)));
            tenon->setObjectName(QStringLiteral("setupStockTenon"));
            tenon->setWordWrap(true);
            if (!blank->problem.empty()) {
                tenon->setStyleSheet(QStringLiteral("color: #c0392b;"));
            }
            result->add(tr("Tenon"), tenon);
            // On the setup whose box it is: stock taken from an earlier setup is that
            // setup's stock as cut, which the blank's values do not describe.
            if (blank->problem.empty() && setup.stock.kind == document::StockKind::Box) {
                // The prepared stock as a model: the part of the job that prepares it (DL-0113).
                auto* asModel = new QPushButton(tr("Add as a Model"));
                asModel->setObjectName(QStringLiteral("setupStockAsModel"));
                asModel->setToolTip(
                    tr("Adds the prepared stock to the project as a model, where the stock is: "
                       "the part of the job that cuts the tenon and the locating slots. Its "
                       "sizes are changed on the model's page"));
                connect(asModel, &QPushButton::clicked, this, [this, id] {
                    if (!doc_) {
                        return;
                    }
                    try {
                        (void)document::commands::run(*doc_, "model.add_dovetail_blank",
                                                      Json{{"setup", id.toString()}},
                                                      "Add dovetail blank");
                    } catch (const Error& e) {
                        QMessageBox::warning(this, tr("Dovetail blank"),
                                             QString::fromUtf8(e.what()));
                    }
                });
                form->addRow(QString(), asModel);
            }
        }
        // Where the part ends up: the stock beyond the part's box on each side.
        const auto around = document::stockAroundPart(
            p, setup,
            [this](const Uuid& m, const Mat3& axes) { return doc_->modelBounds(m, axes); },
            [this](const Uuid& m, const Vec3& point, const Vec3& direction) {
                return doc_->modelRadius(m, point, direction);
            },
            [this](const Uuid& m, const Vec3& point, const Vec3& direction) {
                return doc_->modelReach(m, point, direction);
            });
        for (int a = 0; around && a < 3; ++a) {
            const auto [below, above] = (*around)[static_cast<std::size_t>(a)];
            auto* label = new QLabel(tr("%1 %2 · %3 %4")
                                         .arg(formatLength(below, unit_), tr(kStockSides[a][0]),
                                              formatLength(above, unit_), tr(kStockSides[a][1])));
            label->setObjectName(QStringLiteral("setupStockAround") + QLatin1String(names[a]));
            label->setToolTip(tr("The stock beyond the part's box along %2 %1, at each side "
                                 "(negative: the part sticks out)")
                                  .arg(QLatin1String(names[a]), axesName));
            result->add(tr("Beyond part %1").arg(QLatin1String(names[a])), label);
        }
    } else {
        auto* warn = new QLabel(
            stock.kind == StockKind::Tube
                ? tr("Stock cannot be resolved with these settings: the tube's inner diameter "
                     "must be above 0 and smaller than its outer diameter.")
            : stock.kind == StockKind::Model
                ? tr("Choose the model that is the stock (not the part, not a fixture).")
                : tr("Stock cannot be resolved with these settings."));
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    }
}

void PropertyPanel::buildStockPosition(QFormLayout* form, const Setup& setup,
                                       const document::Stock& shown, const StockEdit& edit) {
    using document::StockPositionUse;
    using document::StockSide;
    const Uuid id = setup.id;
    const char* names[] = {"X", "Y", "Z"};
    const QString axesName = setup.stockAxes ? tr("stock") : tr("WCS");
    for (int a = 0; a < 3; ++a) {
        const auto use = document::stockPositionUse(shown, a);
        if (use == StockPositionUse::None) {
            continue;
        }
        const QString axis = QLatin1String(names[a]);
        const document::StockPosition at = shown.position[static_cast<std::size_t>(a)];
        auto* offset = new LengthSpinBox(at.offset, unit_, -100000.0);
        offset->setObjectName(QStringLiteral("setupStockOffset") + axis);
        connect(offset, &LengthSpinBox::mmChanged, this, [edit, a](double v) {
            edit("Move stock",
                 [&](document::Stock& st) { st.position[static_cast<std::size_t>(a)].offset = v; });
        });
        enableSetupFormula(offset, setup, "stock_position_" + axis.toLower().toStdString());
        if (use == StockPositionUse::Shift) {
            // Moved from where it is placed, by a file of an earlier version ("Base X"): shown
            // until it is 0, so nothing moves the stock unseen.
            offset->setToolTip(tr("Moves the stock along %2 %1 from where it is placed (from "
                                  "an earlier version's Base %1). Set it to 0 to remove it")
                                   .arg(axis, axesName));
            form->addRow(tr("Moved along %1").arg(axis), offset);
            continue;
        }
        const QString low = tr(kStockSides[a][0]);
        const QString high = tr(kStockSides[a][1]);
        auto* from = new QComboBox;
        from->setObjectName(QStringLiteral("setupStockFrom") + axis);
        from->addItem(tr("Centre"), static_cast<int>(StockSide::Centre));
        from->addItem(tr("From %1 (−%2)").arg(low, axis), static_cast<int>(StockSide::Min));
        from->addItem(tr("From %1 (+%2)").arg(high, axis), static_cast<int>(StockSide::Max));
        from->setCurrentIndex(from->findData(static_cast<int>(at.side)));
        from->setToolTip(tr("What the stock is placed from along %4 %1: its middle on the "
                            "part's, or its %2 or %3 side from the part's")
                             .arg(axis, low, high, axesName));
        // Another reference keeps the stock where it is: the offset is measured again.
        connect(from, &QComboBox::currentIndexChanged, this, [this, edit, from, id, a] {
            const auto side = static_cast<StockSide>(from->currentData().toInt());
            const auto boxes = sizedBox(id);
            edit("Change stock position", [&](document::Stock& st) {
                auto& to = st.position[static_cast<std::size_t>(a)];
                to = boxes ? document::stockPositionFrom(side, boxes->first.min[a],
                                                         boxes->first.max[a], boxes->second, a)
                           : document::StockPosition{side, 0.0};
            });
        });
        switch (at.side) {
        case StockSide::Centre:
            offset->setToolTip(tr("Moves the stock's middle along %2 +%1 from the part's "
                                  "middle (0 = centred)")
                                   .arg(axis, axesName));
            break;
        case StockSide::Min:
        case StockSide::Max: {
            const QString side = at.side == StockSide::Min ? low : high;
            offset->setToolTip(tr("From the part's %1 side out to the stock's %1 side (0 = "
                                  "flush; negative: the part sticks out)")
                                   .arg(side));
            break;
        }
        }
        auto* row = new QWidget;
        auto* line = fieldRow(row);
        line->addWidget(from, 1);
        line->addWidget(offset, 1);
        const bool round = shown.kind != StockKind::Box;
        form->addRow(round ? tr("Position along %1").arg(axis) : tr("Position %1").arg(axis), row);
    }
}

std::optional<document::Stock> PropertyPanel::fixedStock(const Uuid& setupId,
                                                         document::StockKind kind) const {
    const Setup* s = doc_ ? doc_->project().findSetup(setupId) : nullptr;
    const auto shape = s ? doc_->stockShape(setupId) : std::nullopt;
    const auto sized = s ? sizedBox(setupId) : std::nullopt;
    if (!shape || !sized) {
        return std::nullopt;
    }
    document::Stock out = s->stock;
    out.kind = kind;
    out.size = document::StockSize::Fixed;
    out.boxCorners.reset();
    out.cylinderPlacement.reset();
    const auto& [box, part] = *sized;
    const Vec3 size = box.size();
    const bool round = kind != document::StockKind::Box;
    if (!round) {
        out.boxSize = size;
    } else {
        const Mat3 axes = document::stockAxesOf(*s);
        if (shape->kind == document::StockShape::Kind::Cylinder ||
            shape->kind == document::StockShape::Kind::Hex) {
            // The same bar on the nearest of the stock's axes, of the same nominal size (a hex's
            // across flats is a round bar's diameter and the other way round).
            (axes.transpose() * shape->axis).cwiseAbs().maxCoeff(&out.axis);
            out.diameter = shape->diameter;
            out.length = shape->length;
        } else {
            // Round stock around the box: its corners on the circle (a hex: around that circle).
            const int k = std::clamp(out.axis, 0, 2);
            out.diameter = std::hypot(size[(k + 1) % 3], size[(k + 2) % 3]);
            out.length = size[k];
        }
    }
    // Where it is, from the same sides as before. Across a bar's axis there is no side: a bar
    // stays where it is, a box becoming one is centred on the part.
    const bool wasRound = shape->kind == document::StockShape::Kind::Cylinder ||
                          shape->kind == document::StockShape::Kind::Hex;
    for (int a = 0; a < 3; ++a) {
        const auto i = static_cast<std::size_t>(a);
        if (round && a != out.axis) {
            out.position[i] = wasRound
                                  ? document::stockPositionFrom(document::StockSide::Centre,
                                                                box.min[a], box.max[a], part, a)
                                  : document::StockPosition{};
        } else {
            out.position[i] = document::stockPositionFrom(s->stock.position[i].side, box.min[a],
                                                          box.max[a], part, a);
        }
    }
    return out;
}

void PropertyPanel::buildLatheSupports(QFormLayout* form, const document::Setup& setup) {
    const Uuid id = setup.id;
    auto edit = [this, id](const char* what, auto change) {
        commit(what, [&](document::Project& p) {
            if (document::Setup* s = p.findSetup(id)) {
                change(*s);
            }
        });
    };
    const auto spin = [&](const char* key, double value, double lo, double hi, const QString& label,
                          const QString& tip, auto set) {
        auto* box = new LengthSpinBox(value, unit_, lo, hi);
        box->setToolTip(tip);
        connect(box, &LengthSpinBox::mmChanged, this, [edit, set](double v) {
            edit("Change lathe support", [&](document::Setup& s) { set(s, v); });
        });
        enableSetupFormula(box, setup, key); // DL-0126
        form->addRow(label, box);
    };

    auto* tailstock = new QCheckBox(tr("Tailstock"));
    tailstock->setChecked(setup.tailstock.has_value());
    tailstock->setToolTip(tr("A centre on the spindle axis, kept clear of like a fixture. It stays "
                             "in for the whole setup: to face and centre drill first, do that in "
                             "a setup before it, and continue that setup's stock here."));
    connect(tailstock, &QCheckBox::toggled, this, [edit](bool on) {
        edit("Tailstock", [&](document::Setup& s) {
            s.tailstock = on ? std::make_optional(document::LatheTailstock{}) : std::nullopt;
        });
    });
    form->addRow(QString(), tailstock);
    if (const auto& t = setup.tailstock) {
        // The centre fitted: a model from the library, or a plain cone of these sizes.
        // Only what fits the machine's quill is offered; one already fitted stays, said.
        const machine::Machine* onMachine = document::findMachineFor(doc_->project(), setup);
        const auto fits = [&](const document::LatheFitting& f) {
            return !onMachine || !document::mountMismatch(f, *onMachine);
        };
        std::vector<document::FittingPackage> centres;
        int notFitting = 0;
        for (document::FittingPackage& pkg : LatheFittingLibrary::load()) {
            const document::LatheFitting* own = doc_->project().findFitting(pkg.fitting.id);
            if (pkg.fitting.kind == document::LatheFitting::Kind::Centre &&
                (!own || *own != pkg.fitting)) {
                if (fits(pkg.fitting)) {
                    centres.push_back(std::move(pkg));
                } else {
                    ++notFitting;
                }
            }
        }
        auto* centreBox = new QComboBox;
        centreBox->setObjectName(QStringLiteral("setupTailstockCentre"));
        centreBox->setToolTip(
            tr("The centre in the quill, such as a live centre, shown and checked "
               "as its model. Its tip goes at the point above, and the quill "
               "starts where it seats."));
        centreBox->addItem(tr("Plain cone"));
        for (const document::LatheFitting& f : doc_->project().fittings) {
            const bool fitted = t->centre && *t->centre == f.id;
            if (f.kind == document::LatheFitting::Kind::Centre && (fits(f) || fitted)) {
                centreBox->addItem(fits(f) ? qs(f.name)
                                           : tr("%1 (does not fit this machine)").arg(qs(f.name)),
                                   qs(f.id.toString()));
                if (fitted) {
                    centreBox->setCurrentIndex(centreBox->count() - 1);
                }
            } else if (f.kind == document::LatheFitting::Kind::Centre) {
                ++notFitting;
            }
        }
        if (!centres.empty()) {
            addListHeading(centreBox, tr("In your library"));
        }
        for (const document::FittingPackage& pkg : centres) {
            centreBox->addItem(qs(pkg.fitting.name), qs(pkg.fitting.id.toString()));
            centreBox->setItemData(centreBox->count() - 1,
                                   tr("%1\nIn your library: copied into the project when chosen")
                                       .arg(qs(pkg.fitting.name)),
                                   Qt::ToolTipRole);
        }
        if (notFitting > 0 && onMachine && onMachine->lathe && onMachine->lathe->tailstock) {
            centreBox->insertSeparator(centreBox->count());
            centreBox->addItem(tr("(%n more that do not fit)", nullptr, notFitting));
            centreBox->setItemData(
                centreBox->count() - 1,
                tr("%n more centres that do not fit a quill taking %1", nullptr, notFitting)
                    .arg(qs(onMachine->lathe->tailstock->quillInterface)),
                Qt::ToolTipRole);
            centreBox->setItemData(centreBox->count() - 1, 0, Qt::UserRole - 1); // disabled
        }
        centreBox->insertSeparator(centreBox->count());
        centreBox->addItem(tr("Manage centres..."), QStringLiteral("manage"));
        connect(centreBox, &QComboBox::activated, this, [this, id, centreBox, centres](int i) {
            const QString itemText = centreBox->itemData(i).toString();
            if (itemText == QLatin1String("manage")) {
                // Once the list is done with its signal: the library rebuilds this page.
                QTimer::singleShot(0, this, [this] { emit manageFittingsRequested(); });
                return;
            }
            const auto chosen = Uuid::parse(ss(itemText));
            std::optional<document::LatheFitting> taken;
            if (chosen) {
                const auto it = std::find_if(
                    centres.begin(), centres.end(),
                    [&](const document::FittingPackage& pkg) { return pkg.fitting.id == *chosen; });
                if (it != centres.end()) {
                    try {
                        doc_->keepFittingFile(*it);
                    } catch (const Error& e) {
                        QMessageBox::warning(this, tr("Tailstock"), QString::fromUtf8(e.what()));
                        return;
                    }
                    taken = it->fitting;
                }
            }
            commit("Change the tailstock's centre", [&](Project& p) {
                putFitting(p, taken);
                if (Setup* st = p.findSetup(id); st && st->tailstock) {
                    st->tailstock->centre = chosen;
                }
            });
        });
        form->addRow(tr("Centre fitted"), centreBox);
        spin("tailstock_tip_z", t->tipZ, -100000.0, 100000.0, tr("Centre's point at Z"),
             tr("In the setup's WCS: where the point sits in the part's centre hole"),
             [](document::Setup& s, double v) { s.tailstock->tipZ = v; });
        if (!t->centre) {
            spin("tailstock_centre_diameter", t->centreDiameter, 0.01, 10000.0,
                 tr("Centre diameter"), QString(),
                 [](document::Setup& s, double v) { s.tailstock->centreDiameter = v; });
        }
        spin("tailstock_quill_diameter", t->quillDiameter, 0.01, 10000.0, tr("Quill diameter"),
             QString(), [](document::Setup& s, double v) { s.tailstock->quillDiameter = v; });
        spin("tailstock_quill_length", t->quillLength, 0.01, 10000.0, tr("Quill length"),
             onMachine && onMachine->lathe && onMachine->lathe->tailstock &&
                     onMachine->lathe->tailstock->quillTravel > 0.0
                 ? tr("How far the quill is out of the tailstock. Machine '%1''s quill goes "
                      "out %2 mm at most.")
                       .arg(qs(onMachine->name))
                       .arg(onMachine->lathe->tailstock->quillTravel)
                 : tr("How far the quill is out of the tailstock"),
             [](document::Setup& s, double v) { s.tailstock->quillLength = v; });
        // Out further than the machine's quill goes: said, never shortened.
        if (const auto why =
                onMachine ? document::quillBeyondTravel(setup, *onMachine) : std::nullopt) {
            auto* warn = new QLabel(qs(*why));
            warn->setObjectName(QStringLiteral("setupQuillBeyondTravel"));
            warn->setWordWrap(true);
            warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
            form->addRow(QString(), warn);
        }
    }
    auto* steady = new QCheckBox(tr("Steady rest"));
    steady->setChecked(setup.steadyRest.has_value());
    steady->setToolTip(tr("Jaws around the work at one height, kept clear of like a fixture: "
                          "passes stop in front of it. What lies behind it is for another setup "
                          "or Z range."));
    connect(steady, &QCheckBox::toggled, this, [edit](bool on) {
        edit("Steady rest", [&](document::Setup& s) {
            s.steadyRest = on ? std::make_optional(document::LatheSteadyRest{}) : std::nullopt;
        });
    });
    form->addRow(QString(), steady);
    if (const auto& r = setup.steadyRest) {
        spin("steady_rest_z", r->z, -100000.0, 100000.0, tr("At Z"),
             tr("The middle of its jaws, in the setup's WCS"),
             [](document::Setup& s, double v) { s.steadyRest->z = v; });
        spin("steady_rest_width", r->width, 0.01, 10000.0, tr("Width"), tr("Of its jaws, along Z"),
             [](document::Setup& s, double v) { s.steadyRest->width = v; });
        auto* grip = new LengthSpinBox(r->gripDiameter, unit_, 0.0, 10000.0);
        grip->setSpecialValueText(tr("Stock diameter"));
        grip->setToolTip(tr("The diameter its jaws close on"));
        connect(grip, &LengthSpinBox::mmChanged, this, [edit](double v) {
            edit("Change lathe support",
                 [&](document::Setup& s) { s.steadyRest->gripDiameter = v; });
        });
        enableSetupFormula(grip, setup, "steady_rest_grip_diameter");
        form->addRow(tr("Grips"), grip);
        spin("steady_rest_outer_diameter", r->outerDiameter, 0.01, 10000.0, tr("Outer diameter"),
             QString(), [](document::Setup& s, double v) { s.steadyRest->outerDiameter = v; });
    }
}

QLabel* PropertyPanel::linkedNote(const Setup& source) {
    auto* note = new QLabel(tr("From setup '%1'").arg(qs(source.name)));
    note->setToolTip(tr("Stock: Workholding same as source setup. Set up... opens them in setup "
                        "'%1'; turn that off to edit a copy here.")
                         .arg(qs(source.name)));
    note->setObjectName(QStringLiteral("setupWorkholdingLinked"));
    note->setWordWrap(true);
    return note;
}

QWidget* PropertyPanel::setUpRow(const QString& name, const QString& objectName,
                                 const Uuid& setupId) {
    auto* row = new QWidget;
    auto* layout = fieldRow(row);
    auto* label = new QLabel(name);
    label->setObjectName(objectName);
    label->setWordWrap(true);
    auto* button = new QPushButton(tr("Set up..."));
    button->setObjectName(objectName + QStringLiteral("SetUp"));
    button->setProperty("keepWidth", true); // beside the name, its text's width
    button->setToolTip(tr("Choose what holds the stock and its jaws, from the project or the "
                          "library, and see what the project has copied in"));
    connect(button, &QPushButton::clicked, this,
            [this, setupId] { emit workholdingSetupRequested(setupId); });
    layout->addWidget(label, 1);
    layout->addWidget(button);
    return row;
}

void PropertyPanel::buildWorkholding(QFormLayout* form, const Setup& setup) {
    const Project& p = doc_->project();
    // What holds the stock, its jaws and how it holds it are set in the workholding dialog
    // (WorkholdingSetupDialog); the page names them, and says what is wrong.
    const document::WorkholdingTemplate* t =
        setup.workholding ? p.findWorkholding(setup.workholding->templateId) : nullptr;
    QWidget* row =
        setUpRow(t ? qs(t->name) : tr("(none)"), QStringLiteral("setupWorkholdingName"), setup.id);
    form->addRow(tr("Workholding"), row);
    // Kept from the source setup (DL-0101): shown, and Set up... opens the source's.
    if (const Setup* source = document::workholdingSource(p, setup)) {
        if (auto* button = row->findChild<QPushButton*>()) {
            button->setToolTip(tr("Set up the workholding of setup '%1', which this setup keeps")
                                   .arg(qs(source->name)));
        }
        form->addRow(QString(), linkedNote(*source));
    }
    if (!setup.workholding) {
        return;
    }
    const document::SetupWorkholding& w = *setup.workholding;
    const document::WorkholdingTemplate* set = w.jawSet ? p.findWorkholding(*w.jawSet) : nullptr;
    if (t && t->jawMount) {
        auto* jaws = new QLabel(set ? jawEntryName(*set, w.jawOption) : tr("(none chosen)"));
        jaws->setObjectName(QStringLiteral("setupJawSetName"));
        form->addRow(tr("Jaws"), jaws);
    }
    // Why the workholding cannot hold the stock this way, or what to look out for: said once.
    // Stock beyond its reach is drawn with the jaws as far as they go.
    const auto problem = [form](const QString& text) {
        auto* label = new QLabel(text.isEmpty() ? text : text.left(1).toUpper() + text.mid(1));
        label->setObjectName(QStringLiteral("setupWorkholdingProblem"));
        label->setWordWrap(true);
        label->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), label);
    };
    try {
        if (const auto pose = document::shownWorkholdingPose(*doc_, setup, true)) {
            if (pose->outOfReach) {
                problem(qs(document::reachMessage(*pose->outOfReach, unit_)) + QLatin1Char('.'));
            } else if (!pose->refusal.empty()) {
                problem(qs(pose->refusal) + QLatin1Char('.'));
            } else if (t && t->jawMount && !set) {
                problem(tr("No jaws chosen for the chuck: Set up... chooses them."));
            }
            if (!pose->warnings.empty()) {
                QStringList lines;
                for (const auto& warning : pose->warnings) {
                    lines << qs(warning);
                }
                auto* warn = new QLabel(lines.join(QLatin1Char('\n')));
                warn->setWordWrap(true);
                warn->setStyleSheet(QStringLiteral("color: #c08000"));
                form->addRow(QString(), warn);
            }
        }
    } catch (const Error& e) {
        problem(QString::fromUtf8(e.what()));
    }
    // The library's copy of the chuck or its jaw set changed since the project took it: the
    // dialog updates it (the project's may hold the stock where the library's would not).
    QStringList newer;
    for (const auto& entry : WorkholdingLibrary::load()) {
        const document::WorkholdingTemplate& lib = entry.package.workholding;
        const bool used = (t && lib.id == t->id) || (w.jawSet && lib.id == *w.jawSet);
        const document::WorkholdingTemplate* own = p.findWorkholding(lib.id);
        if (used && own && *own != lib) {
            newer << qs(lib.name);
        }
    }
    if (!newer.isEmpty()) {
        auto* hint = new QLabel(tr("The library's %1 differs from this project's copy: Set up... "
                                   "can update it.")
                                    .arg(newer.join(tr(" and "))));
        hint->setObjectName(QStringLiteral("setupWorkholdingNewer"));
        hint->setWordWrap(true);
        hint->setStyleSheet(QStringLiteral("color: #c08000"));
        form->addRow(QString(), hint);
    }
    // Soft jaws are bored by an operation of the setup.
    const bool soft = set && set->jawSet && set->jawSet->kind == document::JawSet::Kind::Soft;
    const bool haveOp =
        std::any_of(setup.operations.begin(), setup.operations.end(),
                    [](const document::Operation& o) { return o.type == "turn_soft_jaws"; });
    if (soft && !haveOp) {
        auto* addOp = new QPushButton(tr("Add the boring operation"));
        addOp->setObjectName(QStringLiteral("setupAddSoftJawOp"));
        addOp->setToolTip(tr("An operation at the start of the setup that bores these jaws to "
                             "their bore: choose its tool and cutting data like any other"));
        const Uuid id = setup.id;
        connect(addOp, &QPushButton::clicked, this, [this, id] {
            commit("Add the soft jaw boring", [&](Project& pr) {
                if (Setup* s = pr.findSetup(id)) {
                    document::Operation op;
                    op.name = ss(tr("Bore soft jaws"));
                    op.type = "turn_soft_jaws";
                    op.parameters = Json::object();
                    s->operations.insert(s->operations.begin(), op);
                }
            });
        });
        form->addRow(QString(), addOp);
    }
}

std::optional<std::pair<geom3d::Aabb3, geom3d::Aabb3>>
PropertyPanel::sizedBox(const Uuid& setupId) const {
    const Setup* s = doc_ ? doc_->project().findSetup(setupId) : nullptr;
    if (!s) {
        return std::nullopt;
    }
    try {
        // Along the stock's axes (DL-0103), as resolveStock places it.
        const Mat3 axes = document::stockAxesOf(*s);
        const geom3d::Aabb3 box =
            document::workBox(*doc_, *s, document::OriginFrom::StockBox, axes);
        geom3d::Aabb3 part; // the project origin without a model
        part.extend(Vec3::Zero());
        if (s->modelId) {
            const auto bounds = document::stockPartBox(
                doc_->project(), *s,
                [this](const Uuid& m, const Mat3& along) { return doc_->modelBounds(m, along); },
                axes);
            if (!bounds) {
                return std::nullopt;
            }
            part = *bounds;
        }
        return std::pair{box, part};
    } catch (const Error&) {
        return std::nullopt;
    }
}

void PropertyPanel::buildStockAxes(QFormLayout* form, const Setup& setup) {
    if (!setup.stockAxes) {
        return; // a lathe's stock lies along its WCS, the spindle axis
    }
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label, const document::WcsOrientation& o) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                try {
                    document::setStockOrientation(*s, o);
                } catch (const Error& e) {
                    emit pickPrompt(QString::fromUtf8(e.what()));
                }
            }
        });
    };
    addHeading(form, tr("Part in the stock"));
    const std::optional<document::WcsOrientation>& from = setup.stockAxes->from;
    auto* mode = new QComboBox;
    mode->setObjectName(QStringLiteral("setupStockAxes"));
    mode->addItem(tr("Part axes"), static_cast<int>(document::OrientationMode::Default));
    mode->addItem(tr("X and Z from picks"), static_cast<int>(document::OrientationMode::XZ));
    mode->addItem(tr("Y and Z from picks"), static_cast<int>(document::OrientationMode::YZ));
    if (!from) {
        // The WCS axes of a file of an earlier version, where the stock lay along the WCS.
        mode->addItem(tr("As set"), -1);
        mode->setCurrentIndex(mode->count() - 1);
    } else {
        mode->setCurrentIndex(mode->findData(static_cast<int>(from->mode)));
    }
    mode->setToolTip(tr("How the part lies in the stock. The stock's X, Y and Z are the part's "
                        "as modelled, or Z from a picked face or edge of the part and X (or Y) "
                        "from another. The stock is sized and placed on the part along them, the "
                        "workholding holds the stock along them, and the WCS points along them "
                        "unless it has picks of its own. Changing them turns the stock and its "
                        "workholding on the part together; they stay as they are on the machine."));
    connect(mode, &QComboBox::currentIndexChanged, this, [edit, mode] {
        const int m = mode->currentData().toInt();
        if (m < 0) {
            return;
        }
        document::WcsOrientation o;
        o.mode = static_cast<document::OrientationMode>(m);
        edit("Change stock axes", o);
    });
    form->addRow(tr("Stock axes"), mode);
    if (!from || from->mode == document::OrientationMode::Default) {
        return;
    }
    const bool alongY = from->mode == document::OrientationMode::YZ;
    const struct {
        const std::optional<document::AxisPick>& pick;
        WcsTarget target;
        QString label;
    } axes[] = {{from->first, WcsTarget::StockFirstAxis, alongY ? tr("Y from") : tr("X from")},
                {from->z, WcsTarget::StockZAxis, tr("Z from")}};
    for (const auto& a : axes) {
        const QString tip = tr("Click a flat or round face, or a straight or circular edge, of "
                               "the part or a fixture model: a face gives its normal (a round "
                               "one its axis), an edge its direction");
        auto* row = fieldRow();
        auto* pick = new QPushButton(tr("Pick"));
        pick->setObjectName(a.target == WcsTarget::StockZAxis
                                ? QStringLiteral("setupStockAxisPickZ")
                                : QStringLiteral("setupStockAxisPickFirst"));
        pick->setCheckable(true);
        pick->setChecked(wcsPick_ && wcsPick_->setup == id && wcsPick_->target == a.target);
        pick->setToolTip(a.pick ? tr("Picked: %1\n%2").arg(qs(a.pick->label), tip) : tip);
        const WcsTarget target = a.target;
        connect(pick, &QPushButton::clicked, this,
                [this, id, target] { startWcsPick(id, target); });
        auto* flip = new QCheckBox(tr("Flip"));
        flip->setObjectName(a.target == WcsTarget::StockZAxis
                                ? QStringLiteral("setupStockAxisFlipZ")
                                : QStringLiteral("setupStockAxisFlipFirst"));
        flip->setChecked(a.pick && a.pick->flip);
        flip->setToolTip(tr("The stock's axis runs the other way: the stock and its workholding "
                            "turn round on the part. Without a pick, the axis keeps its line."));
        connect(flip, &QCheckBox::toggled, this, [this, id, target](bool on) {
            commit("Flip stock axis", [&](Project& pr) {
                Setup* s = pr.findSetup(id);
                if (!s || !s->stockAxes || !s->stockAxes->from) {
                    return;
                }
                try {
                    document::Frame current;
                    const Mat3 now = document::stockAxesOf(*s);
                    current.xAxis = now.col(0);
                    current.zAxis = now.col(2);
                    document::setStockOrientation(
                        *s, document::flipAxis(*s->stockAxes->from,
                                               target == WcsTarget::StockZAxis
                                                   ? document::OrientationAxis::Z
                                                   : document::OrientationAxis::First,
                                               on, current));
                } catch (const Error& e) {
                    emit pickPrompt(QString::fromUtf8(e.what()));
                }
            });
        });
        // A share of the row: the page's buttons take the width they are given (compactPage).
        row->addWidget(pick, 2);
        row->addWidget(flip);
        row->addStretch(3);
        addPickRow(form, a.label, row, a.pick ? qs(a.pick->label) : QString(),
                   a.target == WcsTarget::StockZAxis ? QStringLiteral("setupStockAxisPickedZ")
                                                     : QStringLiteral("setupStockAxisPickedFirst"));
    }
}

void PropertyPanel::buildWcs(QFormLayout* form, const Setup& setup) {
    const Uuid id = setup.id;
    auto edit = [this, id](const std::string& label, std::function<void(Setup&)> change) {
        commit(label, [&](Project& pr) {
            if (Setup* s = pr.findSetup(id)) {
                change(*s);
            }
        });
    };
    auto problemLabel = [form](const QString& text) {
        auto* warn = new QLabel(text);
        warn->setWordWrap(true);
        warn->setStyleSheet(QStringLiteral("color: #c0392b;"));
        form->addRow(QString(), warn);
    };
    // A picked face, edge or vertex: what it is, the pick button and (axes) the flip box.
    auto pickRow = [this, form, id](const QString& label, const QString& picked, WcsTarget target,
                                    const QString& tip) {
        auto* row = fieldRow();
        auto* pick = new QPushButton(tr("Pick"));
        pick->setObjectName(target == WcsTarget::FirstAxis ? QStringLiteral("setupWcsPickFirst")
                            : target == WcsTarget::ZAxis   ? QStringLiteral("setupWcsPickZ")
                                                           : QStringLiteral("setupWcsPickOrigin"));
        pick->setCheckable(true);
        pick->setChecked(wcsPick_ && wcsPick_->setup == id && wcsPick_->target == target);
        pick->setToolTip(picked.isEmpty() ? tip : tr("Picked: %1\n%2").arg(picked, tip));
        connect(pick, &QPushButton::clicked, this,
                [this, id, target] { startWcsPick(id, target); });
        // A share of the row: the page's buttons take the width they are given (compactPage).
        row->addWidget(pick, 2);
        row->addStretch(3);
        addPickRow(form, label, row, picked,
                   target == WcsTarget::FirstAxis ? QStringLiteral("setupWcsPickedFirst")
                   : target == WcsTarget::ZAxis   ? QStringLiteral("setupWcsPickedZ")
                                                  : QStringLiteral("setupWcsPickedOrigin"));
        return row;
    };

    // -- The work offset the WCS is on the machine, as the setup's post writes them, as many as
    // it declares and the machine has.
    addWorkOffsetRows(form, doc_->project(), setup, setup.workOffset, false, [edit](int n) {
        edit("Change work offset", [&](Setup& s) { s.workOffset = n; });
    });

    // -- The WCS axes: the stock's (the part's own on a lathe), or Z and X (or Y) from picked
    // faces and edges. Only the WCS turns (DL-0103).
    addHeading(form, tr("WCS axes"));
    const bool ownAxes = (setup.wcs.zAxis.normalized() - Vec3::UnitZ()).norm() < 1e-9 &&
                         (setup.wcs.xAxis.normalized() - Vec3::UnitX()).norm() < 1e-9;
    const document::WcsOrientation orientation =
        setup.orientation.value_or(document::WcsOrientation{});
    auto* mode = new QComboBox;
    mode->setObjectName(QStringLiteral("setupWcsAxes"));
    mode->addItem(setup.stockAxes ? tr("Stock axes") : tr("Part axes"),
                  static_cast<int>(document::OrientationMode::Default));
    mode->addItem(tr("X and Z from picks"), static_cast<int>(document::OrientationMode::XZ));
    mode->addItem(tr("Y and Z from picks"), static_cast<int>(document::OrientationMode::YZ));
    if (!setup.orientation && !ownAxes) {
        mode->addItem(tr("As set (earlier version)"), -1);
        mode->setCurrentIndex(mode->count() - 1);
    } else {
        mode->setCurrentIndex(mode->findData(static_cast<int>(orientation.mode)));
    }
    mode->setToolTip(
        setup.stockAxes
            ? tr("Where the WCS axes point: along the stock's axes (Stock axes, under Stock), or "
                 "Z from a picked face or edge and X (or Y) from another, square to Z. Only the "
                 "WCS turns: the part, the stock, the workholding and their place on the machine "
                 "stay as they are.")
            : tr("The WCS axes: the part's as modelled, or Z from a picked face or edge and X (or "
                 "Y) from another, square to Z. Pick on the part or a fixture."));
    connect(mode, &QComboBox::currentIndexChanged, this, [this, edit, mode] {
        const int m = mode->currentData().toInt();
        if (m < 0) {
            return;
        }
        edit("Change part orientation", [&](Setup& s) {
            document::WcsOrientation o;
            o.mode = static_cast<document::OrientationMode>(m);
            try {
                document::setOrientation(s, o);
            } catch (const Error& e) {
                emit pickPrompt(QString::fromUtf8(e.what()));
            }
        });
    });
    form->addRow(tr("Orientation"), mode);
    if (setup.orientation && orientation.mode != document::OrientationMode::Default) {
        const bool alongY = orientation.mode == document::OrientationMode::YZ;
        const struct {
            const std::optional<document::AxisPick>& pick;
            WcsTarget target;
            QString label;
        } axes[] = {{orientation.first, WcsTarget::FirstAxis, alongY ? tr("Y from") : tr("X from")},
                    {orientation.z, WcsTarget::ZAxis, tr("Z from")}};
        for (const auto& a : axes) {
            QHBoxLayout* row =
                pickRow(a.label, a.pick ? qs(a.pick->label) : QString(), a.target,
                        tr("Click a flat or round face, or a straight or circular edge, of the "
                           "part or a fixture: a face gives its normal (a round one its axis), an "
                           "edge its direction"));
            auto* flip = new QCheckBox(tr("Flip"));
            flip->setObjectName(a.target == WcsTarget::ZAxis ? QStringLiteral("setupWcsFlipZ")
                                                             : QStringLiteral("setupWcsFlipFirst"));
            flip->setChecked(a.pick && a.pick->flip);
            flip->setToolTip(tr("The WCS axis runs the other way. Nothing else moves. Without a "
                                "pick, the axis keeps its line."));
            const WcsTarget target = a.target;
            connect(flip, &QCheckBox::toggled, this, [this, edit, target](bool on) {
                edit("Flip WCS axis", [&](Setup& s) {
                    if (!s.orientation) {
                        return;
                    }
                    try {
                        document::setOrientation(
                            s, document::flipAxis(*s.orientation,
                                                  target == WcsTarget::ZAxis
                                                      ? document::OrientationAxis::Z
                                                      : document::OrientationAxis::First,
                                                  on, s.wcs));
                    } catch (const Error& e) {
                        emit pickPrompt(QString::fromUtf8(e.what()));
                    }
                });
            });
            row->insertWidget(1, flip);
        }
    }

    // -- Origin: a point of the stock's, the part's or the fixtures' box, or a picked point,
    // moved by an offset along the WCS axes; kept there when the stock or the fixtures change.
    addHeading(form, tr("WCS origin"));
    auto* from = new QComboBox;
    from->addItem(tr("Stock box"), static_cast<int>(document::OriginFrom::StockBox));
    from->addItem(tr("Part box"), static_cast<int>(document::OriginFrom::PartBox));
    from->addItem(tr("Fixture box"), static_cast<int>(document::OriginFrom::FixtureBox));
    from->addItem(tr("Picked point"), static_cast<int>(document::OriginFrom::Point));
    if (!setup.originFrom) {
        // A setup that cuts soft jaws has the zero of the one that holds the part (DL-0145).
        from->addItem(setup.workholding && setup.workholding->cutsJaws
                          ? tr("As set")
                          : tr("As set (earlier version)"),
                      -1);
        from->setCurrentIndex(from->count() - 1);
    } else {
        from->setCurrentIndex(from->findData(static_cast<int>(setup.originFrom->from)));
    }
    from->setToolTip(tr("What the WCS origin is measured from: a point of the stock's, the "
                        "part's or the fixtures' (fixture models and workholding) box, or a "
                        "picked circle's centre, face's centre or corner"));
    connect(from, &QComboBox::currentIndexChanged, this, [edit, from] {
        const int f = from->currentData().toInt();
        if (f < 0) {
            return;
        }
        edit("Change WCS origin", [&](Setup& s) {
            document::WcsOrigin o = s.originFrom.value_or(document::WcsOrigin{});
            o.from = static_cast<document::OriginFrom>(f);
            s.originFrom = o;
        });
    });
    form->addRow(tr("Origin from"), from);

    if (!setup.originFrom) {
        // Files of earlier versions: the origin as set, in the part's frame, until a reference
        // is chosen.
        const char* names[] = {"X", "Y", "Z"};
        for (int a = 0; a < 3; ++a) {
            auto* spin = new LengthSpinBox(setup.wcs.origin[a], unit_);
            connect(spin, &LengthSpinBox::mmChanged, this, [edit, a](double v) {
                edit("Move WCS origin", [&](Setup& s) { s.wcs.origin[a] = v; });
            });
            enableSetupFormula(spin, setup, std::string("wcs_origin_") + kAxisKeys[a]);
            form->addRow(tr("Origin %1 (part frame)").arg(QLatin1String(names[a])), spin);
        }
        return;
    }
    const document::WcsOrigin& origin = *setup.originFrom;
    if (origin.from == document::OriginFrom::Point) {
        pickRow(tr("Point"), qs(origin.label), WcsTarget::Origin,
                tr("Click a circular edge (its centre), a face (its centre; a round face's axis) "
                   "or a corner of the part or a fixture"));
    } else {
        // The box's level along Z and its 3 x 3 position seen from above.
        auto* level = new QComboBox;
        level->addItem(tr("Top"), 2);
        level->addItem(tr("Middle"), 1);
        level->addItem(tr("Bottom"), 0);
        level->setCurrentIndex(level->findData(origin.box[2]));
        connect(level, &QComboBox::currentIndexChanged, this, [edit, level] {
            const int k = level->currentData().toInt();
            edit("Change WCS origin", [&](Setup& s) {
                if (s.originFrom) {
                    s.originFrom->box[2] = k;
                }
            });
        });
        auto* grid = new QGridLayout;
        grid->setSpacing(2);
        const char* arrows[3][3] = {{"↖", "↑", "↗"}, {"←", "•", "→"}, {"↙", "↓", "↘"}};
        const char* yNames[3] = {QT_TR_NOOP("back"), "", QT_TR_NOOP("front")};
        const char* xNames[3] = {QT_TR_NOOP("left"), "", QT_TR_NOOP("right")};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) {
                auto* b = new QToolButton;
                b->setText(QString::fromUtf8(arrows[row][col]));
                b->setFixedSize(28, 24);
                b->setCheckable(true);
                const int ix = col;     // 0 = WCS X min (left)
                const int iy = 2 - row; // 2 = WCS Y max (back)
                b->setChecked(origin.box[0] == ix && origin.box[1] == iy);
                const QString where =
                    row == 1 && col == 1
                        ? tr("centre")
                        : QStringLiteral("%1 %2").arg(tr(yNames[row]), tr(xNames[col])).trimmed();
                b->setToolTip(tr("The origin at the %1 of the box, seen from above").arg(where));
                connect(b, &QToolButton::clicked, this, [edit, ix, iy] {
                    edit("Change WCS origin", [&](Setup& s) {
                        if (s.originFrom) {
                            s.originFrom->box[0] = ix;
                            s.originFrom->box[1] = iy;
                        }
                    });
                });
                grid->addWidget(b, row, col);
            }
        }
        // The point seen from above, said in words beside the buttons; then its level.
        const QString across = origin.box[0] == 0   ? tr("left")
                               : origin.box[0] == 2 ? tr("right")
                                                    : QString();
        const QString along = origin.box[1] == 0   ? tr("front")
                              : origin.box[1] == 2 ? tr("back")
                                                   : QString();
        QString where = QStringLiteral("%1 %2").arg(along, across).trimmed();
        if (where.isEmpty()) {
            where = tr("centre");
        }
        where[0] = where.at(0).toUpper();
        QLabel* chosen = mutedCaption(tr("%1, seen from above").arg(where));
        chosen->setObjectName(QStringLiteral("setupWcsBoxPointName"));
        auto* boxRow = new QHBoxLayout;
        boxRow->setSpacing(kFieldSpacing);
        boxRow->addLayout(grid);
        boxRow->addWidget(chosen, 1);
        form->addRow(tr("Box point"), boxRow);
        level->setObjectName(QStringLiteral("setupWcsBoxLevel"));
        level->setToolTip(tr("The level of the origin in the box: its top, its middle or its "
                             "bottom"));
        form->addRow(tr("Box level"), level);
    }
    const char* names[] = {"X", "Y", "Z"};
    for (int a = 0; a < 3; ++a) {
        auto* spin = new LengthSpinBox(origin.offset[a], unit_);
        spin->setToolTip(
            tr("Moves the origin from the chosen point along WCS %1").arg(QLatin1String(names[a])));
        connect(spin, &LengthSpinBox::mmChanged, this, [edit, a](double v) {
            edit("Offset WCS origin", [&](Setup& s) {
                if (s.originFrom) {
                    s.originFrom->offset[a] = v;
                }
            });
        });
        enableSetupFormula(spin, setup, std::string("wcs_offset_") + kAxisKeys[a]);
        form->addRow(tr("Offset %1").arg(QLatin1String(names[a])), spin);
    }
    // Why it cannot be found, if it cannot (the view shows where it is).
    try {
        document::resolveWcsOrigin(*doc_, setup);
    } catch (const Error& e) {
        problemLabel(QString::fromUtf8(e.what()));
    }
}

} // namespace ocam::gui
