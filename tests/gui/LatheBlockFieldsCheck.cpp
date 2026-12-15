// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "LatheBlockFieldsCheck.hpp"

#include "LatheFittingsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/document/LatheFitting.hpp>
#include <ocam/document/LatheMachine.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFormLayout>
#include <QLabel>
#include <QStringList>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace ocam::gui {
namespace {

using test::LatheFittingsDialogProbe;

const QString kName = QStringLiteral("MXW20 - Radial Milling Unit (test)");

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
    for (int i = 0; i < 50; ++i) {
        QApplication::processEvents();
        QThread::msleep(10);
    }
}

/// A block as the Wasino MXW20 radial milling unit is, on the generic radial block's model:
/// its tool's axis on the seat's, the nose 15 out, round shanks to 20 mm.
document::FittingPackage radialUnit() {
    document::FittingPackage p = document::builtinFittings()[0];
    p.builtin = false;
    p.fitting.id = Uuid::generate();
    p.fitting.name = kName.toStdString();
    p.fitting.description = "A radial milling unit as the Wasino MXW20 (test).";
    p.fitting.seat = {Vec3::Zero(), Vec3::UnitZ(), "the station's face"};
    p.fitting.mount = {Vec3(0.0, 0.0, 15.0), Vec3::UnitZ(), "the nose, on the tool's axis"};
    p.fitting.overhang = 40.0;
    p.fitting.takes = document::LatheFitting::Takes::Round;
    p.fitting.squareShank.reset();
    p.fitting.roundBar = 20.0;
    p.fitting.mountType = "Wasino LJ milling unit";
    return p;
}

/// The block as the library has it now.
std::optional<document::LatheFitting> inLibrary(const Uuid& id) {
    for (const document::FittingPackage& p : LatheFittingLibrary::load()) {
        if (p.fitting.id == id) {
            return p.fitting;
        }
    }
    return std::nullopt;
}

} // namespace

int checkLatheBlockFields(const QString& directory,
                          const std::function<void(QWidget&)>& keepAside) {
    Check check;
    QDir(directory).mkpath(QStringLiteral("fittings"));
    const QString folder = QDir(directory).filePath(QStringLiteral("fittings"));
    const std::filesystem::path path(folder.toStdU16String());
    std::error_code ec;
    for (const auto& item : std::filesystem::directory_iterator(path, ec)) {
        std::filesystem::remove(item.path(), ec); // a run before left its block
    }
    // Written as a library from before #278 has it: version 2, no "driven".
    const document::FittingPackage unit = radialUnit();
    try {
        Json old = document::toJson(unit.fitting);
        old["version"] = 2;
        old.erase("driven");
        writeFileAtomic(path / (unit.fitting.id.toString() + ".json"), dumpJson(old));
        writeFileAtomic(path / (unit.file.sha256 + ".step"), *unit.file.bytes);
    } catch (const Error& e) {
        std::fprintf(stderr, "library: %s\n", e.what());
        return 3;
    }
    test::setLibraryFolder(QStringLiteral("fittingLibraryFolder"), folder);

    LatheFittingsDialog dialog;
    keepAside(dialog);
    dialog.show();
    if (!dialog.selectByName(kName)) {
        std::fprintf(stderr, "the dialog does not list '%s'\n", kName.toUtf8().constData());
        test::setLibraryFolder(QStringLiteral("fittingLibraryFolder"), {});
        return 3;
    }
    settle();
    auto* takes = dialog.findChild<QComboBox*>(QStringLiteral("fittingTakes"));
    auto* driven = dialog.findChild<QCheckBox*>(QStringLiteral("fittingDriven"));
    auto* onLathe = dialog.findChild<QCheckBox*>(QStringLiteral("fittingOnLathe"));
    if (!takes || !driven || !onLathe) {
        std::fprintf(stderr, "no Tool shank, driven or on-lathe field\n");
        test::setLibraryFolder(QStringLiteral("fittingLibraryFolder"), {});
        return 3;
    }

    // The Tool shank row: its label and its three choices, Round chosen.
    QStringList choices;
    for (int i = 0; i < takes->count(); ++i) {
        choices << takes->itemText(i);
    }
    QString label;
    for (QWidget* w = takes->parentWidget(); w && label.isEmpty(); w = w->parentWidget()) {
        if (auto* form = qobject_cast<QFormLayout*>(w->layout())) {
            if (auto* l = qobject_cast<QLabel*>(form->labelForField(takes))) {
                label = l->text();
            }
        }
    }
    check.expect(label == QStringLiteral("Tool shank"),
                 QStringLiteral("the row is called '%1'").arg(label));
    check.expect(choices == QStringList({QStringLiteral("Square"), QStringLiteral("Round"),
                                         QStringLiteral("Square or round")}),
                 QStringLiteral("Tool shank offers %1").arg(choices.join(QStringLiteral(" / "))));
    check.expect(takes->currentText() == QStringLiteral("Round"),
                 QStringLiteral("the unit takes '%1'").arg(takes->currentText()));

    // A library block from before says nothing: its mount type names a milling unit.
    check.expect(driven->text() == QStringLiteral("Driven (live) tool holder"),
                 QStringLiteral("the driven field is called '%1'").arg(driven->text()));
    check.expect(driven->isChecked() && dialog.current() && dialog.current()->driven,
                 QStringLiteral("a milling unit from before is a driven holder"));

    // The example tool in the preview: a round shank, its tip on the tool mount's axis, out of
    // the nose by the overhang (a square shank stood off to one side before).
    if (const document::LatheFitting* f = dialog.current()) {
        const document::ExampleTool tool = document::exampleTool(*f);
        const Vec3 d = f->mount.direction.normalized();
        const Vec3 off = tool.tip - f->mount.point;
        const double along = off.dot(d);
        const double aside = (off - along * d).norm();
        std::size_t sides = 0;
        for (const sim::ConvexPrism& prism : tool.shank) {
            sides = std::max(sides, prism.lower.size());
        }
        check.expect(tool.round && tool.sizeStated && std::abs(tool.size - 20.0) < 1e-9 &&
                         sides >= 12,
                     QStringLiteral("the example tool has a round shank, %1 mm, %2 sides")
                         .arg(tool.size)
                         .arg(sides));
        check.expect(
            aside < 1e-9 && std::abs(along - f->overhang) < 1e-9,
            QStringLiteral("its tip is on the axis (%1 off), %2 out").arg(aside).arg(along));
    }
    onLathe->setChecked(true);
    settle();
    const QString shot = QDir(directory).filePath(QStringLiteral("lathe_block_fields.png"));
    check.expect(LatheFittingsDialogProbe(dialog).snapshot().save(shot),
                 QStringLiteral("saved %1").arg(shot));
    onLathe->setChecked(false);
    settle();

    // Static, saved; driven again, saved; then Square or round.
    const Uuid id = unit.fitting.id;
    driven->setChecked(false);
    settle();
    QString why;
    check.expect(dialog.saveCurrent(&why) && inLibrary(id) && !inLibrary(id)->driven,
                 QStringLiteral("unticked and saved: static %1").arg(why));
    driven->setChecked(true);
    settle();
    check.expect(dialog.saveCurrent(&why) && inLibrary(id) && inLibrary(id)->driven,
                 QStringLiteral("ticked and saved: driven %1").arg(why));
    takes->setCurrentIndex(2);
    emit takes->activated(2);
    settle();
    check.expect(dialog.current() && dialog.current()->takes == document::LatheFitting::Takes::Both,
                 QStringLiteral("Square or round takes both"));

    test::setLibraryFolder(QStringLiteral("fittingLibraryFolder"), {});
    std::printf("lathe block fields check: %s\n", check.failed() == 0 ? "all ok" : "WRONG");
    std::fflush(stdout);
    return check.failed() == 0 ? 0 : 6;
}

} // namespace ocam::gui
