// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The user folder's first copy (DL-0147), with INI files in the place of the registry.

#include "UserFiles.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/UserFolder.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_exception.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <QDir>
#include <QSettings>
#include <QStringList>
#include <QTemporaryDir>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace ocam;
using namespace ocam::gui;
using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::MessageMatches;
namespace fs = std::filesystem;

namespace {

void put(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

QString native(const fs::path& path) {
    return QDir::toNativeSeparators(QString::fromStdU16String(path.u16string()));
}

/// Every file under `folder` with its contents.
std::map<std::string, std::string> filesOf(const fs::path& folder) {
    std::map<std::string, std::string> files;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        files[entry.path().lexically_relative(folder).generic_string()] =
            entry.is_directory() ? "(folder)" : text(entry.path());
    }
    return files;
}

/// A user of an earlier version: libraries, and settings that name some of them.
struct User {
    QTemporaryDir dir;
    fs::path root{dir.path().toStdU16String()};
    fs::path profile = root / "profile";
    fs::path data = root / "roaming" / "OxCAM" / "OxCAM";
    QSettings settings{native(root / "registry.ini"), QSettings::IniFormat};
    QSettings none{native(root / "none.ini"), QSettings::IniFormat};

    User() {
        fs::create_directories(profile);
        put(data / "posts" / "mine.js", "// mine");
        put(data / "tool-libraries" / "shop.ocamtools", "tools");
        fs::create_directories(data / "snippets");
        settings.setValue("toolLibraries",
                          QStringList{native(data / "tool-libraries" / "shop.ocamtools"),
                                      native(root / "elsewhere" / "other.ocamtools")});
        settings.setValue("defaultToolLibrary",
                          QString::fromStdU16String(
                              (data / "tool-libraries" / "shop.ocamtools").generic_u16string()));
        settings.setValue("setupSheetFolder", native(data));
        settings.setValue("recentProjects", QStringList{native(root / "parts" / "a.ocam")});
        settings.setValue("shortcuts/setup.simulate", "Ctrl+Shift+F6");
        settings.setValue("showStartHub", false);
        settings.sync();
    }
    fs::path make() {
        return makeUserFolder(profile, {{data, &settings}, {root / "opencam", &none}});
    }
    /// The names in the profile, without the user folder.
    std::vector<std::string> others() const {
        std::vector<std::string> names;
        for (const auto& entry : fs::directory_iterator(profile)) {
            if (entry.path().filename() != "OxCAM") {
                names.push_back(entry.path().filename().string());
            }
        }
        return names;
    }
};

} // namespace

TEST_CASE("the first start copies the libraries and settings and leaves the old ones") {
    User user;
    const auto before = filesOf(user.root / "roaming");
    const std::string registry = text(user.root / "registry.ini");
    CHECK_FALSE(findUserFolder(user.profile));

    const fs::path folder = user.make();
    CHECK(folder == user.profile / "OxCAM");
    CHECK(findUserFolder(user.profile) == folder);
    CHECK(text(folder / "posts" / "mine.js") == "// mine");
    CHECK(text(folder / "tool-libraries" / "shop.ocamtools") == "tools");
    CHECK(fs::is_directory(folder / "snippets")); // empty: the examples were deleted
    CHECK(filesOf(user.root / "roaming") == before);
    CHECK(text(user.root / "registry.ini") == registry);
    CHECK(user.others().empty());

    const QSettings settings(native(folder / "OxCAM.ini"), QSettings::IniFormat);
    const QString copied = native(folder / "tool-libraries" / "shop.ocamtools");
    CHECK(settings.value("toolLibraries").toStringList() ==
          QStringList{copied, native(user.root / "elsewhere" / "other.ocamtools")});
    CHECK(settings.value("defaultToolLibrary").toString() == copied);
    CHECK(settings.value("setupSheetFolder").toString() == native(folder));
    CHECK(settings.value("recentProjects").toStringList() ==
          QStringList{native(user.root / "parts" / "a.ocam")});
    CHECK(settings.value("shortcuts/setup.simulate").toString() == "Ctrl+Shift+F6");
    CHECK_FALSE(settings.value("showStartHub").toBool());
}

TEST_CASE("the next start copies nothing") {
    User user;
    const fs::path folder = user.make();
    put(folder / "posts" / "mine.js", "// changed since");
    put(user.data / "posts" / "later.js", "// by an earlier version");
    CHECK(user.make() == folder);
    CHECK(text(folder / "posts" / "mine.js") == "// changed since");
    CHECK_FALSE(fs::exists(folder / "posts" / "later.js"));
}

TEST_CASE("OpenCAM's files are copied when there are none of OxCAM's") {
    User user;
    const fs::path folder = makeUserFolder(
        user.profile, {{user.root / "nothing", &user.none}, {user.data, &user.settings}});
    CHECK(text(folder / "posts" / "mine.js") == "// mine");
}

TEST_CASE("a new user gets an empty folder") {
    User user;
    const fs::path folder = makeUserFolder(user.profile, {{user.root / "nothing", &user.none}});
    CHECK(filesOf(folder).size() == 2);
    CHECK(fs::is_regular_file(folder / kUserFolderMarker));
    CHECK(fs::is_regular_file(folder / kUserFolderSettings));
}

TEST_CASE("a folder called OxCAM that is not OxCAM's stays as it is") {
    User user;
    put(user.profile / "OxCAM" / "README.md", "the source code");
    const auto before = filesOf(user.profile / "OxCAM");
    const fs::path folder = user.make();
    CHECK(folder == user.profile / "OxCAM files" / "OxCAM");
    CHECK(text(folder / "posts" / "mine.js") == "// mine");
    CHECK(filesOf(user.profile / "OxCAM") == before);
    CHECK(findUserFolder(user.profile) == folder);

    User other;
    put(other.profile / "OxCAM" / "a.txt", "");
    put(other.profile / "OxCAM files" / "OxCAM" / "b.txt", "");
    CHECK_THROWS_MATCHES(other.make(), Error, MessageMatches(ContainsSubstring("are not OxCAM's")));
    CHECK(filesOf(other.profile).size() == 5);
}

TEST_CASE("a copy that fails leaves no folder, and the next start makes it") {
    User user;
    // Whoever runs the test, a link to nothing can't be copied.
    std::error_code ec;
    fs::create_symlink(user.root / "gone.js", user.data / "posts" / "broken.js", ec);
    if (ec) {
        SKIP("this account can't make links");
    }
    CHECK_THROWS_MATCHES(user.make(), Error, MessageMatches(ContainsSubstring("broken.js")));
    CHECK_FALSE(fs::exists(user.profile / "OxCAM"));
    CHECK(user.others().empty());

    fs::remove(user.data / "posts" / "broken.js");
    CHECK(text(user.make() / "posts" / "mine.js") == "// mine");
}

TEST_CASE("what an interrupted copy left is cleaned up, and nothing else") {
    User user;
    put(user.profile / "OxCAM.copying-1" / "oxcam-user-folder.unfinished", "");
    put(user.profile / "OxCAM.copying-1" / "posts" / "mine.js", "// mi");
    put(user.profile / "OxCAM.copying-notes" / "notes.txt", "the user's");
    CHECK_FALSE(findUserFolder(user.profile));
    CHECK(text(user.make() / "posts" / "mine.js") == "// mine");
    CHECK(user.others() == std::vector<std::string>{"OxCAM.copying-notes"});
}

TEST_CASE("starts at the same time copy once") {
    User user;
    for (int i = 0; i < 200; ++i) {
        put(user.data / "machines" / (std::to_string(i) + ".json"), std::string(20000, 'm'));
    }
    std::vector<std::thread> starts;
    std::vector<std::size_t> found(6);
    for (std::size_t& files : found) {
        starts.emplace_back([&user, &files] {
            QSettings settings(native(user.root / "registry.ini"), QSettings::IniFormat);
            const fs::path folder = makeUserFolder(user.profile, {{user.data, &settings}});
            const auto machines = fs::directory_iterator(folder / "machines");
            files = static_cast<std::size_t>(std::distance(begin(machines), end(machines)));
        });
    }
    for (std::thread& start : starts) {
        start.join();
    }
    CHECK(found == std::vector<std::size_t>(6, 200));
    CHECK(user.others().empty());
}

TEST_CASE("the user folder is still used when its marker was deleted") {
    User user;
    const fs::path folder = user.make();
    put(folder / "posts" / "new.js", "// new");
    fs::remove(folder / kUserFolderMarker);
    CHECK(findUserFolder(user.profile) == folder);
    CHECK(user.make() == folder);
    CHECK(fs::is_regular_file(folder / kUserFolderMarker));
    CHECK(text(folder / "posts" / "new.js") == "// new");
    CHECK_FALSE(fs::exists(user.profile / "OxCAM files"));
}

TEST_CASE("a folder with libraries but no marker and settings is named, not passed over") {
    User user;
    const fs::path folder = user.make();
    fs::remove(folder / kUserFolderMarker);
    fs::remove(folder / kUserFolderSettings);
    CHECK_THROWS_MATCHES(user.make(), Error,
                         MessageMatches(ContainsSubstring(native(folder).toStdString()) &&
                                        ContainsSubstring("oxcam-user-folder.txt")));
    CHECK_FALSE(fs::exists(user.profile / "OxCAM files"));
    CHECK(user.others().empty());

    put(folder / kUserFolderMarker, ""); // what the message says to do
    CHECK(user.make() == folder);
}

TEST_CASE("a copy made after a failed one has what was saved in between") {
    User user;
    // A folder that may be the user's stops the copy, and the old places stay in use.
    fs::create_directories(user.profile / "OxCAM" / "posts");
    CHECK_THROWS_AS(user.make(), Error);
    put(user.data / "posts" / "mine.js", "// saved after the failure");
    user.settings.setValue("showStartHub", true);

    fs::remove_all(user.profile / "OxCAM");
    const fs::path folder = user.make();
    CHECK(text(folder / "posts" / "mine.js") == "// saved after the failure");
    CHECK(QSettings(native(folder / "OxCAM.ini"), QSettings::IniFormat)
              .value("showStartHub")
              .toBool());
}

TEST_CASE("a place that can't be looked at stops the copy") {
    User user;
    // Whoever runs the test, a link to itself leads nowhere.
    const fs::path loop = user.root / "loop";
    std::error_code ec;
    fs::create_directory_symlink(loop, loop, ec);
    if (ec) {
        SKIP("this account can't make links");
    }
    // Earlier libraries, which are not none.
    CHECK_THROWS_MATCHES(makeUserFolder(user.profile, {{loop, &user.none}}), Error,
                         MessageMatches(ContainsSubstring("loop")));
    CHECK_FALSE(fs::exists(user.profile / "OxCAM"));

    // A folder that may be the user's.
    fs::create_directories(user.profile / "OxCAM");
    fs::create_directory_symlink(loop, user.profile / "OxCAM" / "posts");
    CHECK_THROWS_MATCHES(user.make(), Error, MessageMatches(ContainsSubstring("posts")));
    CHECK_FALSE(fs::exists(user.profile / "OxCAM files"));
}
