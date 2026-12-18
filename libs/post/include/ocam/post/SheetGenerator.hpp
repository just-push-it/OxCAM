// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup sheet generators (ADR-0012, DL-0124): JavaScript modules that turn a project's sheet
// data into HTML, run in the posts' sandbox (DL-0039).
//
//   SheetGenerator::load() : compiles a generator, reads its manifest
//   SheetGenerator::run()  : calls it with the sheet data in a fresh runtime
//
// A generator can import only oxcam:sheet (picture, escape, warning, error). It has no file,
// network, process, clock or random access.

#pragma once

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/Engine.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam::post {

/// The generator API version (ADR-0012). A generator's manifest names the version it needs
/// (`engine`); generators that need a newer one are refused.
inline constexpr int kSheetEngineVersion = 1;

/// What the URL of a picture starts with: "oxcam-picture:<index>" (SheetResult::pictures).
inline constexpr std::string_view kPictureScheme = "oxcam-picture:";

/// The generator's `manifest` export.
struct SheetManifest {
    std::string id;
    std::string name;
    std::string version;
    std::string description; ///< May be empty.
    int engine = kSheetEngineVersion;
    /// The PDF page: "a4", "letter", or empty for the locale's.
    std::string pageSize;
    bool landscape = false;
    double margin = 12.0; ///< [mm]
};

struct SheetResult {
    std::string html;
    /// The requests picture() took, in order: entry n is "oxcam-picture:<n>". Each is the
    /// request object as the generator gave it (the arguments of the render command).
    std::vector<Json> pictures;
    std::vector<std::string> warnings;
};

/// Checks a picture request when the generator makes it; throws Error with what is wrong, which
/// stops the generator at the line that asked.
using PictureCheck = std::function<void(const Json& request)>;

/// A compiled generator: its source and manifest. Cheap to copy and safe to share between
/// threads; every load() and run() evaluates the module in a runtime of its own.
class SheetGenerator {
public:
    /// Compiles `source` (an ES module) and reads its manifest. `name` is the file name shown in
    /// messages ("my-sheet.js"). Throws Error(Parse) for syntax errors, failing top-level code,
    /// a missing or invalid manifest and a default export that is not a function;
    /// Error(Unsupported) for a newer engine; OperationCancelled when `cancel` is set.
    static SheetGenerator load(std::string source, std::string name, CancelToken& cancel,
                               const EngineLimits& limits = {});

    const std::string& name() const noexcept { return name_; }
    const std::string& source() const noexcept { return source_; }
    const SheetManifest& manifest() const noexcept { return manifest_; }

    /// Calls the generator with `data` (read-only to it) and returns its HTML and the pictures it
    /// asked for. `check` validates each new picture request (none: any object). Throws
    /// Error(InvalidArgument) naming the generator's file and line when it fails, naming the file
    /// only ("sheet.js: message") when it calls error(), and OperationCancelled when `cancel` is
    /// set.
    SheetResult run(const Json& data, CancelToken& cancel, const PictureCheck& check = {}) const;

private:
    std::string source_;
    std::string name_;
    EngineLimits limits_;
    SheetManifest manifest_;
};

/// A generator file of a folder.
struct SheetFile {
    SheetGenerator generator;
    std::string source;
    std::filesystem::path file;
};

/// Every *.js file in `folder` (not its subfolders) that loads as a generator, ordered by
/// manifest id; the rest as for loadPostFolder (PostFolder.hpp): a problem sentence each, or an
/// Error(Io) without `problems`. A missing folder is an Error(Io) naming it. Cancelling
/// `cancel` stops the generator loading and leaves the rest out.
std::vector<SheetFile> loadSheetFolder(const std::filesystem::path& folder,
                                       std::vector<std::string>* problems = nullptr,
                                       CancelToken* cancel = nullptr);

/// Takes the generators whose id is a built-in generator's out of `generators`, each with a
/// sentence in `problems`: built-in ids are reserved.
void dropBuiltinSheetIds(std::vector<SheetFile>& generators, std::vector<std::string>* problems);

/// The built-in generators: the *.js files of <data>/setup-sheets, loaded on first use, by id.
/// Throws Error(Io) naming the folder when it is missing or a generator in it does not load, and
/// Error(InvalidArgument) for an unknown id.
const SheetGenerator& builtinSheetGenerator(std::string_view id);
/// The ids of the built-in generators, alphabetically.
std::vector<std::string> builtinSheetGeneratorIds();

/// The id of the generator OxCAM uses unless the user chooses another.
inline constexpr std::string_view kDefaultSheetGenerator = "default";

} // namespace ocam::post
