// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SoftJawsCheck.hpp"

#include "DocumentProbe.hpp"
#include "MainWindow.hpp"
#include "PropertyPanel.hpp"
#include "SoftJawVise.hpp"
#include "Units.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "WorkholdingSetupDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/SoftJaws.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QPushButton>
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
    check(press(), "Generate soft jaws is pressed");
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
    std::printf("soft jaws test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 17;
}

} // namespace ocam::gui
