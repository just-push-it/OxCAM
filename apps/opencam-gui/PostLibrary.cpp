// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PostLibrary.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/PostFolder.hpp>

#include <fmt/format.h>

#include <QFile>
#include <QObject>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>
#include <algorithm>
#include <cctype>
#include <string_view>

namespace ocam::gui {

std::filesystem::path PostLibrary::folder() {
    const QSettings settings;
    QString dir = settings.value(QStringLiteral("postLibraryFolder")).toString();
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
              QStringLiteral("/posts");
    }
    std::filesystem::path path(dir.toStdU16String());
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return path;
}

namespace {

std::string pathText(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    return std::string(u.begin(), u.end());
}

/// The library's posts as load() takes them (post::loadPostFolder, then post::dropBuiltinIds),
/// with the sentence of each file that it leaves out.
std::vector<post::PostFile> loadFolder(const std::filesystem::path& folder,
                                       std::vector<std::string>& problems) {
    std::vector<post::PostFile> files;
    try {
        files = post::loadPostFolder(folder, &problems);
        // Built-in ids are reserved: a library post never replaces a built-in one (#261).
        post::dropBuiltinIds(files, &problems);
    } catch (const Error& e) {
        // Nothing unchecked: a post whose id could not be checked against the built-in ones
        // might take a built-in's place.
        problems.push_back(e.what());
        files.clear();
    }
    return files;
}

} // namespace

std::vector<PostLibrary::File> PostLibrary::scan() {
    const std::filesystem::path dir = folder();
    std::vector<std::string> problems;
    std::vector<post::PostFile> loaded = loadFolder(dir, problems);
    std::vector<File> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (it->path().extension() != ".js" || !it->is_regular_file(entry)) {
            continue;
        }
        File file;
        file.file = it->path();
        const auto taken = std::ranges::find(loaded, file.file, &post::PostFile::file);
        if (taken != loaded.end()) {
            file.source = std::move(taken->source);
            file.post = std::move(taken->post);
            out.push_back(std::move(file));
            continue;
        }
        // Left out by load(): its sentence, without the path it starts with.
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
            file.post =
                post::PostScript::load(file.source, std::string(name.begin(), name.end()), cancel);
            const std::vector<std::string> builtins = post::builtinPostIds();
            file.builtinId =
                std::ranges::find(builtins, file.post->manifest().id) != builtins.end();
        } catch (const Error&) {
            // Its error is load()'s, above.
        }
        out.push_back(std::move(file));
    }
    std::sort(out.begin(), out.end(),
              [](const File& a, const File& b) { return a.file.filename() < b.file.filename(); });
    return out;
}

std::vector<PostLibrary::Entry> PostLibrary::load(std::vector<std::string>* problems) {
    std::vector<std::string> found;
    std::vector<post::PostFile> files = loadFolder(folder(), found);
    if (problems) {
        problems->insert(problems->end(), found.begin(), found.end());
    }
    std::vector<Entry> out;
    for (post::PostFile& f : files) {
        out.push_back({std::move(f.post), std::move(f.source), std::move(f.file)});
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        return a.post.manifest().name < b.post.manifest().name;
    });
    return out;
}

std::filesystem::path PostLibrary::fileFor(const std::string& id) {
    return folder() / std::filesystem::path(std::u8string(id.begin(), id.end()) + u8".js");
}

void PostLibrary::write(const std::filesystem::path& file, const std::string& source) {
    writeFileAtomic(file, source);
}

bool PostLibrary::moveToTrash(const std::filesystem::path& file, QString* why) {
    QFile f(QString::fromStdU16String(file.u16string()));
    if (!f.exists()) {
        if (why) {
            *why = QObject::tr("The file is not there any more.");
        }
        return false;
    }
    if (!f.moveToTrash()) {
        if (why) {
            *why = f.errorString();
        }
        return false;
    }
    return true;
}

namespace {

bool isPostId(const std::string& id) {
    if (id.empty() || !(std::islower(static_cast<unsigned char>(id[0])) ||
                        std::isdigit(static_cast<unsigned char>(id[0])))) {
        return false;
    }
    return std::ranges::all_of(id, [](char c) {
        return std::islower(static_cast<unsigned char>(c)) ||
               std::isdigit(static_cast<unsigned char>(c)) || c == '.' || c == '_' || c == '-';
    });
}

bool samePath(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code ec;
    return !a.empty() && !b.empty() && std::filesystem::equivalent(a, b, ec);
}

} // namespace

QString PostLibrary::idProblem(const std::string& id, const std::filesystem::path& except) {
    return idProblem(id, except, scan());
}

QString PostLibrary::idProblem(const std::string& id, const std::filesystem::path& except,
                               const std::vector<File>& files) {
    if (!isPostId(id)) {
        return QObject::tr("An id is lower-case letters, digits, '.', '_' and '-', starting with "
                           "a letter or a digit.");
    }
    const std::vector<std::string> builtins = post::builtinPostIds();
    if (std::ranges::find(builtins, id) != builtins.end()) {
        return QObject::tr("'%1' is the id of a built-in post.").arg(QString::fromStdString(id));
    }
    const std::filesystem::path own = fileFor(id);
    std::error_code ec;
    if (std::filesystem::exists(own, ec) && !samePath(own, except)) {
        return QObject::tr("My posts already has a file %1.")
            .arg(QString::fromStdU16String(own.filename().u16string()));
    }
    for (const File& file : files) {
        if (file.post && file.error.empty() && file.post->manifest().id == id &&
            !samePath(file.file, except)) {
            return QObject::tr("The post in %1 has the id '%2'.")
                .arg(QString::fromStdU16String(file.file.filename().u16string()),
                     QString::fromStdString(id));
        }
    }
    return QString();
}

std::string PostLibrary::copyId(const std::string& id) {
    const std::vector<File> files = scan();
    for (int n = 1;; ++n) {
        std::string candidate = id + (n == 1 ? std::string("-copy") : fmt::format("-copy-{}", n));
        if (idProblem(candidate, {}, files).isEmpty()) {
            return candidate;
        }
    }
}

namespace {

constexpr std::string_view kLineSeparator = "\xE2\x80\xA8";      // U+2028
constexpr std::string_view kParagraphSeparator = "\xE2\x80\xA9"; // U+2029

} // namespace

std::string PostLibrary::withIdAndName(const std::string& source, const std::string& id,
                                       const std::string& name) {
    std::string out = post::withIdAndName(source, id, name);
    // What the text says is what the post declares only if nothing else sets them (code that
    // builds the manifest, a regular expression the scan took for code): load it and see.
    CancelToken cancel;
    const post::PostScript loaded = post::PostScript::load(out, id + ".js", cancel);
    if (loaded.manifest().id != id || loaded.manifest().name != name) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("OxCAM could not change the post's id and name: after the change "
                                "its manifest says id '{}', name '{}'. Change them in the file "
                                "instead",
                                loaded.manifest().id, loaded.manifest().name));
    }
    return out;
}

bool PostLibrary::nameHasLineBreak(const std::string& name) {
    return name.find_first_of("\n\r") != std::string::npos ||
           name.find(kLineSeparator) != std::string::npos ||
           name.find(kParagraphSeparator) != std::string::npos;
}

std::string PostLibrary::templateSource(const std::string& id, const std::string& name,
                                        bool lathe) {
    // The name ends a // comment wherever it has a line break: those become spaces there.
    std::string commentName = name;
    for (const std::string_view breakText :
         {kLineSeparator, kParagraphSeparator, std::string_view("\r"), std::string_view("\n")}) {
        for (size_t at = commentName.find(breakText); at != std::string::npos;
             at = commentName.find(breakText, at + 1)) {
            commentName.replace(at, breakText.size(), " ");
        }
    }
    // The manifest as the base posts declare theirs; the class changes nothing yet.
    const std::string base = lathe ? "FanucLathe" : "FanucMill";
    const std::string machines = lathe ? R"(["lathe2"])" : R"(["mill3"])";
    const std::string cycles = lathe ? R"(["tap", "tap_left"])"
                                     : R"(["drill", "dwell", "peck", "chip_break", "tap", )"
                                       R"("tap_left", "bore"])";
    const std::string verify = lathe ? "fanuc-lathe" : "fanuc-mill";
    return fmt::format(
        R"js(// {name}: a post of my own, on OxCAM's Fanuc-style {kind} base (docs/user/posts/fanuc-base.md).
// Change what your control does differently by overriding the base's settings and handlers,
// and dry-run the post on the machine before cutting.

import {{ {base} }} from "oxcam:fanuc";

export const manifest = {{
  id: {idText},
  name: {nameText},
  version: "1.0.0",
  engine: 1,
  machines: {machines},
  extension: "nc",
  arcs: {{ maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true }},
  cycles: {cycles},
  verify: "{verify}",
}};

export const options = [];

export default class extends {base} {{
  constructor(context) {{
    super(context);
  }}
}}
)js",
        fmt::arg("name", commentName), fmt::arg("kind", lathe ? "lathe" : "mill"),
        fmt::arg("base", base), fmt::arg("idText", Json(id).dump()),
        fmt::arg("nameText", Json(name).dump()), fmt::arg("machines", machines),
        fmt::arg("cycles", cycles), fmt::arg("verify", verify));
}

QString PostLibrary::externalEditor() {
    return QSettings().value(QStringLiteral("postEditorCommand")).toString().trimmed();
}

void PostLibrary::setExternalEditor(const QString& command) {
    if (command.trimmed().isEmpty()) {
        QSettings().remove(QStringLiteral("postEditorCommand"));
    } else {
        QSettings().setValue(QStringLiteral("postEditorCommand"), command.trimmed());
    }
}

bool PostLibrary::openInExternalEditor(const std::filesystem::path& file, QString* why) {
    const QString path = QString::fromStdU16String(file.u16string());
    QString command = externalEditor();
    if (command.isEmpty()) {
        // Never the application .js files open with: on Windows that is the script host, which
        // would run the post.
#if defined(Q_OS_WIN)
        command = QStringLiteral("notepad.exe");
#elif defined(Q_OS_MACOS)
        command = QStringLiteral("open -t");
#else
        if (why) {
            *why = QObject::tr("Set the editor to open posts with in Preferences > General > Post "
                               "editor (for example: gedit, or code --wait).");
        }
        return false;
#endif
    }
    QStringList arguments = QProcess::splitCommand(command);
    if (arguments.isEmpty()) {
        return false;
    }
    const QString program = arguments.takeFirst();
    arguments << path;
    if (QProcess::startDetached(program, arguments)) {
        return true;
    }
    if (why) {
        *why = QObject::tr("'%1' did not start. Check the post editor in Preferences > General.")
                   .arg(program);
    }
    return false;
}

Json PostLibrary::userDefaults(const std::string& postId) {
    return post::readPostDefaults(folder(), postId);
}

void PostLibrary::setUserDefaults(const std::string& postId, const Json& values) {
    post::writePostDefaults(folder(), postId, values);
    // What an earlier version kept in the settings, left there when it could not be moved,
    // would come back at the next start: the file is newer.
    QSettings().remove(QStringLiteral("postDefaults/") + QString::fromStdString(postId));
}

bool PostLibrary::hasUserDefaults(const std::string& postId) {
    return !userDefaults(postId).empty();
}

void PostLibrary::moveDefaultsOutOfSettings() {
    QSettings settings;
    settings.beginGroup(QStringLiteral("postDefaults"));
    const QStringList ids = settings.childKeys();
    if (ids.isEmpty()) {
        return;
    }
    const std::filesystem::path library = folder();
    for (const QString& id : ids) {
        const std::string postId = id.toStdString();
        try {
            // A file that is there already is newer than the settings: it stays. Something else
            // at its path (a folder, a file that does not read as defaults) keeps the settings'
            // value where it is.
            const std::filesystem::path file = post::postDefaultsFile(library, postId);
            std::error_code ec;
            if (std::filesystem::exists(file, ec)) {
                if (!std::filesystem::is_regular_file(file, ec) ||
                    !parseJson(readFileBytes(file), "post defaults").is_object()) {
                    continue;
                }
            } else {
                const Json values =
                    parseJson(settings.value(id).toString().toStdString(), "post defaults");
                if (values.is_object()) {
                    post::writePostDefaults(library, postId, values);
                }
            }
        } catch (const Error&) {
            continue; // unreadable or not written: left in the settings
        }
        settings.remove(id);
    }
}

} // namespace ocam::gui
