// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SetupSheetLibrary.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>

#include <fmt/format.h>

#include <QSettings>
#include <QStandardPaths>
#include <algorithm>

namespace ocam::gui {
namespace {

std::string pathText(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

/// The user's generators as load() takes them, with the sentence of each file it leaves out.
std::vector<post::SheetFile> loadFolder(std::vector<std::string>& problems,
                                        CancelToken* cancel = nullptr) {
    try {
        std::vector<post::SheetFile> files =
            post::loadSheetFolder(SetupSheetLibrary::folder(), &problems, cancel);
        try {
            post::dropBuiltinSheetIds(files, &problems);
        } catch (const Error&) {
            // No built-in generator loads (Libraries > Setup Sheets says why): none to clash with.
        }
        return files;
    } catch (const OperationCancelled&) {
        throw;
    } catch (const Error& e) {
        problems.push_back(e.what());
        return {};
    }
}

} // namespace

std::filesystem::path SetupSheetLibrary::folder() {
    const QSettings settings;
    QString dir = settings.value(QStringLiteral("setupSheetLibraryFolder")).toString();
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
              QStringLiteral("/setup-sheets");
    }
    std::filesystem::path path(dir.toStdU16String());
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return path;
}

std::vector<SetupSheetLibrary::Entry> SetupSheetLibrary::load(std::vector<std::string>* problems,
                                                              CancelToken* cancel) {
    std::vector<Entry> out;
    try {
        for (const std::string& id : post::builtinSheetGeneratorIds()) {
            out.push_back({post::builtinSheetGenerator(id), {}, true});
        }
    } catch (const Error& e) {
        if (problems) {
            problems->push_back(e.what());
        }
    }
    std::vector<std::string> found;
    std::vector<post::SheetFile> files = loadFolder(found, cancel);
    if (problems) {
        problems->insert(problems->end(), found.begin(), found.end());
    }
    std::sort(files.begin(), files.end(), [](const post::SheetFile& a, const post::SheetFile& b) {
        return a.generator.manifest().name < b.generator.manifest().name;
    });
    for (post::SheetFile& f : files) {
        out.push_back({std::move(f.generator), std::move(f.file), false});
    }
    return out;
}

std::vector<SetupSheetLibrary::File> SetupSheetLibrary::scan() {
    const std::filesystem::path dir = folder();
    std::vector<std::string> problems;
    std::vector<post::SheetFile> loaded = loadFolder(problems);
    std::vector<File> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (it->path().extension() != ".js" || !it->is_regular_file(entry)) {
            continue;
        }
        File file;
        file.file = it->path();
        const auto taken = std::ranges::find(loaded, file.file, &post::SheetFile::file);
        if (taken != loaded.end()) {
            file.source = std::move(taken->source);
            file.generator = std::move(taken->generator);
            out.push_back(std::move(file));
            continue;
        }
        const std::string prefix = pathText(file.file) + ": ";
        const auto said = std::ranges::find_if(
            problems, [&](const std::string& p) { return p.starts_with(prefix); });
        file.error = said != problems.end() ? said->substr(prefix.size())
                     : !problems.empty()    ? problems.back()
                                            : std::string("it is not loaded");
        try {
            file.source = readFileBytes(file.file);
            CancelToken cancel;
            const std::u8string name = file.file.filename().u8string();
            file.generator = post::SheetGenerator::load(
                file.source, std::string(name.begin(), name.end()), cancel);
        } catch (const Error&) {
            // Its error is the folder's, above.
        }
        out.push_back(std::move(file));
    }
    std::sort(out.begin(), out.end(),
              [](const File& a, const File& b) { return a.file.filename() < b.file.filename(); });
    return out;
}

std::filesystem::path SetupSheetLibrary::fileFor(const std::string& id) {
    return folder() / std::filesystem::path(std::u8string(id.begin(), id.end()) + u8".js");
}

std::string SetupSheetLibrary::copyId(const std::string& id) {
    const std::vector<File> files = scan();
    const std::vector<std::string> builtins = post::builtinSheetGeneratorIds();
    for (int n = 1;; ++n) {
        std::string candidate = id + (n == 1 ? std::string("-copy") : fmt::format("-copy-{}", n));
        const bool taken = std::ranges::find(builtins, candidate) != builtins.end() ||
                           std::filesystem::exists(fileFor(candidate)) ||
                           std::ranges::any_of(files, [&](const File& f) {
                               return f.generator && f.generator->manifest().id == candidate;
                           });
        if (!taken) {
            return candidate;
        }
    }
}

std::filesystem::path SetupSheetLibrary::writeCopy(const std::string& source, const std::string& id,
                                                   const std::string& name) {
    const std::string copy = post::withIdAndName(source, id, name);
    const std::filesystem::path file = fileFor(id);
    if (std::filesystem::exists(file)) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("{} already exists", pathText(file.filename())));
    }
    CancelToken cancel;
    const std::u8string fileName = file.filename().u8string();
    const post::SheetGenerator loaded =
        post::SheetGenerator::load(copy, std::string(fileName.begin(), fileName.end()), cancel);
    if (loaded.manifest().id != id) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("the copy's id is '{}', not '{}'", loaded.manifest().id, id));
    }
    writeFileAtomic(file, copy);
    return file;
}

std::string SetupSheetLibrary::lastUsed() {
    return QSettings().value(QStringLiteral("setupSheetGenerator")).toString().toStdString();
}

void SetupSheetLibrary::setLastUsed(const std::string& id) {
    QSettings().setValue(QStringLiteral("setupSheetGenerator"), QString::fromStdString(id));
}

} // namespace ocam::gui
