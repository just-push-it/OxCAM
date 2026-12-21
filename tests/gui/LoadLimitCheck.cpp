// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "LoadLimitCheck.hpp"

#include "MainWindow.hpp"
#include "PropertyPanel.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/document/Project.hpp>

#include <QApplication>
#include <QDoubleSpinBox>
#include <QStringList>
#include <QWidget>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace ocam::gui {
namespace {

int failed = 0;

void expect(bool ok, const char* what) {
    std::printf("%s: %s\n", what, ok ? "ok" : "FAILED");
    std::fflush(stdout);
    failed += ok ? 0 : 1;
}

void settle() {
    for (int i = 0; i < 10; ++i) {
        QApplication::processEvents();
    }
}

constexpr double kPi = 3.14159265358979323846;

bool hasRadialDepth(const QStringList& rows) {
    return std::any_of(rows.begin(), rows.end(), [](const QString& row) {
        return row.startsWith(QStringLiteral("Radial depth"));
    });
}

} // namespace

int checkLoadLimit(MainWindow& window) {
    using test::MainWindowProbe;
    using test::PropertyPanelProbe;
    failed = 0;
    MainWindowProbe probe(window);
    PropertyPanel* panel = probe.propertyPanel();
    const document::Document* doc = probe.document();
    if (!panel || !doc) {
        std::fprintf(stderr, "no property panel or document\n");
        return 1;
    }
    std::optional<Uuid> rough;
    std::optional<Uuid> other;
    for (const document::Setup& s : doc->project().setups) {
        for (const document::Operation& o : s.operations) {
            if (o.type == "zlevel_rough" && !rough) {
                rough = o.id;
            } else if (o.type != "zlevel_rough" && o.toolId && !other) {
                other = o.id;
            }
        }
    }
    if (!rough) {
        expect(false, "the project has 3D roughing");
        return 1;
    }
    // As a new operation: neither set.
    probe.modify("Unset the load limit", [&](document::Project& p) {
        document::Operation* o = p.findOperation(*rough);
        o->parameters.erase("load_limit");
        o->parameters.erase("max_engagement");
        o->presetOverrides.radialDepth.reset();
    });
    probe.selectOperationById(*rough);
    settle();
    const document::Operation* op = probe.document()->project().findOperation(*rough);
    const tooling::Tool* tool = probe.document()->project().tools.findTool(*op->toolId);
    const tooling::CuttingPreset* preset = tool->findPreset(*op->presetId);
    const double r = 0.5 * tool->mill.diameter;
    const double radial = std::min(preset->radialDepth, 2.0 * r);
    const auto field = [&](const char* key) {
        return panel->findChild<QDoubleSpinBox*>(QStringLiteral("param_") + QLatin1String(key));
    };
    const auto degreesOf = [&](double width) {
        return std::acos(1.0 - width / r) * 180.0 / kPi;
    };
    const auto saved = [&]() -> std::optional<double> {
        const document::Operation* o = probe.document()->project().findOperation(*rough);
        if (!o || !o->parameters.contains("load_limit")) {
            return std::nullopt;
        }
        return o->parameters.at("load_limit").get<double>();
    };
    QDoubleSpinBox* load = field("load_limit");
    QDoubleSpinBox* angle = field("max_engagement");
    std::printf("tool %.3f mm, preset radial depth %.3f mm; shown %.3f mm, %.2f deg\n", 2.0 * r,
                preset->radialDepth, load ? load->value() : -1.0, angle ? angle->value() : -1.0);
    expect(load && angle && std::abs(load->value() - radial) < 0.0011 &&
               std::abs(angle->value() - degreesOf(radial)) < 0.011,
           "unset: Load limit is the preset's radial depth, Largest engagement its angle");
    const QStringList rows = PropertyPanelProbe(*panel).cuttingRows();
    std::printf("cutting rows: %s\n", qPrintable(rows.join(QStringLiteral(" | "))));
    expect(!hasRadialDepth(rows), "3D roughing's Cutting tab has no Radial depth");
    if (other) {
        probe.selectOperationById(*other);
        settle();
        expect(hasRadialDepth(PropertyPanelProbe(*panel).cuttingRows()),
               "another milling operation's Cutting tab has Radial depth");
        probe.selectOperationById(*rough);
        settle();
    }
    // An angle typed: its width is saved, and shown as the Load limit.
    if (QDoubleSpinBox* a = field("max_engagement")) {
        a->setValue(140.0);
        settle();
    }
    const double width140 = r * (1.0 - std::cos(140.0 * kPi / 180.0));
    load = field("load_limit");
    std::printf("140 deg typed: %.4f mm saved, %.3f mm shown\n", saved().value_or(-1.0),
                load ? load->value() : -1.0);
    expect(saved() && std::abs(*saved() - width140) < 1e-6 && load &&
               std::abs(load->value() - width140) < 0.0011,
           "an angle typed saves its width and shows it as the Load limit");
    // A width typed: saved as it is, and its angle shown.
    if (QDoubleSpinBox* l = field("load_limit")) {
        l->setValue(0.5 * r);
        settle();
    }
    angle = field("max_engagement");
    std::printf("%.3f mm typed: %.4f mm saved, %.2f deg shown\n", 0.5 * r, saved().value_or(-1.0),
                angle ? angle->value() : -1.0);
    expect(saved() && std::abs(*saved() - 0.5 * r) < 1e-6 && angle &&
               std::abs(angle->value() - degreesOf(0.5 * r)) < 0.011,
           "a width typed is saved and shows its angle");
    const document::Operation* after = probe.document()->project().findOperation(*rough);
    expect(after && !after->parameters.contains("max_engagement"), "the angle is never saved");
    return failed;
}

} // namespace ocam::gui
