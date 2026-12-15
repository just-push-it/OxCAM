// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "RingLabelsCheck.hpp"

#include "MainWindow.hpp"
#include "OcctView.hpp"
#include "Units.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Generate.hpp>

#include <QComboBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QStringList>
#include <QTabWidget>
#include <algorithm>
#include <cstdio>
#include <optional>
#include <tuple>
#include <vector>

namespace ocam::gui {
namespace {

void settle() {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 300) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

template <typename T> T* named(MainWindow& window, const QString& name) {
    return window.findChild<T*>(name);
}

} // namespace

int checkRingLabels(MainWindow& window, const QString& screenshot) {
    using view::test::ShownLabel;
    test::MainWindowProbe probe(window);
    int failed = 0;
    const auto expect = [&](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        std::fflush(stdout);
        failed += ok ? 0 : 1;
    };
    const document::Document* doc = probe.document();
    OcctView* view = probe.view();
    if (!doc || !view || doc->project().setups.empty() ||
        doc->project().setups.front().operations.empty() ||
        doc->project().setups.front().operations.front().type != "rotary_pocket") {
        std::fprintf(stderr, "the rotary project's first operation is a wrapped pocket\n");
        return 2;
    }
    probe.selectOperation(0);
    settle();
    auto* tabs = named<QTabWidget>(window, QStringLiteral("operationTabs"));
    QWidget* heights = tabs ? tabs->findChild<QWidget*>(QStringLiteral("tab_heights")) : nullptr;
    expect(heights != nullptr, QStringLiteral("a Heights tab"));
    if (!heights) {
        return 6;
    }
    tabs->setCurrentWidget(heights);
    settle();
    if (!screenshot.isEmpty()) {
        expect(test::grabWithView(window, *view).save(screenshot),
               QStringLiteral("the window is saved to ") + screenshot);
    }

    const test::OcctViewProbe viewProbe(*view);
    const LengthUnit unit = doc->project().displayUnit;
    // The labels drawn now against the limits the operation has now.
    const auto check = [&](const QString& when) {
        const document::Setup& setup = doc->project().setups.front();
        const document::AxialLimitValues values =
            document::operationLimits(*doc, setup, setup.operations.front());
        const std::vector<ShownLabel> rings =
            viewProbe.limitLabels().value_or(std::vector<ShownLabel>{});
        const std::vector<ShownLabel> planes =
            viewProbe.heightLabels().value_or(std::vector<ShownLabel>{});
        expect(rings.size() == 2,
               when + QStringLiteral(": two ring labels, got %1").arg(rings.size()));
        // The heights' style: the smallest of their labels is an ordinary one (an emphasized
        // label is larger).
        const auto plain = std::min_element(
            planes.begin(), planes.end(),
            [](const ShownLabel& a, const ShownLabel& b) { return a.height < b.height; });
        expect(plain != planes.end() && plain->subtitle,
               when + QStringLiteral(": the heights are labelled on boxes"));
        for (const auto& [name, at, stops] :
             {std::tuple{QStringLiteral("Front"), values.front, values.frontStops},
              std::tuple{QStringLiteral("Back"), values.back, values.backStops}}) {
            const QString text = name + QLatin1Char(' ') + formatLength(at, unit, false);
            const auto found = std::find_if(rings.begin(), rings.end(), [&](const ShownLabel& l) {
                return l.text.trimmed() == text;
            });
            expect(found != rings.end(),
                   when + QStringLiteral(": a label \"%1\" (labels: %2)").arg(text, [&] {
                       QStringList all;
                       for (const ShownLabel& l : rings) {
                           all << l.text;
                       }
                       return all.join(QStringLiteral("|"));
                   }()));
            if (found == rings.end()) {
                continue;
            }
            expect(found->displayed, when + QStringLiteral(": %1's label is shown").arg(name));
            expect(found->subtitle && found->textColour == 0xFFFFFF,
                   when + QStringLiteral(": %1's label is white on a box").arg(name));
            expect(found->boxColour == viewProbe.limitColour(stops),
                   when + QStringLiteral(": %1's box is its ring's colour (%2)")
                              .arg(name, stops ? QStringLiteral("a stop's")
                                               : QStringLiteral("not a stop's")));
            expect(
                plain != planes.end() && found->height == plain->height &&
                    found->textColour == plain->textColour &&
                    found->text == QStringLiteral("  ") + text + QStringLiteral("  ") &&
                    plain->text.startsWith(QStringLiteral("  ")) &&
                    plain->text.endsWith(QStringLiteral("  ")),
                when +
                    QStringLiteral(": %1's label has a height label's size and padding").arg(name));
        }
    };
    check(QStringLiteral("as opened"));

    // The Back 30 from WCS zero, stopping at the tool's edge: its label says so, in a stop's
    // colour.
    if (auto* from = named<QComboBox>(window, QStringLiteral("limitFrom_back"))) {
        from->setCurrentIndex(from->findData(static_cast<int>(document::LimitRef::Origin)));
    }
    settle();
    if (auto* offset = named<LengthSpinBox>(window, QStringLiteral("limitOffset_back"))) {
        offset->setMm(30.0);
    }
    settle();
    if (auto* end = named<QComboBox>(window, QStringLiteral("limitEnd_back"))) {
        end->setCurrentIndex(end->findData(static_cast<int>(document::LimitEnd::Stop)));
    }
    settle();
    const document::LimitSetting back =
        doc->project().setups.front().operations.front().limits.back;
    expect(back.from == document::LimitRef::Origin && back.end == document::LimitEnd::Stop,
           QStringLiteral("the Back is set from WCS zero, a stop"));
    check(QStringLiteral("the Back moved, a stop"));

    // Another tab: no ring labels. The page was built again by the edits: its tabs are new.
    tabs = named<QTabWidget>(window, QStringLiteral("operationTabs"));
    QWidget* settings = tabs ? tabs->findChild<QWidget*>(QStringLiteral("tab_settings")) : nullptr;
    expect(settings != nullptr, QStringLiteral("a Settings tab"));
    if (settings) {
        tabs->setCurrentWidget(settings);
    }
    settle();
    const auto left = viewProbe.limitLabels().value_or(std::vector<ShownLabel>{});
    expect(std::none_of(left.begin(), left.end(), [](const ShownLabel& l) { return l.displayed; }),
           QStringLiteral("no ring labels on another tab"));
    std::printf("ring labels test: %s\n", failed == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return failed == 0 ? 0 : 6;
}

} // namespace ocam::gui
