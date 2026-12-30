// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SoftJawsCheck.hpp"

#include "DocumentProbe.hpp"
#include "MachinePartsImportDialog.hpp"
#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "SoftJawVise.hpp"
#include "Units.hpp"
#include "WorkholdingLengths.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "WorkholdingSetupDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/view/ProjectScene.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFocusEvent>
#include <QImage>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::WorkholdingLibraryDialogProbe;
using test::WorkholdingSetupDialogProbe;

void settle() {
    for (int i = 0; i < 5; ++i) {
        QApplication::processEvents();
    }
}

/// Types a value in a length field, without leaving it.
void typeIn(LengthSpinBox& box, const QString& text) {
    box.setFocus(Qt::MouseFocusReason);
    auto* line = box.findChild<QLineEdit*>();
    line->selectAll();
    line->insert(text);
}

/// Clicks elsewhere: the field takes its value as the button goes down, and events are handled
/// until it is released. False when what was pressed is gone by then.
bool clickFrom(LengthSpinBox& box, QWidget* on) {
    QPointer<QWidget> at = on;
    const auto mouse = [&](QEvent::Type type, Qt::MouseButtons held) {
        const QPointF p(8, 8);
        QMouseEvent e(type, p, at->mapToGlobal(p), Qt::LeftButton, held, Qt::NoModifier);
        QApplication::sendEvent(at, &e);
    };
    QFocusEvent out(QEvent::FocusOut, Qt::MouseFocusReason);
    QApplication::sendEvent(&box, &out);
    mouse(QEvent::MouseButtonPress, Qt::LeftButton);
    settle();
    if (!at) {
        return false;
    }
    mouse(QEvent::MouseButtonRelease, Qt::NoButton);
    settle();
    return true;
}

/// A failure behind the progress window (#593): the message is alone on the screen, whether the
/// progress window was up when it came (`late`) or was still to show itself.
bool saysFailureAlone(QWidget& window, bool late) {
    const auto progressShown = [] {
        const QWidgetList all = QApplication::topLevelWidgets();
        return std::any_of(all.begin(), all.end(), [](const QWidget* w) {
            return qobject_cast<const QProgressDialog*>(w) && w->isVisible();
        });
    };
    bool wasUp = false;
    bool behind = false;
    int seen = 0;
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, &window, [&] {
        const QWidgetList all = QApplication::topLevelWidgets();
        QMessageBox* box = nullptr;
        for (QWidget* w : all) {
            auto* b = qobject_cast<QMessageBox*>(w);
            box = b && b->isVisible() ? b : box;
        }
        if (!box) {
            wasUp = wasUp || progressShown();
            return;
        }
        behind = behind || progressShown() || QApplication::activeModalWidget() != box;
        // Longer than the progress window waits before it shows itself.
        if (++seen == 16) {
            box->accept();
        }
    });
    watch.start(50);
    const bool done = runWithProgress(&window, QStringLiteral("Generate soft jaws"),
                                      [&](CancelToken&, ProgressSink&) {
                                          QThread::msleep(late ? 1200 : 20);
                                          throw std::runtime_error("refused");
                                      });
    watch.stop();
    return !done && seen == 16 && !behind && wasUp == late;
}

/// The finished jaws in the 3D view (DL-0145): drawn once, where the vise holds them, hidden by
/// their model's eye and picked as that model. In the setup that cuts them, the model and its
/// blanks as any model and stock.
int checkJawsInView(MainWindowProbe& main, const Uuid& holds, const Uuid& cuts,
                    const std::string& when) {
    namespace doc = document;
    int failed = 0;
    const auto check = [&](bool ok, const std::string& what) {
        std::printf("%s: %s: %s\n", ok ? "ok" : "FAILED", when.c_str(), what.c_str());
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const doc::Document& document = *main.document();
    const doc::Setup setup = *document.project().findSetup(holds);
    const Uuid jaws = *setup.workholding->softJaws->model;
    const Uuid blanks = *setup.workholding->softJaws->blanks;
    const double clearance = setup.workholding->softJaws->clearance;
    OcctView& view = *main.view();
    test::OcctViewProbe shown(view);
    test::ProjectTreeProbe tree(*main.tree());
    const auto clickEye = [&](const Uuid& model) {
        const auto at = tree.eyePoint(model);
        check(at.has_value(), "the tree has the model's line");
        if (at) {
            tree.click(*at);
        }
        settle();
    };
    // How many of the vise's finished jaws are drawn, and whether all the rest of it is.
    const auto vise = [&](const Uuid& of) {
        const auto pose = doc::shownWorkholdingPose(document, *document.project().findSetup(of));
        int finished = 0;
        bool rest = true;
        for (const doc::PosedPart& p : pose->parts) {
            if (p.jawSide != 0) {
                finished += shown.drawsModel(p.id) ? 1 : 0;
            } else if (p.shown) {
                rest = rest && shown.drawsModel(p.id);
            }
        }
        return std::pair(finished, rest);
    };
    using Seen = std::pair<int, bool>;

    main.selectSetup(holds);
    settle();
    const doc::Project before = document.project();
    check(vise(holds) == Seen(2, true) && !shown.showsModel(jaws),
          "the jaws are drawn in the vise, not also where they were cut");
    using T = cad::SubShapeType;
    const cad::Model& whole = *document.model(jaws);
    const auto pose = doc::shownWorkholdingPose(document, setup);
    const auto held = [&](const char* name) -> const doc::PosedPart& {
        return *std::ranges::find_if(pose->parts, [&](const doc::PosedPart& p) {
            return p.jawSide != 0 && p.name.starts_with(name);
        });
    };
    const cad::Model& moving = *doc::posedPartModel(document, held("Moving"));
    const auto onMoving = [&](T type, int index) {
        return cad::subShapeIn(whole, type, index, moving) > 0;
    };
    for (const T type : {T::Face, T::Edge}) {
        const int n = cad::subShapeCount(whole, type);
        int same = 0;
        int away = 0; // on the moving jaw while it is held off where it was cut
        std::vector<OcctView::PickedShape> all;
        for (int i = 1; i <= n; ++i) {
            all.push_back({jaws, type, i});
            view.selectShapes({all.back()});
            const auto got = view.selectedShapes();
            if (clearance > 0.0 && onMoving(type, i)) {
                away += got.empty() ? 1 : 0;
                continue;
            }
            same +=
                got.size() == 1 && got[0].model == jaws && got[0].type == type && got[0].index == i
                    ? 1
                    : 0;
        }
        view.selectShapes({});
        check(same > 0 && same + away == n && (away > 0) == (clearance > 0.0),
              "each face and edge is selected as itself, none on a jaw that moved");
        view.markShapes(all);
        check(shown.markedShapes() == static_cast<std::size_t>(n), "and marked");
        view.markShapes({});
    }
    const auto clickAcross = [&] {
        int right = 0;
        int wrong = 0;
        for (int x = 3; x < 18; ++x) {
            for (int y = 3; y < 18; ++y) {
                const QPoint at(view.width() * x / 20, view.height() * y / 20);
                shown.pickAt(at);
                const auto picks = view.selectedShapes();
                if (picks.size() != 1 || picks[0].model != jaws || picks[0].type != T::Face) {
                    continue;
                }
                const auto face = cad::subShapeGeometry(whole, T::Face, picks[0].index);
                const auto hit = shown.surfacePoint(at);
                if (face.kind != cad::SubShapeGeometry::Kind::Plane || !hit) {
                    continue;
                }
                const Transform3 toProject =
                    document.project().findModel(jaws)->placement.toParent();
                const double off = std::abs(
                    (*hit - toProject * face.point).dot(toProject.linear() * face.direction));
                (off < 0.01 ? right : wrong) += 1;
            }
        }
        view.selectShapes({});
        return std::pair(right, wrong);
    };
    const auto [right, wrong] = clickAcross();
    std::printf("%d clicks on the jaws gave the face there, %d another\n", right, wrong);
    check(right > 0 && wrong == 0, "a click on a jaw picks the model's face where it is seen");

    // A zero picked on each jaw is on the jaw as it is drawn.
    for (const char* name : {"Fixed", "Moving"}) {
        const doc::PosedPart& jaw = held(name);
        const Transform3 drawn = setup.wcs.toParent() * jaw.toWcs;
        const geom3d::Aabb3 box = doc::posedPartModel(document, jaw)->info().bounds;
        view.fitAll();
        for (auto* from : main.propertyPanel()->findChildren<QComboBox*>()) {
            if (const int point = from->findText(QStringLiteral("Picked point")); point >= 0) {
                from->setCurrentIndex(point);
                break;
            }
        }
        settle();
        auto* pick =
            main.propertyPanel()->findChild<QPushButton*>(QStringLiteral("setupWcsPickOrigin"));
        check(pick != nullptr, "the setup's page has Pick for the zero");
        if (!pick) {
            break;
        }
        pick->click();
        settle();
        // On its top, near its end.
        const QPoint top =
            shown.widgetPoint(drawn * Vec3(box.center().x(), box.max.y() - 6.0, box.max.z()));
        const QString clicked = shown.pickAt(top);
        emit view.selectionChanged(clicked); // as a click in the view does
        settle();
        const doc::Setup& now = *document.project().findSetup(holds);
        const auto& from = now.originFrom;
        const bool picked = from && from->point && from->point->modelId == jaws;
        check(picked && onMoving(from->point->type, from->point->index) ==
                            (std::string(name) == "Moving"),
              std::string(name) + " jaw: the zero is picked on it");
        if (picked) {
            const Vec3 at =
                drawn * cad::subShapeGeometry(whole, from->point->type, from->point->index).point;
            check((now.wcs.origin - at).norm() < 1e-6,
                  std::string(name) + " jaw: the zero is where the jaw is drawn");
        }
        main.propertyPanel()->cancelPick();
        while (document.project() != before && document.canUndo()) {
            const_cast<doc::Document*>(main.document())->undo();
        }
        settle();
    }
    main.selectSetup(holds);
    settle();
    check(document.project() == before, "undone: the project is as before");

    const doc::Operation& pocket = document.project().findSetup(cuts)->operations.front();
    const std::string key = doc::toolpathInputKey(document, setup, pocket);
    clickEye(jaws);
    check(vise(holds) == Seen(0, true), "their eye hides the jaws, and nothing else of the vise");
    check(clickAcross() == std::pair(0, 0), "hidden: no click picks them");
    check(document.project() == before && doc::toolpathInputKey(document, setup, pocket) == key,
          "hidden: the project and a toolpath's input key are the same");
    clickEye(blanks);
    clickEye(jaws);
    check(vise(holds) == Seen(2, true), "clicked again: the jaws are back");
    check(!shown.showsModel(blanks), "the blanks are not in this setup");
    clickEye(blanks);

    main.selectSetup(cuts);
    settle();
    check(vise(cuts) == Seen(0, true) && shown.drawsModel(jaws) && shown.showsAsStock(blanks),
          "the setup that cuts them: the model in its blanks");
    clickEye(jaws);
    check(!shown.drawsModel(jaws) && shown.drawsModel(blanks), "its eye hides the finished shape");
    clickEye(jaws);
    clickEye(blanks);
    check(shown.drawsModel(jaws) && shown.drawsModel(blanks), "the blanks stay, as stock does");
    clickEye(blanks);
    return failed;
}

/// The list of the soft jaws' reliefs (#578), in a setup that keeps the jaw solid at `wall`.
int checkReliefs(MainWindow& window, const Uuid& setupId, int wall,
                 const std::filesystem::path& out) {
    namespace doc = document;
    using T = cad::SubShapeType;
    using Row = doc::SoftJawReliefRow;
    int failed = 0;
    const auto check = [&](bool ok, const char* what) {
        std::printf("%s: reliefs: %s\n", ok ? "ok" : "FAILED", what);
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto save = [&](const char* name, WorkholdingSetupDialog& dialog) {
        OcctView& view = WorkholdingSetupDialogProbe(dialog).preview();
        view.lookFrom({-1.0, -0.8, 1.2}, Vec3::UnitZ());
        view.fitAll();
        check(WorkholdingSetupDialogProbe(dialog).snapshot().save(
                  QString::fromStdU16String((out / name).u16string())),
              name);
    };
    MainWindowProbe main(window);
    auto* document = const_cast<doc::Document*>(main.document());
    const Uuid part = *document->project().findSetup(setupId)->modelId;
    ::ocam::test::edit(*document).modify("Corner relief", [&](doc::Project& p) {
        p.findSetup(setupId)->workholding->softJaws->relief = 3.0;
    });
    settle();
    const auto setUp = [&](const Vec3& up) {
        ::ocam::test::edit(*document).modify(
            "Up along", [&](doc::Project& p) { p.findSetup(setupId)->workholding->up = up; });
        settle();
    };
    const Vec3 upright = document->project().findSetup(setupId)->workholding->up;
    setUp(Vec3::UnitX());
    WorkholdingSetupDialog* dialog = main.setUpWorkholding(setupId);
    settle();
    (void)WorkholdingSetupDialogProbe(*dialog).reliefs(); // once they are found
    settle();
    auto* turned = dialog->findChild<QTreeWidget*>(QStringLiteral("setupSoftJawReliefs"));
    check(turned && turned->topLevelItemCount() > 0, "reliefs with the vise up along X");
    if (turned && turned->topLevelItemCount() > 0) {
        const Vec3 up = doc::stockAxesOf(*document->project().findSetup(setupId)).col(0);
        turned->setCurrentItem(turned->topLevelItem(0));
        settle();
        emit turned->itemDoubleClicked(turned->topLevelItem(0), 0);
        settle();
        const Vec3 seen =
            test::OcctViewProbe(WorkholdingSetupDialogProbe(*dialog).preview()).viewUp();
        check(seen.dot(up) > 0.4, "a double click has the vise's up up the view");
    }
    dialog->reject();
    settle();
    setUp(upright);
    dialog = main.setUpWorkholding(setupId);
    settle();
    const auto rows = [&]() -> const std::vector<Row>& {
        return WorkholdingSetupDialogProbe(*dialog).reliefs();
    };
    const auto soft = [&]() -> const doc::SoftJaws& {
        return *dialog->edited().project().findSetup(setupId)->workholding->softJaws;
    };
    const auto list = [&] {
        return dialog->findChild<QTreeWidget*>(QStringLiteral("setupSoftJawReliefs"));
    };
    const auto size = [&] {
        return dialog->findChild<LengthSpinBox*>(QStringLiteral("setupSoftJawReliefSize"));
    };
    const auto into = [&] {
        return dialog->findChild<QComboBox*>(QStringLiteral("setupSoftJawReliefInto"));
    };
    const auto solid = [&] {
        return dialog->findChild<QCheckBox*>(QStringLiteral("setupSoftJawReliefSolid"));
    };
    const auto isNear = [](double a, double b) {
        return std::abs(a - b) < 1e-6;
    };
    const std::vector<Row> found = rows();
    settle();
    int corner = -1;
    int overhang = -1;
    for (std::size_t i = 0; i < found.size(); ++i) {
        const Row& r = found[i];
        if (r.kind == Row::Kind::Corner && r.type == T::Edge && r.index > 0 && corner < 0 &&
            r.faces.size() == 2) {
            corner = static_cast<int>(i);
        }
        if (std::ranges::find(r.faces, wall) != r.faces.end() && r.kind == Row::Kind::Overhang) {
            overhang = static_cast<int>(i);
        }
    }
    check(list() && list()->topLevelItemCount() == static_cast<int>(found.size()) && corner >= 0 &&
              overhang >= 0,
          "the corners and the overhang are listed");
    if (corner < 0 || overhang < 0) {
        return failed;
    }
    check(!size() && !into() && !solid(), "no fields until a row is selected");
    OcctView& view = WorkholdingSetupDialogProbe(*dialog).preview();
    const auto tops = [&] {
        std::vector<int> at;
        for (const char* name :
             {"setupSoftJawStopsClear", "setupSoftJawReliefs", "setupGenerateSoftJaws"}) {
            at.push_back(dialog->findChild<QWidget*>(QString::fromLatin1(name))
                             ->mapTo(dialog, QPoint())
                             .y());
        }
        return at;
    };
    const std::vector<int> unselected = tops();
    for (std::size_t i = 0; i < found.size(); ++i) {
        const Row& r = found[i];
        auto* item = list()->topLevelItem(static_cast<int>(i));
        list()->setCurrentItem(item);
        settle();
        check(tops() == unselected, "the rows stay where they are, whatever is selected");
        view.fitAll();
        const auto middleOff = [&] {
            const bool edge = r.index > 0;
            const Vec3 at = cad::subShapeGeometry(*document->model(part), edge ? r.type : T::Face,
                                                  edge ? r.index : r.faces.front())
                                .point;
            const QPoint seen = test::OcctViewProbe(view).widgetPoint(
                document->project().findModel(part)->placement.toParent() * at);
            const QPoint off = seen - view.rect().center();
            return std::max(std::abs(off.x()) / static_cast<double>(view.width()),
                            std::abs(off.y()) / static_cast<double>(view.height()));
        };
        emit list() -> itemDoubleClicked(item, 0);
        settle();
        check(middleOff() < 0.25, "a double click brings its spot to the middle of the view");
        if (r.kind == Row::Kind::Corner && i == static_cast<std::size_t>(corner)) {
            WorkholdingSetupDialogProbe(*dialog).snapshot().save(
                QString::fromStdU16String((out / "relief_turned.png").u16string()));
        }
    }
    list()->setCurrentItem(nullptr);
    list()->clearSelection();
    settle();
    view.selectShapes({{part, T::Edge, found[corner].index}});
    emit view.selectionChanged({});
    settle();
    check(list()->topLevelItem(corner)->isSelected() && size() && isNear(size()->mm(), 3.0) &&
              into() && into()->count() == 3 && into()->currentIndex() == 0 && !solid(),
          "a click on the corner selects its row: Size and Into");
    save("relief_corner.png", *dialog);
    size()->setValue(size()->value() * 2.0);
    settle();
    check(soft().reliefs.size() == 1 && isNear(soft().reliefs[0].size, 6.0) &&
              soft().reliefs[0].index == found[corner].index && size() && isNear(size()->mm(), 6.0),
          "its own size");
    check(isNear(rows()[corner].size, 6.0) && list()->topLevelItem(corner)->isSelected(),
          "found again: the row is still selected");
    const std::vector<Row> before = rows();
    const std::vector<Row> after = WorkholdingSetupDialogProbe(*dialog).reliefsAfterEdit(
        before, [&] { size()->setValue(size()->value() * 1.5); });
    check(isNear(after[corner].size, 9.0), "rows found before an edit do not undo it");
    settle();
    check(isNear(rows()[corner].size, 9.0) && size() && isNear(size()->mm(), 9.0),
          "and they are found again");
    into()->setCurrentIndex(1);
    settle();
    check(soft().reliefs.size() == 1 && soft().reliefs[0].into &&
              soft().reliefs[0].into->index == found[corner].faces[0],
          "into one wall");
    typeIn(*size(), QStringLiteral("0.05"));
    (void)rows();
    settle();
    check(size() && size()->text().contains(QStringLiteral("0.05")),
          "what is being typed stays while the list is found");
    size()->setValue(size()->value());
    settle();
    (void)rows();
    check(WorkholdingSetupDialogProbe(*dialog).removeRelief(corner), "a corner has an x");
    settle();
    check(isNear(soft().reliefs[0].size, 0.0) && rows().size() == found.size() &&
              isNear(rows()[corner].size, 0.0) &&
              !WorkholdingSetupDialogProbe(*dialog).removeRelief(corner),
          "removed: it stays in the list at 0");
    list()->setCurrentItem(list()->topLevelItem(overhang));
    settle();
    check(solid() && solid()->isChecked() && !size() &&
              !WorkholdingSetupDialogProbe(*dialog).removeRelief(overhang),
          "the overhang has Keep solid, on at the stop");
    save("relief_overhang.png", *dialog);
    if (solid()) {
        solid()->setChecked(false);
        settle();
    }
    check(!soft().stops[0].keepSolid && solid() && !solid()->isChecked(), "off: the stop's too");
    auto* clear = dialog->findChild<QToolButton*>(QStringLiteral("setupSoftJawStopsClear"));
    clear->click();
    settle();
    check(!rows()[overhang].solid, "without the stop it is cleared");
    if (solid()) {
        solid()->setChecked(true);
        settle();
    }
    check(soft().stops.empty() && soft().solid.size() == 1 && soft().solid[0].index == wall &&
              rows()[overhang].solid,
          "solid without a stop");

    // A corner where the jaw has a point, and a wall, added.
    const cad::Model& shape = *dialog->edited().model(part);
    const auto at = [&](Row::Kind kind, T type, int index) -> std::optional<Row> {
        try {
            return doc::softJawReliefAt(dialog->edited(),
                                        *dialog->edited().project().findSetup(setupId), kind, type,
                                        index, Vec3::Zero());
        } catch (const Error&) {
            return std::nullopt;
        }
    };
    int point = 0;
    int plain = 0; // no corner
    for (int e = 1; e <= cad::subShapeCount(shape, T::Edge); ++e) {
        const auto row = at(Row::Kind::Corner, T::Edge, e);
        point = row && row->point && point == 0 ? e : point;
        plain = row || plain != 0 ? plain : e;
    }
    const auto add = [&](const char* name) {
        return dialog->findChild<QPushButton*>(QLatin1String(name));
    };
    const auto click = [&](T type, int index) {
        view.selectShapes({{part, type, index}});
        emit view.selectionChanged({});
        settle();
    };
    const auto field = [&](const char* name) {
        return dialog->findChild<LengthSpinBox*>(QLatin1String(name));
    };
    check(point > 0 && plain > 0 && add("setupSoftJawAddCorner") && add("setupSoftJawAddWall"),
          "Corner and Wall");
    add("setupSoftJawAddWall")->click();
    settle();
    check(add("setupSoftJawAddWall")->isChecked(), "Wall waits for a click");
    add("setupSoftJawAddCorner")->click();
    settle();
    check(add("setupSoftJawAddCorner")->isChecked() && !add("setupSoftJawAddWall")->isChecked(),
          "one at a time");
    click(T::Edge, plain);
    check(add("setupSoftJawAddCorner")->isChecked() && soft().reliefs.size() == 1 &&
              rows().size() == found.size(),
          "a click on no corner adds nothing");
    click(T::Edge, point);
    check(!add("setupSoftJawAddCorner")->isChecked() && soft().reliefs.size() == 2 &&
              soft().reliefs[1].index == point && isNear(soft().reliefs[1].size, 0.0) &&
              rows().size() == found.size() + 1 && size() && isNear(size()->mm(), 0.0) && !into(),
          "a point: Size alone, at 0");
    check(dialog->focusWidget() == size(), "to be typed at once");
    size()->setValue(size()->value() + size()->singleStep());
    settle();
    check(soft().reliefs[1].size > 0.0 && rows().back().point && rows().back().jaw,
          "it is in the jaws");
    add("setupSoftJawAddCorner")->click();
    settle();
    click(T::Edge, point);
    check(soft().reliefs.size() == 2 && rows().size() == found.size() + 1 && size() &&
              size()->mm() > 0.0,
          "picked again it is only selected");
    const int side = found[corner].faces[0];
    const double length = at(Row::Kind::Wall, T::Face, side)->length;
    add("setupSoftJawAddWall")->click();
    settle();
    click(T::Face, side);
    check(soft().walls.size() == 1 && soft().walls[0].index == side && !soft().walls[0].to &&
              rows().size() == found.size() + 2 && size() && isNear(size()->mm(), 0.0) &&
              field("setupSoftJawReliefFrom") &&
              isNear(field("setupSoftJawReliefFrom")->mm(), 0.0) &&
              std::abs(field("setupSoftJawReliefTo")->mm() - length) < 1e-3 && !into(),
          "a wall: Depth, From and To, all of it");
    size()->setValue(size()->value() + size()->singleStep());
    settle();
    field("setupSoftJawReliefTo")->setValue(0.75 * field("setupSoftJawReliefTo")->value());
    settle();
    check(soft().walls[0].depth > 0.0 && soft().walls[0].to &&
              std::abs(*soft().walls[0].to - 0.75 * length) < 0.01 && rows().back().jaw &&
              std::abs(field("setupSoftJawReliefTo")->mm() - 0.75 * length) < 0.01,
          "as deep and as long as typed");
    save("relief_wall.png", *dialog);
    dialog->findChild<QPushButton*>(QStringLiteral("setupGenerateSoftJaws"))->click();
    settle();
    check(WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty() &&
              rows().size() == found.size() + 2,
          "the jaws are cut with them");
    save("relief_added.png", *dialog);
    check(WorkholdingSetupDialogProbe(*dialog).removeRelief(static_cast<int>(rows().size()) - 1),
          "a wall has an x");
    settle();
    check(soft().walls.empty() && rows().size() == found.size() + 1, "off the list");
    check(WorkholdingSetupDialogProbe(*dialog).removeRelief(static_cast<int>(rows().size()) - 1),
          "so has an added corner");
    settle();
    check(soft().reliefs.size() == 1 && rows().size() == found.size(), "off the list as well");
    dialog->findChild<QPushButton*>(QStringLiteral("setupGenerateSoftJaws"))->click();
    settle();
    dialog->accept();
    settle();
    const doc::Setup& kept = *document->project().findSetup(setupId);
    check(kept.workholding->softJaws->reliefs.size() == 1 &&
              kept.workholding->softJaws->solid.size() == 1 &&
              !doc::softJawsOutOfDate(*document, kept),
          "OK keeps them, up to date");
    // A corner that is no longer on the part is picked again, on the list already or not: into the
    // same wall when that meets the new corner.
    const doc::SoftJaws asKept = *kept.workholding->softJaws;
    const Row& target = found[corner];
    int elsewhere = 0; // an upright face away from it
    for (int f = 1; f <= cad::subShapeCount(*document->model(part), T::Face); ++f) {
        elsewhere = std::ranges::find(target.faces, f) == target.faces.end() ? f : elsewhere;
    }
    for (const double relief : {3.0, 0.0}) {
        for (const int wallOf : {target.faces[1], elsewhere}) {
            const cad::Model& now = *document->model(part);
            const auto ref = [&](T type, int index) {
                return doc::ShapeRef{part, type, index, cad::signatureOf(now, type, index)};
            };
            doc::SoftJawRelief lost{ref(T::Edge, target.index), 4.0, ref(T::Face, wallOf)};
            lost.signature.centroid += Vec3(500, 500, 500);
            lost.index = cad::subShapeCount(now, T::Edge) + 1;
            ::ocam::test::edit(*document).modify("A corner that is gone", [&](doc::Project& p) {
                doc::SoftJaws& set = *p.findSetup(setupId)->workholding->softJaws;
                set.relief = relief;
                set.reliefs = {lost};
                set.walls.clear();
                set.solid.clear();
            });
            settle();
            dialog = main.setUpWorkholding(setupId);
            settle();
            const std::vector<Row> with = rows();
            const auto gone = std::ranges::find(with, true, &Row::missing);
            check(gone != with.end(), "a corner that is gone is listed");
            if (gone != with.end()) {
                list()->setCurrentItem(list()->topLevelItem(static_cast<int>(gone - with.begin())));
                settle();
                dialog->findChild<QPushButton*>(QStringLiteral("setupSoftJawAddCorner"))->click();
                settle();
                OcctView& shown = WorkholdingSetupDialogProbe(*dialog).preview();
                shown.selectShapes({{part, T::Edge, target.index}});
                emit shown.selectionChanged({});
                settle();
                const int meets = wallOf == elsewhere ? 0 : wallOf;
                const auto& set = soft().reliefs;
                check(set.size() == 1 && set[0].index == target.index && isNear(set[0].size, 4.0) &&
                          (set[0].into ? set[0].into->index : 0) == meets,
                      "picked again: its size, and its wall when that is there");
                check(std::ranges::count(rows(), true, &Row::missing) == 0 && size() &&
                          isNear(size()->mm(), 4.0) && into() &&
                          into()->currentData().toInt() == meets,
                      "and the window shows them");
            }
            dialog->reject();
            settle();
        }
    }
    ::ocam::test::edit(*document).modify("As before", [&](doc::Project& p) {
        *p.findSetup(setupId)->workholding->softJaws = asKept;
    });
    settle();
    // Closed while they are being found.
    dialog = main.setUpWorkholding(setupId);
    dialog->reject();
    settle();
    return failed;
}

/// A stop behind an overhang of the part: the window asks to keep the jaw solid there.
int checkKeepSolid(MainWindow& window, const document::WorkholdingPackage& vise,
                   const std::map<std::string, cad::Model>& bodies,
                   const std::filesystem::path& out) {
    namespace doc = document;
    using T = cad::SubShapeType;
    int failed = 0;
    const auto check = [&](bool ok, const char* what) {
        std::printf("%s: keep solid: %s\n", ok ? "ok" : "FAILED", what);
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto save = [&](const QImage& image, const char* name) {
        check(image.save(QString::fromStdU16String((out / name).u16string())), name);
    };
    MainWindowProbe main(window);
    auto* document = const_cast<doc::Document*>(main.document());
    const Uuid part = ::ocam::test::edit(*document).addImportedModel(
        ::ocam::test::imported("Notched lever", ::ocam::test::softJawNotchedLever(1.0)));
    const Uuid setupId = ::ocam::test::edit(*document).addSetup(part);
    document->useWorkholding(vise, bodies, setupId);
    const cad::Model& lever = *document->model(part);
    int wall = 0; // the notch's short one
    for (int f = 1; f <= cad::subShapeCount(lever, T::Face); ++f) {
        const auto g = cad::subShapeGeometry(lever, T::Face, f);
        wall = g.kind == cad::SubShapeGeometry::Kind::Plane &&
                       g.direction.dot(Vec3(-4.7, -3.0, 0).normalized()) > 0.9999
                   ? f
                   : wall;
    }
    check(wall > 0, "the lever has the notch");
    ::ocam::test::edit(*document).modify("Vise", [&](doc::Project& p) {
        doc::Setup& s = *p.findSetup(setupId);
        s.name = "Notched lever in soft jaws";
        s.workholding->rotation = 270; // the notch in the fixed jaw
        s.workholding->softJaws->clearance = 0.05;
        doc::SoftJawStop stop;
        stop.modelId = part;
        stop.index = wall;
        stop.signature = cad::signatureOf(lever, T::Face, wall);
        s.workholding->softJaws->stops = {stop};
    });
    settle();
    WorkholdingSetupDialog* dialog = main.setUpWorkholding(setupId);
    settle();
    const auto soft = [&]() -> const doc::SoftJaws& {
        return *dialog->edited().project().findSetup(setupId)->workholding->softJaws;
    };
    int asked = 0;
    bool lit = false;
    bool keep = false;
    QString said;
    QTimer answer;
    QObject::connect(&answer, &QTimer::timeout, &window, [&] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) {
            return;
        }
        ++asked;
        said = box->text();
        lit = WorkholdingSetupDialogProbe(*dialog).refusedStop() == wall;
        if (asked == 1) {
            WorkholdingSetupDialogProbe(*dialog).preview().lookFrom({-1.0, -0.8, 1.2},
                                                                    Vec3::UnitZ());
            save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "solid_asked.png");
            save(box->grab().toImage(), "solid_question.png");
        }
        for (QAbstractButton* b : box->buttons()) {
            if ((box->buttonRole(b) == QMessageBox::AcceptRole) == keep) {
                b->click();
                return;
            }
        }
    });
    const auto generate = [&] {
        answer.start(100);
        dialog->findChild<QPushButton*>(QStringLiteral("setupGenerateSoftJaws"))->click();
        answer.stop();
        settle();
    };
    const doc::Project before = dialog->edited().project();
    generate();
    check(asked == 1 && lit && said.contains(QStringLiteral("Face %1").arg(wall)),
          "it asks, with the face shown");
    check(dialog->edited().project() == before, "Cancel changes nothing");
    keep = true;
    generate();
    check(asked == 2 && soft().model && soft().stops.size() == 1 && soft().stops[0].keepSolid &&
              WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(),
          "Keep solid: the jaws are cut");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "solid.png");
    generate();
    check(asked == 2, "generated again: not asked again");
    dialog->accept();
    settle();
    const doc::Setup& kept = *document->project().findSetup(setupId);
    check(kept.workholding->softJaws->stops[0].keepSolid &&
              !doc::softJawsOutOfDate(*document, kept),
          "OK keeps it, up to date");
    document->save(out / "solid.ocam");
    return failed + checkReliefs(window, setupId, wall, out);
}

} // namespace

int checkSoftJaws(MainWindow& window, const std::filesystem::path& out) {
    namespace doc = document;
    int failed = 0;
    const auto check = [&](bool ok, const char* what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const auto save = [&](const QImage& image, const char* name) {
        check(image.save(QString::fromStdU16String((out / name).u16string())), name);
    };
    std::filesystem::create_directories(out);
    CancelToken cancel;
    NullProgress progress;
    const doc::WorkholdingPackage vise = ::ocam::test::softJawVise(::ocam::test::JawsAre::InBodies);
    const auto bodies = doc::importWorkholdingBodies(vise, cancel, progress);

    // The library's tick, on the same vise's parts.
    {
        std::vector<doc::SolidPart> parts;
        for (const doc::WorkholdingPart& p : vise.workholding.parts) {
            parts.push_back({p.name, bodies.at(p.sha256), p.colour});
        }
        WorkholdingLibraryDialog library;
        library.resize(1500, 1000);
        library.show();
        WorkholdingLibraryDialogProbe probe(library);
        probe.newFromParts("Vise with soft jaws", parts);
        probe.setType(doc::FixtureType::Vise);
        settle();
        auto* tick = library.findChild<QCheckBox*>(QStringLiteral("workholdingSoftJaws"));
        check(tick && !tick->isChecked() && !library.editedPackage().workholding.softJaws,
              "Soft jaws is off by default");
        if (!tick) {
            return 17;
        }
        tick->setChecked(true);
        settle();
        check(library.editedPackage().workholding.softJaws, "ticked: the vise has soft jaws");
        save(probe.snapshot(), "library.png");
        auto* clearance =
            library.findChild<QDoubleSpinBox*>(QStringLiteral("workholdingSoftJawClearance"));
        auto* relief =
            library.findChild<QDoubleSpinBox*>(QStringLiteral("workholdingSoftJawRelief"));
        auto* gap = library.findChild<QDoubleSpinBox*>(QStringLiteral("workholdingSoftJawGap"));
        check(gap && clearance && relief && gap->isVisible() && mmOf(clearance) == 0.0 &&
                  mmOf(relief) == 0.0 && !library.editedPackage().workholding.softJawGap,
              "what they start with is OxCAM's own until it is typed");
        if (gap && clearance && relief) {
            setMm(clearance, 0.05);
            setMm(relief, 6.0);
            settle();
            const doc::WorkholdingTemplate typed = library.editedPackage().workholding;
            check(std::abs(typed.softJawClearance - 0.05) < 1e-9 &&
                      std::abs(typed.softJawRelief - 6.0) < 1e-9 && !typed.softJawGap,
                  "a typed clearance and relief are the vise's, and no gap");
            const double shown = mmOf(gap);
            gap->setFocus();
            QFocusEvent leave(QEvent::FocusOut, Qt::TabFocusReason);
            QApplication::sendEvent(gap, &leave);
            settle();
            check(!library.editedPackage().workholding.softJawGap,
                  "passing through Gap does not make it the vise's");
            auto* line = gap->findChild<QLineEdit*>();
            const QString text = line->text();
            line->selectAll();
            for (const QChar c : text) {
                QKeyEvent key(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
                QApplication::sendEvent(line, &key);
            }
            QFocusEvent done(QEvent::FocusOut, Qt::TabFocusReason);
            QApplication::sendEvent(gap, &done);
            settle();
            const auto same = library.editedPackage().workholding.softJawGap;
            check(same && std::abs(*same - shown) < 1e-9, "the gap typed as shown is the vise's");
            setMm(gap, 5.0);
            settle();
            const auto own = library.editedPackage().workholding.softJawGap;
            check(own && std::abs(*own - 5.0) < 1e-9, "a typed gap is the vise's");
            tick->setChecked(false);
            settle();
            check(!gap->isVisible() && library.editedPackage().workholding.softJawClearance == 0.0,
                  "without soft jaws the vise has none of them");
        }
        probe.setType(doc::FixtureType::Seat);
        settle();
        check(!library.editedPackage().workholding.softJaws, "a plate has none");
        probe.discard();
    }

    // The part, and a setup that holds it in the vise.
    MainWindowProbe main(window);
    auto* document = const_cast<doc::Document*>(main.document());
    ::ocam::test::edit(*document).modify("Empty", [&](doc::Project& p) {
        p.setups.clear();
        p.models.clear();
        p.name = "Soft jaws";
    });
    const Uuid part = ::ocam::test::edit(*document).addImportedModel(
        ::ocam::test::imported("Lever", ::ocam::test::softJawLever()));
    const Uuid setupId = ::ocam::test::edit(*document).addSetup(part);
    document->useWorkholding(vise, bodies, setupId);
    ::ocam::test::edit(*document).modify("Vise", [&](doc::Project& p) {
        p.findSetup(setupId)->name = "Lever in soft jaws";
        p.findSetup(setupId)->workholding->rotation = 90;
    });
    settle();
    document->save(out / "before.ocam");

    WorkholdingSetupDialog* dialog = main.setUpWorkholding(setupId);
    settle();
    if (!dialog) {
        std::printf("no workholding dialog\n");
        return 2;
    }
    const auto field = [&](const char* name) {
        return dialog->findChild<LengthSpinBox*>(QString::fromLatin1(name));
    };
    const auto press = [&] {
        auto* button = dialog->findChild<QPushButton*>(QStringLiteral("setupGenerateSoftJaws"));
        if (button) {
            button->click();
        }
        settle();
        return button != nullptr;
    };
    const auto stops = [&] {
        return dialog->findChild<QPushButton*>(QStringLiteral("setupSoftJawStops"));
    };
    const auto pressPick = [&] {
        if (stops()) {
            stops()->click();
        }
        settle();
        return stops() && stops()->isChecked();
    };
    // How many finished jaws the window's view draws, and whether all the rest of the vise is.
    const auto drawn = [&] {
        const doc::Document& edited = dialog->edited();
        test::OcctViewProbe view(WorkholdingSetupDialogProbe(*dialog).preview());
        int finished = 0;
        bool rest = true;
        const auto pose =
            doc::shownWorkholdingPose(edited, *edited.project().findSetup(dialog->setupId()));
        for (const doc::PosedPart& p : pose->parts) {
            if (p.jawSide != 0) {
                finished += view.drawsModel(p.id) ? 1 : 0;
            } else if (p.shown) {
                rest = rest && view.drawsModel(p.id);
            }
        }
        return std::pair(finished, rest);
    };
    const std::pair whole(2, true);
    // Without the part, the finished jaws are drawn apart from the vise, each with its pocket's
    // floor (#616).
    const auto jawsDrawnApart = [&](bool apart) {
        const doc::Document& edited = dialog->edited();
        test::OcctViewProbe view(WorkholdingSetupDialogProbe(*dialog).preview());
        const auto pose =
            doc::shownWorkholdingPose(edited, *edited.project().findSetup(dialog->setupId()));
        return std::all_of(pose->parts.begin(), pose->parts.end(), [&](const doc::PosedPart& p) {
            return view.jawFloors(p.id) == (apart && p.jawSide != 0 ? 1 : -1);
        });
    };
    check(field("setupSoftJawGap") && field("setupSoftJawClearance") &&
              field("setupSoftJawRelief") && field("setupSoftJawClearance")->mm() == 0.0 &&
              field("setupSoftJawRelief")->mm() == 0.0,
          "Gap, Clearance and Corner relief, the last two at 0");
    check(dialog->findChild<QComboBox*>(QStringLiteral("setupJawPosition")) != nullptr,
          "Jaw position until the jaws are generated");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "before.png");
    if (field("setupSoftJawRelief")) {
        field("setupSoftJawRelief")->setValue(6.0);
        settle();
    }
    check(pressPick() && !drawn().second, "Pick: the jaws are out of the way of the part");
    check(press(), "Generate soft jaws is pressed");
    check(stops() && !stops()->isChecked() && drawn() == whole,
          "generated while picking: Pick is off and both jaws are shown");
    check(!dialog->findChild<QComboBox*>(QStringLiteral("setupJawPosition")),
          "no Jaw position with generated jaws");
    check(WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(), "nothing is said");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "setup.png");
    check(document->project().models.size() == 1, "the project has them only with OK");
    dialog->accept();
    settle();

    const auto setup = [&]() -> const doc::Setup& {
        return *document->project().findSetup(setupId);
    };
    check(document->project().models.size() == 3 && document->project().setups.size() == 2 &&
              document->project().setups.back().id == setupId,
          "OK adds the jaws, their blanks and a setup before this one");
    if (!setup().workholding->softJaws->model ||
        !document->project().findModel(*setup().workholding->softJaws->model)) {
        check(false, "the setup has the project's own jaws");
        return 17;
    }
    const Uuid jaws = *setup().workholding->softJaws->model;
    check(!doc::softJawsOutOfDate(*document, setup()), "they are up to date");
    const Uuid cuts = document->project().setups.front().id;
    main.selectModel(jaws);
    settle();
    save(main.propertyPanel()->grab().toImage(), "page.png");
    document->undo();
    check(document->project().models.size() == 1 && document->project().setups.size() == 1,
          "one undo takes it all back");
    document->redo();
    settle();
    dialog = main.setUpWorkholding(cuts);
    settle();
    if (!dialog) {
        check(false, "the workholding window opens for the setup that cuts them");
        return 17;
    }
    check(!field("setupSoftJawGap") && !field("setupGripDepth"),
          "the setup that cuts them has no fields for the vise");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "jaws.png");
    dialog->reject();
    settle();
    // The jaws' pocket as a user would mill it, for the saved project.
    ::ocam::test::edit(*document).modify("Pocket", [&](doc::Project& p) {
        using T = cad::SubShapeType;
        const cad::Model& m = *document->model(jaws);
        doc::Operation op;
        op.type = "pocket2d";
        op.name = "Soft jaw pocket";
        for (const tooling::Tool& t : p.tools.tools) {
            if (t.type == tooling::ToolType::FlatEndMill) {
                op.toolId = t.id;
                op.presetId = t.presets.front().id;
            }
        }
        for (int f = 1; f <= cad::subShapeCount(m, T::Face); ++f) {
            const auto g = cad::subShapeGeometry(m, T::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.z() > 0.999 &&
                std::abs(g.point.z() + 6.0) < 1e-6) {
                doc::ShapeRef ref;
                ref.modelId = jaws;
                ref.index = f;
                ref.signature = cad::signatureOf(m, T::Face, f);
                op.geometry.push_back(ref);
            }
        }
        check(op.geometry.size() == 2 && op.toolId, "each jaw has a floor 6 mm down");
        // The pocket leaves a wedge where its walls meet the gap: a contour takes them off.
        doc::Operation walls = op;
        walls.id = Uuid::generate();
        walls.type = "contour2d";
        walls.name = "Soft jaw walls";
        walls.heights = doc::defaultHeights(walls);
        walls.geometry.clear();
        for (int e = 1; e <= cad::subShapeCount(m, T::Edge); ++e) {
            const auto [low, high] = cad::subShapeExtent(m, T::Edge, e, Vec3::UnitZ());
            const auto [left, right] = cad::subShapeExtent(m, T::Edge, e, Vec3::UnitX());
            const bool atGap = right - left < 1e-6 && std::abs(left) < 1.6;
            if (std::abs(low + 6.0) > 1e-6 || std::abs(high + 6.0) > 1e-6 || atGap) {
                continue;
            }
            doc::ShapeRef ref;
            ref.modelId = jaws;
            ref.type = T::Edge;
            ref.index = e;
            ref.signature = cad::signatureOf(m, T::Edge, e);
            ref.contour = left + right < 0.0 ? 1 : 2;
            ref.extendStart = ref.extendEnd = 1.5;
            walls.geometry.push_back(ref);
        }
        p.findSetup(cuts)->operations.push_back(op);
        p.findSetup(cuts)->operations.push_back(walls);
    });
    try {
        document->save(out / "soft_jaws.ocam");
    } catch (const Error& e) {
        check(false, e.what());
    }

    // A deeper grip: said in the window, generated again, and kept with OK.
    dialog = main.setUpWorkholding(setupId);
    settle();
    if (!dialog || !field("setupGripDepth")) {
        check(false, "the grip depth is still typed");
        return 17;
    }
    field("setupGripDepth")->setValue(field("setupGripDepth")->value() * 1.25);
    settle();
    check(
        WorkholdingSetupDialogProbe(*dialog).problemText().contains(QStringLiteral("out of date")),
        "a deeper grip: they are out of date");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "outofdate.png");
    check(press() && WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(),
          "generated again: up to date");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "again.png");
    dialog->accept();
    settle();
    check(setup().workholding->softJaws->model == jaws && document->project().models.size() == 3 &&
              document->project().setups.size() == 2 &&
              !doc::softJawsOutOfDate(*document, setup()) &&
              std::abs(setup().workholding->gripDepth.value_or(0.0) - 7.5) < 0.01,
          "the same models and setup, cut to the deeper grip");
    const doc::Operation& pocket = document->project().findSetup(cuts)->operations.front();
    const cad::Model* deeper = document->model(jaws);
    check(pocket.geometry.size() == 2 && deeper &&
              std::all_of(pocket.geometry.begin(), pocket.geometry.end(),
                          [&](const doc::ShapeRef& r) {
                              return std::abs(
                                         cad::subShapeGeometry(*deeper, r.type, r.index).point.z() +
                                         7.5) < 1e-6;
                          }),
          "the pocket has the deeper floors");
    failed += checkJawsInView(main, setupId, cuts, "no clearance");
    ::ocam::test::edit(*document).modify("Clearance", [&](doc::Project& p) {
        p.findSetup(setupId)->workholding->softJaws->clearance = 0.5;
    });
    (void)::ocam::test::edit(*document).generateSoftJaws(setupId);
    settle();
    failed += checkJawsInView(main, setupId, cuts, "0.5 mm clearance");

    check(saysFailureAlone(window, true), "a refusal after the progress window is up is alone");
    check(saysFailureAlone(window, false), "and one before it stays alone");

    // Its size, and what its view shows, are as they were left (#593).
    for (const char* key : {"workholdingSetupGeometry", "workholdingSetupStock",
                            "workholdingSetupPart", "workholdingSetupHolding"}) {
        QSettings().remove(QString::fromLatin1(key)); // of an earlier run
    }
    dialog = main.setUpWorkholding(setupId);
    settle();
    const auto tick = [&](const char* name) {
        return dialog->findChild<QCheckBox*>(QString::fromLatin1(name));
    };
    const auto viewShows = [&](bool stock, bool model) {
        test::OcctViewProbe view(WorkholdingSetupDialogProbe(*dialog).preview());
        return tick("workholdingSetupStock")->isChecked() == stock &&
               tick("workholdingSetupPart")->isChecked() == model &&
               view.drawsStockOverlay() == stock && view.drawsModel(part) == model;
    };
    const auto noneDrawn = [&] {
        const doc::Document& edited = dialog->edited();
        test::OcctViewProbe view(WorkholdingSetupDialogProbe(*dialog).preview());
        const auto pose =
            doc::shownWorkholdingPose(edited, *edited.project().findSetup(dialog->setupId()));
        return std::ranges::none_of(pose->parts,
                                    [&](const doc::PosedPart& p) { return view.drawsModel(p.id); });
    };
    check(tick("workholdingSetupStock") && tick("workholdingSetupPart") && viewShows(true, true),
          "the stock and the part are shown at first");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "shown.png");
    const QSize wide = dialog->size() + QSize(60, 40);
    dialog->resize(wide);
    tick("workholdingSetupStock")->click();
    settle();
    check(viewShows(false, true) && drawn() == whole, "without the stock");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "no_stock.png");
    tick("workholdingSetupPart")->click();
    settle();
    check(viewShows(false, false) && drawn() == whole, "without the part");
    check(jawsDrawnApart(true), "the jaws and their floors are drawn apart from the vise");
    check(tick("workholdingSetupHolding")->isChecked(), "the workholding is shown at first");
    tick("workholdingSetupHolding")->click();
    settle();
    check(viewShows(false, false) && noneDrawn(), "without the workholding");
    dialog->reject();
    dialog = main.setUpWorkholding(setupId);
    settle();
    check(!tick("workholdingSetupHolding")->isChecked() && noneDrawn(),
          "opened again: still without it");
    tick("workholdingSetupHolding")->click();
    settle();
    check(drawn() == whole && jawsDrawnApart(true), "and back");
    dialog->reject();
    dialog = main.setUpWorkholding(setupId);
    settle();
    check(dialog->size() == wide && viewShows(false, false), "opened again: as it was left");
    pressPick();
    check(viewShows(false, true), "Pick shows the part");
    pressPick();
    check(drawn() == whole && jawsDrawnApart(false),
          "with the part the jaws are drawn as the rest of the vise");
    tick("workholdingSetupStock")->click();
    dialog->showMaximized();
    settle();
    dialog->reject();
    dialog = main.setUpWorkholding(setupId);
    settle();
    check(dialog->isMaximized() && viewShows(true, true), "maximized too");
    dialog->showNormal();
    dialog->reject();
    settle();

    // A stop picked in the window's view, and a flat moving jaw.
    dialog = main.setUpWorkholding(setupId);
    settle();
    auto* moving = dialog->findChild<QComboBox*>(QStringLiteral("setupSoftJawMoving"));
    check(stops() && !stops()->isChecked() && moving && moving->count() == 2 &&
              moving->currentIndex() == 0,
          "no stops, and the moving jaw has the part's shape");
    if (!stops() || !moving) {
        return 17;
    }
    moving->setCurrentIndex(1);
    settle();
    const cad::Model& lever = *document->model(part);
    using T = cad::SubShapeType;
    int end = 0;
    for (int f = 1; f <= cad::subShapeCount(lever, T::Face); ++f) {
        const auto g = cad::subShapeGeometry(lever, T::Face, f);
        // The small boss's outside.
        end = g.kind == cad::SubShapeGeometry::Kind::Cylinder && std::abs(g.radius - 11.0) < 1e-6
                  ? f
                  : end;
    }
    OcctView& preview = WorkholdingSetupDialogProbe(*dialog).preview();
    const auto click = [&](int face) {
        preview.selectShapes({{part, T::Face, face}});
        emit preview.selectionChanged({});
        settle();
    };
    click(end);
    check(!dialog->findChild<QToolButton*>(QStringLiteral("setupSoftJawStopsClear"))
               ->isVisibleTo(dialog),
          "a click does nothing until Pick is pressed");
    stops()->click();
    settle();
    click(end);
    check(stops()->isChecked() && stops()->text() == QStringLiteral("Face %1").arg(end),
          "the clicked face is a stop");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "stops.png");
    click(end);
    check(stops()->text() == QStringLiteral("Pick"), "clicked again it is not");
    // One that is refused is shown on the part, to pick another.
    int top = 0;
    for (int f = 1; f <= cad::subShapeCount(lever, T::Face) && top == 0; ++f) {
        const auto g = cad::subShapeGeometry(lever, T::Face, f);
        top = g.kind == cad::SubShapeGeometry::Kind::Plane && g.direction.z() > 0.99 ? f : 0;
    }
    click(top);
    stops()->click();
    settle();
    QString refusal;
    QTimer closer;
    QObject::connect(&closer, &QTimer::timeout, &window, [&refusal] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            refusal = box->text();
            box->accept();
        }
    });
    closer.start(100);
    dialog->findChild<QPushButton*>(QStringLiteral("setupGenerateSoftJaws"))->click();
    closer.stop();
    settle();
    check(refusal.contains(QStringLiteral("not upright")) && stops()->isChecked() &&
              WorkholdingSetupDialogProbe(*dialog).refusedStop() == top,
          "the refused stop is shown on the part");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "refused.png");
    click(top);
    check(!WorkholdingSetupDialogProbe(*dialog).refusedStop(), "until the stops change");
    click(end);
    stops()->click();
    settle();
    check(!stops()->isChecked() && WorkholdingSetupDialogProbe(*dialog).problemText().contains(
                                       QStringLiteral("out of date")),
          "the jaws are out of date");
    check(press() && WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(),
          "generated with a stop and a flat moving jaw");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "flat.png");
    // The flat jaw has no more of the edges the contour was picked on: that is said.
    bool said = false;
    QTimer::singleShot(500, &window, [&said] {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            said = true;
            box->accept();
        }
    });
    dialog->accept();
    check(said, "OK says that faces picked on the jaws are gone");
    settle();
    const auto& kept = *setup().workholding->softJaws;
    check(kept.flat && kept.stops.size() == 1 && kept.stops[0].index == end &&
              !doc::softJawsOutOfDate(*document, setup()),
          "OK keeps both, up to date");
    ::ocam::test::edit(*document).modify("Clear", [&](doc::Project& p) {
        p.findSetup(setupId)->workholding->softJaws->stops.clear();
        p.findSetup(setupId)->workholding->softJaws->flat = false;
    });
    (void)::ocam::test::edit(*document).generateSoftJaws(setupId);
    settle();
    // A value is typed, then something else in the form is clicked once.
    const doc::Project untyped = document->project();
    const auto edited = [&]() -> const doc::SoftJaws& {
        return *dialog->edited().project().findSetup(setupId)->workholding->softJaws;
    };
    const auto isNear = [](double a, double b) {
        return std::abs(a - b) < 1e-6;
    };
    const auto inMm = [&](const char* name, double typed) {
        // As the field shows it, in the user's unit.
        auto* box = field(name);
        const double now = box->value();
        return now == 0.0 ? typed : typed * box->mm() / now;
    };
    dialog = main.setUpWorkholding(setupId);
    settle();
    const double typed = inMm("setupSoftJawGap", 0.02);
    typeIn(*field("setupSoftJawClearance"), QStringLiteral("0.02"));
    const bool generate =
        clickFrom(*field("setupSoftJawClearance"),
                  dialog->findChild<QPushButton*>(QStringLiteral("setupGenerateSoftJaws")));
    check(generate && isNear(edited().clearance, typed) &&
              isNear(dialog->edited().project().findModel(*edited().model)->softJaws->clearance,
                     typed) &&
              WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(),
          "clearance typed, Generate clicked once: the jaws are cut with it");
    typeIn(*field("setupSoftJawClearance"), QStringLiteral("0.03"));
    check(clickFrom(*field("setupSoftJawClearance"), stops()) && stops()->isChecked() &&
              isNear(edited().clearance, 1.5 * typed),
          "typed, Pick clicked once: picking");
    WorkholdingSetupDialogProbe(*dialog).preview().selectShapes({{part, T::Face, end}});
    emit WorkholdingSetupDialogProbe(*dialog).preview().selectionChanged({});
    settle();
    check(edited().stops.size() == 1, "a stop is picked");
    typeIn(*field("setupSoftJawClearance"), QStringLiteral("0.02"));
    check(clickFrom(*field("setupSoftJawClearance"),
                    dialog->findChild<QToolButton*>(QStringLiteral("setupSoftJawStopsClear"))) &&
              edited().stops.empty() && isNear(edited().clearance, typed),
          "typed, the stops' x clicked once: they are gone");
    typeIn(*field("setupSoftJawClearance"), QStringLiteral("0.03"));
    QPointer<QComboBox> list = dialog->findChild<QComboBox*>(QStringLiteral("setupSoftJawMoving"));
    const bool opened = clickFrom(*field("setupSoftJawClearance"), list);
    check(opened && list && QApplication::activePopupWidget(),
          "typed, Moving jaw clicked once: its list is open");
    if (list) {
        list->hidePopup();
        list->setCurrentIndex(1);
    }
    settle();
    check(edited().flat && isNear(edited().clearance, 1.5 * typed) && !list,
          "and its choice is taken");
    typeIn(*field("setupSoftJawClearance"), QStringLiteral("0.02"));
    field("setupSoftJawRelief")->setFocus(Qt::MouseFocusReason);
    clickFrom(*field("setupSoftJawClearance"), field("setupSoftJawRelief"));
    check(isNear(edited().clearance, typed) && dialog->focusWidget() == field("setupSoftJawRelief"),
          "typed, another field clicked once: the keyboard is in it");
    const auto key = [&](const char* name, int code) {
        QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier);
        QApplication::sendEvent(field(name), &down);
    };
    typeIn(*field("setupSoftJawClearance"), QStringLiteral("0.03"));
    key("setupSoftJawClearance", Qt::Key_Return);
    settle();
    check(dialog->isVisible() && isNear(edited().clearance, 1.5 * typed) &&
              dialog->focusWidget() == field("setupSoftJawClearance"),
          "typed, Enter: taken, and the window stays open");
    typeIn(*field("setupSoftJawClearance"), QStringLiteral("0.02"));
    QPointer<LengthSpinBox> left = field("setupSoftJawClearance");
    key("setupSoftJawClearance", Qt::Key_Tab);
    if (left) {
        QFocusEvent leave(QEvent::FocusOut, Qt::TabFocusReason);
        QApplication::sendEvent(left, &leave);
    }
    settle();
    check(isNear(edited().clearance, typed) && dialog->focusWidget() == field("setupSoftJawRelief"),
          "typed, Tab: taken, and the next field has the keyboard");
    dialog->reject();
    settle();
    check(document->project() == untyped, "Cancel: the project is as before");
    // Picking lasts while faces are picked, and ends with any other change.
    const doc::Project generated = document->project();
    ::ocam::test::edit(*document).modify("Another vise", [&](doc::Project& p) {
        doc::WorkholdingTemplate other =
            *p.findWorkholding(p.findSetup(setupId)->workholding->templateId);
        other.id = Uuid::generate();
        other.name = "Other vise";
        p.workholdings.push_back(other);
    });
    dialog = main.setUpWorkholding(setupId);
    settle();
    check(!stops()->isChecked() && drawn() == whole, "opened: the jaws are shown");
    pressPick();
    check(WorkholdingSetupDialogProbe(*dialog).chooseHolding(QStringLiteral("Other vise")),
          "another vise is chosen");
    settle();
    check(stops() && !stops()->isChecked() && drawn().second, "with it the jaws are shown");
    dialog->reject();
    dialog = main.setUpWorkholding(setupId);
    settle();
    const auto clickFace = [&](int face) {
        OcctView& view = WorkholdingSetupDialogProbe(*dialog).preview();
        view.selectShapes({{part, T::Face, face}});
        emit view.selectionChanged({});
        settle();
    };
    pressPick();
    clickFace(end);
    clickFace(top);
    check(stops()->isChecked() &&
              stops()->text() == QStringLiteral("Face %1, Face %2").arg(end).arg(top) &&
              drawn().first == 0,
          "two faces are picked one after the other");
    dialog->findChild<QToolButton*>(QStringLiteral("setupSoftJawStopsClear"))->click();
    settle();
    check(stops()->isChecked() && stops()->text() == QStringLiteral("Pick"),
          "cleared: still picking");
    for (const char* name :
         {"setupSoftJawGap", "setupSoftJawClearance", "setupSoftJawRelief", "setupGripDepth"}) {
        const bool on = stops()->isChecked() || pressPick();
        field(name)->setValue(field(name)->value() + 0.5);
        settle();
        check(on && !stops()->isChecked() && drawn() == whole,
              (std::string(name) + " changed: the jaws are shown").c_str());
    }
    pressPick();
    dialog->findChild<QComboBox*>(QStringLiteral("setupSoftJawMoving"))->setCurrentIndex(1);
    settle();
    check(!stops()->isChecked() && drawn() == whole, "Moving jaw changed: the jaws are shown");
    dialog->reject();
    settle();
    document->undo();
    settle();
    check(document->project() == generated, "Cancel keeps the project as it was");
    // A model's page: where the model is placed, as every model there.
    view::ProjectSceneOptions page;
    page.setup = setupId;
    page.allModels = true;
    const view::ProjectScene scene = view::projectScene(*document, page);
    const Transform3 cut = document->project().findModel(jaws)->placement.toParent();
    check(std::count_if(scene.models.begin(), scene.models.end(),
                        [&](const view::SceneModel& m) {
                            return m.id == jaws && m.selectable && m.placement.isApprox(cut);
                        }) == 1 &&
              std::none_of(scene.models.begin(), scene.models.end(),
                           [](const view::SceneModel& m) { return m.of.has_value(); }),
          "a model's page has the jaws once, where they were cut");
    failed += checkKeepSolid(window, vise, bodies, out);
    std::printf("soft jaws test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 17;
}

} // namespace ocam::gui
