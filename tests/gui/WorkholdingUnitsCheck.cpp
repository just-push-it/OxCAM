// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "WorkholdingUnitsCheck.hpp"

#include "Units.hpp"
#include "WorkholdingLengths.hpp"
#include "WorkholdingLibraryDialog.hpp"
#include "WorkholdingWizard.hpp"
#include "probes/Probes.hpp"

#include <ocam/cad/Assembly.hpp>
#include <ocam/cad/Datum.hpp>
#include <ocam/cad/Model.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>

#include <QApplication>
#include <QLabel>
#include <QLineEdit>
#include <QString>
#include <QTableWidget>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {
namespace {

using test::WorkholdingLibraryDialogProbe;

void settle() {
    for (int i = 0; i < 5; ++i) {
        QApplication::processEvents();
    }
}

void type(QDoubleSpinBox* spin, const QString& text) {
    auto* edit = spin->findChild<QLineEdit*>();
    edit->setText(text);
    emit edit->textEdited(text);
    spin->interpretText();
    settle();
}

int column(const QTableWidget* table, const char* header) {
    for (int c = 0; c < table->columnCount(); ++c) {
        if (table->horizontalHeaderItem(c)->text() == QString::fromLatin1(header)) {
            return c;
        }
    }
    return -1;
}

using test::WorkholdingWizardProbe;
using T = cad::SubShapeType;

/// The wizard on a maker's file, answered up to its last page.
struct Wizard {
    std::vector<std::string> names;
    std::unique_ptr<WorkholdingWizard> dialog;
    bool ok = true;

    explicit Wizard(const std::filesystem::path& step) {
        CancelToken cancel;
        NullProgress progress;
        document::WorkholdingPackage start;
        start.workholding.name = "From the wizard";
        std::map<std::string, cad::Model> models;
        for (auto& body : cad::importStepAssembly(step, cancel, progress)) {
            const document::WorkholdingPart part =
                document::addWorkholdingPart(start, body.name, body.model);
            models.emplace(part.sha256, cad::Model::importStepData(start.files.at(part.sha256),
                                                                   body.name, cancel, progress));
            names.push_back(body.name);
        }
        dialog = std::make_unique<WorkholdingWizard>(start, models);
        dialog->show();
    }
    WorkholdingWizardProbe probe() const { return WorkholdingWizardProbe(*dialog); }
    void next() { ok = ok && dialog->next(); }
    void kind(document::FixtureType type) {
        dialog->setType(type);
        next();
    }
    void part(std::size_t i) {
        ok = ok && probe().clickPart(names.at(i));
        next();
    }
    /// The first flat face of a part whose outward normal is `wanted`.
    void face(std::size_t i, const std::function<bool(const Vec3&)>& wanted) {
        const cad::Model& m = *probe().partModel(names.at(i));
        int found = 0;
        for (int f = 1; f <= cad::subShapeCount(m, T::Face) && found == 0; ++f) {
            const auto g = cad::subShapeGeometry(m, T::Face, f);
            if (g.kind == cad::SubShapeGeometry::Kind::Plane && wanted(g.direction)) {
                found = f;
            }
        }
        ok = ok && found > 0 && probe().clickShape(names.at(i), T::Face, found);
        next();
    }
};

std::function<bool(const Vec3&)> facing(const Vec3& n) {
    return [n](const Vec3& d) {
        return d.isApprox(n, 1e-6);
    };
}

} // namespace

int checkWorkholdingUnits(const std::filesystem::path& folder) {
    namespace doc = document;
    int failed = 0;
    const auto check = [&](bool ok, const std::string& what) {
        std::printf("%s: %s\n", ok ? "ok" : "FAILED", what.c_str());
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    // Sizes with more digits than any field shows.
    const std::filesystem::path viseFile = folder / "vise.ocamhold";
    doc::WorkholdingPackage vise = doc::loadWorkholdingFile(viseFile);
    vise.workholding.name = "Vise";
    vise.workholding.type = doc::FixtureType::Vise;
    vise.workholding.holdings.front().gripDepth = 19.0 / 3.0;
    vise.workholding.holdings.front().bed = "Bed";
    vise.workholding.members.front().minTravel = -100.0 / 7.0;
    vise.workholding.members.front().maxTravel = 500.0 / 7.0;
    doc::WorkholdingDatum bed = *vise.workholding.findDatum("Jaw tops");
    bed.name = "Bed";
    bed.point.z() -= 100.0 / 3.0;
    vise.workholding.datums.push_back(bed);
    vise.workholding.parallels = {10.0 / 3.0, {3.175, 10.0 / 3.0, 10.0 / 3.0 + 1e-7}, 400.0 / 3.0};
    const std::filesystem::path dovetailFile = folder / "dovetail.ocamhold";
    doc::WorkholdingPackage dovetail = doc::loadWorkholdingFile(dovetailFile);
    dovetail.workholding.name = "Dovetail";
    dovetail.workholding.type = doc::FixtureType::Dovetail;
    doc::StockHolding& held = dovetail.workholding.holdings.front();
    held.depth = 10.0 / 3.0;
    held.tenonWidth = 100.0 / 3.0;
    held.slotWidth = 19.0 / 3.0;
    held.slotOffsets = {-20.0 / 3.0, 20.0 / 3.0};
    held.slotAcross = {0.0, 40.0 / 3.0};
    doc::saveWorkholdingFile(viseFile, vise);
    doc::saveWorkholdingFile(dovetailFile, dovetail);
    const std::string viseBytes = readFileBytes(viseFile);
    const std::string dovetailBytes = readFileBytes(dovetailFile);

    for (const LengthUnit unit : {LengthUnit::Inch, LengthUnit::Millimeter}) {
        const bool inch = unit == LengthUnit::Inch;
        const std::string in = inch ? " (in)" : " (mm)";
        setPreferredUnit(unit);
        WorkholdingLibraryDialog library;
        library.resize(1500, 1000);
        library.show();
        WorkholdingLibraryDialogProbe probe(library);
        const auto shown = [&] {
            return library.editedPackage().workholding;
        };
        const auto spin = [&](const char* name) {
            return library.findChild<UnitSpinBox*>(QString::fromLatin1(name));
        };

        check(probe.clickRow(QStringLiteral("Vise")), "the vise is listed" + in);
        settle();
        check(doc::toJson(shown()) == doc::toJson(vise.workholding),
              "opening the vise changes none of its sizes" + in);
        auto* length = spin("workholdingParallelLength");
        auto* thicknesses =
            library.findChild<QLineEdit*>(QStringLiteral("workholdingParallelThicknesses"));
        QTableWidget* members = probe.membersTable();
        QTableWidget* holdings = probe.holdingsTable();
        const int grip = column(holdings, "Grip depth");
        const int most = column(members, "Max travel");
        check(length && length->text() == (inch ? "5.249344 in" : "133.333333 mm") && thicknesses &&
                  thicknesses->text().startsWith(inch ? "0.125 in, " : "3.175 mm, "),
              "the parallels' sizes are in the unit" + in);
        check(holdings->item(0, grip)->text() == (inch ? "0.249344" : "6.333333333") &&
                  members->item(0, most)->text() == (inch ? "2.812148" : "71.42857143"),
              "the tables are in the unit" + in);
        check(probe.openingText().endsWith(inch ? QStringLiteral(" in") : QStringLiteral(" mm")),
              "the opening is in the unit" + in);
        // Typed in either unit.
        holdings->item(0, grip)->setText(QStringLiteral("6 mm"));
        settle();
        check(shown().holdings.front().gripDepth == 6.0 &&
                  holdings->item(0, grip)->text() == (inch ? "0.23622" : "6"),
              "6 mm typed in a table" + in);
        holdings->item(0, grip)->setText(QStringLiteral("0.25in"));
        settle();
        check(std::abs(shown().holdings.front().gripDepth - 6.35) < 1e-12 &&
                  holdings->item(0, grip)->text() == (inch ? "0.25" : "6.35"),
              "0.25 in typed in a table" + in);
        holdings->item(0, grip)->setText(QStringLiteral("1"));
        settle();
        check(std::abs(shown().holdings.front().gripDepth - (inch ? 25.4 : 1.0)) < 1e-12,
              "a number alone is in the unit" + in);
        type(length, QStringLiteral("152.4 mm"));
        check(std::abs(shown().parallels.length - 152.4) < 1e-9 &&
                  length->text() == (inch ? "6 in" : "152.4 mm"),
              "152.4 mm typed in a field" + in);
        type(length, QStringLiteral("5in"));
        check(std::abs(shown().parallels.length - 127.0) < 1e-9, "5 in typed in a field" + in);
        check(shown().parallels.thicknesses == vise.workholding.parallels.thicknesses &&
                  shown().parallels.increment == vise.workholding.parallels.increment &&
                  shown().members == vise.workholding.members,
              "the sizes nobody typed are as they were" + in);
        // Text a cell cannot read as a length: the length it had stays, and shows.
        const double scale = inch ? 25.4 : 1.0;
        const auto cell = [&](QTableWidget* table, int c, const char* text) {
            table->item(0, c)->setText(QString::fromLatin1(text));
            settle();
            return table->item(0, c)->text();
        };
        const auto travel = [&] {
            return shown().members.front().maxTravel;
        };
        const auto gripped = [&] {
            return shown().holdings.front().gripDepth;
        };
        check(cell(members, most, "1e2") == "100" && std::abs(travel() - 100.0 * scale) < 1e-9 &&
                  cell(holdings, grip, "1e1") == "10" && std::abs(gripped() - 10.0 * scale) < 1e-9,
              "1e2 typed in a table" + in);
        for (const char* text : {"rubbish", "1.2.3", "nan", "5 kg", "-"}) {
            check(cell(members, most, text) == "100" && std::abs(travel() - 100.0 * scale) < 1e-9 &&
                      cell(holdings, grip, text) == "10" &&
                      std::abs(gripped() - 10.0 * scale) < 1e-9,
                  std::string(text) + " typed in a table is refused" + in);
        }
        check(cell(members, most, "").isEmpty() && travel() == 0.0 &&
                  cell(holdings, grip, "").isEmpty() && gripped() == 0.0,
              "an empty cell is 0" + in);
        // An exact size is its entry's, and only until that is edited.
        const auto edit = [&](const QString& text) {
            thicknesses->setText(text);
            emit thicknesses->textEdited(text);
            settle();
            return shown().parallels.thicknesses;
        };
        const std::vector<double> had = vise.workholding.parallels.thicknesses;
        const QString asOpened = thicknesses->text();
        const QString second = asOpened.split(QStringLiteral(", ")).at(1);
        const double typed = QString(second).chopped(3).toDouble() * scale;
        check(typed != had[1] && edit(asOpened + QStringLiteral(", ") + second) ==
                                     std::vector<double>{had[0], had[1], had[2], typed},
              "a thickness typed like another is what was typed" + in);
        edit(QStringLiteral("9 mm"));
        check(edit(second) == std::vector<double>{typed},
              "a thickness typed again is what was typed" + in);
        setMm(length, 400.0 / 3.0);
        const QString lengthShown = length->text();
        type(length, QStringLiteral("9 mm"));
        type(length, lengthShown);
        check(shown().parallels.length != 400.0 / 3.0 &&
                  std::abs(shown().parallels.length - 400.0 / 3.0) < 1e-4,
              "a field's value typed again is what was typed" + in);
        probe.discard();

        check(probe.clickRow(QStringLiteral("Dovetail")), "the dovetail fixture is listed" + in);
        settle();
        // Its floor is measured from the flanks each time (DL-0113): the test fixture's has none.
        doc::WorkholdingTemplate expected = dovetail.workholding;
        expected.holdings.front().floorDepth = shown().holdings.front().floorDepth;
        check(doc::toJson(shown()) == doc::toJson(expected),
              "opening the dovetail fixture changes none of its sizes" + in);
        const QString cut = probe.resultText();
        check(cut.contains(inch ? QStringLiteral("1.3123 in wide and 0.1312 in deep")
                                : QStringLiteral("33.333 mm wide and 3.333 mm deep")) &&
                  cut.contains(inch ? QStringLiteral("0.2493 in") : QStringLiteral("6.333 mm")) &&
                  (!inch || !cut.contains(QStringLiteral(" mm"))),
              "what the stock is cut to is in the unit" + in);
        auto* pins = library.findChild<QTableWidget*>(QStringLiteral("workholdingPins"));
        check(pins && pins->rowCount() == 2 &&
                  pins->item(1, 0)->text() == (inch ? "0.262467" : "6.666666667"),
              "the pins are in the unit" + in);
        if (pins && pins->rowCount() == 2) {
            pins->item(0, 0)->setText(QStringLiteral("-1 in"));
            settle();
            const doc::StockHolding h = shown().holdings.front();
            check(h.slotOffsets.size() == 2 && std::abs(h.slotOffsets[0] + 25.4) < 1e-12 &&
                      h.slotOffsets[1] == held.slotOffsets[1] && h.slotAcross == held.slotAcross,
                  "a pin moved: only it" + in);
        }
        probe.discard();
        library.close();
        check(readFileBytes(viseFile) == viseBytes && readFileBytes(dovetailFile) == dovetailBytes,
              "the files are as they were" + in);
    }

    // The wizard: the same clicks give the same workholding in either unit.
    const std::filesystem::path steps = folder.parent_path();
    std::optional<doc::WorkholdingTemplate> firstVise;
    std::optional<doc::WorkholdingTemplate> firstDovetail;
    const auto same = [](std::optional<doc::WorkholdingTemplate>& first,
                         const doc::WorkholdingTemplate& w) {
        if (!first) {
            first = w;
        }
        return first->members == w.members && first->holdings == w.holdings;
    };
    for (const LengthUnit unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
        const bool inch = unit == LengthUnit::Inch;
        const std::string in = inch ? " (in)" : " (mm)";
        setPreferredUnit(unit);
        {
            Wizard w(steps / "selfcentring_assembly.step");
            w.kind(doc::FixtureType::SelfCentringVise);
            w.part(1);
            w.part(2);
            w.face(1, facing(Vec3::UnitY()));
            w.face(2, facing(-Vec3::UnitY()));
            w.face(2, facing(Vec3::UnitZ()));
            w.next(); // what it stands on: the bottom centre
            check(w.ok, "the wizard makes a vise" + in);
            if (!w.ok) {
                continue;
            }
            const WorkholdingWizardProbe probe = w.probe();
            const QString suffix = inch ? QStringLiteral(" in") : QStringLiteral(" mm");
            check(probe.largestOpening()->text().endsWith(suffix) &&
                      probe.gripDepth()->text() == (inch ? "0.19685 in" : "5.00 mm") &&
                      probe.openingText().endsWith(suffix),
                  "the wizard's lengths are in the unit" + in);
            check(w.dialog->finish() && same(firstVise, w.dialog->result().workholding) &&
                      w.dialog->result().workholding.holdings.front().gripDepth == 5.0,
                  "its own values are the same sizes" + in);
            type(probe.gripDepth(), QStringLiteral("0.25 in"));
            check(w.dialog->finish() &&
                      std::abs(w.dialog->result().workholding.holdings.front().gripDepth - 6.35) <
                          1e-9,
                  "0.25 in typed in the wizard" + in);
            type(probe.gripDepth(), QStringLiteral("12.7mm"));
            check(w.dialog->finish() &&
                      std::abs(w.dialog->result().workholding.holdings.front().gripDepth - 12.7) <
                          1e-9 &&
                      probe.gripDepth()->text() == (inch ? "0.5 in" : "12.70 mm"),
                  "12.7 mm typed in the wizard" + in);
        }
        {
            Wizard w(steps / "dovetail_pins_assembly.step");
            const auto leaning = [](double towards) {
                return [towards](const Vec3& d) {
                    return d.y() * towards > 0.5 && d.z() < -0.1;
                };
            };
            w.kind(doc::FixtureType::Dovetail);
            w.face(1, leaning(1.0));
            w.face(2, leaning(-1.0));
            w.face(1, facing(Vec3::UnitZ()));
            w.next(); // no pins,
            w.next(); // no centre,
            w.next(); // and it stands on its bottom centre
            check(w.ok, "the wizard makes a dovetail fixture" + in);
            if (!w.ok) {
                continue;
            }
            const auto* cut = w.dialog->findChild<QLabel*>(QStringLiteral("wizardDovetailAsRead"));
            check(cut &&
                      cut->text().contains(inch ? "1.1811 in wide and 0.2165 in deep"
                                                : "30.000 mm wide and 5.500 mm deep") &&
                      cut->text().contains(inch ? "0.2362 in below" : "6.000 mm below"),
                  "what the stock is cut to is in the unit in the wizard" + in);
            check(w.dialog->finish() && same(firstDovetail, w.dialog->result().workholding) &&
                      w.dialog->result().workholding.holdings.front().floorClearance == 0.5,
                  "the dovetail's own values are the same sizes" + in);
            // Refused, with the depths in the unit.
            type(w.probe().tenonDepth(), QStringLiteral("5.8 mm"));
            check(!w.dialog->finish() &&
                      w.probe().problemText().contains(inch ? "0.2283 in" : "5.800 mm") &&
                      (!inch || !w.probe().problemText().contains(" mm")),
                  "the wizard's refusal is in the unit" + in);
        }
    }
    std::printf("workholding units test: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 17;
}

} // namespace ocam::gui
