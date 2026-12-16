// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TurningSpindleCheck.hpp"

#include "MainWindow.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Project.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QStringList>
#include <QWidget>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ocam::gui {
namespace {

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
    for (int i = 0; i < 10; ++i) {
        QApplication::processEvents();
    }
}

const QString kVc = QStringLiteral("Cutting speed=cuttingSpeed");
const QString kCss = QStringLiteral("Constant surface speed=param_css");
const QString kLimit = QStringLiteral("Spindle limit (rpm)=param_max_rpm");
const QString kRpm = QStringLiteral("Spindle speed (rpm)=param_spindle_rpm");

/// Whether the tab `key` of the page holds a parameter's field.
bool onTab(PropertyPanel& panel, const char* key, const char* param) {
    const auto* tab = panel.findChild<QWidget*>(QStringLiteral("tab_") + QLatin1String(key));
    return tab && tab->findChild<QWidget*>(QStringLiteral("param_") + QLatin1String(param));
}

/// Whether `rows` has `run` one after the other.
bool inOrder(const QStringList& rows, const QStringList& run) {
    const qsizetype at = rows.indexOf(run.front());
    if (at < 0 || at + run.size() > rows.size()) {
        return false;
    }
    for (qsizetype k = 1; k < run.size(); ++k) {
        if (!rows.at(at + k).startsWith(run.at(k))) {
            return false;
        }
    }
    return true;
}

} // namespace

int checkTurningSpindle(MainWindow& window) {
    using test::MainWindowProbe;
    using test::PropertyPanelProbe;
    Check check;
    MainWindowProbe probe(window);
    PropertyPanel* panel = probe.propertyPanel();
    const document::Document* doc = probe.document();
    if (!panel || !doc) {
        std::fprintf(stderr, "no property panel or document\n");
        return 1;
    }
    std::vector<std::pair<Uuid, std::string>> operations;
    for (const document::Setup& s : doc->project().setups) {
        for (const document::Operation& o : s.operations) {
            operations.emplace_back(o.id, o.type);
        }
    }
    const QString kFeed = QStringLiteral("Feed per revolution");
    std::optional<Uuid> firstTurning;
    for (const auto& [id, type] : operations) {
        probe.selectOperationById(id);
        settle();
        const QStringList rows = PropertyPanelProbe(*panel).cuttingRows();
        const QString name = QString::fromStdString(type);
        if (type.rfind("turn_", 0) != 0) {
            check.expect(!rows.contains(kCss) && !rows.contains(kLimit) && !rows.contains(kRpm) &&
                             !onTab(*panel, "settings", "max_rpm") &&
                             !onTab(*panel, "settings", "css") &&
                             !onTab(*panel, "settings", "spindle_rpm"),
                         name + QStringLiteral(": no spindle settings of turning"));
            continue;
        }
        std::printf("%s rows: %s\n", qPrintable(name),
                    qPrintable(rows.join(QStringLiteral(" | "))));
        check.expect(!rows.contains(QStringLiteral("Spindle speed=turningSpindleSpeed")),
                     name + QStringLiteral(": no Spindle speed text"));
        if (type == "turn_thread") {
            // Always a constant rpm: the Spindle speed, without the cutting speed or a choice.
            check.expect(!rows.contains(kVc) && !rows.contains(kCss) && !rows.contains(kLimit) &&
                             rows.contains(kRpm) && !onTab(*panel, "settings", "spindle_rpm"),
                         name + QStringLiteral(": Spindle speed, no cutting speed, constant "
                                               "surface speed or limit"));
            continue;
        }
        firstTurning = firstTurning ? firstTurning : std::optional(id);
        check.expect(inOrder(rows, {kVc, kCss, kLimit, kFeed}) && !rows.contains(kRpm) &&
                         !onTab(*panel, "settings", "max_rpm") && !onTab(*panel, "settings", "css"),
                     name + QStringLiteral(": Cutting speed, Constant surface speed, Spindle "
                                           "limit, Feed per revolution; no Spindle speed"));
    }
    if (!firstTurning) {
        check.expect(false, QStringLiteral("the project has a turning operation"));
        return 1;
    }
    // Unticked, the operation turns at the Spindle speed it sets: no limit, no cutting speed.
    probe.selectOperationById(*firstTurning);
    settle();
    auto* css = panel->findChild<QCheckBox*>(QStringLiteral("param_css"));
    const auto saved = [&](const char* key) {
        const document::Operation* o = probe.document()->project().findOperation(*firstTurning);
        return o && o->parameters.contains(key) ? o->parameters.at(key) : Json();
    };
    if (css && css->isChecked()) {
        css->click();
        settle();
    }
    check.expect(saved("css") == Json(false), QStringLiteral("unticked, css is saved off"));
    const QStringList off = PropertyPanelProbe(*panel).cuttingRows();
    std::printf("css off: %s\n", qPrintable(off.join(QStringLiteral(" | "))));
    check.expect(inOrder(off, {kCss, kRpm, kFeed}) && !off.contains(kVc) && !off.contains(kLimit),
                 QStringLiteral("off: Constant surface speed, Spindle speed, Feed per revolution; "
                                "no cutting speed or limit"));
    // Ticked again: back as it was.
    css = panel->findChild<QCheckBox*>(QStringLiteral("param_css"));
    if (css && !css->isChecked()) {
        css->click();
        settle();
    }
    const QStringList on = PropertyPanelProbe(*panel).cuttingRows();
    check.expect(saved("css") == Json(true) && inOrder(on, {kVc, kCss, kLimit, kFeed}) &&
                     !on.contains(kRpm),
                 QStringLiteral("ticked again: the cutting speed and the limit, no Spindle speed"));
    // Out of its range, as a file can hold it: the page is still built.
    probe.modify("Spindle limit out of range", [&](document::Project& p) {
        if (document::Operation* o = p.findOperation(*firstTurning)) {
            o->parameters["max_rpm"] = 0;
        }
    });
    settle();
    const QStringList built = PropertyPanelProbe(*panel).cuttingRows();
    check.expect(built.contains(QStringLiteral("Coolant=operationCoolant")),
                 QStringLiteral("with a limit of 0 the page is built"));
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
