// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WorkholdingSetupDialog.hpp"

#include "FieldFormulas.hpp"
#include "MachinePartsImportDialog.hpp"
#include "OcctView.hpp"
#include "Units.hpp"
#include "WaitCursor.hpp"
#include "WorkholdingLibraryDialog.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <set>
#include <utility>

namespace ocam::gui {
namespace {

using document::HoldingKind;
using document::SetupWorkholding;
using document::WorkholdingPackage;
using document::WorkholdingTemplate;

QString qs(const std::string& s) {
    return QString::fromStdString(s);
}

std::string ss(const QString& s) {
    return s.trimmed().toStdString();
}

// What a row of the lists stands for.
enum class Source { None, Project, Library };
constexpr int kSourceRole = Qt::UserRole;
constexpr int kIdRole = Qt::UserRole + 1;
constexpr int kOptionRole = Qt::UserRole + 2;

/// The flat faces of a finished soft jaw (its model has Z up in the vise) that look up, below its
/// highest one.
std::vector<int> floorsBelowTop(const cad::Model& jaw) {
    std::vector<std::pair<int, double>> up;
    double top = -std::numeric_limits<double>::infinity();
    for (int f = 1; f <= cad::subShapeCount(jaw, cad::SubShapeType::Face); ++f) {
        const auto g = cad::subShapeGeometry(jaw, cad::SubShapeType::Face, f);
        if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.z() > 0.999) {
            up.emplace_back(f, g.point.z());
            top = std::max(top, up.back().second);
        }
    }
    std::vector<int> floors;
    for (const auto& [face, height] : up) {
        if (height < top - 1e-3) {
            floors.push_back(face);
        }
    }
    return floors;
}

QString kindText(const WorkholdingTemplate& t) {
    if (t.jawSet) {
        return t.jawSet->kind == document::JawSet::Kind::Soft ? QObject::tr("Soft jaws")
                                                              : QObject::tr("Hard jaws");
    }
    if (t.holdings.empty()) {
        return QObject::tr("Workholding");
    }
    switch (t.holdings.front().kind) {
    case HoldingKind::Jaws:
        return QObject::tr("Vise");
    case HoldingKind::Dovetail:
        return QObject::tr("Dovetail");
    case HoldingKind::Seat:
        return QObject::tr("Fixture");
    case HoldingKind::Chuck:
        return t.jawMount ? QObject::tr("Chuck (%1)").arg(qs(t.jawMount->interfaceName))
                          : QObject::tr("Chuck");
    }
    return {};
}

QTreeWidget* newList(const QStringList& headers, const char* name) {
    auto* list = new QTreeWidget;
    list->setObjectName(QString::fromLatin1(name));
    list->setHeaderLabels(headers);
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->header()->setStretchLastSection(true);
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < headers.size(); ++c) {
        list->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    }
    list->header()->setStretchLastSection(false);
    return list;
}

/// Where the workholding takes no parallels any more, the setup's go: a grip depth is typed, or
/// None is chosen.
void withoutParallels(SetupWorkholding& w) {
    w.parallelHeight.reset();
    w.parallelThickness = 0.0;
}

} // namespace

WorkholdingSetupDialog::WorkholdingSetupDialog(const document::Document& doc, const Uuid& setupId,
                                               LengthUnit unit, QWidget* parent)
    : QDialog(parent), doc_(doc.snapshot()), setupId_(setupId), unit_(unit) {
    setWindowTitle(tr("Workholding: %1").arg(qs(setup().name)));
    setObjectName(QStringLiteral("workholdingSetupDialog"));
    setWindowFlags(windowFlags() | Qt::WindowMinMaxButtonsHint);
    resize(1200, 820);

    auto* layout = new QVBoxLayout(this);
    auto* splitter = new QSplitter;
    layout->addWidget(splitter, 1);

    // Left: what holds the stock, its jaws, and how it holds it.
    auto* side = new QWidget;
    side->setMinimumWidth(480);
    auto* sideLayout = new QVBoxLayout(side);
    sideLayout->setContentsMargins(0, 0, 0, 0);

    auto* holdingBox = new QGroupBox(tr("Workholding"));
    auto* holdingLayout = new QVBoxLayout(holdingBox);
    holdings_ = newList({tr("Name"), tr("Kind"), tr("From")}, "workholdingSetupHoldings");
    holdings_->setToolTip(tr("A vise, chuck or fixture from this project or the library. Choosing "
                             "a library one copies it into the project."));
    holdingLayout->addWidget(holdings_);
    sideLayout->addWidget(holdingBox, 2);

    jawsBox_ = new QGroupBox(tr("Jaw Selection"));
    auto* jawsLayout = new QVBoxLayout(jawsBox_);
    jaws_ = newList({tr("Name"), tr("Kind"), tr("From")}, "workholdingSetupJaws");
    jaws_->setToolTip(tr("The top jaws modelled with the chuck, or a jaw set for its jaw "
                         "interface, each way it goes on the master jaws"));
    jawsLayout->addWidget(jaws_);
    otherJaws_ = new QLabel;
    otherJaws_->setWordWrap(true);
    otherJaws_->setStyleSheet(QStringLiteral("color: palette(mid)"));
    jawsLayout->addWidget(otherJaws_);
    sideLayout->addWidget(jawsBox_, 2);

    placementBox_ = new QGroupBox(tr("Holding the stock"));
    placementLayout_ = new QVBoxLayout(placementBox_);
    sideLayout->addWidget(placementBox_, 3);
    splitter->addWidget(side);

    // Right: the stock held, and what the project has copied in.
    auto* viewPane = new QWidget;
    auto* viewLayout = new QVBoxLayout(viewPane);
    viewLayout->setContentsMargins(0, 0, 0, 0);
    preview_ = new OcctView;
    preview_->setMinimumSize(420, 340);
    viewLayout->addWidget(preview_, 1);
    auto* fit = new QPushButton(tr("Fit"));
    auto* fitRow = new QHBoxLayout;
    fitRow->addWidget(fit);
    fitRow->addStretch(1);
    const QSettings settings;
    stockShown_ = new QCheckBox(tr("Stock"));
    stockShown_->setObjectName(QStringLiteral("workholdingSetupStock"));
    stockShown_->setChecked(settings.value(QStringLiteral("workholdingSetupStock"), true).toBool());
    partShown_ = new QCheckBox(tr("Part"));
    partShown_->setObjectName(QStringLiteral("workholdingSetupPart"));
    partShown_->setChecked(settings.value(QStringLiteral("workholdingSetupPart"), true).toBool());
    fitRow->addWidget(stockShown_);
    fitRow->addWidget(partShown_);
    holdingShown_ = new QCheckBox(tr("Workholding"));
    holdingShown_->setObjectName(QStringLiteral("workholdingSetupHolding"));
    holdingShown_->setChecked(
        settings.value(QStringLiteral("workholdingSetupHolding"), true).toBool());
    fitRow->addWidget(holdingShown_);
    viewLayout->addLayout(fitRow);
    summary_ = new QLabel;
    summary_->setObjectName(QStringLiteral("workholdingSetupSummary"));
    summary_->setWordWrap(true);
    viewLayout->addWidget(summary_);
    problem_ = new QLabel;
    problem_->setObjectName(QStringLiteral("workholdingSetupProblem"));
    problem_->setWordWrap(true);
    problem_->setStyleSheet(QStringLiteral("color: #c0392b;"));
    viewLayout->addWidget(problem_);

    auto* copiesBox = new QGroupBox(tr("Copied into this project"));
    auto* copiesLayout = new QVBoxLayout(copiesBox);
    copies_ = newList({tr("Name"), tr("Used by"), tr("Library")}, "workholdingSetupCopies");
    copies_->setToolTip(tr("The project keeps its own copy of every workholding its setups use, "
                           "so it opens the same anywhere. Unused copies are dropped."));
    copies_->setMaximumHeight(130);
    copiesLayout->addWidget(copies_);
    auto* copyButtons = new QHBoxLayout;
    update_ = new QPushButton(tr("Update from library"));
    update_->setObjectName(QStringLiteral("workholdingSetupUpdate"));
    update_->setToolTip(tr("Replace the project's copy with the library's, keeping what every "
                           "setup chose"));
    save_ = new QPushButton(tr("Save to library"));
    save_->setObjectName(QStringLiteral("workholdingSetupSave"));
    save_->setToolTip(tr("Put the project's copy in the library"));
    auto* manage = new QPushButton(tr("Manage library..."));
    copyButtons->addWidget(update_);
    copyButtons->addWidget(save_);
    copyButtons->addStretch(1);
    copyButtons->addWidget(manage);
    copiesLayout->addLayout(copyButtons);
    viewLayout->addWidget(copiesBox);
    splitter->addWidget(viewPane);
    splitter->setStretchFactor(0, 2);
    splitter->setStretchFactor(1, 3);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(holdings_, &QTreeWidget::itemSelectionChanged, this,
            &WorkholdingSetupDialog::holdingChosen);
    connect(jaws_, &QTreeWidget::itemSelectionChanged, this, &WorkholdingSetupDialog::jawsChosen);
    connect(copies_, &QTreeWidget::itemSelectionChanged, this,
            &WorkholdingSetupDialog::copySelected);
    connect(fit, &QPushButton::clicked, this, [this] { preview_->fitAll(); });
    connect(holdingShown_, &QCheckBox::toggled, this, [this] { updatePreview(); });
    connect(stockShown_, &QCheckBox::toggled, this, [this] { updatePreview(); });
    connect(partShown_, &QCheckBox::toggled, this, [this] { updatePreview(); });
    connect(preview_, &OcctView::selectionChanged, this, [this] {
        pickingStops_ ? stopClicked() : addingRelief_ ? addedReliefClicked() : reliefClicked();
    });
    connect(update_, &QPushButton::clicked, this, [this] {
        if (const QTreeWidgetItem* item = copies_->currentItem()) {
            updateCopy(item->text(0));
        }
    });
    connect(save_, &QPushButton::clicked, this, [this] {
        const QTreeWidgetItem* item = copies_->currentItem();
        const auto id = item ? Uuid::parse(ss(item->data(0, kIdRole).toString())) : std::nullopt;
        if (!id) {
            return;
        }
        if (inLibrary(*id) &&
            QMessageBox::question(
                this, tr("Save to library"),
                tr("Replace the library's %1 with this project's copy?").arg(item->text(0))) !=
                QMessageBox::Yes) {
            return;
        }
        try {
            if (const auto package = doc_.workholdingPackage(*id)) {
                WorkholdingLibrary::save(*package);
            }
        } catch (const Error& e) {
            QMessageBox::warning(this, tr("Save to library"), QString::fromUtf8(e.what()));
        }
        reloadLibrary();
        rebuild();
    });
    connect(manage, &QPushButton::clicked, this, [this] {
        WorkholdingLibraryDialog dialog(this);
        dialog.exec();
        reloadLibrary();
        rebuild();
    });

    qApp->installEventFilter(this);
    reloadLibrary();
    rebuild();
    restoreGeometry(settings.value(QStringLiteral("workholdingSetupGeometry")).toByteArray());
}

WorkholdingSetupDialog::~WorkholdingSetupDialog() {
    stopFindingReliefs();
}

void WorkholdingSetupDialog::done(int result) {
    QSettings settings;
    settings.setValue(QStringLiteral("workholdingSetupGeometry"), saveGeometry());
    settings.setValue(QStringLiteral("workholdingSetupStock"), stockShown_->isChecked());
    settings.setValue(QStringLiteral("workholdingSetupPart"), partShown_->isChecked());
    settings.setValue(QStringLiteral("workholdingSetupHolding"), holdingShown_->isChecked());
    QDialog::done(result);
}

bool WorkholdingSetupDialog::eventFilter(QObject* watched, QEvent* event) {
    const QEvent::Type type = event->type();
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick) {
        const auto* widget = qobject_cast<QWidget*>(watched);
        mouseDown_ = mouseDown_ || (widget && isAncestorOf(widget));
    } else if (type == QEvent::MouseButtonRelease) {
        mouseDown_ = false;
    }
    if (rebuildWaits_ && (type == QEvent::MouseButtonRelease || type == QEvent::Hide)) {
        rebuildWaits_ = false;
        // After what was released or closed has done its work.
        QTimer::singleShot(0, this, &WorkholdingSetupDialog::rebuildWhenFree);
    }
    if (reliefsWait_ && (type == QEvent::MouseButtonRelease || type == QEvent::Hide)) {
        reliefsWait_ = false;
        QTimer::singleShot(0, this, &WorkholdingSetupDialog::showReliefs);
    }
    return QDialog::eventFilter(watched, event);
}

void WorkholdingSetupDialog::keyPressEvent(QKeyEvent* event) {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && placement_ &&
        placement_->isAncestorOf(focusWidget())) {
        event->accept();
        return;
    }
    QDialog::keyPressEvent(event);
}

const document::Setup& WorkholdingSetupDialog::setup() const {
    return *doc_.project().findSetup(setupId_);
}

void WorkholdingSetupDialog::reloadLibrary() {
    library_ = WorkholdingLibrary::load();
}

const WorkholdingPackage* WorkholdingSetupDialog::inLibrary(const Uuid& id) const {
    for (const auto& entry : library_) {
        if (entry.package.workholding.id == id) {
            return &entry.package;
        }
    }
    return nullptr;
}

void WorkholdingSetupDialog::rebuild() {
    if (!setup().workholding || !setup().workholding->softJaws) {
        pickingStops_ = false;
        addingRelief_.reset();
    }
    filling_ = true;
    fillHoldings();
    fillJaws();
    fillCopies();
    filling_ = false;
    fillPlacement();
    updatePreview();
}

void WorkholdingSetupDialog::fillHoldings() {
    const document::Project& p = doc_.project();
    const auto& w = setup().workholding;
    holdings_->clear();
    const auto add = [&](const QString& name, const QString& kind, const QString& from,
                         Source source, const Uuid* id) {
        auto* item = new QTreeWidgetItem(holdings_, {name, kind, from});
        item->setData(0, kSourceRole, static_cast<int>(source));
        if (id) {
            item->setData(0, kIdRole, qs(id->toString()));
        }
        if ((source == Source::None && !w) ||
            (source == Source::Project && w && id && w->templateId == *id)) {
            holdings_->setCurrentItem(item);
        }
        return item;
    };
    add(tr("(none)"), QString(), QString(), Source::None, nullptr);
    for (const WorkholdingTemplate& t : p.workholdings) {
        if (t.jawSet) {
            continue;
        }
        const WorkholdingPackage* lib = inLibrary(t.id);
        add(qs(t.name), kindText(t),
            !lib                    ? tr("This project only")
            : lib->workholding == t ? tr("This project")
                                    : tr("This project (the library's differs)"),
            Source::Project, &t.id);
    }
    for (const auto& entry : library_) {
        const WorkholdingTemplate& t = entry.package.workholding;
        if (t.jawSet || p.findWorkholding(t.id)) {
            continue;
        }
        add(qs(t.name), kindText(t), tr("Library"), Source::Library, &t.id);
    }
}

void WorkholdingSetupDialog::fillJaws() {
    const document::Project& p = doc_.project();
    const auto& w = setup().workholding;
    jaws_->clear();
    otherJaws_->clear();
    const WorkholdingTemplate* chuck = w ? p.findWorkholding(w->templateId) : nullptr;
    const bool mounts = chuck && chuck->jawMount;
    jawsBox_->setVisible(mounts);
    if (!mounts) {
        return;
    }
    const auto addSet = [&](const WorkholdingTemplate& t, Source source, const QString& from) {
        for (const document::JawOption& o : t.jawSet->options) {
            const QString name = t.jawSet->options.size() > 1
                                     ? tr("%1 (%2)").arg(qs(t.name), qs(o.name))
                                     : qs(t.name);
            auto* item = new QTreeWidgetItem(jaws_, {name, kindText(t), from});
            item->setData(0, kSourceRole, static_cast<int>(source));
            item->setData(0, kIdRole, qs(t.id.toString()));
            item->setData(0, kOptionRole, qs(o.name));
            if (source == Source::Project && w->jawSet == t.id &&
                t.jawSet->findOption(w->jawOption) == &o) {
                jaws_->setCurrentItem(item);
            }
        }
    };
    int other = 0;
    for (const WorkholdingTemplate& t : p.workholdings) {
        if (!t.jawSet) {
            continue;
        }
        if (!document::jawSetFits(*chuck, t) && w->jawSet != t.id) {
            ++other;
            continue;
        }
        const WorkholdingPackage* lib = inLibrary(t.id);
        addSet(t, Source::Project,
               !lib                    ? tr("This project only")
               : lib->workholding == t ? tr("This project")
                                       : tr("This project (the library's differs)"));
    }
    for (const auto& entry : library_) {
        const WorkholdingTemplate& t = entry.package.workholding;
        if (!t.jawSet || p.findWorkholding(t.id)) {
            continue;
        }
        if (!document::jawSetFits(*chuck, t)) {
            ++other;
            continue;
        }
        addSet(t, Source::Library, tr("Library"));
    }
    QStringList notes;
    if (jaws_->topLevelItemCount() == 0) {
        notes << tr("No jaw set in the project or the library fits its interface (%1): make one "
                    "in the library.")
                     .arg(qs(chuck->jawMount->interfaceName));
    }
    if (other > 0) {
        notes << tr("%n more jaw set(s) for other interfaces.", nullptr, other);
    }
    otherJaws_->setText(notes.join(QLatin1Char(' ')));
}

void WorkholdingSetupDialog::pickJaws(const std::vector<WorkholdingTemplate>& earlier) {
    const auto& w = setup().workholding;
    const WorkholdingTemplate* chuck = w ? doc_.project().findWorkholding(w->templateId) : nullptr;
    if (!chuck || !chuck->jawMount || w->jawSet) {
        return;
    }
    // The project's sets (as they were before the chuck changed), then the library's.
    for (const WorkholdingTemplate& t : earlier) {
        if (t.jawSet && !t.jawSet->options.empty() && document::jawSetFits(*chuck, t)) {
            document::commands::applyChange(
                doc_, "Put jaws on the chuck", [&](document::Project& p) {
                    if (!p.findWorkholding(t.id)) {
                        p.workholdings.push_back(t); // its files stay in the document
                    }
                    SetupWorkholding& h = *p.findSetup(setupId_)->workholding;
                    h.jawSet = t.id;
                    h.jawOption = t.jawSet->options.front().name;
                    h.step.clear();
                });
            return;
        }
    }
    for (const auto& entry : library_) {
        const WorkholdingTemplate& t = entry.package.workholding;
        if (t.jawSet && !t.jawSet->options.empty() && document::jawSetFits(*chuck, t)) {
            const WorkholdingPackage chosen = entry.package;
            if (useFromLibrary(chosen)) {
                document::commands::applyChange(
                    doc_, "Put jaws on the chuck", [&](document::Project& p) {
                        p.findSetup(setupId_)->workholding->jawOption =
                            chosen.workholding.jawSet->options.front().name;
                    });
            }
            return;
        }
    }
}

void WorkholdingSetupDialog::fillCopies() {
    const document::Project& p = doc_.project();
    const QString current = copies_->currentItem() ? copies_->currentItem()->text(0) : QString();
    copies_->clear();
    for (const WorkholdingTemplate& t : p.workholdings) {
        QStringList users;
        for (const document::Setup& s : p.setups) {
            if (s.workholding &&
                (s.workholding->templateId == t.id || s.workholding->jawSet == t.id)) {
                users << qs(s.name);
            }
        }
        const WorkholdingPackage* lib = inLibrary(t.id);
        auto* item = new QTreeWidgetItem(
            copies_, {qs(t.name), users.isEmpty() ? tr("(none)") : users.join(QStringLiteral(", ")),
                      !lib                    ? tr("Not in it")
                      : lib->workholding == t ? tr("Same")
                                              : tr("Differs")});
        item->setData(0, kIdRole, qs(t.id.toString()));
        if (item->text(0) == current) {
            copies_->setCurrentItem(item);
        }
    }
    copySelected();
}

void WorkholdingSetupDialog::copySelected() {
    const QTreeWidgetItem* item = copies_->currentItem();
    const auto id = item ? Uuid::parse(ss(item->data(0, kIdRole).toString())) : std::nullopt;
    const WorkholdingTemplate* own = id ? doc_.project().findWorkholding(*id) : nullptr;
    const WorkholdingPackage* lib = id ? inLibrary(*id) : nullptr;
    update_->setEnabled(own && lib && lib->workholding != *own);
    save_->setEnabled(own && (!lib || lib->workholding != *own));
}

bool WorkholdingSetupDialog::useFromLibrary(const WorkholdingPackage& package) {
    QApplication::setOverrideCursor(kWaitCursor);
    try {
        CancelToken cancel;
        NullProgress progress;
        doc_.useWorkholding(package, document::importWorkholdingBodies(package, cancel, progress),
                            setupId_);
        QApplication::restoreOverrideCursor();
        return true;
    } catch (const Error& e) {
        QApplication::restoreOverrideCursor();
        QMessageBox::warning(this, tr("Workholding"), QString::fromUtf8(e.what()));
        return false;
    }
}

void WorkholdingSetupDialog::holdingChosen() {
    if (filling_) {
        return;
    }
    softDraft_.reset(); // a bore being typed was for the jaws that were on
    pickingStops_ = false;
    const QTreeWidgetItem* item = holdings_->currentItem();
    if (!item) {
        return;
    }
    const auto source = static_cast<Source>(item->data(0, kSourceRole).toInt());
    const auto id = Uuid::parse(ss(item->data(0, kIdRole).toString()));
    const std::vector<WorkholdingTemplate> earlier = doc_.project().workholdings;
    // Jaws that do not go on the chosen chuck come off it.
    const auto fitJaws = [this](document::Project& p) {
        document::Setup& s = *p.findSetup(setupId_);
        if (!s.workholding || !s.workholding->jawSet) {
            return;
        }
        const WorkholdingTemplate* chuck = p.findWorkholding(s.workholding->templateId);
        const WorkholdingTemplate* set = p.findWorkholding(*s.workholding->jawSet);
        if (!chuck || !chuck->jawMount || !set || !document::jawSetFits(*chuck, *set)) {
            s.workholding->jawSet.reset();
            s.workholding->jawOption.clear();
            s.workholding->step.clear();
            s.workholding->softBore.reset();
        }
    };
    try {
        if (source == Source::None) {
            document::commands::applyChange(doc_, "Remove workholding", [&](document::Project& p) {
                p.findSetup(setupId_)->workholding.reset();
                document::removeUnusedWorkholdings(p);
            });
        } else if (source == Source::Project && id) {
            document::commands::applyChange(doc_, "Change workholding", [&](document::Project& p) {
                document::Setup& s = *p.findSetup(setupId_);
                SetupWorkholding w = s.workholding.value_or(SetupWorkholding{});
                w.templateId = *id;
                document::startParallels(p, s.workholding ? &*s.workholding : nullptr, w);
                document::startSoftJaws(s.workholding ? &*s.workholding : nullptr, w);
                s.workholding = w;
                fitJaws(p);
            });
        } else if (source == Source::Library && id) {
            if (const WorkholdingPackage* package = inLibrary(*id)) {
                const WorkholdingPackage chosen = *package;
                if (useFromLibrary(chosen)) {
                    document::commands::applyChange(doc_, "Fit jaws", [&](document::Project& p) {
                        fitJaws(p);
                        document::removeUnusedWorkholdings(p);
                    });
                }
            }
        }
        // A chuck that takes jaw sets holds nothing without one: the first that fits goes on.
        pickJaws(earlier);
        document::commands::applyChange(
            doc_, "Tidy", [](document::Project& p) { document::removeUnusedWorkholdings(p); });
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Workholding"), QString::fromUtf8(e.what()));
    }
    rebuild();
}

void WorkholdingSetupDialog::jawsChosen() {
    if (filling_) {
        return;
    }
    softDraft_.reset(); // a bore being typed was for the jaws that were on
    const QTreeWidgetItem* item = jaws_->currentItem();
    if (!item || !setup().workholding) {
        return;
    }
    const auto source = static_cast<Source>(item->data(0, kSourceRole).toInt());
    const auto id = Uuid::parse(ss(item->data(0, kIdRole).toString()));
    const std::string option = ss(item->data(0, kOptionRole).toString());
    const auto place = [&](const std::string& label,
                           const std::function<void(SetupWorkholding&)>& f) {
        document::commands::applyChange(doc_, label, [&](document::Project& p) {
            SetupWorkholding& h = *p.findSetup(setupId_)->workholding;
            f(h);
            // Soft jaws stop the stock on their bore's floor (#265): an offset in past a hard
            // set's stop does not carry over to them.
            const WorkholdingTemplate* set = h.jawSet ? p.findWorkholding(*h.jawSet) : nullptr;
            if (set && set->jawSet && set->jawSet->kind == document::JawSet::Kind::Soft &&
                h.stopOffset < 0.0) {
                h.stopOffset = 0.0;
            }
            document::removeUnusedWorkholdings(p);
        });
    };
    try {
        if (source == Source::Project && id) {
            place("Change jaw set", [&](SetupWorkholding& h) {
                if (h.jawSet != *id || h.jawOption != option) {
                    h.step.clear(); // another set's or way's steps are its own
                }
                h.jawSet = *id;
                h.jawOption = option;
            });
        } else if (source == Source::Library && id) {
            if (const WorkholdingPackage* package = inLibrary(*id)) {
                const WorkholdingPackage chosen = *package;
                if (useFromLibrary(chosen)) {
                    place("Change jaw set", [&](SetupWorkholding& h) { h.jawOption = option; });
                }
            }
        }
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Jaws"), QString::fromUtf8(e.what()));
    }
    rebuild();
}

bool WorkholdingSetupDialog::updateCopy(const QString& name) {
    for (const WorkholdingTemplate& t : doc_.project().workholdings) {
        if (qs(t.name) != name) {
            continue;
        }
        const WorkholdingPackage* lib = inLibrary(t.id);
        if (!lib || lib->workholding == t) {
            return false;
        }
        const WorkholdingPackage package = *lib;
        QApplication::setOverrideCursor(kWaitCursor);
        try {
            CancelToken cancel;
            NullProgress progress;
            doc_.updateWorkholding(package,
                                   document::importWorkholdingBodies(package, cancel, progress));
            QApplication::restoreOverrideCursor();
        } catch (const Error& e) {
            QApplication::restoreOverrideCursor();
            QMessageBox::warning(this, tr("Update from library"), QString::fromUtf8(e.what()));
            return false;
        }
        pickingStops_ = false;
        addingRelief_.reset();
        rebuild();
        return true;
    }
    return false;
}

void WorkholdingSetupDialog::updatePreview() {
    const document::Project& p = doc_.project();
    const document::Setup& s = setup();
    std::vector<OcctView::ViewModel> models;
    if (s.modelId && partShown_->isChecked()) {
        const document::ModelEntry* entry = p.findModel(*s.modelId);
        const cad::Model* model = doc_.model(*s.modelId);
        if (entry && model) {
            // Clicks pick stops of the soft jaws, or the spots of their reliefs.
            const bool pickable = s.workholding && s.workholding->softJaws;
            models.push_back({entry->id, *model, entry->placement.toParent(), false, pickable});
        }
    }
    const bool partDrawn = !models.empty();
    std::vector<OcctView::PickedShape> stops;
    if (pickingStops_ && s.workholding && s.workholding->softJaws) {
        for (const document::ShapeRef& r : s.workholding->softJaws->stops) {
            const cad::Model* model = doc_.model(r.modelId);
            if (const auto index = model ? cad::matchSubShape(*model, r.type, r.signature, r.index)
                                         : std::nullopt) {
                stops.push_back({r.modelId, r.type, *index});
            }
        }
    }
    problem_->clear();
    QString what = tr("No workholding.");
    if (s.workholding) {
        const WorkholdingTemplate* t = p.findWorkholding(s.workholding->templateId);
        const WorkholdingTemplate* set =
            s.workholding->jawSet ? p.findWorkholding(*s.workholding->jawSet) : nullptr;
        what = t ? qs(t->name) : tr("(missing)");
        if (set && set->jawSet) {
            const document::JawOption* o = set->jawSet->findOption(s.workholding->jawOption);
            what += tr(", with %1")
                        .arg(o && set->jawSet->options.size() > 1
                                 ? tr("%1 (%2)").arg(qs(set->name), qs(o->name))
                                 : qs(set->name));
        }
        try {
            if (const auto pose = document::shownWorkholdingPose(doc_, s)) {
                const Transform3 wcsToProject = s.wcs.toParent();
                const document::StockHolding* holding =
                    t ? document::holdingUsed(*t, *s.workholding) : nullptr;
                const auto jaws =
                    isPicking() && holding
                        ? document::softJawParts(*t, *holding)
                        : std::array<const document::WorkholdingPart*, 2>{nullptr, nullptr};
                // The jaws, finished or not, would cover the faces to pick.
                const auto isJaw = [&](const document::PosedPart& body) {
                    return body.jawSide != 0 ||
                           (body.withoutSolid == 0 &&
                            std::any_of(jaws.begin(), jaws.end(),
                                        [&](const auto* j) { return j && j->id == body.id; }));
                };
                for (const document::PosedPart& body : pose->parts) {
                    if (!body.shown || !holdingShown_->isChecked() ||
                        (isPicking() && isJaw(body))) {
                        continue;
                    }
                    if (const cad::Model* m = document::posedPartModel(doc_, body)) {
                        models.push_back({body.id, *m, wcsToProject * body.toWcs, true, false,
                                          body.outOfReach ? std::optional<std::uint32_t>(0xD03A2Fu)
                                                          : std::nullopt});
                        // Finished soft jaws on their own: with the part they stay darker than it.
                        if (body.jawSide != 0 && !partDrawn) {
                            models.back().jawFloors = floorsBelowTop(*m);
                        }
                    }
                }
                if (pose->outOfReach) {
                    problem_->setText(qs(document::reachMessage(*pose->outOfReach, unit_)) +
                                      QLatin1Char('.'));
                } else if (!pose->refusal.empty()) {
                    problem_->setText(qs(pose->refusal) + QLatin1Char('.'));
                } else if (document::softJawsOutOfDate(doc_, s) && !pose->warnings.empty()) {
                    problem_->setText(qs(pose->warnings.front()) + QLatin1Char('.'));
                }
            }
        } catch (const Error& e) {
            problem_->setText(QString::fromUtf8(e.what()));
        }
        if (problem_->text().isEmpty() && t && t->jawMount && !set) {
            problem_->setText(tr("choose the chuck's jaws in Jaw Selection."));
        }
        const QString text = problem_->text();
        if (!text.isEmpty()) {
            problem_->setText(text.left(1).toUpper() + text.mid(1));
        }
    }
    summary_->setText(what);
    // As the main view: in the setup's axes, turned as its machine stands (DL-0077).
    Mat3 frame = Mat3::Identity();
    Mat3 standing = Mat3::Identity();
    machine::IsometricSide isometric = machine::IsometricSide::FrontRight;
    try {
        frame = s.wcs.normalized().toParent().linear();
    } catch (const Error&) {
    }
    if (const machine::Machine* m = document::findMachineFor(p, s)) {
        standing = m->standing().worldAxes();
        isometric = m->standing().isometric;
    }
    const bool turned = preview_->setReferenceFrame(frame, standing, isometric);
    preview_->setPicking(isPicking());
    preview_->setModels(models);
    preview_->setStockShown(stockShown_->isChecked());
    std::optional<document::StockLeft> left;
    try {
        left = document::shownStockLeft(doc_, s);
    } catch (const Error&) {
        // the first setup's stock shows
    }
    preview_->setStock(doc_.stockShape(setupId_), left);
    preview_->markShapes(stops);
    lightSpots();
    if (turned || !fitted_) {
        preview_->snapView(preview_->isometricView(), false);
        preview_->fitAll();
        fitted_ = true;
    }
}

namespace {

/// Gives the keyboard to a field just put in a form: until the form is laid out it is not shown,
/// and would not take it.
void focusNew(QWidget* field) {
    for (QWidget* w = field; w && !w->isWindow(); w = w->parentWidget()) {
        if (w->isHidden() && !w->testAttribute(Qt::WA_WState_ExplicitShowHide)) {
            w->show();
        }
    }
    field->setFocus(Qt::OtherFocusReason);
}

} // namespace

void WorkholdingSetupDialog::rebuildLater() {
    if (rebuildPending_) {
        return;
    }
    rebuildPending_ = true;
    // After the edit's signal returns: the form that sent it is replaced.
    QTimer::singleShot(0, this, &WorkholdingSetupDialog::rebuildWhenFree);
}

void WorkholdingSetupDialog::rebuildWhenFree() {
    if (!rebuildPending_) {
        return;
    }
    if (generating_) {
        return; // it rebuilds when it is done
    }
    const QWidget* modal = QApplication::activeModalWidget();
    if (mouseDown_ || QApplication::activePopupWidget() || (modal && modal != this)) {
        rebuildWaits_ = true;
        return;
    }
    rebuildPending_ = false;
    // The keyboard stays in the field it is in.
    const QWidget* focus = focusWidget();
    const QString field =
        focus && placement_ && placement_->isAncestorOf(focus) ? focus->objectName() : QString();
    rebuild();
    if (auto* same = field.isEmpty() ? nullptr : placement_->findChild<QWidget*>(field)) {
        focusNew(same);
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(same)) {
            spin->selectAll();
        }
    }
}

bool WorkholdingSetupDialog::place(const std::string& label,
                                   const std::function<void(SetupWorkholding&)>& change,
                                   Picking picking) {
    pickingStops_ = pickingStops_ && picking == Picking::GoesOn;
    addingRelief_.reset();
    bool placed = true;
    try {
        document::commands::applyChange(doc_, label, [&](document::Project& p) {
            if (document::Setup* s = p.findSetup(setupId_); s && s->workholding) {
                change(*s->workholding);
            }
            document::removeUnusedWorkholdings(p);
        });
    } catch (const Error& e) {
        QMessageBox::warning(this, tr("Workholding"), QString::fromUtf8(e.what()));
        placed = false;
    }
    rebuildLater();
    return placed;
}

void WorkholdingSetupDialog::takeFormula(UnitSpinBox* box, const std::string& key,
                                         std::function<void(document::Setup&)> prepare) {
    // Set in the snapshot as the dialog's other changes are (DL-0126, #345).
    const FormulaCommit commit = [this](const std::string& label,
                                        const std::function<void(document::Project&)>& change) {
        pickingStops_ = false;
        addingRelief_.reset();
        try {
            document::commands::applyChange(doc_, label, change);
        } catch (const Error& e) {
            QMessageBox::warning(this, tr("Workholding"), QString::fromUtf8(e.what()));
        }
        rebuildLater();
    };
    if (std::optional<FieldFormula> f = setupFieldFormula([this] { return &doc_; }, unit_, setup(),
                                                          key, commit, std::move(prepare))) {
        box->enableFormulas(std::move(*f));
    }
}

void WorkholdingSetupDialog::placeSoftBore(const std::function<void(document::SoftBore&)>& apply) {
    const document::Setup* s = doc_.project().findSetup(setupId_);
    if (!s || !s->workholding) {
        return;
    }
    document::SoftBore b = s->workholding->softBore ? *s->workholding->softBore
                                                    : softDraft_.value_or(document::SoftBore{});
    apply(b);
    // What the project file needs of a bore (project.v16.schema.json, soft_bore): a depth, a
    // clamping diameter and, when typed, a diameter, each more than 0.
    const bool complete =
        b.clampDiameter > 0.0 && b.depth > 0.0 && (!b.diameter || *b.diameter > 0.0);
    if (complete) {
        softDraft_ = b; // kept should the change be refused
        if (place("Change soft jaw bore", [&](SetupWorkholding& h) { h.softBore = b; })) {
            softDraft_.reset();
        }
        return;
    }
    softDraft_ = b;
    if (s->workholding->softBore) {
        place("Change soft jaw bore", [](SetupWorkholding& h) { h.softBore.reset(); });
    } else {
        rebuildLater();
    }
}

void WorkholdingSetupDialog::addParallels(QFormLayout* form, const WorkholdingTemplate& vise,
                                          const document::StockHolding& holding,
                                          const SetupWorkholding& w) {
    // One the vise does not have (any more) is listed as it is set.
    const auto fill = [this](QComboBox* combo, std::vector<double> values, double now) {
        const auto same = [now](double v) {
            return std::abs(v - now) <= 1e-3;
        };
        if (std::none_of(values.begin(), values.end(), same)) {
            values.push_back(now);
        }
        for (const double v : values) {
            combo->addItem(v > 0.0 ? formatLength(v, unit_) : tr("None"), v);
            if (same(v)) {
                combo->setCurrentIndex(combo->count() - 1);
            }
        }
    };
    std::vector<double> heights{0.0};
    try {
        const std::vector<double> have = document::parallelHeights(vise, holding);
        heights.insert(heights.end(), have.begin(), have.end());
    } catch (const Error&) {
        // Its bed or jaw tops are not there: the problem line says so.
    }
    auto* height = new QComboBox;
    height->setObjectName(QStringLiteral("setupParallels"));
    fill(height, heights, w.parallelHeight.value_or(0.0));
    if (!w.parallelHeight) {
        height->setCurrentIndex(-1); // not chosen: set up before the vise took parallels
    }
    const double first = vise.parallels.thicknesses.empty() ? 0.0 : vise.parallels.thicknesses[0];
    const bool takes = document::takesParallels(vise, holding);
    // Its thickness is not shown while there are none: one the vise has lost meanwhile is not kept.
    const bool kept =
        std::any_of(vise.parallels.thicknesses.begin(), vise.parallels.thicknesses.end(),
                    [&](double t) { return std::abs(t - w.parallelThickness) <= 1e-3; });
    connect(height, &QComboBox::currentIndexChanged, this, [this, height, first, takes, kept] {
        const double v = height->currentData().toDouble();
        place("Change parallels", [&](SetupWorkholding& h) {
            if (!takes) {
                withoutParallels(h);
                return;
            }
            if (v > 0.0 && !(h.parallelHeight.value_or(0.0) > 0.0) && !kept) {
                h.parallelThickness = first;
            }
            h.parallelHeight = v;
        });
    });
    form->addRow(tr("Parallels"), height);
    if (takes && w.parallelHeight.value_or(0.0) > 0.0) {
        auto* thickness = new QComboBox;
        thickness->setObjectName(QStringLiteral("setupParallelThickness"));
        fill(thickness, vise.parallels.thicknesses, w.parallelThickness);
        connect(thickness, &QComboBox::currentIndexChanged, this, [this, thickness] {
            const double v = thickness->currentData().toDouble();
            place("Change parallels", [&](SetupWorkholding& h) { h.parallelThickness = v; });
        });
        form->addRow(tr("Parallel thickness"), thickness);
    }
}

const document::Document* WorkholdingSetupDialog::softJawsFrom() const noexcept {
    const auto& w = setup().workholding;
    return softJawsFrom_ && w && w->softJaws && w->softJaws->model ? &*softJawsFrom_ : nullptr;
}

void WorkholdingSetupDialog::pickStops(bool on) {
    if (pickingStops_ != on) {
        pickingStops_ = on;
        refusedStop_.reset();
        if (on) {
            addingRelief_.reset();
            partShown_->setChecked(true); // the stops are picked on it
        }
        rebuildLater();
    }
}

void WorkholdingSetupDialog::stopClicked() {
    const document::Setup& s = setup();
    if (!pickingStops_ || !s.modelId || !s.workholding || !s.workholding->softJaws) {
        return;
    }
    const cad::Model* model = doc_.model(*s.modelId);
    for (const OcctView::PickedShape& shape : preview_->selectedShapes()) {
        if (!model || shape.model != *s.modelId || shape.type != cad::SubShapeType::Face) {
            continue;
        }
        document::SoftJawStop face;
        face.modelId = shape.model;
        face.index = shape.index;
        face.signature = cad::signatureOf(*model, face.type, face.index);
        refusedStop_.reset();
        place(
            "Pick soft jaw stop",
            [&](SetupWorkholding& h) {
                auto& stops = h.softJaws->stops;
                if (std::erase_if(stops, [&](const document::ShapeRef& r) {
                        return r.modelId == face.modelId &&
                               cad::matchSubShape(*model, r.type, r.signature, r.index) ==
                                   face.index;
                    }) == 0) {
                    stops.push_back(face);
                }
            },
            Picking::GoesOn);
        break;
    }
    preview_->selectShapes({});
}

void WorkholdingSetupDialog::addSoftJaws(QFormLayout* form, const WorkholdingTemplate& vise,
                                         const document::StockHolding& holding,
                                         const document::SoftJaws& soft) {
    const auto length = [&](const QString& label, const char* name, double value,
                            double document::SoftJaws::*field) {
        auto* spin = new LengthSpinBox(value, unit_, 0.0);
        spin->setObjectName(QLatin1String(name));
        connect(spin, &LengthSpinBox::mmChanged, this, [this, field](double v) {
            place("Change soft jaws", [&](SetupWorkholding& h) {
                if (h.softJaws) {
                    (*h.softJaws).*field = v;
                }
            });
        });
        form->addRow(label, spin);
    };
    length(tr("Gap"), "setupSoftJawGap", soft.gap, &document::SoftJaws::gap);
    length(tr("Clearance"), "setupSoftJawClearance", soft.clearance,
           &document::SoftJaws::clearance);
    length(tr("Corner relief"), "setupSoftJawRelief", soft.relief, &document::SoftJaws::relief);

    QStringList faces;
    for (const document::ShapeRef& r : soft.stops) {
        faces << tr("Face %1").arg(r.index);
    }
    auto* pick = new QPushButton(faces.isEmpty() ? tr("Pick") : faces.join(QStringLiteral(", ")));
    pick->setObjectName(QStringLiteral("setupSoftJawStops"));
    pick->setCheckable(true);
    pick->setChecked(pickingStops_);
    connect(pick, &QPushButton::toggled, this, &WorkholdingSetupDialog::pickStops);
    auto* clear = new QToolButton;
    clear->setObjectName(QStringLiteral("setupSoftJawStopsClear"));
    clear->setText(QStringLiteral("✕"));
    clear->setAutoRaise(true);
    clear->setAccessibleName(tr("Remove"));
    clear->setVisible(!faces.isEmpty());
    connect(clear, &QToolButton::clicked, this, [this] {
        refusedStop_.reset();
        place(
            "Remove soft jaw stops", [](SetupWorkholding& h) { h.softJaws->stops.clear(); },
            Picking::GoesOn);
    });
    auto* row = new QWidget;
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->addWidget(pick, 1);
    rowLayout->addWidget(clear);
    form->addRow(tr("Stops"), row);

    // Both jaws of a self-centring vise set the part.
    bool oneMoves = false;
    try {
        oneMoves = document::fixedSoftJaw(vise, holding).has_value();
    } catch (const Error&) {
        // It does not close: the problem line says so.
    }
    if (oneMoves || soft.flat) {
        auto* moving = new QComboBox;
        moving->setObjectName(QStringLiteral("setupSoftJawMoving"));
        moving->addItem(tr("Part shape"), false);
        moving->addItem(tr("Flat"), true);
        moving->setCurrentIndex(soft.flat ? 1 : 0);
        connect(moving, &QComboBox::currentIndexChanged, this, [this, moving] {
            const bool flat = moving->currentData().toBool();
            place("Change soft jaws", [&](SetupWorkholding& h) { h.softJaws->flat = flat; });
        });
        form->addRow(tr("Moving jaw"), moving);
    }

    addReliefs(form);

    auto* generate = new QPushButton(tr("Generate soft jaws"));
    generate->setObjectName(QStringLiteral("setupGenerateSoftJaws"));
    connect(generate, &QPushButton::clicked, this, &WorkholdingSetupDialog::generateSoftJaws);
    form->addRow(QString(), generate);
}

namespace {

/// Whether both rows are of the same spot; the size and what is set there may differ.
bool sameSpot(const document::SoftJawReliefRow& a, const document::SoftJawReliefRow& b) {
    if (a.kind != b.kind || a.missing != b.missing || (a.jaw && b.jaw && a.jaw != b.jaw)) {
        return false;
    }
    const bool overhang = a.kind == document::SoftJawReliefRow::Kind::Overhang;
    return !overhang && a.index > 0 ? a.type == b.type && a.index == b.index
                                    : a.index == b.index && a.faces == b.faces;
}

QString shapeName(cad::SubShapeType type, int index) {
    return (type == cad::SubShapeType::Edge ? QObject::tr("Edge %1") : QObject::tr("Face %1"))
        .arg(index);
}

/// Where a saved shape is on the part now.
std::optional<int> indexOn(const document::ShapeRef& r, const Uuid& part, const cad::Model& model) {
    return r.modelId == part ? cad::matchSubShape(model, r.type, r.signature, r.index)
                             : std::nullopt;
}

bool isAt(const document::ShapeRef& r, const Uuid& part, const cad::Model& model,
          cad::SubShapeType type, int index) {
    return r.type == type && indexOn(r, part, model) == index;
}

} // namespace

void WorkholdingSetupDialog::addReliefs(QFormLayout* form) {
    reliefs_ = new QTreeWidget;
    reliefs_->setObjectName(QStringLiteral("setupSoftJawReliefs"));
    reliefs_->setHeaderHidden(true);
    reliefs_->setRootIsDecorated(false);
    reliefs_->setColumnCount(4);
    reliefs_->header()->setStretchLastSection(false);
    reliefs_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    reliefs_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    connect(reliefs_, &QTreeWidget::itemSelectionChanged, this, [this] {
        const int row = reliefs_->indexOfTopLevelItem(reliefs_->selectedItems().value(0));
        if (row >= 0) {
            selectRelief(static_cast<std::size_t>(row), false);
        }
    });
    connect(reliefs_, &QTreeWidget::itemDoubleClicked, this, &WorkholdingSetupDialog::turnToRelief);
    auto* box = new QWidget;
    auto* boxLayout = new QVBoxLayout(box);
    boxLayout->setContentsMargins(0, 0, 0, 0);
    auto* add = new QHBoxLayout;
    const auto button = [&](const QString& text, const char* name,
                            document::SoftJawReliefRow::Kind kind) {
        auto* b = new QPushButton(text);
        b->setObjectName(QLatin1String(name));
        b->setCheckable(true);
        b->setChecked(addingRelief_ == kind);
        connect(b, &QPushButton::toggled, this,
                [this, kind](bool on) { addRelief(on ? std::optional(kind) : std::nullopt); });
        add->addWidget(b);
    };
    button(tr("Corner"), "setupSoftJawAddCorner", document::SoftJawReliefRow::Kind::Corner);
    button(tr("Wall"), "setupSoftJawAddWall", document::SoftJawReliefRow::Kind::Wall);
    add->addStretch(1);
    boxLayout->addLayout(add);
    boxLayout->addWidget(reliefs_);
    form->addRow(tr("Reliefs"), box);
    auto* fields = new QWidget;
    reliefFields_ = new QFormLayout(fields);
    reliefFields_->setContentsMargins(0, 0, 0, 0);
    reliefFields_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->addRow(QString(), fields);
    showReliefs();
    fillReliefFields();
    findReliefs();
}

void WorkholdingSetupDialog::stopFindingReliefs() {
    for (const auto& [worker, cancel] : reliefWork_) {
        cancel->requestCancel();
    }
    for (const auto& [worker, cancel] : std::exchange(reliefWork_, {})) {
        disconnect(worker, nullptr, this, nullptr);
        worker->wait();
        delete worker;
    }
    reliefsFor_.reset();
}

void WorkholdingSetupDialog::findReliefs() {
    const document::Setup& s = setup();
    const WorkholdingTemplate* t = doc_.project().findWorkholding(s.workholding->templateId);
    if (reliefsFor_ && reliefsFor_->first == s && reliefsFor_->second == *t) {
        return;
    }
    reliefsFor_.emplace(s, *t);
    reliefsNext_.reset();
    for (const auto& [worker, cancel] : reliefWork_) {
        cancel->requestCancel();
    }
    const auto cancel = std::make_shared<CancelToken>();
    const auto from = std::make_shared<const document::Document>(doc_.snapshot());
    const auto rows = std::make_shared<std::vector<document::SoftJawReliefRow>>();
    QThread* worker = QThread::create([cancel, from, rows, id = setupId_] {
        try {
            *rows = document::softJawReliefs(*from, *from->project().findSetup(id), *cancel);
        } catch (const std::exception&) {
            // Generate says what is wrong.
        }
    });
    reliefWork_.emplace_back(worker, cancel);
    connect(worker, &QThread::finished, this, [this, worker, cancel, rows] {
        // Stopped meanwhile, the worker is gone (stopFindingReliefs).
        if (std::erase_if(reliefWork_, [&](const auto& w) { return w.second == cancel; }) == 0) {
            return;
        }
        worker->deleteLater();
        if (!cancel->isCancelled()) {
            reliefsFound(std::move(*rows));
        }
    });
    worker->start();
}

void WorkholdingSetupDialog::reliefsFound(std::vector<document::SoftJawReliefRow> rows) {
    reliefsNext_ = std::move(rows);
    showReliefs();
}

void WorkholdingSetupDialog::showReliefs() {
    using Row = document::SoftJawReliefRow;
    if (!reliefs_) {
        return;
    }
    if (reliefs_->topLevelItemCount() > 0 && (mouseDown_ || QApplication::activePopupWidget())) {
        reliefsWait_ = true;
        return;
    }
    if (reliefsNext_) {
        std::vector<Row> found = *std::exchange(reliefsNext_, std::nullopt);
        const document::Setup& now = setup();
        const WorkholdingTemplate* t =
            now.workholding ? doc_.project().findWorkholding(now.workholding->templateId) : nullptr;
        if (t && reliefsFor_ && reliefsFor_->first == now && reliefsFor_->second == *t) {
            reliefRows_ = std::move(found);
        } else {
            reliefsFor_.reset(); // changed since: they are found again
        }
    }
    // What is being typed stays.
    const QWidget* focus = focusWidget();
    const bool typing =
        focus && reliefFields_ && reliefFields_->parentWidget()->isAncestorOf(focus);
    const std::optional<Row> before = relief_;
    if (relief_) {
        const auto same =
            std::ranges::find_if(reliefRows_, [&](const Row& r) { return sameSpot(r, *relief_); });
        if (same != reliefRows_.end()) {
            relief_ = *same;
        } else if (!typing) {
            relief_.reset();
        }
    }
    {
        const QSignalBlocker quiet(reliefs_);
        reliefs_->clear();
        for (const Row& r : reliefRows_) {
            const bool overhang = r.kind == Row::Kind::Overhang;
            QStringList faces;
            for (const int f : r.faces) {
                faces << tr("Face %1").arg(f);
            }
            if (faces.isEmpty()) {
                faces << shapeName(r.type, r.index);
            }
            auto* item = new QTreeWidgetItem(reliefs_, {overhang ? tr("Overhang")
                                                        : r.kind == Row::Kind::Corner ? tr("Corner")
                                                                                      : tr("Wall"),
                                                        faces.join(QStringLiteral(", ")),
                                                        !overhang ? formatLength(r.size, unit_)
                                                        : r.solid ? tr("solid")
                                                                  : tr("cleared")});
            item->setSizeHint(1, QSize(0, fontMetrics().height() + 6)); // with an x or not
            item->setSelected(relief_ && sameSpot(r, *relief_));
            // A corner at 0 that the jaws have stays, to be typed again.
            if (r.missing || !r.jaw || isAdded(r) || (!overhang && r.index > 0 && r.size > 0.0)) {
                auto* remove = new QToolButton;
                remove->setText(QStringLiteral("✕"));
                remove->setAutoRaise(true);
                remove->setMaximumHeight(fontMetrics().height() + 6);
                remove->setAccessibleName(tr("Remove"));
                connect(remove, &QToolButton::clicked, this, [this, r] { removeRelief(r); });
                reliefs_->setItemWidget(item, 3, remove);
            }
        }
        if (!reliefs_->selectedItems().isEmpty()) {
            reliefs_->scrollToItem(reliefs_->selectedItems().front());
        }
    }

    if (relief_ != before && !typing) {
        fillReliefFields();
    }
    if (relief_.has_value() != before.has_value()) {
        lightSpots();
    }
}

void WorkholdingSetupDialog::fillReliefFields() {
    using Row = document::SoftJawReliefRow;
    if (!reliefFields_) {
        return;
    }
    while (reliefFields_->rowCount() > 0) {
        reliefFields_->removeRow(0);
    }
    const bool corner = relief_ && relief_->kind == Row::Kind::Corner;
    if (relief_ && !relief_->missing && corner && relief_->index > 0) {
        auto* size = new LengthSpinBox(relief_->size, unit_, 0.0);
        size->setObjectName(QStringLiteral("setupSoftJawReliefSize"));
        connect(size, &LengthSpinBox::mmChanged, this, [this](double v) {
            if (relief_) {
                setRelief(*relief_, v, relief_->into);
            }
        });
        reliefFields_->addRow(tr("Size"), size);
        if (!relief_->faces.empty() && !relief_->point) {
            auto* into = new QComboBox;
            into->setObjectName(QStringLiteral("setupSoftJawReliefInto"));
            into->addItem(tr("Both walls"), 0);
            for (const int f : relief_->faces) {
                into->addItem(tr("Face %1").arg(f), f);
            }
            if (into->findData(relief_->into) < 0) {
                into->addItem(tr("Face %1").arg(relief_->into), relief_->into);
            }
            into->setCurrentIndex(std::max(0, into->findData(relief_->into)));
            connect(into, &QComboBox::currentIndexChanged, this, [this, into] {
                if (relief_) {
                    setRelief(*relief_, relief_->size, into->currentData().toInt());
                }
            });
            reliefFields_->addRow(tr("Into"), into);
        }
    } else if (relief_ && !relief_->missing && relief_->kind == Row::Kind::Wall) {
        const auto length = [&](const QString& label, const char* name, double value,
                                const std::function<void(Row&, double)>& set) {
            auto* spin = new LengthSpinBox(value, unit_, 0.0);
            spin->setObjectName(QLatin1String(name));
            connect(spin, &LengthSpinBox::mmChanged, this, [this, set](double v) {
                if (relief_) {
                    Row row = *relief_;
                    set(row, v);
                    setWall(row);
                }
            });
            reliefFields_->addRow(label, spin);
        };
        length(tr("Depth"), "setupSoftJawReliefSize", relief_->size,
               [](Row& r, double v) { r.size = v; });
        length(tr("From"), "setupSoftJawReliefFrom", relief_->from,
               [](Row& r, double v) { r.from = v; });
        length(tr("To"), "setupSoftJawReliefTo", relief_->to.value_or(relief_->length),
               [](Row& r, double v) { r.to = v; });
    } else if (relief_ && relief_->kind == Row::Kind::Overhang && !relief_->missing &&
               relief_->canKeep) {
        auto* keep = new QCheckBox(tr("Keep solid"));
        keep->setObjectName(QStringLiteral("setupSoftJawReliefSolid"));
        keep->setChecked(relief_->solid);
        connect(keep, &QCheckBox::toggled, this, [this](bool on) {
            if (relief_) {
                keepSolid(*relief_, on);
            }
        });
        reliefFields_->addRow(QString(), keep);
    }
    QWidget* fields = reliefFields_->parentWidget();
    fields->setVisible(reliefFields_->rowCount() > 0);
    // The list takes the room the fields leave: nothing moves as a row is selected.
    const auto* form = qobject_cast<const QFormLayout*>(fields->parentWidget()->layout());
    const int between = form ? form->verticalSpacing() : 0;
    const LengthSpinBox length(0.0, unit_, 0.0); // a wall has three
    int spare = between + 3 * length.sizeHint().height() + 2 * reliefFields_->verticalSpacing();
    // From the widgets: the layout does not count new ones until they are shown.
    for (int row = 0; row < reliefFields_->rowCount(); ++row) {
        spare -= reliefFields_->itemAt(row, QFormLayout::FieldRole)->widget()->sizeHint().height() +
                 (row == 0 ? between : reliefFields_->verticalSpacing());
    }
    const int height = 6 * (fontMetrics().height() + 6) + 4 + std::max(0, spare);
    reliefs_->setFixedHeight(height);
    reliefs_->resize(reliefs_->width(), height);
    if (!reliefs_->selectedItems().isEmpty()) {
        reliefs_->scrollToItem(reliefs_->selectedItems().front());
    }
}

void WorkholdingSetupDialog::selectRelief(std::optional<std::size_t> row, bool scroll) {
    relief_ = row && *row < reliefRows_.size() ? std::optional(reliefRows_[*row]) : std::nullopt;
    if (reliefs_ && scroll) {
        const QSignalBlocker quiet(reliefs_);
        reliefs_->clearSelection();
        if (relief_) {
            if (auto* item = reliefs_->topLevelItem(static_cast<int>(*row))) {
                item->setSelected(true);
                reliefs_->scrollToItem(item);
            }
        }
    }
    fillReliefFields();
    if (relief_) {
        partShown_->setChecked(true); // the spot is lit on it
    }
    lightSpots();
}

void WorkholdingSetupDialog::turnToRelief() {
    const document::Setup& s = setup();
    const cad::Model* part = s.modelId ? doc_.model(*s.modelId) : nullptr;
    if (!part || !s.workholding || !relief_ || relief_->missing) {
        return;
    }
    using T = cad::SubShapeType;
    const Transform3 partToProject = doc_.project().findModel(*s.modelId)->placement.toParent();
    const auto boxOf = [&](T type, int index) {
        geom3d::Aabb3 box;
        for (int k = 0; k < 3; ++k) {
            const auto [low, high] = cad::subShapeExtent(*part, type, index, Vec3::Unit(k));
            box.min[k] = low;
            box.max[k] = high;
        }
        return box;
    };
    const bool corner = relief_->kind == document::SoftJawReliefRow::Kind::Corner;
    geom3d::Aabb3 spot;
    if (relief_->index > 0) {
        spot = boxOf(relief_->type, relief_->index);
    } else {
        for (const int f : relief_->faces) {
            spot.extend(boxOf(T::Face, f));
        }
    }
    if (spot.isEmpty()) {
        return;
    }
    // From the jaw's side of it and above, with the vise's up up the view.
    const Mat3 vise = document::stockAxesOf(s) * document::holdingFrame(s.workholding->up);
    const Vec3 up = vise.col(2);
    Vec3 out = Vec3::Zero();
    const bool wall = relief_->kind == document::SoftJawReliefRow::Kind::Wall;
    for (const int f : wall ? std::vector{relief_->index} : relief_->faces) {
        const auto g = cad::subShapeGeometry(*part, T::Face, f);
        const Vec3 way = g.kind == cad::SubShapeGeometry::Kind::Plane
                             ? g.direction
                             : Vec3(spot.center() - g.point);
        const Vec3 flat = partToProject.linear() * way;
        const Vec3 level = flat - flat.dot(up) * up;
        if (level.norm() > 1e-9) {
            out += level.normalized();
        }
        if (!corner) {
            break; // the longest
        }
    }
    if (out.norm() < 1e-6) {
        out = -vise.col(1);
    }
    preview_->lookFrom(out.normalized() + 1.5 * up, up);
    geom3d::Aabb3 around;
    const double room = corner ? std::max(8.0, 4.0 * relief_->size) : 8.0;
    for (int k = 0; k < 8; ++k) {
        const Vec3 at((k & 1) != 0 ? spot.max.x() : spot.min.x(),
                      (k & 2) != 0 ? spot.max.y() : spot.min.y(),
                      (k & 4) != 0 ? spot.max.z() : spot.min.z());
        around.extend(partToProject * at + Vec3::Constant(room));
        around.extend(partToProject * at - Vec3::Constant(room));
    }
    preview_->fitBox(around);
}

void WorkholdingSetupDialog::reliefClicked() {
    using Row = document::SoftJawReliefRow;
    const document::Setup& s = setup();
    if (!s.modelId || !s.workholding || !s.workholding->softJaws) {
        return;
    }
    const std::vector<OcctView::PickedShape> clicked = preview_->selectedShapes();
    if (clicked.empty()) {
        return;
    }
    for (const OcctView::PickedShape& shape : clicked) {
        const auto row = std::ranges::find_if(reliefRows_, [&](const Row& r) {
            return shape.model == *s.modelId && !r.missing &&
                   (r.kind != Row::Kind::Overhang
                        ? r.type == shape.type && r.index == shape.index
                        : shape.type == cad::SubShapeType::Face &&
                              std::ranges::find(r.faces, shape.index) != r.faces.end());
        });
        if (row != reliefRows_.end()) {
            selectRelief(static_cast<std::size_t>(row - reliefRows_.begin()), true);
            break;
        }
    }
    preview_->selectShapes({});
}

void WorkholdingSetupDialog::lightSpots() {
    const document::Setup& s = setup();
    std::vector<OcctView::PickedShape> lit;
    if (s.modelId && pickingStops_ && refusedStop_) {
        lit.push_back({*s.modelId, cad::SubShapeType::Face, *refusedStop_});
    } else if (s.modelId && s.workholding && s.workholding->softJaws && relief_ &&
               !relief_->missing) {
        if (relief_->index > 0) {
            lit.push_back({*s.modelId, relief_->type, relief_->index});
        } else {
            for (const int f : relief_->faces) {
                lit.push_back({*s.modelId, cad::SubShapeType::Face, f});
            }
        }
    }
    preview_->highlightShapes(lit);
}

bool WorkholdingSetupDialog::setRelief(const document::SoftJawReliefRow& row, double size,
                                       int into) {
    const document::SoftJawReliefRow at = row; // the caller's may be the one that is replaced
    const document::Setup& s = setup();
    const cad::Model* model = s.modelId ? doc_.model(*s.modelId) : nullptr;
    if (!model) {
        return false;
    }
    const auto refTo = [&](cad::SubShapeType type, int index) {
        return document::ShapeRef{*s.modelId, type, index, cad::signatureOf(*model, type, index)};
    };
    document::SoftJawRelief relief{refTo(at.type, at.index), size, {}};
    if (into > 0) {
        relief.into = refTo(cad::SubShapeType::Face, into);
    }
    const Uuid part = *s.modelId;
    if (!place("Change soft jaw relief", [&](SetupWorkholding& h) {
            auto& reliefs = h.softJaws->reliefs;
            const auto had = std::ranges::find_if(reliefs, [&](const document::ShapeRef& r) {
                return isAt(r, part, *model, at.type, at.index);
            });
            if (had != reliefs.end()) {
                *had = relief;
            } else {
                reliefs.push_back(relief);
            }
        })) {
        return false;
    }
    for (document::SoftJawReliefRow& r : reliefRows_) {
        if (sameSpot(r, at)) {
            r.size = size;
            r.into = into;
            r.changed = true;
        }
    }
    if (relief_ && sameSpot(*relief_, at)) {
        relief_->size = size;
        relief_->into = into;
        relief_->changed = true;
    }
    return true;
}

void WorkholdingSetupDialog::addRelief(std::optional<document::SoftJawReliefRow::Kind> kind) {
    if (addingRelief_ == kind) {
        return;
    }
    addingRelief_ = kind;
    if (kind) {
        pickingStops_ = false;
        refusedStop_.reset();
        partShown_->setChecked(true); // it is picked on it
    }
    rebuildLater();
}

void WorkholdingSetupDialog::addedReliefClicked() {
    using Row = document::SoftJawReliefRow;
    const document::Setup& s = setup();
    if (!addingRelief_ || !s.modelId || !s.workholding || !s.workholding->softJaws) {
        return;
    }
    const std::vector<OcctView::PickedShape> clicked = preview_->selectedShapes();
    if (clicked.empty()) {
        return;
    }
    preview_->selectShapes({});
    const document::ModelEntry* entry = doc_.project().findModel(*s.modelId);
    const cad::Model* model = doc_.model(*s.modelId);
    const OcctView::PickedShape& shape = clicked.front();
    if (!entry || !model || shape.model != *s.modelId || shape.type == cad::SubShapeType::Vertex) {
        return;
    }
    const Vec3 at = preview_->lastPickedPoint()
                        ? Vec3(entry->placement.toParent().inverse() * *preview_->lastPickedPoint())
                        : cad::subShapeGeometry(*model, shape.type, shape.index).point;
    Row row;
    try {
        row = document::softJawReliefAt(doc_, s, *addingRelief_, shape.type, shape.index, at);
    } catch (const Error&) {
        return; // no corner, or no wall: another click may be on one
    }
    // The corner's edge on the list may be the one above or below it.
    const auto isListed = [&](const Row& r) {
        if (sameSpot(r, row)) {
            return true;
        }
        if (r.missing || r.kind != Row::Kind::Corner || row.kind != r.kind || r.type != row.type ||
            r.index == 0) {
            return false;
        }
        try {
            const Row there = document::softJawReliefAt(doc_, s, r.kind, r.type, r.index, at);
            return there.point == row.point && (there.at - row.at).norm() < 1e-3;
        } catch (const Error&) {
            return false;
        }
    };
    const auto listed = std::ranges::find_if(reliefRows_, isListed);
    row.at = Vec2::Zero();
    // In the place of a selected one that is no longer on the part.
    const std::optional<Row> gone =
        relief_ && relief_->missing && relief_->kind == row.kind ? relief_ : std::nullopt;
    if (listed != reliefRows_.end() && (!gone || listed->changed)) {
        addingRelief_.reset();
        selectRelief(static_cast<std::size_t>(listed - reliefRows_.begin()), true);
        rebuildLater();
    } else {
        const bool isNew = listed == reliefRows_.end();
        if (!isNew) {
            row = *listed;
        }
        int into = 0;
        if (gone) {
            into = row.point ? 0 : intoOf(*gone);
            if (std::ranges::find(row.faces, into) == row.faces.end()) {
                into = 0; // it does not meet this corner
            }
            row.size = gone->size;
            row.from = gone->from;
            row.to = gone->to;
        } else if (row.kind == Row::Kind::Corner && !row.point) {
            row.size = s.workholding->softJaws->relief; // which it has
        }
        row.changed = true;
        const bool wall = row.kind == Row::Kind::Wall;
        const std::optional<Row> before = relief_;
        if (isNew) {
            reliefRows_.push_back(row);
        }
        relief_ = row;
        if (!(wall ? setWall(row) : setRelief(row, row.size, into))) {
            if (isNew) {
                reliefRows_.pop_back();
            }
            relief_ = before;
        } else if (gone) {
            removeRelief(*gone);
        }
        showReliefs();
        fillReliefFields();
        lightSpots();
    }
    // Typed at once.
    if (auto* size = findChild<LengthSpinBox*>(QStringLiteral("setupSoftJawReliefSize"))) {
        focusNew(size);
        size->selectAll();
    }
}

int WorkholdingSetupDialog::intoOf(const document::SoftJawReliefRow& gone) const {
    const document::Setup& s = setup();
    const cad::Model* model = s.modelId ? doc_.model(*s.modelId) : nullptr;
    if (!model) {
        return 0;
    }
    for (const document::SoftJawRelief& r : s.workholding->softJaws->reliefs) {
        const bool isGone =
            !indexOn(r, *s.modelId, *model) || (r.into && !indexOn(*r.into, *s.modelId, *model));
        if (isGone && r.into && r.type == gone.type && r.index == gone.index) {
            return indexOn(*r.into, *s.modelId, *model).value_or(0);
        }
    }
    return 0;
}

bool WorkholdingSetupDialog::setWall(const document::SoftJawReliefRow& row) {
    const document::SoftJawReliefRow at = row;
    const document::Setup& s = setup();
    const cad::Model* model = s.modelId ? doc_.model(*s.modelId) : nullptr;
    if (!model) {
        return false;
    }
    const Uuid part = *s.modelId;
    document::SoftJawWall wall{
        {part, at.type, at.index, cad::signatureOf(*model, at.type, at.index)},
        at.size,
        at.from,
        at.to,
        at.start};
    if (!place("Change soft jaw relief", [&](SetupWorkholding& h) {
            auto& walls = h.softJaws->walls;
            const auto had = std::ranges::find_if(walls, [&](const document::ShapeRef& r) {
                return isAt(r, part, *model, at.type, at.index);
            });
            if (had != walls.end()) {
                *had = wall;
            } else {
                walls.push_back(wall);
            }
        })) {
        return false;
    }
    for (document::SoftJawReliefRow& r : reliefRows_) {
        if (sameSpot(r, at)) {
            r = at;
        }
    }
    if (relief_ && sameSpot(*relief_, at)) {
        relief_ = at;
    }
    return true;
}

bool WorkholdingSetupDialog::isAdded(const document::SoftJawReliefRow& row) const {
    using Kind = document::SoftJawReliefRow::Kind;
    const auto& held = setup().workholding;
    return row.kind == Kind::Wall ||
           (row.kind == Kind::Corner && row.changed &&
            (row.point || !(held && held->softJaws && held->softJaws->relief > 0.0)));
}

void WorkholdingSetupDialog::removeRelief(const document::SoftJawReliefRow& row) {
    using Row = document::SoftJawReliefRow;
    if (!row.missing && row.jaw && !isAdded(row)) {
        setRelief(row, 0.0, row.into);
        return;
    }
    // One the jaws do not have is taken off the list.
    const document::Setup& s = setup();
    const cad::Model* model = s.modelId ? doc_.model(*s.modelId) : nullptr;
    const Uuid part = s.modelId.value_or(Uuid{});
    const auto on = [&](const document::ShapeRef& r) {
        return model ? indexOn(r, part, *model) : std::nullopt;
    };
    if (place("Remove soft jaw relief", [&](SetupWorkholding& h) {
            if (row.kind == Row::Kind::Corner) {
                std::erase_if(h.softJaws->reliefs, [&](const document::SoftJawRelief& r) {
                    const bool gone = !on(r) || (r.into && !on(*r.into));
                    return r.type == row.type && (row.missing ? gone && r.index == row.index
                                                              : !gone && on(r) == row.index);
                });
            } else if (row.kind == Row::Kind::Wall) {
                std::erase_if(h.softJaws->walls, [&](const document::ShapeRef& r) {
                    return row.missing ? !on(r) && r.index == row.index : on(r) == row.index;
                });
            } else {
                std::erase_if(h.softJaws->solid, [&](const document::ShapeRef& r) {
                    return row.missing ? !on(r) && r.index == row.faces.front()
                                       : on(r) == row.faces.front();
                });
            }
        })) {
        const Row gone = row; // the caller's may be one of them
        std::erase_if(reliefRows_, [&](const Row& r) { return sameSpot(r, gone); });
        if (relief_ && sameSpot(*relief_, gone)) {
            relief_.reset();
        }
    }
}

void WorkholdingSetupDialog::keepSolid(const document::SoftJawReliefRow& row, bool on) {
    const document::SoftJawReliefRow at = row;
    const document::Setup& s = setup();
    const cad::Model* model = s.modelId ? doc_.model(*s.modelId) : nullptr;
    if (!model || at.faces.empty()) {
        return;
    }
    const Uuid part = *s.modelId;
    const auto onSpot = [&](const document::ShapeRef& r) {
        return std::ranges::any_of(
            at.faces, [&](int f) { return isAt(r, part, *model, cad::SubShapeType::Face, f); });
    };
    if (!place("Keep soft jaw solid", [&](SetupWorkholding& h) {
            document::SoftJaws& set = *h.softJaws;
            bool stop = false;
            for (document::SoftJawStop& r : set.stops) {
                if (onSpot(r)) {
                    r.keepSolid = on;
                    stop = true;
                }
            }
            std::erase_if(set.solid, onSpot);
            if (on && !stop) {
                const int face = at.faces.front();
                set.solid.push_back({part, cad::SubShapeType::Face, face,
                                     cad::signatureOf(*model, cad::SubShapeType::Face, face)});
            }
        })) {
        return;
    }
    for (document::SoftJawReliefRow& r : reliefRows_) {
        r.solid = sameSpot(r, at) ? on : r.solid;
    }
    if (relief_ && sameSpot(*relief_, at)) {
        relief_->solid = on;
    }
}

bool WorkholdingSetupDialog::keepSolidAt(int face) {
    // The face lit on the part, as when it is refused.
    const bool picking = std::exchange(pickingStops_, true);
    refusedStop_ = face;
    const bool part = partShown_->isChecked();
    partShown_->setChecked(true);
    updatePreview();
    QMessageBox ask(QMessageBox::Question, tr("Generate soft jaws"),
                    tr("The jaw is cleared at Face %1 so it can pull straight back past the part. "
                       "Keep it solid there? The part then goes in and out from above.")
                        .arg(face),
                    QMessageBox::Cancel, this);
    const QPushButton* keep = ask.addButton(tr("Keep solid"), QMessageBox::AcceptRole);
    ask.exec();
    pickingStops_ = picking;
    refusedStop_.reset();
    partShown_->setChecked(part);
    if (ask.clickedButton() != keep) {
        return false;
    }
    for (document::SoftJawReliefRow& r : reliefRows_) {
        r.solid = r.solid || (r.canKeep && std::ranges::find(r.faces, face) != r.faces.end());
    }
    const cad::Model* model = doc_.model(*setup().modelId);
    return place(
        "Keep soft jaw solid",
        [&](SetupWorkholding& h) {
            for (document::SoftJawStop& stop : h.softJaws->stops) {
                stop.keepSolid =
                    stop.keepSolid ||
                    cad::matchSubShape(*model, stop.type, stop.signature, stop.index) == face;
            }
        },
        Picking::GoesOn);
}

void WorkholdingSetupDialog::generateSoftJaws() {
    const QString title = tr("Generate soft jaws");
    stopFindingReliefs(); // found again when it is done
    generating_ = true;   // the button it came from stays until it is done
    std::optional<document::Document> from;
    bool made = false;
    bool asked = true;
    while (asked) {
        asked = false;
        from.emplace(doc_.snapshot());
        refusedStop_.reset();
        std::optional<int> overhang;
        // Cut on a worker; the command then finds them made.
        const bool done =
            runWithProgress(this, title, [&](CancelToken& cancel, ProgressSink& progress) {
                try {
                    (void)document::makeSoftJaws(*from, *from->project().findSetup(setupId_),
                                                 cancel, progress);
                } catch (const document::SoftJawStopError& e) {
                    if (e.overhang()) {
                        overhang = e.face();
                        return;
                    }
                    refusedStop_ = e.face();
                    throw;
                }
            });
        made = done && !overhang;
        if (done && overhang) {
            asked = keepSolidAt(*overhang);
            if (!asked) {
                generating_ = false;
                rebuildPending_ = false;
                rebuildLater();
                return;
            }
        }
    }
    generating_ = false;
    addingRelief_.reset();
    // The stop a refusal is about is shown on the part, for another to be picked.
    pickingStops_ = refusedStop_.has_value();
    if (pickingStops_) {
        partShown_->setChecked(true);
    }
    if (made) {
        try {
            const Json result = document::commands::run(doc_, "setup.generate_soft_jaws",
                                                        Json{{"setup", setupId_.toString()}});
            softJawsFrom_.emplace(from->snapshot());
            QStringList warnings;
            for (const Json& w : result.value("warnings", Json::array())) {
                warnings << qs(w.get<std::string>());
            }
            if (!warnings.isEmpty()) {
                QMessageBox::warning(this, title, warnings.join(QLatin1Char('\n')));
            }
        } catch (const Error& e) {
            QMessageBox::warning(this, title, QString::fromUtf8(e.what()));
        }
    }
    rebuildPending_ = false; // one held back meanwhile
    rebuildLater();
}

void WorkholdingSetupDialog::fillPlacement() {
    using document::GripSide;
    using document::JawSetting;
    delete placement_; // its widgets' signals have returned (rebuildLater)
    placement_ = new QWidget;
    // At the top: what is spare below does not spread its rows.
    placementLayout_->addWidget(placement_, 0, Qt::AlignTop);
    auto* form = new QFormLayout(placement_);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    const document::Project& p = doc_.project();
    const document::Setup& s = setup();
    const WorkholdingTemplate* t =
        s.workholding ? p.findWorkholding(s.workholding->templateId) : nullptr;
    if (!s.workholding || !t) {
        form->addRow(new QLabel(tr("Choose a workholding.")));
        return;
    }
    const SetupWorkholding& w = *s.workholding;
    if (w.cutsJaws) {
        return; // it stands where the setup that holds the part has it
    }
    const document::StockHolding* holding =
        t->holdings.empty()
            ? nullptr
            : (w.holding.empty() ? &t->holdings.front() : t->findHolding(w.holding));
    if (t->holdings.size() > 1) {
        auto* choice = new QComboBox;
        choice->setObjectName(QStringLiteral("setupHolding"));
        for (const auto& h : t->holdings) {
            choice->addItem(qs(h.name), qs(h.name));
        }
        choice->setCurrentIndex(std::max(0, choice->findData(qs(holding ? holding->name : ""))));
        choice->setToolTip(tr("Where in the workholding the stock sits"));
        connect(choice, &QComboBox::currentIndexChanged, this, [this, choice] {
            const std::string name = ss(choice->currentData().toString());
            place("Change stock holding", [&](SetupWorkholding& h) {
                const SetupWorkholding before = h;
                h.holding = name;
                document::startParallels(doc_.project(), &before, h);
            });
        });
        form->addRow(tr("Holding"), choice);
    }
    const HoldingKind kind = holding ? holding->kind : HoldingKind::Jaws;
    const bool chuck = kind == HoldingKind::Chuck;
    // Which way it stands on the stock (DL-0100, DL-0103): along one of the stock's axes, which
    // the WCS turns without moving. A lathe's stands on its spindle axis, the WCS Z.
    const machine::Machine* machine = document::findMachineFor(p, s);
    const bool lathe = machine && machine->isLathe();
    // What the directions are named by: the stock's axes, or the WCS axes where the stock lies
    // along them (lathes).
    const QString axesName = s.stockAxes && !lathe ? tr("Stock") : tr("WCS");
    if (!lathe) {
        auto* up = new QComboBox;
        up->setObjectName(QStringLiteral("setupWorkholdingUp"));
        up->addItem(tr("%1 +Z (the stock's top up)").arg(axesName), 4);
        up->addItem(tr("%1 +X (a bar along X)").arg(axesName), 0);
        up->addItem(tr("%1 -X (a bar along X)").arg(axesName), 1);
        up->addItem(tr("%1 +Y").arg(axesName), 2);
        up->addItem(tr("%1 -Y").arg(axesName), 3);
        up->addItem(tr("%1 -Z").arg(axesName), 5);
        up->setCurrentIndex(std::max(0, up->findData(document::modelAxisIndex(w.up))));
        up->setToolTip(tr("The direction out of the %1, towards the stock, along one of the "
                          "stock's axes (Stock axes, under Stock): +Z holds the stock by its "
                          "bottom; +X or -X holds a bar lying along X by one of its ends, as on a "
                          "4th axis's faceplate. It is set on the stock, not in the WCS: turning "
                          "the WCS does not move it.")
                           .arg(chuck ? tr("chuck") : tr("workholding")));
        connect(up, &QComboBox::currentIndexChanged, this, [this, up] {
            const Vec3 axis = document::modelAxis(up->currentData().toInt());
            place("Turn workholding up", [&](SetupWorkholding& h) { h.up = axis; });
        });
        form->addRow(chuck ? tr("Chuck faces") : tr("Up along"), up);
    }
    const WorkholdingTemplate* set = w.jawSet ? p.findWorkholding(*w.jawSet) : nullptr;
    const bool jawSetOn = chuck && t->jawMount && set && set->jawSet;
    const bool soft = jawSetOn && set->jawSet->kind == document::JawSet::Kind::Soft;

    // Generated soft jaws stand as they were cut.
    if (kind != HoldingKind::Seat && !(w.softJaws && w.softJaws->model)) {
        const bool dovetail = kind == HoldingKind::Dovetail;
        auto* jaws = new QComboBox;
        jaws->setObjectName(QStringLiteral("setupJawPosition"));
        jaws->addItem(dovetail ? tr("The holding's tenon width") : tr("Auto"),
                      static_cast<int>(JawSetting::OnStock));
        jaws->addItem(dovetail ? tr("A tenon width of") : tr("Manual"),
                      static_cast<int>(JawSetting::Opening));
        jaws->setCurrentIndex(jaws->findData(static_cast<int>(w.jaws)));
        jaws->setToolTip(dovetail ? tr("The width of the stock's dovetail tenon at its shoulder; "
                                       "the moving flank closes on it")
                                  : tr("Auto: the jaws close on the stock. Manual: they go to the "
                                       "opening you type."));
        connect(jaws, &QComboBox::currentIndexChanged, this, [this, jaws] {
            const auto setting = static_cast<JawSetting>(jaws->currentData().toInt());
            // A typed opening starts from the opening the members have now.
            double now = 0.0;
            try {
                if (const auto pose = document::shownWorkholdingPose(doc_, setup())) {
                    now = pose->opening;
                }
            } catch (const Error&) {
            }
            place("Change jaws", [&](SetupWorkholding& h) {
                h.jaws = setting;
                if (setting == JawSetting::Opening && h.opening <= 0.0) {
                    h.opening = now;
                }
            });
        });
        form->addRow(dovetail ? tr("Tenon") : tr("Jaw position"), jaws);
        if (w.jaws == JawSetting::Opening) {
            auto* opening = new LengthSpinBox(w.opening, unit_, 0.0);
            opening->setObjectName(QStringLiteral("setupJawOpening"));
            opening->setToolTip(dovetail ? tr("The tenon's width at its shoulder")
                                : chuck  ? tr("The diameter the jaws are open to")
                                         : tr("The distance between the jaw faces"));
            connect(opening, &LengthSpinBox::mmChanged, this, [this](double v) {
                place("Change jaw opening", [&](SetupWorkholding& h) { h.opening = v; });
            });
            takeFormula(opening, "workholding_opening");
            form->addRow(dovetail ? tr("Tenon width") : tr("Opening"), opening);
        }
    }
    // With a jaw set on the chuck, its step's stop face sets how far the work goes in.
    const bool parallels = holding && document::takesParallels(*t, *holding);
    // A holding that took them once still shows those it has, to choose None.
    if (parallels ||
        (holding && kind != HoldingKind::Jaws && w.parallelHeight.value_or(0.0) > 0.0)) {
        addParallels(form, *t, *holding, w);
    }
    if (kind == HoldingKind::Jaws || (chuck && !jawSetOn)) {
        double gripDepth = w.gripDepth.value_or(holding ? holding->gripDepth : 0.0);
        try {
            gripDepth = holding ? document::gripDepthInUse(*t, *holding, w) : gripDepth;
        } catch (const Error&) {
            // Its bed or jaw tops are not there: the problem line says so.
        }
        auto* grip = new LengthSpinBox(gripDepth, unit_, 0.0);
        grip->setObjectName(QStringLiteral("setupGripDepth"));
        grip->setToolTip(chuck ? tr("How far the bar reaches into the jaws, behind their front "
                                    "(the holding's own until changed)")
                               : tr("How far the stock reaches down into the jaws, below their "
                                    "tops (the holding's own until changed)"));
        connect(grip, &LengthSpinBox::mmChanged, this, [this](double v) {
            place("Change grip depth", [&](SetupWorkholding& h) {
                h.gripDepth = v;
                withoutParallels(h);
            });
        });
        if (parallels) {
            grip->setEnabled(false); // what the parallels leave up to the jaw tops
        } else {
            // The holding's own until set: a formula sets it, as a value typed does.
            takeFormula(grip, "workholding_grip_depth", [gripDepth](document::Setup& st) {
                if (st.workholding && !st.workholding->gripDepth) {
                    st.workholding->gripDepth = gripDepth;
                }
                if (st.workholding) {
                    withoutParallels(*st.workholding);
                }
            });
        }
        if (!parallels && w.parallelHeight) {
            // The vise took parallels once: the same depth typed again is a depth typed too.
            auto typed = std::make_shared<bool>(false);
            if (auto* text = grip->findChild<QLineEdit*>()) {
                connect(text, &QLineEdit::textEdited, this, [typed] { *typed = true; });
            }
            connect(grip, &UnitSpinBox::numberEntered, this, [this, typed] {
                const document::Setup* now = doc_.project().findSetup(setupId_);
                if (*typed && now && now->workholding && now->workholding->parallelHeight) {
                    place("Change grip depth", withoutParallels);
                }
            });
        }
        form->addRow(chuck ? tr("Grip length") : tr("Grip depth"), grip);
    }
    if (w.softJaws && holding) {
        addSoftJaws(form, *t, *holding, *w.softJaws);
    }
    auto* along = new QComboBox;
    along->setObjectName(QStringLiteral("setupJawAlong"));
    // The holding frame's X turned about its up (the stock's X, Y, -X, -Y when up is +Z).
    Mat3 frame = Mat3::Identity();
    try {
        frame = document::holdingFrame(lathe ? Vec3(Vec3::UnitZ()) : w.up);
    } catch (const Error&) {
        // Not along an axis: the problem line says so.
    }
    const Vec3 turns[] = {Vec3::UnitX(), Vec3::UnitY(), -Vec3::UnitX(), -Vec3::UnitY()};
    for (int k = 0; k < 4; ++k) {
        const std::string name = document::modelDirectionText(frame * turns[k]);
        along->addItem(
            QStringLiteral("%1 %2").arg(axesName, qs(name.front() == '+' ? name.substr(1) : name)),
            90 * k);
    }
    along->setCurrentIndex(std::max(0, along->findData(w.rotation)));
    along->setToolTip(kind == HoldingKind::Seat
                          ? tr("The stock's direction that lies along the seat's X axis")
                      : chuck ? tr("The direction of the jaw with the gripping face (the bar is "
                                   "centred on the spindle either way)")
                              : tr("The stock's direction across the jaws (from face A towards "
                                   "face B)"));
    connect(along, &QComboBox::currentIndexChanged, this, [this, along] {
        const int rotation = along->currentData().toInt();
        place("Turn workholding", [&](SetupWorkholding& h) { h.rotation = rotation; });
    });
    form->addRow(kind == HoldingKind::Seat ? tr("Stock X along")
                 : chuck                   ? tr("First jaw along")
                                           : tr("Jaws close along"),
                 along);
    if (kind != HoldingKind::Seat && !chuck) {
        auto* shift = new LengthSpinBox(w.shift, unit_);
        shift->setObjectName(QStringLiteral("setupJawShift"));
        shift->setToolTip(tr("Moves the stock along the jaws, away from their centre"));
        connect(shift, &LengthSpinBox::mmChanged, this, [this](double v) {
            place("Shift stock in the jaws", [&](SetupWorkholding& h) { h.shift = v; });
        });
        takeFormula(shift, "workholding_shift");
        form->addRow(tr("Shift along jaws"), shift);
    }

    std::optional<document::JawPlacement> placed;
    if (jawSetOn) {
        auto* grip = new QComboBox;
        grip->setObjectName(QStringLiteral("setupJawGrip"));
        grip->addItem(tr("OD"), static_cast<int>(GripSide::Outside));
        grip->addItem(tr("ID"), static_cast<int>(GripSide::Inside));
        grip->setCurrentIndex(w.grip == GripSide::Inside ? 1 : 0);
        grip->setToolTip(tr("What the jaws hold: the stock's outside, or a bore in it (with the "
                            "jaws opening into it)"));
        connect(grip, &QComboBox::currentIndexChanged, this, [this, grip] {
            const auto side = static_cast<GripSide>(grip->currentData().toInt());
            place("Change grip", [&](SetupWorkholding& h) {
                h.grip = side;
                h.step.clear();
            });
        });
        form->addRow(tr("Part gripping"), grip);
        const document::JawOption* option = set->jawSet->findOption(w.jawOption);
        auto* step = new QComboBox;
        step->setObjectName(QStringLiteral("setupJawStep"));
        step->addItem(tr("Auto"), QString());
        if (option) {
            for (const document::JawStep& st : option->steps) {
                step->addItem(qs(st.name), qs(st.name));
            }
        }
        step->setCurrentIndex(std::max(0, step->findData(qs(w.step))));
        step->setToolTip(soft ? tr("The step the jaws clamp the boring ring or plug by (Auto: "
                                   "the first)")
                              : tr("The step that grips, its face against the work (Auto: the "
                                   "first that grips OD or ID as chosen)"));
        connect(step, &QComboBox::currentIndexChanged, this, [this, step] {
            const std::string name = ss(step->currentData().toString());
            place("Change jaw step", [&](SetupWorkholding& h) { h.step = name; });
        });
        form->addRow(soft ? tr("Clamps on") : tr("Step"), step);
        // Measured from the step's stop face (soft jaws: the bore's floor). Hard jaws take the
        // stock in past it (negative), as far as the chuck and the jaws let it (DL-0069).
        auto* offset = new LengthSpinBox(w.stopOffset, unit_, soft ? 0.0 : -100000.0);
        offset->setObjectName(QStringLiteral("setupJawStopOffset"));
        offset->setToolTip(
            soft ? tr("How far the stock's end is from the bore's floor: 0 against it. The floor "
                      "is a stop: to hold the stock deeper, bore the jaws deeper")
                 : tr("How far the stock's end is from the step's stop face: 0 against it. "
                      "Negative: that far in past the stop, deeper into the jaws and the chuck, as "
                      "far as they let it (the chuck's body, unless the stock fits through its "
                      "bore)"));
        connect(offset, &LengthSpinBox::mmChanged, this, [this](double v) {
            place("Change offset from stop", [&](SetupWorkholding& h) { h.stopOffset = v; });
        });
        takeFormula(offset, "workholding_stop_offset");
        form->addRow(soft ? tr("Offset from bore floor") : tr("Offset from stop face"), offset);

        // Where the jaws went, as the pose has it. Why they cannot is said under the view, once.
        try {
            if (const auto pose = document::shownWorkholdingPose(doc_, s);
                pose && !pose->outOfReach && pose->refusal.empty()) {
                placed = pose->jaws;
            }
        } catch (const Error&) {
        }
        if (soft) {
            const document::SoftBore bore =
                w.softBore ? *w.softBore : softDraft_.value_or(document::SoftBore{});
            auto* fromStock = new QCheckBox(tr("From the held diameter"));
            fromStock->setObjectName(QStringLiteral("setupSoftBoreFromStock"));
            fromStock->setChecked(!bore.diameter);
            fromStock->setToolTip(tr("Bored to the diameter of the stock where the jaws hold it, "
                                     "plus the clearance (minus it for an inside grip); off: "
                                     "typed"));
            const double boredTo = placed && placed->boreDiameter ? *placed->boreDiameter : 0.0;
            connect(fromStock, &QCheckBox::toggled, this, [this, boredTo](bool on) {
                placeSoftBore([&](document::SoftBore& b) {
                    b.diameter = on ? std::nullopt : std::optional<double>(boredTo);
                });
            });
            form->addRow(tr("Bore"), fromStock);
            const auto boreField = [&](const QString& label, const QString& tip, double value,
                                       const char* name, double lo, const std::string& key,
                                       std::function<void(document::SoftBore&, double)> apply) {
                auto* box = new LengthSpinBox(value, unit_, lo);
                box->setObjectName(QString::fromLatin1(name));
                box->setToolTip(tip);
                connect(box, &LengthSpinBox::mmChanged, this, [this, apply](double v) {
                    placeSoftBore([&](document::SoftBore& b) { apply(b, v); });
                });
                // A bore the setup has (not one still being typed) takes formulas.
                takeFormula(box, key);
                form->addRow(label, box);
            };
            if (bore.diameter) {
                boreField(tr("Bore diameter"), tr("What the jaws are bored (or turned) to"),
                          *bore.diameter, "setupSoftBoreDiameter", 0.0, "workholding_bore_diameter",
                          [](document::SoftBore& b, double v) { b.diameter = v; });
            } else {
                boreField(tr("Clearance"),
                          tr("How much looser than the held diameter: added for an outside grip, "
                             "taken off for an inside one"),
                          bore.clearance, "setupSoftBoreClearance", -100.0,
                          "workholding_bore_clearance",
                          [](document::SoftBore& b, double v) { b.clearance = v; });
            }
            boreField(tr("Bore depth"), tr("How far back from the jaws' front they are bored"),
                      bore.depth, "setupSoftBoreDepth", 0.0, "workholding_bore_depth",
                      [](document::SoftBore& b, double v) { b.depth = v; });
            boreField(tr("Clamping while bored"),
                      tr("The diameter of the ring or plug the jaws clamp on their step while "
                         "they are bored"),
                      bore.clampDiameter, "setupSoftBoreClamp", 0.0,
                      "workholding_bore_clamp_diameter",
                      [](document::SoftBore& b, double v) { b.clampDiameter = v; });
        }
    }

    if (holding) {
        // Members that move on their own and do not close on the stock: typed travel.
        std::set<std::string> closing;
        if (kind != HoldingKind::Seat) {
            for (const std::string& face : {holding->faceA, holding->faceB}) {
                std::string datum = face;
                for (int depth = 0; depth < 16; ++depth) {
                    const document::WorkholdingDatum* d = t->findDatum(datum);
                    if (!d) {
                        break;
                    }
                    if (d->kind == document::DatumKind::Typed) {
                        closing.insert(d->member);
                        break;
                    }
                    if (d->kind == document::DatumKind::Picked) {
                        if (const auto* part = d->part ? t->findPart(*d->part) : nullptr) {
                            closing.insert(part->member);
                        }
                        break;
                    }
                    datum = d->from;
                }
            }
        }
        for (const auto& m : t->members) {
            if (!m.linkedTo.empty() || closing.contains(m.name)) {
                continue;
            }
            const auto it = w.travel.find(m.name);
            const double at = it == w.travel.end() ? 0.0 : it->second;
            auto* travel = new LengthSpinBox(at, unit_, m.minTravel, m.maxTravel);
            travel->setToolTip(tr("This member's position, from where it is modelled"));
            const std::string name = m.name;
            connect(travel, &LengthSpinBox::mmChanged, this, [this, name](double v) {
                place("Move " + name, [&](SetupWorkholding& h) { h.travel[name] = v; });
            });
            // A member not moved yet stands at 0: a formula moves it, as a value typed does.
            takeFormula(travel, "workholding.travel." + name, [name, at](document::Setup& st) {
                if (st.workholding && !st.workholding->travel.contains(name)) {
                    st.workholding->travel[name] = at;
                }
            });
            form->addRow(tr("%1 travel").arg(qs(m.name)), travel);
        }
    }

    // What the jaws come to.
    QString text;
    if (placed) {
        const document::JawPlacement& j = *placed;
        text =
            tr("%1 holds Ø%2, master jaw 1 at %3 (its travel: %4 to %5).")
                .arg(qs(j.step), formatLength(j.gripDiameter, unit_), formatLength(j.travel, unit_),
                     formatLength(j.minTravel, unit_), formatLength(j.maxTravel, unit_));
        if (j.boreDiameter) {
            text +=
                QLatin1Char(' ') +
                tr("Bored to Ø%1, %2 deep, clamping Ø%3 with master jaw 1 at %4.")
                    .arg(formatLength(*j.boreDiameter, unit_), formatLength(j.boreDepth, unit_),
                         formatLength(j.clampDiameter, unit_), formatLength(j.boringTravel, unit_));
        }
    }
    auto* note = new QLabel(text);
    note->setObjectName(QStringLiteral("setupJawPlacement"));
    note->setWordWrap(true);
    note->setVisible(!text.isEmpty());
    form->addRow(note);
}

} // namespace ocam::gui
