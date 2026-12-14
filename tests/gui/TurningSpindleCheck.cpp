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

const QString kCss = QStringLiteral("Constant surface speed=param_css");
const QString kLimit = QStringLiteral("Spindle limit (rpm)=param_max_rpm");

/// Whether the tab `key` of the page holds a parameter's field.
bool onTab(PropertyPanel& panel, const char* key, const char* param) {
    const auto* tab = panel.findChild<QWidget*>(QStringLiteral("tab_") + QLatin1String(key));
    return tab && tab->findChild<QWidget*>(QStringLiteral("param_") + QLatin1String(param));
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
    std::optional<Uuid> firstTurning;
    for (const auto& [id, type] : operations) {
        probe.selectOperationById(id);
        settle();
        const QStringList rows = PropertyPanelProbe(*panel).cuttingRows();
        const QString name = QString::fromStdString(type);
        if (type.rfind("turn_", 0) != 0) {
            check.expect(!rows.contains(kCss) && !rows.contains(kLimit) &&
                             !onTab(*panel, "settings", "max_rpm") &&
                             !onTab(*panel, "settings", "css"),
                         name + QStringLiteral(": no spindle limit or constant surface speed"));
            continue;
        }
        firstTurning = firstTurning ? firstTurning : std::optional(id);
        std::printf("%s rows: %s\n", qPrintable(name),
                    qPrintable(rows.join(QStringLiteral(" | "))));
        const qsizetype speed = rows.indexOf(QStringLiteral("Cutting speed=cuttingSpeed"));
        const bool inOrder =
            speed >= 0 && speed + 4 < rows.size() && rows.at(speed + 1) == kCss &&
            rows.at(speed + 2) == kLimit &&
            rows.at(speed + 3) == QStringLiteral("Spindle speed=turningSpindleSpeed") &&
            rows.at(speed + 4).startsWith(QStringLiteral("Feed per revolution"));
        check.expect(inOrder, name + QStringLiteral(": Cutting speed, Constant surface speed, "
                                                    "Spindle limit, Spindle speed, Feed per "
                                                    "revolution on the Cutting tab"));
        check.expect(onTab(*panel, "cutting", "max_rpm") && onTab(*panel, "cutting", "css") &&
                         !onTab(*panel, "settings", "max_rpm") && !onTab(*panel, "settings", "css"),
                     name + QStringLiteral(": neither field on the Settings tab"));
        const QString text = PropertyPanelProbe(*panel).turningSpindleSpeed();
        std::printf("%s spindle speed: %s\n", qPrintable(name), qPrintable(text));
        check.expect(text.contains(QStringLiteral("capped at 3000 rpm, the spindle limit")) &&
                         text.contains(QStringLiteral("Ø")),
                     name + QStringLiteral(": the spindle speed shows the limit and where"));
    }
    if (!firstTurning) {
        check.expect(false, QStringLiteral("the project has a turning operation"));
        return 1;
    }
    // The box sets the saved value, and the spindle speed follows it.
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
    const QString constant = PropertyPanelProbe(*panel).turningSpindleSpeed();
    std::printf("css off: %s\n", qPrintable(constant));
    check.expect(constant.startsWith(QStringLiteral("Constant (G97)")),
                 QStringLiteral("off, the spindle speed is constant (G97)"));
    // Above the machine's spindle max: said where the limit is set.
    probe.modify("Spindle limit above the machine's", [&](document::Project& p) {
        if (document::Operation* o = p.findOperation(*firstTurning)) {
            o->parameters["max_rpm"] = 100000;
        }
    });
    settle();
    const QString above = PropertyPanelProbe(*panel).turningSpindleSpeed();
    std::printf("above the machine: %s\n", qPrintable(above));
    check.expect(above.contains(QStringLiteral("capped at 100000 rpm")) &&
                     above.contains(QStringLiteral("toolpaths are not generated")),
                 QStringLiteral("a limit above the machine's says toolpaths are not generated"));
    // Out of its range, as a file can hold it: the page is built, and the row says why.
    probe.modify("Spindle limit out of range", [&](document::Project& p) {
        if (document::Operation* o = p.findOperation(*firstTurning)) {
            o->parameters["max_rpm"] = 0;
        }
    });
    settle();
    const QString outOfRange = PropertyPanelProbe(*panel).turningSpindleSpeed();
    std::printf("out of range: %s\n", qPrintable(outOfRange));
    const QStringList built = PropertyPanelProbe(*panel).cuttingRows();
    check.expect(outOfRange.contains(QStringLiteral("max_rpm")) &&
                     outOfRange.contains(QStringLiteral("outside")) &&
                     built.contains(QStringLiteral("Coolant=operationCoolant")),
                 QStringLiteral("a limit of 0 is said in the row, and the page is built"));
    return check.failed() == 0 ? 0 : 1;
}

} // namespace ocam::gui
