// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Properties panel's pages of the project, its folders and patterns, models, sketches and
// tools.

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
#include "Translations.hpp"
#include "Units.hpp"
#include "ViewColors.hpp"
#include "WorkholdingLibrary.hpp"

#include <ocam/cad/Features.hpp>
#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Formulas.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/LatheMachine.hpp>
#include <ocam/document/ModelPlacement.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/document/Wcs.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/strategies/Probing.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QTimer>
#include <algorithm>
#include <functional>
#include <tuple>
#include <utility>
#include <vector>

namespace ocam::gui {

void PropertyPanel::buildSeveral(const std::vector<Uuid>& operations) {
    const Project& p = doc_->project();
    QFormLayout* form =
        newForm(tr("%n toolpaths selected", nullptr, static_cast<int>(operations.size())));
    // Each setup's selected operations, in program order.
    for (const Setup& s : p.setups) {
        QStringList names;
        for (const document::Operation& op : s.operations) {
            if (std::find(operations.begin(), operations.end(), op.id) != operations.end()) {
                names << (op.enabled ? qs(op.name) : tr("%1 (off)").arg(qs(op.name)));
            }
        }
        if (names.isEmpty()) {
            continue;
        }
        auto* list = new QLabel(names.join(QLatin1Char('\n')));
        list->setWordWrap(true);
        form->addRow(qs(s.name), list);
    }
    auto* hint = new QLabel(tr("Select one toolpath to edit it. Right-click for what applies to "
                               "all of them; drag them to move them."));
    hint->setWordWrap(true);
    form->addRow(hint);
}

void PropertyPanel::buildFolder(const Setup& setup, const document::OperationFolder& folder) {
    QFormLayout* form = newForm(qs(folder.name));
    form->addRow(tr("Setup"), new QLabel(qs(setup.name)));
    // Its operations, in program order (#194).
    const std::vector<Uuid> ids = document::folderOperations(setup, folder.id);
    QStringList names;
    for (const document::Operation& op : setup.operations) {
        if (std::find(ids.begin(), ids.end(), op.id) != ids.end()) {
            names << (op.enabled ? qs(op.name) : tr("%1 (off)").arg(qs(op.name)));
        }
    }
    auto* list = new QLabel(names.isEmpty() ? tr("None yet") : names.join(QLatin1Char('\n')));
    list->setWordWrap(true);
    form->addRow(tr("Operations"), list);
    buildPattern(form, setup, folder);
    auto* hint = new QLabel(
        folder.pattern
            ? tr("Its operations are generated once, at instance 1, and machined at every "
                 "instance: the copies are checked against the fixtures and the part, simulated "
                 "and posted with the same feeds and speeds. Drag operations into it.")
            : tr("A folder groups operations; they are machined in the order the tree shows. "
                 "Right-click for what applies to all of its operations (Post, Generate, "
                 "Simulate); drag operations into it."));
    hint->setWordWrap(true);
    form->addRow(hint);
}

void PropertyPanel::setFolderPattern(const Uuid& setupId, const Uuid& folderId,
                                     const std::optional<document::OperationPattern>& pattern,
                                     const std::string& label) {
    if (!doc_) {
        return;
    }
    if (pattern) {
        // As folder.set checks it: values that make a pattern, picks it can take.
        const document::Setup* setup = doc_->project().findSetup(setupId);
        std::string problem = document::patternProblem(*pattern);
        if (problem.empty() && setup) {
            try {
                (void)document::patternAxes(*doc_, *setup, *pattern);
            } catch (const Error& e) {
                problem = e.what();
            }
        }
        if (!problem.empty()) {
            const QString why = QString::fromStdString(problem);
            QTimer::singleShot(0, this, [this, why] {
                QMessageBox::warning(this, tr("Pattern"), why);
                showSelection(selection_); // the fields as the project has them
            });
            return;
        }
    }
    commit(label, [&](Project& p) {
        document::Setup* setup = p.findSetup(setupId);
        document::OperationFolder* folder =
            setup ? document::findFolder(*setup, folderId) : nullptr;
        if (folder) {
            folder->pattern = pattern;
        }
    });
}

void PropertyPanel::buildPattern(QFormLayout* form, const document::Setup& setup,
                                 const document::OperationFolder& folder) {
    using document::OperationPattern;
    using document::PatternKind;
    const Uuid setupId = setup.id;
    const Uuid folderId = folder.id;
    const std::optional<OperationPattern> now = folder.pattern;
    // One value changed: the pattern as it is with that change, one undo step.
    const auto change = [this, setupId, folderId,
                         now](const std::function<void(OperationPattern&)>& edit) {
        OperationPattern p = now.value_or(OperationPattern{});
        edit(p);
        setFolderPattern(setupId, folderId, p, "Change pattern");
    };
    addHeading(form, tr("Pattern"));
    // Patterns are for mills (DL-0121): a lathe setup's folder says so, unless it has one
    // already (moved there), which it can only take away.
    const machine::Machine* onMachine =
        doc_ ? document::findMachineFor(doc_->project(), setup) : nullptr;
    if (onMachine && onMachine->isLathe() && !now) {
        auto* note = new QLabel(tr("Pattern folders are for mills: this setup is on a lathe."));
        note->setWordWrap(true);
        form->addRow(note);
        return;
    }
    auto* type = new QComboBox;
    type->setObjectName(QStringLiteral("patternType"));
    type->addItem(tr("None (a plain folder)"));
    type->addItem(tr("Linear"));
    type->addItem(tr("Circular"));
    type->setCurrentIndex(!now ? 0 : now->kind == PatternKind::Linear ? 1 : 2);
    type->setToolTip(tr("A pattern folder machines its operations at every instance of a linear "
                        "or circular pattern (mills only)"));
    connect(type, &QComboBox::activated, this, [this, setupId, folderId, now](int index) {
        if (index == 0) {
            setFolderPattern(setupId, folderId, std::nullopt, "Make plain folder");
            return;
        }
        OperationPattern p = now.value_or(OperationPattern{});
        p.kind = index == 1 ? PatternKind::Linear : PatternKind::Circular;
        setFolderPattern(setupId, folderId, p, "Set pattern");
    });
    form->addRow(tr("Type"), type);
    if (!now) {
        return;
    }
    const OperationPattern& pat = *now;
    // Its fields take formulas (DL-0126): pattern.<folder>.<field> of the setup.
    const std::string fieldKey = "pattern." + folderId.toString() + ".";
    const auto countBox = [this, &setup, &fieldKey](int value, const QString& name,
                                                    const QString& tip, const std::string& key) {
        auto* box = new UnitSpinBox(Quantity::Length, QString());
        box->setObjectName(name);
        box->setDecimals(0);
        box->setRange(1, 10000);
        box->setValue(value);
        box->setToolTip(tip);
        enableSetupFormula(box, setup, fieldKey + key);
        return box;
    };
    const auto shapeText = [this](const std::optional<document::ShapeRef>& ref) {
        if (!ref) {
            return QString();
        }
        const document::ModelEntry* entry =
            doc_ ? doc_->project().findModel(ref->modelId) : nullptr;
        const QString what = ref->type == cad::SubShapeType::Edge ? tr("edge") : tr("face");
        return entry ? tr("A %1 of %2").arg(what, qs(entry->name)) : tr("A %1").arg(what);
    };
    if (pat.kind == PatternKind::Linear) {
        // Direction 1, and direction 2 for a grid.
        const auto direction = [&](bool second) {
            const document::PatternDirection d =
                second ? pat.second.value_or(document::PatternDirection{
                             document::PatternAxis::Y, std::nullopt, false, 2, 10.0,
                             document::PatternSpacing::Between})
                       : pat.first;
            const auto editDir = [change, second](
                                     const std::function<void(document::PatternDirection&)>& e) {
                change([&](OperationPattern& p) {
                    if (second) {
                        document::PatternDirection d2 =
                            p.second.value_or(document::PatternDirection{document::PatternAxis::Y});
                        e(d2);
                        p.second = d2;
                    } else {
                        e(p.first);
                    }
                });
            };
            const QString prefix = second ? QStringLiteral("pattern2") : QStringLiteral("pattern1");
            addHeading(form, second ? tr("Direction 2") : tr("Direction 1"));
            auto* row = new QHBoxLayout;
            auto* axis = new QComboBox;
            axis->setObjectName(prefix + QStringLiteral("Axis"));
            axis->addItem(tr("X"));
            axis->addItem(tr("Y"));
            axis->addItem(tr("Z"));
            axis->addItem(tr("Picked"));
            axis->setCurrentIndex(static_cast<int>(d.axis));
            axis->setToolTip(tr("Along the setup's WCS X, Y or Z, or a picked straight edge or "
                                "planar face (its normal)"));
            connect(axis, &QComboBox::activated, this, [editDir](int index) {
                editDir([&](document::PatternDirection& dir) {
                    dir.axis = static_cast<document::PatternAxis>(index);
                });
            });
            row->addWidget(axis);
            const QString pickId = prefix + QStringLiteral("Pick");
            auto* pick = pickButton(pickId, tr("Pick"));
            pick->setObjectName(pickId);
            pick->setToolTip(tr("Along the straight edge, or the planar face's normal, you pick "
                                "next"));
            connect(pick, &QPushButton::clicked, this, [this, pickId, editDir] {
                withPick(pickId, std::nullopt,
                         tr("Pick a straight edge or a planar face for the pattern's direction"),
                         [editDir](const document::ShapeRef& ref) {
                             editDir([&](document::PatternDirection& dir) {
                                 dir.axis = document::PatternAxis::Picked;
                                 dir.shape = ref;
                             });
                         });
            });
            row->addWidget(pick);
            auto* flip = new QCheckBox(tr("Flip"));
            flip->setObjectName(prefix + QStringLiteral("Flip"));
            flip->setChecked(d.flip);
            flip->setToolTip(tr("The other way along the direction"));
            connect(flip, &QCheckBox::toggled, this, [editDir](bool on) {
                editDir([&](document::PatternDirection& dir) { dir.flip = on; });
            });
            row->addWidget(flip);
            row->addStretch();
            addPickRow(form, tr("Along"), row,
                       d.axis == document::PatternAxis::Picked ? shapeText(d.shape) : QString(),
                       prefix + QStringLiteral("Picked"));
            const std::string n = second ? "2" : "1";
            auto* count =
                countBox(d.count, prefix + QStringLiteral("Count"),
                         tr("Instances along this direction, the first included"), "count_" + n);
            connect(count, &QDoubleSpinBox::valueChanged, this, [editDir](double v) {
                editDir([&](document::PatternDirection& dir) {
                    dir.count = static_cast<int>(std::lround(v));
                });
            });
            form->addRow(tr("Count"), count);
            auto* spacing = new LengthSpinBox(d.spacing, unit_, -100000.0, 100000.0);
            spacing->setObjectName(prefix + QStringLiteral("Spacing"));
            spacing->setToolTip(tr("Between neighbouring instances, or from the first to the "
                                   "last (Spacing is)"));
            connect(spacing, &LengthSpinBox::mmChanged, this, [editDir](double v) {
                editDir([&](document::PatternDirection& dir) { dir.spacing = v; });
            });
            enableSetupFormula(spacing, setup, fieldKey + "spacing_" + n);
            form->addRow(tr("Spacing"), spacing);
            auto* spacingIs = new QComboBox;
            spacingIs->setObjectName(prefix + QStringLiteral("SpacingIs"));
            spacingIs->addItem(tr("Between neighbours"));
            spacingIs->addItem(tr("First to last"));
            spacingIs->setCurrentIndex(d.spacingIs == document::PatternSpacing::Total ? 1 : 0);
            connect(spacingIs, &QComboBox::activated, this, [editDir](int index) {
                editDir([&](document::PatternDirection& dir) {
                    dir.spacingIs = index == 1 ? document::PatternSpacing::Total
                                               : document::PatternSpacing::Between;
                });
            });
            form->addRow(tr("Spacing is"), spacingIs);
        };
        direction(false);
        auto* grid = new QCheckBox(tr("Second direction (a grid)"));
        grid->setObjectName(QStringLiteral("patternGrid"));
        grid->setChecked(pat.second.has_value());
        connect(grid, &QCheckBox::toggled, this, [change](bool on) {
            change([&](OperationPattern& p) {
                if (on) {
                    p.second = document::PatternDirection{document::PatternAxis::Y};
                } else {
                    p.second.reset();
                }
            });
        });
        form->addRow(QString(), grid);
        if (pat.second) {
            direction(true);
        }
    } else {
        addHeading(form, tr("Axis"));
        auto* row = new QHBoxLayout;
        auto* axis = new QComboBox;
        axis->setObjectName(QStringLiteral("patternAxis"));
        axis->addItem(tr("Setup Z"));
        axis->addItem(tr("4th axis (A)"));
        axis->addItem(tr("Picked"));
        axis->setCurrentIndex(static_cast<int>(pat.axis));
        axis->setToolTip(tr("About the setup's Z through the centre, the 4th axis (each "
                            "instance indexed on A), or a picked cylindrical face or circular "
                            "edge"));
        connect(axis, &QComboBox::activated, this, [change](int index) {
            change(
                [&](OperationPattern& p) { p.axis = static_cast<document::CircularAxis>(index); });
        });
        row->addWidget(axis);
        const QString pickId = QStringLiteral("patternAxisPick");
        auto* pick = pickButton(pickId, tr("Pick"));
        pick->setObjectName(pickId);
        pick->setToolTip(tr("About the cylindrical face or circular edge you pick next"));
        connect(pick, &QPushButton::clicked, this, [this, pickId, change] {
            withPick(pickId, std::nullopt,
                     tr("Pick a cylindrical face or a circular edge for the pattern's axis"),
                     [change](const document::ShapeRef& ref) {
                         change([&](OperationPattern& p) {
                             p.axis = document::CircularAxis::Picked;
                             p.axisShape = ref;
                         });
                     });
        });
        row->addWidget(pick);
        row->addStretch();
        addPickRow(form, tr("About"), row,
                   pat.axis == document::CircularAxis::Picked ? shapeText(pat.axisShape)
                                                              : QString(),
                   QStringLiteral("patternAxisPicked"));
        if (pat.axis == document::CircularAxis::SetupZ) {
            const char* names[] = {"patternCentreX", "patternCentreY"};
            const QString labels[] = {tr("Centre X"), tr("Centre Y")};
            for (int a = 0; a < 2; ++a) {
                auto* centre = new LengthSpinBox(pat.centre[a], unit_);
                centre->setObjectName(QLatin1String(names[a]));
                centre->setToolTip(tr("Where the axis is, in the setup's WCS"));
                connect(centre, &LengthSpinBox::mmChanged, this, [change, a](double v) {
                    change([&](OperationPattern& p) { p.centre[a] = v; });
                });
                enableSetupFormula(centre, setup, fieldKey + (a == 0 ? "centre_x" : "centre_y"));
                form->addRow(labels[a], centre);
            }
        }
        auto* count = countBox(pat.count, QStringLiteral("patternCount"),
                               tr("Instances round the axis, the first included"), "count");
        connect(count, &QDoubleSpinBox::valueChanged, this, [change](double v) {
            change([&](OperationPattern& p) { p.count = static_cast<int>(std::lround(v)); });
        });
        form->addRow(tr("Count"), count);
        auto* equal = new QCheckBox(tr("Equal spacing"));
        equal->setObjectName(QStringLiteral("patternEqual"));
        equal->setChecked(pat.equalSpacing);
        equal->setToolTip(tr("The angle is the total the instances share out (360°: all round); "
                             "otherwise it is the angle between neighbours"));
        connect(equal, &QCheckBox::toggled, this,
                [change](bool on) { change([&](OperationPattern& p) { p.equalSpacing = on; }); });
        form->addRow(QString(), equal);
        auto* angle = new UnitSpinBox(Quantity::Angle, degreeText());
        angle->setObjectName(QStringLiteral("patternAngle"));
        angle->setRange(-360.0, 360.0);
        angle->setDecimals(3);
        angle->setValue(pat.angle);
        connect(angle, &QDoubleSpinBox::valueChanged, this,
                [change](double v) { change([&](OperationPattern& p) { p.angle = v; }); });
        enableSetupFormula(angle, setup, fieldKey + "angle");
        form->addRow(pat.equalSpacing ? tr("Total angle") : tr("Angle between"), angle);
        auto* step = new QLabel(
            tr("%1 between neighbours")
                .arg(QString::number(document::circularStep(pat), 'g', 6) + degreeText()));
        step->setObjectName(QStringLiteral("patternStep"));
        form->addRow(QString(), step);
        auto* direction = new QComboBox;
        direction->setObjectName(QStringLiteral("patternDirection"));
        direction->addItem(tr("Anticlockwise"));
        direction->addItem(tr("Clockwise"));
        direction->setCurrentIndex(pat.clockwise ? 1 : 0);
        direction->setToolTip(tr("Seen from the positive end of the axis"));
        connect(direction, &QComboBox::activated, this, [change](int index) {
            change([&](OperationPattern& p) { p.clockwise = index == 1; });
        });
        form->addRow(tr("Direction"), direction);
    }
    addHeading(form, tr("Instances"));
    QStringList skipped;
    for (int n : pat.skip) {
        skipped << QString::number(n);
    }
    auto* skip = new QLineEdit(skipped.join(QStringLiteral(", ")));
    skip->setObjectName(QStringLiteral("patternSkip"));
    skip->setPlaceholderText(tr("none"));
    skip->setToolTip(tr("Instance numbers not machined, such as 3, 5 (instance 1, the operations "
                        "as they are, is always machined). A linear pattern numbers along "
                        "direction 1 first."));
    connect(skip, &QLineEdit::editingFinished, this, [this, skip, change, now] {
        std::vector<int> numbers;
        for (const QString& part : skip->text().split(
                 QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
            bool ok = false;
            const int n = part.toInt(&ok);
            if (!ok) {
                QTimer::singleShot(0, this, [this, part] {
                    QMessageBox::warning(this, tr("Pattern"),
                                         tr("'%1' is not an instance number").arg(part));
                    showSelection(selection_);
                });
                return;
            }
            numbers.push_back(n);
        }
        std::sort(numbers.begin(), numbers.end());
        numbers.erase(std::unique(numbers.begin(), numbers.end()), numbers.end());
        if (numbers == now->skip) {
            return;
        }
        change([&](OperationPattern& p) { p.skip = numbers; });
    });
    form->addRow(tr("Skip"), skip);
    auto* order = new QComboBox;
    order->setObjectName(QStringLiteral("patternOrder"));
    order->addItem(tr("By operation"));
    order->addItem(tr("By instance"));
    order->setCurrentIndex(pat.order == document::PatternOrder::ByInstance ? 1 : 0);
    order->setToolTip(tr("By operation: each operation at every instance before the next "
                         "operation (fewer tool changes). By instance: all the operations at "
                         "an instance before the next instance."));
    connect(order, &QComboBox::activated, this, [change](int index) {
        change([&](OperationPattern& p) {
            p.order = index == 1 ? document::PatternOrder::ByInstance
                                 : document::PatternOrder::ByOperation;
        });
    });
    form->addRow(tr("Order"), order);
    const int all = document::instanceCount(pat);
    const int machined = all - static_cast<int>(pat.skip.size());
    auto* summary = new QLabel(qs(document::patternSummary(pat, unit_)) + QLatin1Char('\n') +
                               tr("%n instance(s) machined", nullptr, std::max(machined, 0)));
    summary->setObjectName(QStringLiteral("patternSummary"));
    summary->setWordWrap(true);
    form->addRow(tr("Machined"), summary);
}

void PropertyPanel::buildProject() {
    const Project& p = doc_->project();
    QFormLayout* form = newForm(tr("Project"));
    auto* name = new QLineEdit(qs(p.name));
    connect(name, &QLineEdit::editingFinished, this, [this, name] {
        commit("Rename project", [&](Project& pr) { pr.name = ss(name->text()); });
    });
    form->addRow(tr("Name"), name);
    // For the setup sheet (#308).
    for (const auto& row :
         {std::tuple{tr("Part"), &Project::part, "Edit part"},
          std::tuple{tr("Material"), &Project::material, "Edit material"},
          std::tuple{tr("Programmer"), &Project::programmer, "Edit programmer"}}) {
        const auto field = std::get<1>(row);
        const char* edit = std::get<2>(row);
        auto* line = new QLineEdit(qs(p.*field));
        connect(line, &QLineEdit::editingFinished, this, [this, line, field, edit] {
            if (ss(line->text()) != doc_->project().*field) {
                commit(edit, [&](Project& pr) { pr.*field = ss(line->text()); });
            }
        });
        form->addRow(std::get<0>(row), line);
    }

    auto* unit = new QComboBox;
    unit->addItem(tr("Millimetres"), static_cast<int>(LengthUnit::Millimeter));
    unit->addItem(tr("Inches"), static_cast<int>(LengthUnit::Inch));
    unit->setCurrentIndex(p.displayUnit == LengthUnit::Inch ? 1 : 0);
    connect(unit, &QComboBox::currentIndexChanged, this, [this, unit] {
        commit("Change display unit", [&](Project& pr) {
            pr.displayUnit = static_cast<LengthUnit>(unit->currentData().toInt());
        });
    });
    form->addRow(tr("Display unit"), unit);

    auto* notes = new QPlainTextEdit(qs(p.notes));
    notes->setMaximumHeight(120);
    auto* saveNotes = new QPushButton(tr("Save notes"));
    connect(saveNotes, &QPushButton::clicked, this, [this, notes] {
        commit("Edit notes", [&](Project& pr) { pr.notes = ss(notes->toPlainText()); });
    });
    form->addRow(tr("Notes"), notes);
    form->addRow(QString(), saveNotes);
    buildProjectVariables(form);

    const auto issues = p.validate();
    auto* status = new QLabel(
        issues.empty() ? tr("No problems found.")
                       : tr("%n problem(s):\n", nullptr, static_cast<int>(issues.size())) +
                             qs(issues.front()));
    status->setWordWrap(true);
    status->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->addRow(tr("Check"), status);
}

UnitSpinBox* PropertyPanel::newVariableValue(QTableWidget* table, int row,
                                             std::shared_ptr<NewVariableValue> pending) {
    // The value of a variable not made yet (DL-0126): a number or a formula of the project
    // scope's variables, as a made one's; it is made once its row has a name too.
    auto* value = new UnitSpinBox(Quantity::Length, lengthUnitText(doc_->project().displayUnit));
    value->setUnitShown(false); // a length typed in another unit is converted
    value->setObjectName(QStringLiteral("projectVariableValue"));
    value->setDecimals(6);
    value->setTrailingZeros(false);
    value->setRange(-1.0e9, 1.0e9);
    value->setFrame(false);
    value->setButtonSymbols(QAbstractSpinBox::NoButtons);
    value->setValue(0.0);
    const auto name = [table, row] {
        const QTableWidgetItem* cell = table->item(row, 0);
        QString t = cell ? cell->text().trimmed() : QString();
        if (t.startsWith(u'#')) {
            t.remove(0, 1);
        }
        return ss(t);
    };
    const auto typed = [this, name, pending](double v) {
        pending->value = ss(QLocale::c().toString(v, 'g', 15));
        pending->formula.clear();
        pending->variables.clear();
        const std::string n = name();
        if (!n.empty()) {
            commit("Add variable #" + n, [&](Project& pr) {
                pr.variables.push_back(
                    {document::checkProjectVariableName(pr, n), pending->value, {}});
            });
        }
    };
    connect(value, &QDoubleSpinBox::valueChanged, this, typed);
    // A number entered that is the value shown (its 0, or a formula's value) changes nothing
    // the field reports: a value too, as a changed one is.
    connect(value, &UnitSpinBox::numberEntered, this, [value, typed](double v) {
        if (std::abs(v - value->value()) < 1e-12) {
            typed(v);
        }
    });
    auto variables = [this]() -> std::vector<tooling::FormulaVariable> {
        return doc_ ? document::projectScopeVariables(doc_->project(),
                                                      document::formulaGeometry(*doc_))
                    : std::vector<tooling::FormulaVariable>{};
    };
    auto put = [name, pending](Project& pr, const std::optional<std::string>& formula) {
        pending->formula = formula.value_or(std::string());
        pending->variables.clear(); // a formula without unknown names
        const std::string n = name();
        if (n.empty() || !formula) {
            return false; // kept for when the row has a name
        }
        pr.variables.push_back({document::checkProjectVariableName(pr, n), "0", *formula});
        return true;
    };
    FieldFormula field =
        formulaField("new variable", nullptr, QString(), std::move(variables), std::move(put));
    // Without a name yet, the variables its unknown-variable prompt made wait with the formula,
    // to be made with the row (as one undo step) once it has a name.
    field.create = [create = field.create, name, pending](const std::string& formula,
                                                          const FieldFormula::NewVariables& made) {
        if (name().empty()) {
            pending->value.clear();
            pending->formula = formula;
            pending->variables = made;
            return;
        }
        create(formula, made);
    };
    value->enableFormulas(std::move(field));
    return value;
}

void PropertyPanel::buildProjectVariables(QFormLayout* form) {
    // The project's variables (issue #302): a name and a value each. A row added is made once
    // it has both; renaming or deleting one leaves the formulas that use it as they are. A value
    // may be a formula of the project scope's variables (DL-0126).
    const Project& p = doc_->project();
    const std::vector<tooling::FormulaVariable> values =
        document::projectVariables(p, document::formulaGeometry(*doc_));
    auto* table = new QTableWidget(static_cast<int>(p.variables.size()), 2);
    table->setObjectName(QStringLiteral("projectVariables"));
    table->setHorizontalHeaderLabels({tr("Name"), tr("Value")});
    table->verticalHeader()->hide();
    table->horizontalHeader()->setStretchLastSection(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setMaximumHeight(160);
    for (std::size_t i = 0; i < p.variables.size(); ++i) {
        const int row = static_cast<int>(i);
        const std::string name = p.variables[i].name;
        table->setItem(row, 0, new QTableWidgetItem(qs(name)));
        auto* value = new UnitSpinBox(Quantity::Length, lengthUnitText(p.displayUnit));
        value->setUnitShown(false); // a length typed in another unit is converted
        value->setObjectName(QStringLiteral("projectVariableValue"));
        value->setDecimals(6);
        value->setTrailingZeros(false);
        value->setRange(-1.0e9, 1.0e9);
        value->setFrame(false);
        value->setButtonSymbols(QAbstractSpinBox::NoButtons);
        // What its formula computes; one that cannot be evaluated keeps the value stored.
        value->setValue(values[i].value.value_or(
            document::projectVariableValue(p.variables[i].value, p.displayUnit).value_or(0.0)));
        connect(value, &QDoubleSpinBox::valueChanged, this, [this, name](double v) {
            commit("Edit variable #" + name, [&](Project& pr) {
                for (document::ProjectVariable& pv : pr.variables) {
                    if (pv.name == name) {
                        pv.value = ss(QLocale::c().toString(v, 'g', 15));
                        pv.formula.clear(); // a value replaces the formula
                    }
                }
            });
        });
        enableVariableFormula(value, name);
        table->setCellWidget(row, 1, value);
    }
    const std::size_t count = p.variables.size();
    // The row not made yet: its value field's number or formula, until it has a name too.
    auto pending = std::make_shared<NewVariableValue>();
    // The variable a row shows, by its name: the project may have changed since (an agent).
    std::vector<std::string> shown;
    for (const document::ProjectVariable& v : p.variables) {
        shown.push_back(v.name);
    }
    const auto shownAt = [shown](auto& pr, std::size_t row) {
        auto& vars = pr.variables;
        const auto it = std::find_if(vars.begin(), vars.end(), [&](const auto& v) {
            return row < shown.size() && v.name == shown[row];
        });
        using Found = decltype(&*it);
        return it == vars.end() ? Found{} : &*it;
    };
    connect(
        table, &QTableWidget::itemChanged, this,
        [this, table, count, shownAt, pending](QTableWidgetItem* item) {
            const auto row = static_cast<std::size_t>(item->row());
            const auto text = [table, row](int column) {
                const QTableWidgetItem* cell = table->item(static_cast<int>(row), column);
                QString t = cell ? cell->text().trimmed() : QString();
                if (column == 0 && t.startsWith(u'#')) {
                    t.remove(0, 1);
                }
                return ss(t);
            };
            if (row >= count) {
                const std::string name = text(0);
                if (name.empty() || (pending->value.empty() && pending->formula.empty())) {
                    return; // made once it has both
                }
                commit("Add variable #" + name, [&](Project& pr) {
                    // The variables its formula's prompt made first, then the row's own.
                    for (const auto& [made, value] : pending->variables) {
                        const std::string checked = document::checkProjectVariableName(pr, made);
                        if (!document::projectVariableValue(value, pr.displayUnit)) {
                            throw Error(ErrorCode::InvalidArgument,
                                        "'" + value + "' is not a number");
                        }
                        pr.variables.push_back({checked, value, {}});
                    }
                    pr.variables.push_back({document::checkProjectVariableName(pr, name),
                                            pending->formula.empty() ? pending->value : "0",
                                            pending->formula});
                });
                return;
            }
            if (!shownAt(doc_->project(), row)) {
                return; // gone since the list was shown; showing the page again lists what is there
            }
            const std::string was = shownAt(doc_->project(), row)->name;
            // A made row's value is its field (above).
            if (item->column() == 0) {
                const std::string name = text(0);
                commit("Rename variable #" + was, [&](Project& pr) {
                    shownAt(pr, row)->name = document::checkProjectVariableName(pr, name, was);
                });
            }
        });
    form->addRow(tr("Variables"), table);

    auto* add = new QPushButton(tr("Add"));
    add->setObjectName(QStringLiteral("addVariable"));
    connect(add, &QPushButton::clicked, this, [this, table, count, pending] {
        // One row not made yet at a time: making a variable shows the page again.
        int row = static_cast<int>(count);
        if (row == table->rowCount()) {
            const QSignalBlocker block(table); // empty: nothing to make yet
            table->insertRow(row);
            table->setItem(row, 0, new QTableWidgetItem);
            table->setCellWidget(row, 1, newVariableValue(table, row, pending));
        }
        table->setCurrentCell(row, 0);
        table->editItem(table->item(row, 0));
    });
    auto* remove = new QPushButton(tr("Delete"));
    remove->setObjectName(QStringLiteral("deleteVariable"));
    connect(remove, &QPushButton::clicked, this, [this, table, count, shownAt, pending] {
        const int row = table->currentRow();
        if (row < 0) {
            return;
        }
        if (static_cast<std::size_t>(row) >= count) {
            table->removeRow(row); // not made yet: what it had goes with it
            *pending = NewVariableValue{};
            return;
        }
        const document::ProjectVariable* gone =
            shownAt(doc_->project(), static_cast<std::size_t>(row));
        if (!gone) {
            return; // deleted already
        }
        const std::string name = gone->name;
        commit("Delete variable #" + name, [&](Project& pr) {
            std::erase_if(pr.variables, [&](const auto& v) { return v.name == name; });
        });
    });
    // Under the list, apart from it.
    auto* buttonsBox = new QWidget;
    QHBoxLayout* buttons = fieldRow(buttonsBox);
    buttons->setContentsMargins(0, kRowSpacing, 0, 0);
    buttons->addWidget(add);
    buttons->addWidget(remove);
    form->addRow(QString(), buttonsBox);
}

void PropertyPanel::buildModel(const document::ModelEntry& model) {
    const Uuid id = model.id;
    QFormLayout* form = newForm(tr("Model"));
    auto* name = new QLineEdit(qs(model.name));
    connect(name, &QLineEdit::editingFinished, this, [this, id, name] {
        commit("Rename model", [&](Project& pr) {
            for (auto& m : pr.models) {
                if (m.id == id) {
                    m.name = ss(name->text());
                }
            }
        });
    });
    form->addRow(tr("Name"), name);
    // Soft jaws, or the blanks they are cut from (DL-0145).
    const bool softJaws = model.softJaws.has_value();
    const auto& models = doc_->project().models;
    const bool softBlanks =
        std::any_of(models.begin(), models.end(), [&](const document::ModelEntry& m) {
            return m.softJaws && m.softJaws->blanksModel == id;
        });
    if (!model.blank && !softJaws && !softBlanks) {
        auto* source = new QLabel(qs(model.sourcePath));
        source->setWordWrap(true);
        source->setTextInteractionFlags(Qt::TextSelectableByMouse);
        form->addRow(tr("Imported from"), source);
    }

    // What the model is, read only: in a box, apart from the rows that are typed in.
    const bool outOfDate = (softJaws || softBlanks) && document::softJawsModelOutOfDate(*doc_, id);
    auto* facts = new ResultBox(model.blank  ? tr("Generated dovetail blank")
                                : outOfDate  ? tr("Generated soft jaws (out of date)")
                                : softJaws   ? tr("Generated soft jaws")
                                : softBlanks ? tr("Soft jaw blanks")
                                             : tr("Geometry"));
    facts->setObjectName(QStringLiteral("modelFacts"));
    QStringList fixtureOf;
    QStringList stockOf;
    for (const auto& s : doc_->project().setups) {
        if (std::find(s.fixtures.begin(), s.fixtures.end(), id) != s.fixtures.end()) {
            fixtureOf << qs(s.name);
        }
        if (s.stock.kind == StockKind::Model && s.stock.model == id) {
            stockOf << qs(s.name);
        }
    }
    const auto wrapped = [](const QString& text) {
        auto* label = new QLabel(text);
        label->setWordWrap(true);
        return label;
    };
    if (!fixtureOf.isEmpty()) {
        facts->add(tr("Fixture in"), wrapped(fixtureOf.join(QStringLiteral(", "))));
    }
    if (!stockOf.isEmpty()) {
        QLabel* label = wrapped(stockOf.join(QStringLiteral(", ")));
        label->setToolTip(tr("The stock of these setups: not machined, the toolpaths and the "
                             "simulation start from it"));
        facts->add(tr("Stock of"), label);
    }

    if (const cad::Model* cadModel = doc_->model(id)) {
        const cad::ModelInfo info = cadModel->info();
        const Vec3 size = info.bounds.size();
        facts->add(tr("Size"), wrapped(QStringLiteral("%1 × %2 × %3")
                                           .arg(formatLength(size.x(), unit_, false),
                                                formatLength(size.y(), unit_, false),
                                                formatLength(size.z(), unit_))));
        facts->add(tr("Volume"), new QLabel(formatVolume(info.volume, unit_)));
        facts->add(tr("Faces"), new QLabel(QString::number(info.faces)));
        const auto holes = cad::findHoles(*cadModel);
        QStringList lines;
        for (const auto& h : holes) {
            lines << QStringLiteral("Ø%1 × %2")
                         .arg(formatLength(h.diameter, unit_, false), formatLength(h.depth, unit_));
        }
        auto* holesLabel = new QLabel(holes.empty() ? tr("none") : lines.join(QLatin1Char('\n')));
        facts->add(tr("Holes (Z)"), holesLabel);
    } else {
        facts->add(tr("Shape"), new QLabel(tr("Not loaded")));
    }
    form->addRow(facts);

    if (model.blank) {
        buildDovetailBlank(addSection(QStringLiteral("modelShape"), tr("Shape"), true), model);
    }
    buildModelPlacement(addSection(QStringLiteral("modelPosition"), tr("Position"), true), model);
}

void PropertyPanel::buildSketch(const document::Sketch& sketch) {
    const Uuid id = sketch.id;
    QFormLayout* form = newForm(tr("Sketch"));
    auto* name = new QLineEdit(qs(sketch.name));
    connect(name, &QLineEdit::editingFinished, this, [this, id, name] {
        commit("Rename sketch", [&](Project& pr) {
            if (document::Sketch* s = pr.findSketch(id)) {
                s->name = ss(name->text());
            }
        });
    });
    form->addRow(tr("Name"), name);
    const Project& p = doc_->project();
    const document::ModelEntry* on = sketch.faceModel ? p.findModel(*sketch.faceModel) : nullptr;
    form->addRow(tr("Plane"),
                 new QLabel(on ? tr("On a face of %1 (follows it)").arg(qs(on->name))
                               : tr("Origin %1, %2, %3; normal %4, %5, %6")
                                     .arg(formatLength(sketch.origin.x(), unit_, false),
                                          formatLength(sketch.origin.y(), unit_, false),
                                          formatLength(sketch.origin.z(), unit_, false))
                                     .arg(sketch.normal.x(), 0, 'g', 4)
                                     .arg(sketch.normal.y(), 0, 'g', 4)
                                     .arg(sketch.normal.z(), 0, 'g', 4)));
    document::Sketch solved = sketch;
    QString freedom;
    try {
        const document::SketchStatus st = document::solveSketch(solved);
        freedom = st.freedom == sketch::Freedom::Under   ? tr("%n degree(s) of freedom", "", st.dof)
                  : st.freedom == sketch::Freedom::Fully ? tr("Fully constrained")
                                                         : tr("Over-constrained");
    } catch (const Error& e) {
        freedom = QString::fromUtf8(e.what());
    }
    form->addRow(tr("Constraints"), new QLabel(freedom));
    const document::SketchProfiles profiles = document::sketchProfiles(sketch, 1e-3);
    QString shape = tr("%n closed profile(s)", "", static_cast<int>(profiles.regions.size()));
    if (!profiles.openEnds.empty()) {
        shape += QStringLiteral("; ") +
                 tr("%n open chain(s)", "", static_cast<int>(profiles.openEnds.size() / 2));
    }
    form->addRow(tr("Profiles"), new QLabel(shape));
    auto* open = new QPushButton(tr("Edit Sketch"));
    open->setObjectName(QStringLiteral("editSketch"));
    connect(open, &QPushButton::clicked, this, [this, id] { emit editSketchRequested(id); });
    form->addRow(QString(), open);
}

void PropertyPanel::buildDovetailBlank(QFormLayout* form, const document::ModelEntry& model) {
    const Uuid id = model.id;
    const document::DovetailBlankSpec& spec = *model.blank;
    addHeading(form, tr("Block"));
    // One value changed: the blank is made again (model.set_dovetail_blank), one undo step.
    const auto setAll = [this, id](Json values) {
        if (!doc_) {
            return;
        }
        values["model"] = id.toString();
        try {
            const Json result = document::commands::run(*doc_, "model.set_dovetail_blank", values,
                                                        "Resize dovetail blank");
            const int broken = static_cast<int>(result.value("broken", Json::array()).size());
            if (broken > 0) {
                // Not from here: this runs in the changed field's own signal, and the page (the
                // field with it) is made again while the message is up.
                QTimer::singleShot(0, this, [this, broken] {
                    QMessageBox::warning(
                        this, tr("Dovetail blank"),
                        tr("The blank has other faces now, and %n face(s), edge(s) or point(s) "
                           "picked on it could not be found again. Pick them again in the "
                           "operations and setups that show a problem.",
                           nullptr, broken));
                });
            }
        } catch (const Error& e) {
            const QString why = QString::fromUtf8(e.what());
            QTimer::singleShot(0, this, [this, why] {
                QMessageBox::warning(this, tr("Dovetail blank"), why);
                // The project is as it was: so are the fields.
                showSelection(selection_);
            });
        }
    };
    const auto set = [setAll](const char* key, const Json& value) {
        setAll(Json{{key, value}});
    };
    const auto length = [&](const QString& label, const char* name, double value,
                            const QString& tip, std::function<void(double)> changed) {
        auto* spin = new LengthSpinBox(value, unit_);
        spin->setObjectName(QLatin1String(name));
        spin->setToolTip(tip);
        connect(spin, &LengthSpinBox::mmChanged, this, std::move(changed));
        form->addRow(label, spin);
    };
    const char* sizeNames[] = {"blankSizeX", "blankSizeY", "blankSizeZ"};
    const QString sizeLabels[] = {tr("Width"), tr("Length"), tr("Height")};
    const QString sizeTips[] = {tr("The stock's size across the dovetail (the blank's X)"),
                                tr("The stock's size along the dovetail (the blank's Y)"),
                                tr("The stock's height, the tenon included (the blank's Z)")};
    for (int a = 0; a < 3; ++a) {
        length(sizeLabels[a], sizeNames[a], spec.size[a], sizeTips[a],
               [this, id, a, set](double v) {
                   const document::ModelEntry* m = doc_ ? doc_->project().findModel(id) : nullptr;
                   if (!m || !m->blank) {
                       return;
                   }
                   Vec3 size = m->blank->size;
                   size[a] = v;
                   set("size", Json::array({size.x(), size.y(), size.z()}));
               });
    }
    addHeading(form, tr("Tenon"));
    length(tr("Width"), "blankTenonWidth", spec.tenon.width,
           tr("The tenon's width where it meets the shoulder"),
           [set](double v) { set("tenon_width", v); });
    length(tr("Depth"), "blankTenonDepth", spec.tenon.depth,
           tr("From the shoulder down to the tenon's bottom"),
           [set](double v) { set("tenon_depth", v); });
    const auto angle = [&](const QString& label, const char* name, const char* key, double value) {
        auto* spin = new UnitSpinBox(Quantity::Angle, degreeText());
        spin->setObjectName(QLatin1String(name));
        spin->setRange(0.001, 90.0); // every angle the blank takes (checkDovetailBlank)
        spin->setDecimals(3);
        spin->setKeyboardTracking(false);
        spin->setValue(radToDeg(value));
        spin->setToolTip(tr("The dovetail angle of this flank, between the shoulder and the "
                            "flank: 60° for a 60° dovetail, the figure its cutter is named by; "
                            "90° for a straight side"));
        connect(spin, &QDoubleSpinBox::valueChanged, this,
                [set, key](double degrees) { set(key, degrees); });
        form->addRow(label, spin);
    };
    angle(tr("Angle at −X"), "blankAngleA", "angle_a_deg", spec.tenon.angleA);
    angle(tr("Angle at +X"), "blankAngleB", "angle_b_deg", spec.tenon.angleB);
    addHeading(form, tr("Locating slots"));
    length(tr("Width"), "blankSlotWidth", spec.tenon.slotWidth,
           tr("The locating slots' width along the dovetail: the pin's diameter and its "
              "clearance. A slot is as deep as the tenon"),
           [set](double v) { set("slot_width", v); });
    // The slots' positions, in the display unit: "along" or "along:across".
    const double perUnit = unit_ == LengthUnit::Inch ? 25.4 : 1.0;
    // Shown rounded, to the digits a length is shown with (4 in inches, 3 in mm): a position
    // taken from a fixture's pin is seldom round in the unit shown. An entry left as shown
    // keeps its exact value (see below); one retyped is what was typed.
    const int digits = lengthDecimals(unit_);
    const auto shown = [perUnit, digits](double mm) {
        QString text = QString::number(mm / perUnit, 'f', digits);
        // But never as 0 what is not: across, the sign is the side the slot opens to, so a
        // pin a hair off the middle is shown in full.
        if (mm != 0.0 && text.toDouble() == 0.0) {
            return QString::number(mm / perUnit, 'g', QLocale::FloatingPointShortest);
        }
        while (text.contains(QLatin1Char('.')) &&
               (text.endsWith(QLatin1Char('0')) || text.endsWith(QLatin1Char('.')))) {
            const bool point = text.endsWith(QLatin1Char('.'));
            text.chop(1);
            if (point) {
                break;
            }
        }
        return text == QStringLiteral("-0") ? QStringLiteral("0") : text;
    };
    QStringList at;
    std::vector<std::pair<double, double>> exact;
    for (std::size_t i = 0; i < spec.tenon.slotOffsets.size(); ++i) {
        const double across = spec.tenon.slotAcrossAt(i);
        const QString along = shown(spec.tenon.slotOffsets[i]);
        at << (across == 0.0 ? along : QStringLiteral("%1:%2").arg(along, shown(across)));
        exact.emplace_back(spec.tenon.slotOffsets[i], across);
    }
    auto* slotsAt = new QLineEdit(at.join(QStringLiteral(", ")));
    slotsAt->setObjectName(QStringLiteral("blankSlotOffsets"));
    slotsAt->setToolTip(tr("Each locating pin's centre from the stock's middle along the "
                           "dovetail, with its place across from the tenon's middle towards +X "
                           "after a colon (20:12), separated by commas (%1); empty for no "
                           "slots. A slot is a half circle about its pin, open through the "
                           "nearer side of the stock. Another number of slots gives the blank "
                           "other faces: what is picked on it is then found again where it can "
                           "be")
                            .arg(lengthSuffix(unit_).trimmed()));
    connect(
        slotsAt, &QLineEdit::editingFinished, this, [this, slotsAt, setAll, perUnit, at, exact] {
            Json offsets = Json::array();
            Json acrosses = Json::array();
            // Empty: no slots. Else every entry between the commas is a position.
            const QString typed = slotsAt->text().trimmed();
            if (typed == at.join(QStringLiteral(", "))) {
                return; // as shown: nothing was typed
            }
            const QStringList entries =
                typed.isEmpty() ? QStringList() : typed.split(QLatin1Char(','));
            // An entry that says what a slot was shown as is that slot, wherever it is in the
            // list now (one before it may have been deleted): the one at its place first.
            std::vector<bool> taken(static_cast<std::size_t>(at.size()), false);
            const auto shownAs = [&](qsizetype i, const QString& text) -> qsizetype {
                if (i < at.size() && !taken[static_cast<std::size_t>(i)] && at[i] == text) {
                    return i;
                }
                for (qsizetype k = 0; k < at.size(); ++k) {
                    if (!taken[static_cast<std::size_t>(k)] && at[k] == text) {
                        return k;
                    }
                }
                return -1;
            };
            for (qsizetype i = 0; i < entries.size(); ++i) {
                const QString& text = entries[i];
                if (const qsizetype k = shownAs(i, text.trimmed()); k >= 0) {
                    // Not retyped: the slot's own position, not the rounded one shown.
                    taken[static_cast<std::size_t>(k)] = true;
                    offsets.push_back(exact[static_cast<std::size_t>(k)].first);
                    acrosses.push_back(exact[static_cast<std::size_t>(k)].second);
                    continue;
                }
                const QStringList pair = text.split(QLatin1Char(':'));
                bool ok = false;
                const double along = pair.value(0).trimmed().toDouble(&ok);
                bool okAcross = pair.size() < 2;
                const double across =
                    pair.size() < 2 ? 0.0 : pair.value(1).trimmed().toDouble(&okAcross);
                if (!ok || !okAcross || pair.size() > 2) {
                    QMessageBox::warning(this, tr("Dovetail blank"),
                                         tr("'%1' is not a position: a number, or two with a colon "
                                            "between them.")
                                             .arg(text.trimmed()));
                    refreshLater();
                    return;
                }
                offsets.push_back(along * perUnit);
                acrosses.push_back(across * perUnit);
            }
            setAll(Json{{"slot_offsets", offsets}, {"slot_across", acrosses}});
        });
    form->addRow(tr("Positions"), slotsAt);
    QLabel* how = mutedCaption(tr("In %1, from the middle: along, or along:across. Commas "
                                  "between slots.")
                                   .arg(lengthSuffix(unit_).trimmed()));
    how->setObjectName(QStringLiteral("blankSlotOffsetsHint"));
    how->setWordWrap(true);
    form->addRow(QString(), how);
}

void PropertyPanel::buildModelPlacement(QFormLayout* form, const document::ModelEntry& model) {
    const Uuid id = model.id;
    const char* axes[] = {"X", "Y", "Z"};
    const char* axisKeys[] = {"x", "y", "z"}; // the formulas' field keys
    auto place = [this, id](const std::string& label, const document::Frame& placement) {
        commit(label, [&](Project& pr) {
            for (auto& m : pr.models) {
                if (m.id == id) {
                    m.placement = placement;
                }
            }
        });
    };
    // The placement as numbers (DL-0096): its origin and its turns about X, then Y, then Z.
    for (int a = 0; a < 3; ++a) {
        auto* spin = new LengthSpinBox(model.placement.origin[a], unit_);
        spin->setObjectName(QStringLiteral("modelOrigin") + QLatin1String(axes[a]));
        connect(spin, &LengthSpinBox::mmChanged, this, [this, id, a](double v) {
            commit("Move model", [&](Project& pr) {
                for (auto& m : pr.models) {
                    if (m.id == id) {
                        m.placement.origin[a] = v;
                    }
                }
            });
        });
        spin->setToolTip(
            tr("The model's origin along the project %1 axis").arg(QLatin1String(axes[a])));
        enableModelFormula(spin, model, std::string("origin_") + axisKeys[a]); // #345
        if (a == 0) {
            addHeading(form, tr("Origin"));
        }
        form->addRow(QLatin1String(axes[a]), spin);
    }
    Vec3 angles = Vec3::Zero();
    try {
        angles = document::placementAngles(model.placement);
    } catch (const Error&) {
        // a degenerate placement: shown as no turn, typing a turn sets it right
    }
    for (int a = 0; a < 3; ++a) {
        auto* spin = new UnitSpinBox(Quantity::Angle, degreeText());
        spin->setObjectName(QStringLiteral("modelAngle") + QLatin1String(axes[a]));
        spin->setRange(-360.0, 360.0);
        spin->setDecimals(3);
        spin->setKeyboardTracking(false);
        spin->setValue(radToDeg(angles[a]));
        spin->setToolTip(tr("The model's turn about the project %1 axis, about its origin (the "
                            "turns apply about X, then Y, then Z)")
                             .arg(QLatin1String(axes[a])));
        enableModelFormula(spin, model, std::string("rotation_") + axisKeys[a]); // #345
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, id, a, place](double degrees) {
            const document::ModelEntry* m = doc_->project().findModel(id);
            if (!m) {
                return;
            }
            Vec3 now = Vec3::Zero();
            try {
                now = document::placementAngles(m->placement);
            } catch (const Error&) {
            }
            now[a] = degToRad(degrees);
            place("Turn model", document::withPlacementAngles(m->placement, now));
        });
        if (a == 0) {
            addHeading(form, tr("Rotation"));
        }
        form->addRow(QLatin1String(axes[a]), spin);
    }
    // What moves the model when pressed, apart from the values above that are the placement.
    form = addSection(QStringLiteral("modelMove"), tr("Turn and align"), true);
    // Turns about the project axes through the model's centre: 90° or a typed angle.
    addHeading(form, tr("Turn about its centre"));
    auto* turnButtons = new QWidget;
    turnButtons->setProperty("narrowRow", true); // see compactPage
    auto* turns = fieldRow(turnButtons);
    auto* angle = new UnitSpinBox(Quantity::Angle, degreeText());
    angle->setObjectName(QStringLiteral("modelTurnAngle"));
    angle->setRange(-360.0, 360.0);
    angle->setDecimals(3);
    angle->setValue(turnAngle_);
    angle->setToolTip(tr("The angle the buttons below turn the model by"));
    connect(angle, &QDoubleSpinBox::valueChanged, this, [this](double v) { turnAngle_ = v; });
    form->addRow(tr("Angle"), angle);
    for (int a = 0; a < 3; ++a) {
        auto* turn = new QPushButton(QLatin1String(axes[a]));
        turn->setObjectName(QStringLiteral("modelTurn") + QLatin1String(axes[a]));
        turn->setToolTip(tr("Turns the model by the angle about the project %1 axis, around its "
                            "centre")
                             .arg(QLatin1String(axes[a])));
        connect(turn, &QPushButton::clicked, this, [this, id, a, place] {
            const cad::Model* loaded = doc_->model(id);
            const document::ModelEntry* m = doc_->project().findModel(id);
            if (!loaded || !m) {
                return;
            }
            // The middle of its box in its own frame: the same point however it is turned, so
            // turned back it is where it was.
            const Vec3 centre = m->placement.toParent() * loaded->info().bounds.center();
            place("Turn model", document::rotatedPlacement(m->placement, Vec3::Unit(a),
                                                           degToRad(turnAngle_), centre));
        });
        turns->addWidget(turn);
    }
    form->addRow(tr("Turn about"), turnButtons);

    // Against another model: align picked faces, edges or corners, or a side at an offset.
    const Project& p = doc_->project();
    if (p.models.size() < 2) {
        return;
    }
    addHeading(form, tr("Align with another model"));
    auto* align = new QPushButton(tr("Pick and Align…"));
    align->setObjectName(QStringLiteral("modelAlign"));
    align->setCheckable(true);
    align->setChecked(alignPick_ && alignPick_->model == id);
    align->setToolTip(tr("Click a face, edge or corner of this model, then one of another model: "
                         "this model turns and moves so that they coincide (faces against each "
                         "other), then moves on by the offset"));
    connect(align, &QPushButton::clicked, this, [this, id] { startAlignPick(id); });
    auto* alignOffset = new LengthSpinBox(alignOffset_, unit_);
    alignOffset->setObjectName(QStringLiteral("modelAlignOffset"));
    alignOffset->setToolTip(tr("How far the model stays off the other one's face, along its "
                               "normal"));
    connect(alignOffset, &LengthSpinBox::mmChanged, this, [this](double v) { alignOffset_ = v; });
    form->addRow(tr("Offset"), alignOffset);
    auto* flush = new QCheckBox(tr("Flush"));
    flush->setObjectName(QStringLiteral("modelAlignFlush"));
    flush->setChecked(alignFlip_);
    flush->setToolTip(tr("Faces point the same way instead of against each other; edges run the "
                         "other way round"));
    connect(flush, &QCheckBox::toggled, this, [this](bool on) { alignFlip_ = on; });
    form->addRow(QString(), flush);
    form->addRow(QString(), align);

    addHeading(form, tr("Offset from another model's side"));

    auto* other = new QComboBox;
    other->setObjectName(QStringLiteral("modelOffsetFrom"));
    for (const auto& m : p.models) {
        if (m.id != id) {
            other->addItem(qs(m.name), qs(m.id.toString()));
        }
    }
    if (sideOffset_.other) {
        other->setCurrentIndex(std::max(0, other->findData(qs(sideOffset_.other->toString()))));
    }
    sideOffset_.other = Uuid::parse(ss(other->currentData().toString()));
    connect(other, &QComboBox::currentIndexChanged, this, [this, other] {
        sideOffset_.other = Uuid::parse(ss(other->currentData().toString()));
    });
    form->addRow(tr("Model"), other);
    auto* axis = new QComboBox;
    axis->setObjectName(QStringLiteral("modelOffsetAxis"));
    for (int a = 0; a < 3; ++a) {
        axis->addItem(QLatin1String(axes[a]), a);
    }
    axis->setCurrentIndex(std::clamp(sideOffset_.axis, 0, 2));
    connect(axis, &QComboBox::currentIndexChanged, this,
            [this, axis] { sideOffset_.axis = axis->currentData().toInt(); });
    form->addRow(tr("Axis"), axis);
    auto* side = new QComboBox;
    side->setObjectName(QStringLiteral("modelOffsetSide"));
    side->addItem(tr("− side"), static_cast<int>(document::BoxSide::Min));
    side->addItem(tr("Middle"), static_cast<int>(document::BoxSide::Middle));
    side->addItem(tr("+ side"), static_cast<int>(document::BoxSide::Max));
    side->setCurrentIndex(side->findData(static_cast<int>(sideOffset_.side)));
    connect(side, &QComboBox::currentIndexChanged, this, [this, side] {
        sideOffset_.side = static_cast<document::BoxSide>(side->currentData().toInt());
    });
    form->addRow(tr("Side"), side);
    auto* distance = new LengthSpinBox(sideOffset_.offset, unit_);
    distance->setObjectName(QStringLiteral("modelOffsetDistance"));
    distance->setToolTip(tr("From the other model's side: outwards for the − and + sides, along "
                            "the axis for the middle"));
    connect(distance, &LengthSpinBox::mmChanged, this,
            [this](double v) { sideOffset_.offset = v; });
    form->addRow(tr("Offset"), distance);
    auto* apply = new QPushButton(tr("Apply"));
    apply->setObjectName(QStringLiteral("modelOffsetApply"));
    apply->setToolTip(tr("Moves the model along the axis only, so that its side is at the other "
                         "model's same side plus the offset"));
    connect(apply, &QPushButton::clicked, this, [this, id, place] {
        const document::ModelEntry* m = doc_->project().findModel(id);
        const auto mine = doc_->modelBounds(id);
        const auto theirs =
            sideOffset_.other ? doc_->modelBounds(*sideOffset_.other) : std::nullopt;
        if (!m || !mine || !theirs) {
            emit pickPrompt(tr("The models' sizes are not known: are they loaded?"));
            return;
        }
        place("Place model",
              document::offsetFromSide(m->placement, *mine, *theirs, sideOffset_.axis,
                                       sideOffset_.side, sideOffset_.offset));
    });
    form->addRow(QString(), apply);
}

void PropertyPanel::startAlignPick(const Uuid& modelId) {
    if (alignPick_ && alignPick_->model == modelId) {
        cancelPick(); // the button again: stop waiting
        return;
    }
    cancelPick();
    alignPick_ = AlignPick{modelId, std::nullopt};
    updatePicking();
    emit vertexPickingRequested(true);
    const document::ModelEntry* entry = doc_->project().findModel(modelId);
    emit pickPrompt(tr("Click the face, edge or corner of '%1' to align (Esc cancels)")
                        .arg(entry ? qs(entry->name) : QString()));
    refreshLater(); // shows the button as waiting
}

void PropertyPanel::stopAlignPick() {
    if (alignPick_) {
        alignPick_.reset();
        updatePicking();
        emit vertexPickingRequested(false);
        emit pickPrompt(QString());
        refreshLater();
    }
}

bool PropertyPanel::applyAlignPick(const ViewPick& pick) {
    // Only on project models (not on a workholding's parts).
    const document::ModelEntry* entry = doc_->project().findModel(pick.model);
    const cad::Model* model = entry ? doc_->model(pick.model) : nullptr;
    if (!model) {
        return false;
    }
    const document::ShapeRef ref{pick.model, pick.type, pick.index,
                                 cad::signatureOf(*model, pick.type, pick.index)};
    AlignPick& want = *alignPick_;
    if (pick.model == want.model) {
        // The feature of the model being placed (picked again: the new one).
        want.moving = ref;
        emit pickPrompt(tr("Now click the face, edge or corner of another model to align it "
                           "with (Esc cancels)"));
        return true;
    }
    if (!want.moving) {
        return false; // first a feature of the model being placed
    }
    const Uuid id = want.model;
    try {
        const document::Frame placed =
            document::alignModel(*doc_, *want.moving, ref, alignOffset_, alignFlip_);
        stopAlignPick();
        commit("Align model", [&](Project& p) {
            for (auto& m : p.models) {
                if (m.id == id) {
                    m.placement = placed;
                }
            }
        });
    } catch (const Error& e) {
        stopAlignPick();
        emit pickPrompt(QString::fromUtf8(e.what()));
    }
    return true;
}

void PropertyPanel::buildTool(const tooling::Tool& tool) {
    QFormLayout* form = newForm(tr("Tool T%1").arg(tool.number));
    const QString type = trToolType(tool.type);
    form->addRow(tr("Name"), new QLabel(qs(tool.name)));
    form->addRow(tr("Type"), new QLabel(type));
    if (tool.type == tooling::ToolType::BarPuller) {
        form->addRow(tr("Largest bar"), new QLabel(formatLength(tool.mill.tipDiameter, tool.unit)));
        form->addRow(tr("Grip"), new QLabel(formatLength(tool.mill.fluteLength, tool.unit)));
    } else if (!tooling::isTurningTool(tool.type)) {
        form->addRow(tr("Diameter"), new QLabel(formatLength(tool.mill.diameter, tool.unit)));
        form->addRow(tr("Flute length"),
                     new QLabel(formatLength(tool.mill.fluteLength, tool.unit)));
        form->addRow(tr("Flutes"), new QLabel(QString::number(tool.mill.flutes)));
    }
    form->addRow(tr("Presets"), new QLabel(QString::number(tool.presets.size())));
    const auto issues = tool.validate();
    if (!issues.empty()) {
        auto* label = new QLabel(qs(issues.front()));
        label->setStyleSheet(QStringLiteral("color: #c0392b;"));
        label->setWordWrap(true);
        form->addRow(tr("Problem"), label);
    }
    auto* edit = new QPushButton(tr("Edit project tools…"));
    connect(edit, &QPushButton::clicked, this, &PropertyPanel::editProjectToolsRequested);
    form->addRow(QString(), edit);
}

} // namespace ocam::gui
