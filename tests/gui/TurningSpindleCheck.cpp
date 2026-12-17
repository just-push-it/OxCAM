// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "TurningSpindleCheck.hpp"

#include "MainWindow.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Project.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStringList>
#include <QWidget>
#include <cmath>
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
const QString kVcAtRpm = QStringLiteral("Cutting speed=turningCuttingSpeed");
constexpr double kPi = 3.14159265358979323846;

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

/// Sets the field to `value` as typed: a spin box's value, the page drawn again after it.
void typeInto(QWidget* field, double value) {
    if (auto* d = qobject_cast<QDoubleSpinBox*>(field)) {
        d->setValue(value);
    } else if (auto* i = qobject_cast<QSpinBox*>(field)) {
        i->setValue(static_cast<int>(value));
    }
    settle();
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
    std::optional<Uuid> thread;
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
            // Always a constant rpm: the Spindle speed with the cutting speed it gives (#291),
            // not the preset's cutting speed, and no choice.
            thread = thread ? thread : std::optional(id);
            check.expect(!rows.contains(kVc) && !rows.contains(kCss) && !rows.contains(kLimit) &&
                             inOrder(rows, {kVcAtRpm, kRpm}) &&
                             !onTab(*panel, "settings", "spindle_rpm"),
                         name + QStringLiteral(": Cutting speed at the rpm, Spindle speed; no "
                                               "preset cutting speed, constant surface speed or "
                                               "limit"));
            continue;
        }
        firstTurning = firstTurning ? firstTurning : std::optional(id);
        check.expect(inOrder(rows, {kVc, kCss, kLimit, kFeed}) && !rows.contains(kRpm) &&
                         !rows.contains(kVcAtRpm) && !onTab(*panel, "settings", "max_rpm") &&
                         !onTab(*panel, "settings", "css"),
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
    check.expect(inOrder(off, {kCss, kVcAtRpm, kRpm, kFeed}) && !off.contains(kVc) &&
                     !off.contains(kLimit),
                 QStringLiteral("off: Constant surface speed, Cutting speed at the rpm, Spindle "
                                "speed, Feed per revolution; no preset cutting speed or limit"));
    // The cutting speed and the Spindle speed are one value at the diameter shown (#291), both
    // ways: a cutting speed typed sets the whole rpm it comes to and shows that rpm's back; an
    // rpm typed shows its cutting speed. Only the rpm is saved, and the post turns at it.
    const auto linked = [&](const Uuid& id, double vcTyped, int rpmTyped) {
        probe.selectOperationById(id);
        settle();
        const document::Document& d = *probe.document();
        const document::Setup* owner = nullptr;
        const document::Operation* op = d.project().findOperation(id, &owner);
        const QString name = op ? QString::fromStdString(op->type) : QStringLiteral("?");
        double diameter = 0.0;
        try {
            CancelToken cancel;
            diameter = document::constantRpmDiameter(d, *owner, *op, cancel);
        } catch (const Error& e) {
            std::printf("%s: no diameter: %s\n", qPrintable(name), e.what());
        }
        const auto savedRpm = [&] {
            const document::Operation* o = probe.document()->project().findOperation(id);
            return o && o->parameters.contains("spindle_rpm")
                       ? o->parameters.at("spindle_rpm").get<int>()
                       : -1;
        };
        // m/min at the diameter for an rpm (the fixtures are in mm).
        const auto vcAt = [&](int rpm) {
            return rpm * kPi * diameter / 1000.0;
        };
        const QString problem = PropertyPanelProbe(*panel).turningCuttingSpeedProblem();
        const QStringList texts = PropertyPanelProbe(*panel).turningCuttingSpeedTexts();
        std::printf("%s: diameter %.4f mm, problem '%s', other texts '%s'\n", qPrintable(name),
                    diameter, qPrintable(problem), qPrintable(texts.join(QStringLiteral("|"))));
        check.expect(diameter > 0.0 && problem.isEmpty(),
                     name + QStringLiteral(": the cutting speed has no problem"));
        check.expect(texts.isEmpty(),
                     name + QStringLiteral(": nothing is written next to the cutting speed"));
        QDoubleSpinBox* vc = PropertyPanelProbe(*panel).turningCuttingSpeed();
        check.expect(vc && vc->isEnabled() && std::abs(vc->value() - vcAt(savedRpm())) < 0.051,
                     name + QStringLiteral(": the cutting speed is the Spindle speed's"));
        if (!vc || diameter <= 0.0) {
            return;
        }
        typeInto(vc, vcTyped);
        const int expected = static_cast<int>(std::lround(vcTyped * 1000.0 / (kPi * diameter)));
        vc = PropertyPanelProbe(*panel).turningCuttingSpeed();
        std::printf("%s: typed %.1f m/min: %d rpm saved, %.2f m/min shown\n", qPrintable(name),
                    vcTyped, savedRpm(), vc ? vc->value() : -1.0);
        check.expect(savedRpm() == expected && vc && std::abs(vc->value() - vcAt(expected)) < 0.051,
                     name + QStringLiteral(": a cutting speed typed sets the whole rpm and shows "
                                           "its cutting speed"));
        typeInto(panel->findChild<QWidget*>(QStringLiteral("param_spindle_rpm")), rpmTyped);
        vc = PropertyPanelProbe(*panel).turningCuttingSpeed();
        std::printf("%s: typed %d rpm: %d rpm saved, %.2f m/min shown\n", qPrintable(name),
                    rpmTyped, savedRpm(), vc ? vc->value() : -1.0);
        check.expect(savedRpm() == rpmTyped && vc && std::abs(vc->value() - vcAt(rpmTyped)) < 0.051,
                     name + QStringLiteral(": an rpm typed shows its cutting speed"));
    };
    // What the setup's post turns at, G97 S, for each rpm.
    const auto posted = [&](const Uuid& id, int rpm) {
        const document::Document& d = *probe.document();
        const document::Setup* owner = nullptr;
        d.project().findOperation(id, &owner);
        CancelToken cancel;
        NullProgress progress;
        const document::PostOutput out = document::postSetup(
            d, owner->id, document::machineFor(d.project(), *owner), cancel, progress);
        if (!out.ok()) {
            std::printf("not posted: %s\n", out.errors.front().c_str());
            return false;
        }
        const QRegularExpression g97(QStringLiteral("G97\\b[^\\n]*\\bS%1\\b").arg(rpm));
        return g97.match(QString::fromStdString(out.gcode)).hasMatch();
    };
    linked(*firstTurning, 150.0, 1111);
    if (thread) {
        linked(*thread, 60.0, 777);
    }
    check.expect(posted(*firstTurning, 1111) && (!thread || posted(*thread, 777)),
                 QStringLiteral("the posted G97 S is the Spindle speed shown"));
    // Ticked again: back as it was.
    probe.selectOperationById(*firstTurning);
    settle();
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
