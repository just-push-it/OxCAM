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
    const doc::WorkholdingPackage vise = ::ocam::test::softJawVise();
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
    const Uuid part = ::ocam::test::edit(*document).addImportedModel(
        ::ocam::test::imported("Part", ::ocam::test::softJawPart()));
    const Uuid setupId = ::ocam::test::edit(*document).addSetup(part);
    document->useWorkholding(vise, bodies, setupId);
    ::ocam::test::edit(*document).modify("Vise", [&](doc::Project& p) {
        p.findSetup(setupId)->name = "Part in soft jaws";
        p.findSetup(setupId)->workholding->rotation = 90;
        std::erase_if(p.setups, [&](const doc::Setup& s) { return s.id != setupId; });
        std::erase_if(p.models, [&](const doc::ModelEntry& m) { return m.id != part; });
    });
    settle();
    document->save(out / "before.ocam");
    const std::size_t undoes = document->project().models.size();
    check(undoes == 1 && document->project().setups.size() == 1, "one part, one setup");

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
    save(window.grab().toImage(), "page.png");
    document->undo();
    check(document->project().models.size() == 1 && document->project().setups.size() == 1,
          "one undo takes it all back");
    document->redo();
    settle();
    dialog = main.setUpWorkholding(cuts);
    settle();
    if (dialog) {
        check(!field("setupSoftJawGap") && !field("setupGripDepth"),
              "the setup that cuts them has no fields for the vise");
        save(WorkholdingSetupDialogProbe(*dialog).snapshot(), "jaws.png");
        dialog->reject();
        settle();
    }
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
    dialog->accept();
    settle();
    check(setup().workholding->softJaws->model == jaws && document->project().models.size() == 3 &&
              document->project().setups.size() == 2 &&
              !doc::softJawsOutOfDate(*document, setup()) &&
              std::abs(setup().workholding->gripDepth.value_or(0.0) - 7.5) < 0.01,
          "the same models and setup, cut to the deeper grip");
    std::printf("soft jaws test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 17;
}

} // namespace ocam::gui
