// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ToolTypesCheck.hpp"

#include "ToolLibraryDialog.hpp"
#include "Translations.hpp"
#include "probes/Probes.hpp"

#include <ocam/tooling/ToolLibrary.hpp>
#include <ocam/tooling/TurningHolder.hpp>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QMenu>
#include <QPixmap>
#include <algorithm>
#include <cstdio>

namespace ocam::gui {
namespace {

bool sortedByName(const QStringList& names) {
    return std::is_sorted(names.begin(), names.end(), [](const QString& a, const QString& b) {
        return QString::localeAwareCompare(a.toLower(), b.toLower()) < 0;
    });
}

/// The combo's entries from `first` up to the next separator or the end.
QStringList entries(const QComboBox& combo, int first) {
    QStringList names;
    for (int i = first; i < combo.count() && !combo.itemText(i).isEmpty(); ++i) {
        names << combo.itemText(i);
    }
    return names;
}

/// Opens the combo's list with every entry in view and saves it.
bool saveList(QComboBox& combo, const QString& png) {
    combo.setMaxVisibleItems(combo.count());
    combo.showPopup();
    QApplication::processEvents();
    const bool saved = combo.view()->window()->grab().save(png);
    combo.hidePopup();
    return saved;
}

} // namespace

int checkToolTypes(const QString& directory) {
    int failed = 0;
    const auto expect = [&failed](bool ok, const QString& what) {
        std::printf("%s: %s\n", what.toUtf8().constData(), ok ? "ok" : "FAILED");
        failed += ok ? 0 : 1;
    };
    QDir().mkpath(directory);
    const QDir dir(directory);

    // One tool of each type, numbered from 1 in allToolTypes() order.
    const auto& types = tooling::allToolTypes();
    tooling::ToolLibrary library;
    for (const tooling::ToolType type : types) {
        library.tools.push_back(
            tooling::makeDefaultTool(type, static_cast<int>(library.tools.size()) + 1));
    }
    ToolLibraryDialog dialog(library, ToolLibraryDialog::Mode::LibraryFile);
    dialog.resize(1200, 800);
    dialog.setToolFilter({}); // whatever an earlier run left in the settings
    dialog.show();
    QApplication::processEvents();
    test::ToolLibraryDialogProbe probe(dialog);

    // The filter: All types, the families, a separator, the types.
    QComboBox& filter = *probe.typeFilter();
    const QStringList families = entries(filter, 1);
    const QStringList filterTypes = entries(filter, static_cast<int>(families.size()) + 2);
    expect(filter.currentIndex() == 0 && filter.itemData(0).toString().isEmpty(),
           QStringLiteral("the filter starts with every type, and shows it"));
    expect(families.size() == 4 && sortedByName(families), QStringLiteral("families sorted"));
    expect(filterTypes.size() == static_cast<qsizetype>(types.size()) && sortedByName(filterTypes),
           QStringLiteral("filter types sorted"));
    expect(saveList(filter, dir.filePath(QStringLiteral("filter.png"))),
           QStringLiteral("filter picture"));
    for (std::size_t i = 0; i < types.size(); ++i) {
        const QString name = trToolType(types[i]);
        filter.setCurrentIndex(filter.findText(name));
        const QStringList shown = probe.toolLines();
        expect(shown.size() == 1 &&
                   shown.front().startsWith(QStringLiteral("T%1  ").arg(static_cast<int>(i) + 1)),
               QStringLiteral("filter by ") + name);
    }
    filter.setCurrentIndex(0);
    expect(probe.toolLines().size() == static_cast<qsizetype>(types.size()),
           QStringLiteral("all types shown again"));

    // The Type field: it shows each tool's own type, and a pick sets the type picked.
    QComboBox& field = *probe.typeField();
    expect(field.count() == static_cast<int>(types.size()) && sortedByName(entries(field, 0)),
           QStringLiteral("Type field sorted"));
    for (std::size_t i = 0; i < types.size(); ++i) {
        const QString name = trToolType(types[i]);
        expect(probe.selectToolNumber(static_cast<int>(i) + 1) && field.currentText() == name,
               QStringLiteral("Type field shows ") + name);
    }
    expect(probe.selectToolNumber(1), QStringLiteral("tool 1 selected"));
    expect(saveList(field, dir.filePath(QStringLiteral("type_field.png"))),
           QStringLiteral("Type field picture"));
    const int drill = field.findText(trToolType(tooling::ToolType::Drill));
    field.setCurrentIndex(drill);
    expect(probe.currentTool() && probe.currentTool()->type == tooling::ToolType::Drill,
           QStringLiteral("Type field sets the type picked"));

    // The New Tool menu: every type and the solid boring bar.
    QMenu* menu = probe.newToolMenu();
    expect(menu != nullptr, QStringLiteral("New Tool has a menu"));
    if (menu) {
        QStringList names;
        for (const QAction* action : menu->actions()) {
            names << action->text();
        }
        expect(names.size() == static_cast<qsizetype>(types.size()) + 1 && sortedByName(names),
               QStringLiteral("New Tool menu sorted"));
        menu->popup(dialog.mapToGlobal(QPoint(0, 0)));
        QApplication::processEvents();
        expect(menu->grab().save(dir.filePath(QStringLiteral("new_tool.png"))),
               QStringLiteral("New Tool menu picture"));
        menu->hide();
        for (QAction* action : menu->actions()) {
            const Uuid before = probe.currentToolId();
            action->trigger();
            const tooling::Tool* added = probe.currentTool();
            const bool isNew = added && added->id != before;
            const auto type = std::find_if(types.begin(), types.end(), [&](tooling::ToolType t) {
                return trToolType(t) == action->text();
            });
            // The solid boring bar is no type of its own: a turning insert with solid geometry.
            const bool solidBar = action->text() == ToolLibraryDialog::tr("Solid boring bar");
            const bool right = isNew && added->solid.has_value() == solidBar &&
                               (solidBar ? added->type == tooling::makeSolidBoringBar(1).type
                                         : type != types.end() && added->type == *type);
            expect(right, QStringLiteral("New Tool > ") + action->text());
        }
    }

    // With no tool, the disabled Type field shows the type it always has.
    ToolLibraryDialog empty(tooling::ToolLibrary{}, ToolLibraryDialog::Mode::LibraryFile);
    expect(test::ToolLibraryDialogProbe(empty).typeField()->currentText() ==
               trToolType(types.front()),
           QStringLiteral("Type field with no tool"));

    std::printf("tool types check: %s\n", failed == 0 ? "all ok" : "FAILED");
    return failed == 0 ? 0 : 1;
}

} // namespace ocam::gui
