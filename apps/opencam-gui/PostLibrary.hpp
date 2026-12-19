// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The user's post processor library: JavaScript post files (*.js) in a folder of the
// application data directory (ADR-0006, DL-0039). Setups use a copy stored in the project, so
// projects stay portable; see Project::posts.

#pragma once

#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>

#include <QString>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ocam::gui {

class PostLibrary {
public:
    /// The library folder (created on demand). Settings key "postLibraryFolder" overrides the
    /// default <app data>/posts.
    static std::filesystem::path folder();

    struct Entry {
        post::PostScript post;
        std::string source; ///< The file's text, as a project copies it.
        std::filesystem::path file;
    };
    /// Every post file in the folder that loads, by name (post::loadPostFolder). Files that do not
    /// load, and posts whose id is a built-in post's (built-in ids are reserved), are reported in
    /// `problems` (one sentence each) and skipped.
    static std::vector<Entry> load(std::vector<std::string>* problems = nullptr);

    /// One post file of the folder, whether it loads or not (Libraries > Posts lists both).
    /// Built-in post ids are reserved (#261): a file whose manifest has one is not loaded, its
    /// `error` says so, and `post` is still read (its id and name).
    struct File {
        std::filesystem::path file;
        std::string source;
        std::optional<post::PostScript> post; ///< None when it does not compile.
        std::string error;                    ///< Why it is not loaded; empty when it is.
        bool builtinId = false;               ///< Not loaded: it has a built-in post's id.
    };
    /// Every .js file in the folder, by file name: those load() takes with their post, the others
    /// with its reason for leaving them out.
    static std::vector<File> scan();

    /// <folder>/<id>.js: the file of a new post.
    static std::filesystem::path fileFor(const std::string& id);
    /// Writes a post file (the text as it is). Throws ocam::Error when it cannot be written.
    static void write(const std::filesystem::path& file, const std::string& source);
    /// Moves a post file to the system's trash or recycle bin; false, with why in `why`, when it
    /// cannot (the file stays).
    static bool moveToTrash(const std::filesystem::path& file, QString* why = nullptr);

    /// Why `id` cannot be the id of a new or renamed post: not a post id
    /// ([a-z0-9][a-z0-9._-]*), a built-in post's, or the id or file name of another post in the
    /// folder than `except`. Empty when it can.
    static QString idProblem(const std::string& id, const std::filesystem::path& except = {});
    /// The same against `files`, a scan() made before (checking as the user types runs no post).
    static QString idProblem(const std::string& id, const std::filesystem::path& except,
                             const std::vector<File>& files);
    /// A free id for a copy of `id`: "<id>-copy", else "<id>-copy-2", "-copy-3", ...
    static std::string copyId(const std::string& id);
    /// The source of a new post with `id` and `name`: a class extending the Fanuc-style mill
    /// or lathe base of oxcam:fanuc, with nothing changed yet. The name's line breaks become
    /// spaces in the file's first-line comment.
    static std::string templateSource(const std::string& id, const std::string& name, bool lathe);
    /// `source` with its manifest's id and name changed (post::withIdAndName), checked: the
    /// result must load as a post with that id and name, or this throws Error and nothing is
    /// to be written.
    static std::string withIdAndName(const std::string& source, const std::string& id,
                                     const std::string& name);
    /// Whether `name` (UTF-8) has a character that ends a line in JavaScript: LF, CR, U+2028 or
    /// U+2029.
    static bool nameHasLineBreak(const std::string& name);

    /// The editor set in Preferences for post files (a command; the file is added as its last
    /// argument). Empty: a text editor of the system (Notepad on Windows, the default text
    /// editor on macOS); never the application .js files open with, which on Windows runs them.
    static QString externalEditor();
    static void setExternalEditor(const QString& command);
    /// Opens a post file in the external editor; false, with why in `why`, when it cannot.
    static bool openInExternalEditor(const std::filesystem::path& file, QString* why = nullptr);

    /// The user's own defaults for a post's program options ({id: value}), in the folder's
    /// <post id>.defaults.json (post::readPostDefaults, #315): every post path uses them under
    /// the setup's and the machine's values. Empty when none.
    static Json userDefaults(const std::string& postId);
    /// Saves them; empty values remove the file (the post's own defaults again). Throws
    /// ocam::Error when the file cannot be written or removed.
    static void setUserDefaults(const std::string& postId, const Json& values);
    static bool hasUserDefaults(const std::string& postId);
    /// Moves the defaults earlier versions kept in the settings ("postDefaults/<post id>") to
    /// their files, where a post has no file yet. Run at start-up.
    static void moveDefaultsOutOfSettings();
};

} // namespace ocam::gui
