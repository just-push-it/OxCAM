// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ParallelsCheck.hpp"

#include "DocumentProbe.hpp"
#include "MainWindow.hpp"
#include "Units.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "WorkholdingSetupDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <QApplication>
#include <QComboBox>
#include <QImage>
#include <QLineEdit>
#include <algorithm>
#include <cmath>
#include <cstdio>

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

/// Types in a field, as from the keyboard.
void type(QWidget* field, const QString& text) {
    auto* edit = qobject_cast<QLineEdit*>(field);
    auto* spin = qobject_cast<UnitSpinBox*>(field);
    if (spin) {
        edit = spin->findChild<QLineEdit*>();
    }
    if (!edit) {
        return;
    }
    edit->setText(text);
    emit edit->textEdited(text);
    if (spin) {
        spin->interpretText();
    }
    settle();
}

} // namespace

int checkParallels(MainWindow& window, const std::filesystem::path& vise,
                   const std::filesystem::path& out) {
    namespace doc = document;
    using T = cad::SubShapeType;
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
    auto* changing = const_cast<doc::Document*>(MainWindowProbe(window).document());
    const Uuid setupId = changing->project().setups.front().id;
    const doc::WorkholdingPackage before = doc::loadWorkholdingFile(vise);
    changing->useWorkholding(before, doc::importWorkholdingBodies(before, cancel, progress),
                             setupId);
    ::ocam::test::edit(*changing).modify("Vise", [&](doc::Project& p) {
        p.displayUnit = LengthUnit::Inch;
        p.findSetup(setupId)->workholding->rotation = 90;
        p.findSetup(setupId)->workholding->gripDepth = 6.35;
    });
    settle();

    // The vise in the library: off until an increment is set, then not saved without the rest.
    std::vector<doc::SolidPart> parts;
    const auto models = doc::importWorkholdingBodies(before, cancel, progress);
    for (const doc::WorkholdingPart& p : before.workholding.parts) {
        parts.push_back({p.name, models.at(p.sha256), p.colour});
    }
    doc::WorkholdingPackage edited;
    {
        WorkholdingLibraryDialog library;
        library.resize(1500, 1000);
        library.show();
        WorkholdingLibraryDialogProbe probe(library);
        probe.newFromParts("Vise 4 in", parts);
        probe.setType(doc::FixtureType::Vise);
        settle();
        const auto pick = [&](const char* label, const char* part, const Vec3& normal,
                              double height) {
            const cad::Model* m = nullptr;
            for (std::size_t i = 0; i < parts.size(); ++i) {
                m = parts[i].name == part ? &parts[i].model : m;
            }
            for (int f = 1; m && f <= cad::subShapeCount(*m, T::Face); ++f) {
                const auto g = cad::subShapeGeometry(*m, T::Face, f);
                if (g.kind == cad::SubShapeGeometry::Kind::Plane &&
                    g.direction.isApprox(normal, 1e-6) &&
                    (std::isnan(height) || std::abs(g.point.z() - height) < 1e-6)) {
                    return probe.pickRole(QString::fromLatin1(label), part, T::Face, f)
                        .contains(QStringLiteral("picked"));
                }
            }
            return false;
        };
        const double any = std::nan("");
        check(pick("Fixed jaw face", "Fixed jaw", Vec3::UnitY(), any) &&
                  pick("Moving jaw face", "Moving jaw", -Vec3::UnitY(), any) &&
                  pick("Jaw tops", "Fixed jaw", Vec3::UnitZ(), any),
              "the vise's faces are picked");
        const QStringList labels = probe.roleLabels();
        check(labels.indexOf(QStringLiteral("Bed")) ==
                  labels.indexOf(QStringLiteral("Jaw tops")) + 1,
              "Bed is under Jaw tops");
        auto* increment =
            library.findChild<UnitSpinBox*>(QStringLiteral("workholdingParallelIncrement"));
        auto* thicknesses =
            library.findChild<QLineEdit*>(QStringLiteral("workholdingParallelThicknesses"));
        auto* length = library.findChild<UnitSpinBox*>(QStringLiteral("workholdingParallelLength"));
        check(increment && thicknesses && length, "the parallels' fields are there");
        if (!increment || !thicknesses || !length) {
            return 17;
        }
        const auto template_ = [&] {
            return library.editedPackage().workholding;
        };
        check(increment->value() == 0.0 && thicknesses->text().isEmpty() &&
                  template_().parallels == doc::Parallels{} && probe.gripDepthShown() &&
                  probe.canSave(),
              "off by default: the vise is saved without them, with its grip depth");
        type(increment, QStringLiteral("0.125in"));
        check(std::abs(template_().parallels.increment - 3.175) < 1e-9, "an increment in inches");
        check(!probe.gripDepthShown(), "the grip depth is hidden with an increment");
        check(!probe.canSave(), "not saved without a bed, a thickness and a length");
        check(pick("Bed", "Base", Vec3::UnitZ(), 40.0), "the bed is picked");
        type(thicknesses, QStringLiteral("0.125in, 1/4"));
        check(probe.issuesText().contains(QStringLiteral("'1/4'")) && !probe.canSave(),
              "a thickness that is no size is named");
        type(thicknesses, QStringLiteral("0.125in, 0.25in, 0.75in"));
        check(!probe.canSave(), "not saved without a length");
        type(length, QStringLiteral("6in"));
        check(probe.issuesText().isEmpty() && probe.canSave(), "all there: it can be saved");
        const doc::Parallels made = template_().parallels;
        check(made.thicknesses.size() == 3 && std::abs(made.thicknesses[1] - 6.35) < 1e-9 &&
                  std::abs(made.length - 152.4) < 1e-9,
              "the sizes are the template's");
        settle();
        save(probe.snapshot(), "library.png");
        edited = library.editedPackage();
        type(thicknesses, QStringLiteral("1/4"));
        probe.setType(doc::FixtureType::Seat);
        check(!probe.issuesText().contains(QStringLiteral("'1/4'")),
              "a thickness of another kind's is not asked about");
        probe.setType(doc::FixtureType::Vise);
        type(thicknesses, QStringLiteral("0.125in"));
        auto* kind = library.findChild<QComboBox*>(QStringLiteral("workholdingType"));
        kind->setCurrentIndex(0);
        check(!template_().type && template_().parallels.increment > 0.0 &&
                  template_().parallels.thicknesses.size() == 1,
              "without a kind the parallels stay");
        probe.discard();
    }

    // The project's copy of the vise is updated: its setup stays as it was.
    doc::WorkholdingPackage update = before;
    update.workholding.parallels = edited.workholding.parallels;
    const doc::WorkholdingDatum* bed =
        edited.workholding.findDatum(edited.workholding.holdings.front().bed);
    if (!bed) {
        check(false, "the edited vise has a bed");
        return 17;
    }
    update.workholding.datums.push_back(*bed);
    for (const doc::WorkholdingPart& p : update.workholding.parts) {
        if (p.name == "Base") {
            update.workholding.datums.back().part = p.id; // the project's vise has its own
        }
    }
    update.workholding.holdings.front().bed = bed->name;
    changing->updateWorkholding(update, doc::importWorkholdingBodies(update, cancel, progress));
    settle();
    WorkholdingSetupDialog* dialog = MainWindowProbe(window).setUpWorkholding(setupId);
    settle();
    if (!dialog) {
        std::printf("no workholding dialog\n");
        return 2;
    }
    const auto held = [&]() -> const doc::SetupWorkholding& {
        return *dialog->edited().project().findSetup(setupId)->workholding;
    };
    const auto combo = [&](const char* name) {
        return dialog->findChild<QComboBox*>(QString::fromLatin1(name));
    };
    const auto grip = [&] {
        return dialog->findChild<LengthSpinBox*>(QStringLiteral("setupGripDepth"));
    };
    const auto choose = [&](const char* name, const QString& text) {
        QComboBox* c = combo(name);
        const int at = c ? c->findText(text) : -1;
        if (at < 0) {
            return false;
        }
        c->setCurrentIndex(at);
        settle();
        return true;
    };
    QComboBox* height = combo("setupParallels");
    check(height && height->currentIndex() == -1 && !combo("setupParallelThickness"),
          "a setup from before: no parallels chosen");
    check(!held().parallelHeight && held().gripDepth == 6.35 && grip() && !grip()->isEnabled() &&
              std::abs(grip()->mm() - 6.35) < 1e-3,
          "its grip depth is kept, and not typed any more");
    check(height && height->count() == 10 && height->itemText(0) == QStringLiteral("None") &&
              height->itemText(1) == QStringLiteral("0.1250 in"),
          "None, and each height below the jaw tops");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "existing.png");
    check(choose("setupParallels", QStringLiteral("1.0000 in")), "1 in chosen");
    QComboBox* thickness = combo("setupParallelThickness");
    check(thickness && thickness->count() == 3 &&
              thickness->currentText() == QStringLiteral("0.1250 in"),
          "the first thickness, of the three");
    check(grip() && !grip()->isEnabled() && std::abs(grip()->mm() - 4.6) < 1e-3,
          "the grip depth is what the parallels leave");
    check(choose("setupParallelThickness", QStringLiteral("0.7500 in")), "3/4 in thick chosen");
    check(WorkholdingSetupDialogProbe(*dialog).problemText().isEmpty(), "nothing is said");
    save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "setup.png");
    check(choose("setupParallels", QStringLiteral("None")) && !combo("setupParallelThickness") &&
              grip() && std::abs(grip()->mm() - 30.0) < 1e-3,
          "None: the stock on the bed, no thickness asked");
    check(choose("setupParallels", QStringLiteral("1.0000 in")) && held().parallelThickness > 19.0,
          "back to 1 in");
    // The vise loses that thickness, then None and a height again: it takes one the vise has.
    ::ocam::test::edit(const_cast<doc::Document&>(dialog->edited()))
        .modify("Thicknesses", [&](doc::Project& p) {
            p.workholdings.front().parallels.thicknesses = {3.175, 6.35};
        });
    check(choose("setupParallels", QStringLiteral("None")), "None again");
    check(choose("setupParallels", QStringLiteral("0.5000 in")) &&
              std::abs(held().parallelThickness - 3.175) < 1e-6,
          "a height chosen again takes a thickness the vise has");
    ::ocam::test::edit(const_cast<doc::Document&>(dialog->edited()))
        .modify("Thicknesses", [&](doc::Project& p) {
            p.workholdings.front().parallels.thicknesses = {3.175, 6.35, 19.05};
            p.findSetup(setupId)->workholding->parallelHeight = 25.4;
            p.findSetup(setupId)->workholding->parallelThickness = 19.05;
        });
    settle();
    dialog->accept();
    settle();
    const auto& kept =
        MainWindowProbe(window).document()->project().findSetup(setupId)->workholding;
    check(kept && kept->parallelHeight && std::abs(*kept->parallelHeight - 25.4) < 1e-9,
          "OK keeps them on the setup");

    // The through hole drilled a little past the plate, beside the first jaw.
    ::ocam::test::edit(*changing).modify("Drill", [&](doc::Project& p) {
        doc::Setup& s = *p.findSetup(setupId);
        std::erase_if(s.operations, [](const doc::Operation& o) { return o.type != "drill"; });
        for (doc::Operation& o : s.operations) {
            o.parameters["breakthrough"] = 2.0;
        }
    });
    try {
        changing->save(out / "parallels.ocam");
    } catch (const Error& e) {
        check(false, e.what());
    }
    std::printf("parallels test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 17;
}

} // namespace ocam::gui
