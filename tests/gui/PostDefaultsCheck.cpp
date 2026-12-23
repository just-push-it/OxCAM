// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostDefaultsCheck.hpp"

#include "PostLibrary.hpp"
#include "PostOptionsForm.hpp"
#include "PostsCheckSupport.hpp"
#include "PostsDialog.hpp"
#include "probes/Probes.hpp"

#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/PostFolder.hpp>

#include <QDoubleSpinBox>
#include <QLabel>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <filesystem>
#include <string>

namespace ocam::gui {

using test::PostsDialogProbe;
using namespace test::posts;

namespace {

const QString kLineNumbers = QStringLiteral("Line numbers");

} // namespace

int checkPostDefaults(MainWindow& window, const QString& directory) {
    Check check("post defaults");
    const EmptyLibraries libraries(directory);
    check.expect(libraries.ok(), QStringLiteral("empty libraries of the check's own"));
    if (!libraries.ok()) {
        return check.finish();
    }
    const std::filesystem::path folder = postsFolder();

    // Defaults kept in the settings move to their files; a file that is there stays.
    post::writePostDefaults(folder, "fanuc-generic-mill", {{"optionalStop", true}});
    // Something at a file's path that is not defaults keeps the settings' value.
    std::filesystem::create_directories(post::postDefaultsFile(folder, "masso-g3-lathe"));
    {
        QSettings settings;
        settings.setValue(QStringLiteral("postDefaults/masso-g3-lathe"),
                          QStringLiteral(R"({"lineNumbers": true})"));
        settings.setValue(QStringLiteral("postDefaults/haas-classic-mill"),
                          QStringLiteral(R"({"lineNumbers": true})"));
        settings.setValue(QStringLiteral("postDefaults/fanuc-generic-mill"),
                          QStringLiteral(R"({"optionalStop": false})"));
    }
    PostLibrary::moveDefaultsOutOfSettings();
    check.expect(post::readPostDefaults(folder, "haas-classic-mill") == Json{{"lineNumbers", true}},
                 QStringLiteral("the settings' defaults are written to their file"));
    check.expect(post::readPostDefaults(folder, "fanuc-generic-mill") ==
                     Json{{"optionalStop", true}},
                 QStringLiteral("a file that was there already stays as it is"));
    {
        QSettings settings;
        settings.beginGroup(QStringLiteral("postDefaults"));
        check.expect(settings.childKeys() == QStringList{QStringLiteral("masso-g3-lathe")},
                     QStringLiteral("and the settings have none left but the one with a folder "
                                    "at its file's path"));
        settings.remove(QStringLiteral("masso-g3-lathe"));
    }
    std::filesystem::remove(post::postDefaultsFile(folder, "masso-g3-lathe"));

    // Saving defaults drops a value the settings kept (one that could not be moved), which
    // would otherwise come back at the next start.
    QSettings().setValue(QStringLiteral("postDefaults/masso-g3-mill"), QStringLiteral("{}"));
    PostLibrary::setUserDefaults("masso-g3-mill", Json::object());
    check.expect(!QSettings().contains(QStringLiteral("postDefaults/masso-g3-mill")),
                 QStringLiteral("saving defaults removes the settings' old value"));

    // The Posts manager shows a post's options from your defaults.
    PostsDialog& dialog = openPosts(window);
    PostsDialogProbe probe(dialog);
    check.expect(probe.select(QStringLiteral("Built in"), "haas-classic-mill") &&
                     probe.optionsShown(),
                 QStringLiteral("a built-in post's options are shown"));
    check.expect(probe.optionValues().value("lineNumbers", false) &&
                     probe.optionSource(kLineNumbers) == PostsDialog::tr("your default"),
                 QStringLiteral("from your defaults (%1)").arg(probe.optionSource(kLineNumbers)));
    check.expect(probe.postDefaultsOffered(), QStringLiteral("Use Post's Defaults is offered"));

    // A change stays while the folder is read again, and is saved with every option.
    check.expect(probe.setOption(kLineNumbers, false) &&
                     probe.optionSource(kLineNumbers) == PostOptionsForm::tr("changed"),
                 QStringLiteral("Line numbers cleared in the form"));
    probe.reload();
    check.expect(!probe.optionValues().value("lineNumbers", true),
                 QStringLiteral("the change stays when the folder is read again"));
    QString why;
    check.expect(probe.saveDefaults(&why), QStringLiteral("Save as My Defaults %1").arg(why));
    const Json saved = PostLibrary::userDefaults("haas-classic-mill");
    check.expect(saved == probe.optionValues() && saved.value("lineNumbers", true) == false &&
                     saved.contains("units"),
                 QStringLiteral("every program option is saved: %1")
                     .arg(QString::fromStdString(saved.dump())));
    check.expect(probe.optionSource(kLineNumbers) == PostsDialog::tr("your default"),
                 QStringLiteral("and shown as your default"));

    // Use Post's Defaults removes them.
    why.clear();
    check.expect(probe.usePostDefaults(&why) &&
                     !std::filesystem::exists(post::postDefaultsFile(folder, "haas-classic-mill")),
                 QStringLiteral("Use Post's Defaults removes the file %1").arg(why));
    check.expect(probe.optionSource(kLineNumbers) == PostOptionsForm::tr("post default") &&
                     !probe.postDefaultsOffered(),
                 QStringLiteral("the form shows the post's own defaults"));

    // Renaming a post of My posts takes its defaults along.
    why.clear();
    check.expect(probe.select(QStringLiteral("Built in"), "haas-classic-mill") &&
                     probe.copySelected("shop-a", "Shop A", &why) &&
                     probe.select(QStringLiteral("My posts"), "shop-a") && probe.optionsShown(),
                 QStringLiteral("a copy in My posts has its options shown %1").arg(why));
    check.expect(probe.setOption(kLineNumbers, true) && probe.saveDefaults(&why),
                 QStringLiteral("its defaults saved %1").arg(why));
    check.expect(probe.renameSelected("shop-b", "Shop B", false, &why),
                 QStringLiteral("renamed to shop-b %1").arg(why));
    check.expect(PostLibrary::userDefaults("shop-b").value("lineNumbers", false),
                 QStringLiteral("its defaults go with it"));
    // Projects that have the post under its old id keep using them.
    check.expect(PostLibrary::userDefaults("shop-a").value("lineNumbers", false),
                 QStringLiteral("and the old id keeps them"));

    dialog.close();

    // A feed the machine's max feed limits (DL-0139): the post's default, a saved value and one
    // typed are no more than it, and the last two are said to be set back.
    PostOptionsForm form;
    const post::PostScript& haas = post::builtinPost("haas-classic-mill");
    const auto feed = [&] {
        return form.values().value("positioningFeed", 0.0);
    };
    const auto said = [&] {
        const auto* line = form.findChild<QLabel*>(QStringLiteral("postOptionSetBack"));
        return line && !line->isHidden();
    };
    const auto field = [&]() -> QDoubleSpinBox* {
        for (auto* spin : form.findChildren<QDoubleSpinBox*>()) {
            if (spin->maximum() == 100000.0) {
                return spin;
            }
        }
        return nullptr;
    };
    form.show(&haas, {}, 10000.0);
    check.expect(feed() == 10000.0 && !said(),
                 QStringLiteral("the positioning feed starts at the max feed, unsaid"));
    check.expect(field() != nullptr, QStringLiteral("its field"));
    if (field()) {
        field()->setValue(9000.0);
        emit field() -> editingFinished();
        check.expect(feed() == 9000.0 && !said(), QStringLiteral("a lower one is taken"));
        field()->setValue(20000.0);
        check.expect(field()->value() == 10000.0 && said(),
                     QStringLiteral("a higher one is set back as it is typed, and said"));
        emit field() -> editingFinished();
        emit field() -> editingFinished(); // leaving the field
        check.expect(feed() == 10000.0 && said(), QStringLiteral("and stays said"));
        field()->setValue(500.0);
        check.expect(!said(), QStringLiteral("until another is typed"));
    }
    const PostOptionsForm::Layer saved20000{
        QStringLiteral("saved"), {}, Json{{"positioningFeed", 20000}}};
    form.show(&haas, {saved20000}, 10000.0);
    check.expect(feed() == 10000.0 && said(), QStringLiteral("a saved one is set back and said"));
    form.show(&haas, {saved20000});
    check.expect(feed() == 20000.0 && !said(), QStringLiteral("without a machine it stays"));
    return check.finish();
}

} // namespace ocam::gui
