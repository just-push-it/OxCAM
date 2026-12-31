// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ViewColors.hpp"

#include <QSettings>

namespace ocam::gui {
namespace {

QString settingsKey(const char* key) {
    return QStringLiteral("colors/") + QString::fromLatin1(key);
}

} // namespace

view::Colors ViewColors::sceneColors() const {
    const auto rgb = [](const QColor& c) {
        return static_cast<std::uint32_t>(c.rgb() & 0xFFFFFFu);
    };
    view::Colors c;
    c.part = rgb(part);
    c.partThroughStock = rgb(partThroughStock);
    c.fixture = rgb(fixture);
    c.stock = rgb(stock);
    c.stockBox = rgb(stockBox);
    c.rapid = rgb(rapid);
    c.cut = rgb(cut);
    c.plunge = rgb(plunge);
    c.ramp = rgb(ramp);
    c.lead = rgb(lead);
    c.link = rgb(link);
    c.probe = rgb(probe);
    c.selected = rgb(selected);
    c.hover = rgb(hover);
    c.geometry = rgb(geometry);
    c.backgroundTop = rgb(backgroundTop);
    c.backgroundBottom = rgb(backgroundBottom);
    return c;
}

const std::vector<ViewColors::Entry>& ViewColors::entries() {
    static const std::vector<Entry> all = {
        {"part", QT_TRANSLATE_NOOP("ViewColors", "Model"), QT_TRANSLATE_NOOP("ViewColors", "Part"),
         &ViewColors::part},
        {"partThroughStock", QT_TRANSLATE_NOOP("ViewColors", "Model"),
         QT_TRANSLATE_NOOP("ViewColors", "Part under transparent stock"),
         &ViewColors::partThroughStock},
        {"fixture", QT_TRANSLATE_NOOP("ViewColors", "Model"),
         QT_TRANSLATE_NOOP("ViewColors", "Fixtures"), &ViewColors::fixture},
        {"stock", QT_TRANSLATE_NOOP("ViewColors", "Stock"),
         QT_TRANSLATE_NOOP("ViewColors", "Remaining stock (simulation)"), &ViewColors::stock},
        {"stockBox", QT_TRANSLATE_NOOP("ViewColors", "Stock"),
         QT_TRANSLATE_NOOP("ViewColors", "Setup stock"), &ViewColors::stockBox},
        {"rapid", QT_TRANSLATE_NOOP("ViewColors", "Toolpaths"),
         QT_TRANSLATE_NOOP("ViewColors", "Rapid moves"), &ViewColors::rapid},
        {"cut", QT_TRANSLATE_NOOP("ViewColors", "Toolpaths"),
         QT_TRANSLATE_NOOP("ViewColors", "Cutting moves"), &ViewColors::cut},
        {"plunge", QT_TRANSLATE_NOOP("ViewColors", "Toolpaths"),
         QT_TRANSLATE_NOOP("ViewColors", "Plunges"), &ViewColors::plunge},
        {"ramp", QT_TRANSLATE_NOOP("ViewColors", "Toolpaths"),
         QT_TRANSLATE_NOOP("ViewColors", "Ramps and helixes"), &ViewColors::ramp},
        {"lead", QT_TRANSLATE_NOOP("ViewColors", "Toolpaths"),
         QT_TRANSLATE_NOOP("ViewColors", "Lead-ins and lead-outs"), &ViewColors::lead},
        {"link", QT_TRANSLATE_NOOP("ViewColors", "Toolpaths"),
         QT_TRANSLATE_NOOP("ViewColors", "Links"), &ViewColors::link},
        {"probe", QT_TRANSLATE_NOOP("ViewColors", "Toolpaths"),
         QT_TRANSLATE_NOOP("ViewColors", "Probe moves"), &ViewColors::probe},
        {"selected", QT_TRANSLATE_NOOP("ViewColors", "Selection"),
         QT_TRANSLATE_NOOP("ViewColors", "Selected faces and edges"), &ViewColors::selected},
        {"hover", QT_TRANSLATE_NOOP("ViewColors", "Selection"),
         QT_TRANSLATE_NOOP("ViewColors", "Under the cursor"), &ViewColors::hover},
        {"geometry", QT_TRANSLATE_NOOP("ViewColors", "Selection"),
         QT_TRANSLATE_NOOP("ViewColors", "An operation's geometry"), &ViewColors::geometry},
        {"backgroundTop", QT_TRANSLATE_NOOP("ViewColors", "Background"),
         QT_TRANSLATE_NOOP("ViewColors", "Top"), &ViewColors::backgroundTop},
        {"backgroundBottom", QT_TRANSLATE_NOOP("ViewColors", "Background"),
         QT_TRANSLATE_NOOP("ViewColors", "Bottom"), &ViewColors::backgroundBottom},
    };
    return all;
}

ViewColors ViewColors::load() {
    ViewColors colors;
    const QSettings settings;
    for (const Entry& e : entries()) {
        const QColor saved(settings.value(settingsKey(e.key)).toString());
        if (saved.isValid()) {
            colors.*e.field = saved;
        }
    }
    return colors;
}

void ViewColors::save() const {
    QSettings settings;
    const ViewColors defaults;
    for (const Entry& e : entries()) {
        // Only colours changed from the defaults, so new defaults reach everyone else.
        if (this->*e.field == defaults.*e.field) {
            settings.remove(settingsKey(e.key));
        } else {
            settings.setValue(settingsKey(e.key), (this->*e.field).name());
        }
    }
}

} // namespace ocam::gui
