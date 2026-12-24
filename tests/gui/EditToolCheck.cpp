// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "EditToolCheck.hpp"

#include "CuttingPresetDialog.hpp"
#include "MainWindow.hpp"
#include "ProjectTree.hpp"
#include "PropertyPanel.hpp"
#include "ToolLibrariesDialog.hpp"
#include "ToolLibraryDialog.hpp"
#include "Units.hpp"
#include "probes/Probes.hpp"

#include <ocam/tooling/ToolLibrary.hpp>

#include <QApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <optional>

namespace ocam::gui {
namespace {

using test::CuttingPresetDialogProbe;
using test::MainWindowProbe;
using test::ToolLibraryDialogProbe;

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

/// Runs the event loop until `done` holds, at most ten seconds; whether it does. The page is drawn
/// again some time after an edit or a closed window.
bool waitUntil(const std::function<bool()>& done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(1);
    }
    return done();
}

/// Calls `work` with the dialog of type `Dialog` once it is open, while `owner` lives.
template <typename Dialog> void whenOpen(QObject& owner, const std::function<void(Dialog&)>& work) {
    auto* poll = new QTimer(&owner);
    QObject::connect(poll, &QTimer::timeout, &owner, [poll, work] {
        auto* dialog = qobject_cast<Dialog*>(QApplication::activeModalWidget());
        if (dialog && dialog->isVisible()) {
            poll->stop();
            poll->deleteLater();
            work(*dialog);
        }
    });
    poll->start(50);
}

/// The page's widget named `name` that shows; null when none does.
template <typename Widget> Widget* shown(MainWindow& window, const char* name) {
    for (auto* w : window.findChildren<Widget*>(QString::fromLatin1(name))) {
        if (w->isVisible()) {
            return w;
        }
    }
    return nullptr;
}

} // namespace

int checkEditTool(MainWindow& window, const QString& directory) {
    Check check;
    QDir().mkpath(directory);
    const QDir dir(directory);
    MainWindowProbe main(window);
    const auto project = [&]() -> const document::Project& {
        return main.document()->project();
    };
    const auto button = [&] {
        return shown<QToolButton>(window, "operationToolEdit");
    };
    const auto enabled = [&](bool on) {
        return waitUntil([&] { return button() && button()->isEnabled() == on; });
    };
    // Clicks the button and runs `work` in the window it opens, which is closed after it.
    using Work = std::function<void(ToolLibrariesDialog&, ToolLibraryDialog&)>;
    const auto open = [&](const Work& work) {
        bool closed = false;
        QObject attempt; // nothing waits for the window after this returns
        whenOpen<ToolLibrariesDialog>(attempt, [&](ToolLibrariesDialog& dialog) {
            if (auto* editor = dialog.findChild<ToolLibraryDialog*>()) {
                work(dialog, *editor);
            }
            dialog.reject();
            closed = true;
        });
        if (enabled(true)) {
            button()->click();
        }
        check.expect(waitUntil([&] { return closed; }),
                     QStringLiteral("the button opens the tool library window"));
        return closed;
    };

    main.selectOperation(1);
    enabled(true);
    const Uuid opId = main.tree()->selection().id;
    const document::Operation* op = project().findOperation(opId);
    const tooling::Tool* used = op && op->toolId ? project().tools.findTool(*op->toolId) : nullptr;
    if (!used || used->presets.empty()) {
        check.expect(false, QStringLiteral("the operation has a tool with a preset"));
        return 1;
    }
    const Uuid toolId = used->id;
    const auto change =
        [&](const std::function<void(document::Project&, document::Operation&)>& f) {
            main.modify("Test change", [&](document::Project& p) { f(p, *p.findOperation(opId)); });
        };

    // As the sample project is, for a look at both.
    main.propertyPanel()->grab().save(dir.filePath(QStringLiteral("tool_row.png")));
    open([&](ToolLibrariesDialog& dialog, ToolLibraryDialog& editor) {
        check.expect(ToolLibraryDialogProbe(editor).currentToolId() == toolId,
                     QStringLiteral("it opens on the operation's tool"));
        dialog.grab().save(dir.filePath(QStringLiteral("tool_window.png")));
    });

    // When it can be pressed.
    const auto preset = op->presetId;
    change([](document::Project&, document::Operation& o) {
        o.toolId.reset();
        o.presetId.reset();
    });
    check.expect(enabled(false), QStringLiteral("without a tool the button is disabled"));
    change([&](document::Project&, document::Operation& o) {
        o.toolId = toolId;
        o.presetId = preset;
    });
    check.expect(enabled(true), QStringLiteral("with a tool the button is enabled"));
    main.setSimulationMode(true);
    check.expect(enabled(false), QStringLiteral("while simulating the button is disabled"));
    main.setSimulationMode(false);
    check.expect(enabled(true), QStringLiteral("after the simulation it is enabled again"));

    // The tool last in a long list, the operation on its second preset, and the filter kept from
    // another time shows probes only.
    Uuid second;
    change([&](document::Project& p, document::Operation& o) {
        for (int i = 0; i < 80; ++i) {
            p.tools.tools.push_back(
                tooling::makeDefaultTool(tooling::ToolType::FlatEndMill, 100 + i));
        }
        tooling::Tool& tool = *std::find_if(p.tools.tools.begin(), p.tools.tools.end(),
                                            [&](const tooling::Tool& t) { return t.id == toolId; });
        tool.number = 900;
        tooling::CuttingPreset another = tool.presets.front();
        another.id = Uuid::generate();
        another.name = "Second";
        tool.presets.insert(tool.presets.begin() + 1, another);
        o.presetId = second = another.id;
    });
    {
        tooling::ToolFilter probes;
        probes.type = tooling::ToolType::Probe;
        ToolLibraryDialog(project().tools, ToolLibraryDialog::Mode::ProjectTools)
            .setToolFilter(probes); // remembered for the windows opened next
    }
    const document::Project before = project();
    const tooling::Tool* toolBefore = before.tools.findTool(toolId);
    const double speed =
        surfaceSpeedIn(toolBefore->findPreset(second)->surfaceSpeed, toolBefore->unit) + 25.0;
    open([&](ToolLibrariesDialog& dialog, ToolLibraryDialog& editor) {
        const auto* list = dialog.findChild<QTreeWidget*>(QStringLiteral("toolLibraryList"));
        check.expect(list && list->currentItem() == list->topLevelItem(0),
                     QStringLiteral("it shows the project's tools"));
        const ToolLibraryDialogProbe probe(editor);
        check.expect(editor.toolFilter().type == tooling::ToolType::Probe,
                     QStringLiteral("the filter leaves the tool out"));
        check.expect(probe.currentToolId() == toolId &&
                         waitUntil([&] { return probe.currentToolInSight(); }),
                     QStringLiteral("the operation's tool is selected and in sight"));
        check.expect(editor.selectedPreset() == second,
                     QStringLiteral("the operation's preset is highlighted"));
        // A new cutting speed in the preset editor.
        whenOpen<CuttingPresetDialog>(dialog, [&](CuttingPresetDialog& presets) {
            CuttingPresetDialogProbe(presets).setCuttingSpeed(speed);
            presets.accept();
        });
        editor.editPresets(1);
    });
    const tooling::Tool* edited = project().tools.findTool(toolId);
    const tooling::CuttingPreset* changed = edited ? edited->findPreset(second) : nullptr;
    check.expect(changed &&
                     std::abs(surfaceSpeedIn(changed->surfaceSpeed, edited->unit) - speed) < 0.01,
                 QStringLiteral("the project's tool has the new cutting speed"));
    check.expect(changed && waitUntil([&] {
                     const auto* field = shown<QDoubleSpinBox>(window, "cuttingSpeed");
                     return field &&
                            std::abs(field->value() - surfaceSpeedIn(changed->surfaceSpeed,
                                                                     project().displayUnit)) < 0.11;
                 }),
                 QStringLiteral("the operation's page shows it"));
    const auto* tabs = shown<QTabWidget>(window, "operationTabs");
    check.expect(main.tree()->selection().id == opId && tabs && tabs->currentWidget() &&
                     tabs->currentWidget()->objectName() == QStringLiteral("tab_cutting"),
                 QStringLiteral("the same operation and tab are shown"));
    main.undo();
    check.expect(project() == before, QStringLiteral("one Undo takes the edit back"));

    // The list of all tools again, as a user's.
    ToolLibraryDialog(project().tools, ToolLibraryDialog::Mode::ProjectTools).setToolFilter({});

    // A probing operation: its probe.
    const tooling::Tool probe = tooling::makeDefaultTool(tooling::ToolType::Probe, 901);
    change([&](document::Project& p, document::Operation& o) {
        p.tools.tools.push_back(probe);
        o.type = "probe_surface";
        o.toolId = probe.id;
        o.presetId.reset();
    });
    open([&](ToolLibrariesDialog&, ToolLibraryDialog& editor) {
        const ToolLibraryDialogProbe shownTool(editor);
        check.expect(shownTool.currentToolId() == probe.id &&
                         waitUntil([&] { return shownTool.currentToolInSight(); }),
                     QStringLiteral("a probing operation's button opens on its probe"));
    });

    // An operation without a tool has no Tool list either.
    change([](document::Project&, document::Operation& o) {
        o.type = "spindle_transfer";
        o.toolId.reset();
    });
    check.expect(waitUntil([&] { return !button(); }),
                 QStringLiteral("an operation that has no tool has no button"));

    std::printf("edit tool check: %s\n", check.failed() == 0 ? "all ok" : "FAILED");
    std::fflush(stdout);
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
