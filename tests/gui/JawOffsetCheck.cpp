// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "JawOffsetCheck.hpp"

#include "DocumentProbe.hpp"
#include "JawSets.hpp"
#include "MainWindow.hpp"
#include "Units.hpp"
#include "WorkholdingSetupDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>

#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QImage>
#include <QLabel>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ocam::gui {
namespace {

using test::MainWindowProbe;
using test::WorkholdingSetupDialogProbe;

class Check {
public:
    void expect(bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed_ += ok ? 0 : 1;
    }
    int failed() const { return failed_; }

private:
    int failed_ = 0;
};

void settle() {
    for (int i = 0; i < 3; ++i) {
        QApplication::processEvents();
    }
}

} // namespace

int checkJawOffset(MainWindow& window, const QString& screenshot) {
    namespace doc = document;
    Check check;
    auto* changing = const_cast<doc::Document*>(MainWindowProbe(window).document());
    if (!changing || changing->project().setups.empty()) {
        std::printf("jaw offset test: no project\n");
        return 2;
    }
    // The jaw sets on the chuck, and a bar too big for its bore: Ø42, 6 a side over the shaft.
    doc::WorkholdingTemplate softSet;
    ::ocam::test::edit(*changing).modify("Jaws", [&](doc::Project& p) {
        const auto sets = testJawSets(p.workholdings.front());
        softSet = sets.second;
        p.workholdings.push_back(sets.first);
        p.workholdings.push_back(sets.second);
        p.setups.front().stock.offsetSide = 6.0;
    });
    settle();
    const Uuid setupId = changing->project().setups.front().id;

    WorkholdingSetupDialog* dialog = MainWindowProbe(window).setUpWorkholding(setupId);
    settle();
    if (!dialog) {
        std::printf("jaw offset test: no workholding dialog\n");
        return 2;
    }
    const auto edited = [&]() -> const doc::Setup& {
        return *dialog->edited().project().findSetup(setupId);
    };
    const auto field = [&] {
        return dialog->findChild<LengthSpinBox*>(QStringLiteral("setupJawStopOffset"));
    };
    const auto labelled = [&](const QString& text) {
        const auto labels = dialog->findChildren<QLabel*>();
        return std::any_of(labels.begin(), labels.end(),
                           [&](QLabel* l) { return l->text() == text; });
    };
    // Where the stop is along the stock's axis, as the dialog's view poses it.
    const auto stopZ = [&]() -> double {
        try {
            const auto pose = doc::shownWorkholdingPose(dialog->edited(), edited());
            return pose && pose->jaws ? pose->jaws->stopZ : 1e9;
        } catch (const Error&) {
            return 1e9;
        }
    };
    const auto choose = [&](const QString& entry) {
        WorkholdingSetupDialogProbe probe(*dialog);
        const bool found = probe.chooseJaws(entry);
        settle();
        if (!found) {
            std::printf("no entry '%s' among:\n%s\n", entry.toUtf8().constData(),
                        probe.jawRows().join(QLatin1Char('\n')).toUtf8().constData());
        }
        return found;
    };
    const auto problem = [&] {
        return WorkholdingSetupDialogProbe(*dialog).problemText();
    };

    // Hard jaws: from the step's stop face, in past it as far as the chuck lets the stock go.
    check.expect(choose(QStringLiteral("Step jaws (test) (OD)")) &&
                     edited().workholding->jawSet.has_value(),
                 QStringLiteral("hard jaws chosen"));
    // The dialog builds its fields again on each change: the field is found each time.
    const auto enter = [&](double mm) {
        if (LengthSpinBox* now = field()) {
            now->setMm(mm);
            settle();
        }
    };
    LengthSpinBox* offset = field();
    check.expect(offset && labelled(QStringLiteral("Offset from stop face")) &&
                     !labelled(QStringLiteral("Jaw face offset")) &&
                     offset->toolTip().contains(QStringLiteral("stop face")) &&
                     offset->toolTip().contains(QStringLiteral("Negative")),
                 QStringLiteral("Offset from stop face, its tooltip saying from what"));
    check.expect(offset && offset->minimum() < -100.0,
                 QStringLiteral("hard jaws: the field takes negative values"));
    const double against = stopZ();
    check.expect(against < 1e8 && problem().isEmpty(),
                 QStringLiteral("against the stop, nothing said"));

    enter(-10.0);
    check.expect(edited().workholding->stopOffset == -10.0,
                 QStringLiteral("-10 taken in the dialog"));
    check.expect(std::abs(stopZ() - (against + 10.0)) < 1e-6,
                 QStringLiteral("-10: the stop 10 up the stock, the stock 10 deeper in"));
    check.expect(problem().isEmpty(), QStringLiteral("-10: nothing said"));

    enter(-60.0);
    const QString said = problem();
    std::printf("past the body: %s\n", said.toUtf8().constData());
    check.expect(said.contains(QStringLiteral("60.000 mm in past the jaws' stop")) &&
                     said.contains(QStringLiteral("'Body'")) &&
                     said.contains(QStringLiteral("50.000 mm in")),
                 QStringLiteral("-60: refused under the view, naming the chuck's body"));

    enter(-10.0);
    check.expect(problem().isEmpty(), QStringLiteral("back at -10: nothing said"));
    if (!screenshot.isEmpty()) {
        check.expect(WorkholdingSetupDialogProbe(*dialog).snapshot().save(screenshot),
                     QStringLiteral("dialog saved"));
    }
    dialog->accept();
    settle();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    settle();
    const doc::Setup& kept = *MainWindowProbe(window).document()->project().findSetup(setupId);
    check.expect(kept.workholding && kept.workholding->stopOffset == -10.0,
                 QStringLiteral("OK keeps -10 on the setup"));

    // Soft jaws: measured from the bore's floor, which is a stop. Cancelled after. OK dropped the
    // set no setup used: it goes back in first.
    ::ocam::test::edit(*changing).modify(
        "Soft jaws", [&](doc::Project& p) { p.workholdings.push_back(softSet); });
    settle();
    dialog = MainWindowProbe(window).setUpWorkholding(setupId);
    settle();
    check.expect(dialog && choose(QStringLiteral("Soft jaws (test)")),
                 QStringLiteral("soft jaws chosen"));
    if (dialog) {
        LengthSpinBox* soft = field();
        check.expect(
            soft && labelled(QStringLiteral("Offset from bore floor")) && soft->minimum() >= 0.0 &&
                soft->mm() == 0.0 && edited().workholding->stopOffset == 0.0 &&
                soft->toolTip().contains(QStringLiteral("bore's floor")),
            QStringLiteral("soft jaws: Offset from bore floor, no negative, the -10 now 0"));
        dialog->reject();
        settle();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        settle();
    }

    std::printf("jaw offset test: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
