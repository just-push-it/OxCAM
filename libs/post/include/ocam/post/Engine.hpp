// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The post engine: post processors are JavaScript modules run by an embedded, sandboxed
// QuickJS-ng (ADR-0006).
//
//   PostScript::load() : compiles a post, reads its manifest and option definitions
//   PostScript::run()  : runs the post's handlers over an NC program in a fresh runtime
//
// A post can only produce text and messages: it has no file, network, process, clock or random
// access, and can import only oxcam: modules. See docs/design-log/0039.

#pragma once

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/post/Post.hpp>

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ocam::post {

/// The engine API version. A post's manifest names the version it needs (`engine`); posts that
/// need a newer one are refused.
inline constexpr int kPostEngineVersion = 1;

/// What a post declares about itself and its control (the post's `manifest` export). Lowering
/// reads the declarations; see DL-0039 for what each one does.
/// Work offsets a post writes: numbers `from` to `to` (1 = the first work offset of a setup) as
/// `code` with "{}" replaced by `start` + (n - from), e.g. {1, 6, "G{}", 54}: G54 to G59.
struct WorkOffsetRange {
    int from = 1;
    int to = 1;
    std::string code;
    int start = 1;
    /// How the user chooses the range ("Standard", "Extended"); named so when the post does not.
    std::string name;

    bool operator==(const WorkOffsetRange&) const = default;
};

struct PostManifest {
    std::string id;
    std::string name;
    std::string version;
    /// What the post is for, in a sentence or two (shown in Libraries > Posts); may be empty.
    std::string description;
    /// The control or controls it writes for ("Fanuc-style", "Haas classic"); may be empty.
    std::string control;
    int engine = kPostEngineVersion;
    std::vector<std::string> machines; ///< Machine kinematics ids (machine::toString(Kinematics)).
    std::string extension;
    double maxArcSweep = 0.0;           ///< [rad]
    std::vector<std::string> arcPlanes; ///< "xy", "zx", "yz"
    bool helicalArcs = true;
    double tolerance = 0.0;          ///< [mm] arcs the post cannot take become lines within it
    std::vector<std::string> cycles; ///< Canned cycle types the control takes.
    /// What the post writes in its cycles beyond the plain cycle (toolpath::CycleFeature).
    std::vector<std::string> cycleFeatures;
    bool tcp = true; ///< Multi-axis: tool centre point control, else machine positions.
    /// How its programs are read back to verify them (BackplotOptions::dialect); none: they are
    /// not. The manifest's "fanuc-mill" and "fanuc-lathe" are oxcam:fanuc's millVerify and
    /// latheLiveVerify, with G94 feed per minute.
    std::optional<BackplotDialect> verify;
    std::string encoding;
    /// It writes a sub-spindle's work and the transfer to it (ADR-0007).
    bool subSpindle = false;
    /// The work offsets the control has and their codes (manifest `workOffsets`); without the
    /// declaration G54-G59 and G54.1 P1-P48 (1-54).
    std::vector<WorkOffsetRange> workOffsets;
};

/// An option the user sets when posting (the post's `options` export).
struct PostOption {
    enum class Type { Bool, Number, Choice, Text };
    enum class Scope { Program, Operation };

    std::string id;
    std::string label;
    Type type = Type::Bool;
    Scope scope = Scope::Program;
    Json defaultValue;
    std::vector<std::string> choices; ///< Choice options.
    std::optional<double> min;        ///< Number options.
    std::optional<double> max;
    /// Number options of the program: a feed [mm/min] that the machine's max feed limits
    /// (`limit: "max_feed"`, DL-0139). Where the machine is known, its editor sets a value above
    /// that back to it.
    bool limitedByMaxFeed = false;
    /// Operation options: whether the hole operations (drilling, tapping, boring, thread and
    /// back boring) have it too (`holes: false` in the post: not, like a smoothing level that
    /// canned cycles do not use). Where they have not, they are not offered it and the post
    /// gets its default for them.
    bool holeOperations = true;
};

struct EngineLimits {
    std::size_t memory = std::size_t{1} << 30; ///< [bytes] heap of one run
    /// [bytes] JavaScript stack. Below the 1 MiB default thread stack of Windows, so deep
    /// recursion ends in a RangeError before the native stack runs out.
    std::size_t stack = std::size_t{512} << 10;
    /// The longest a post's top level may run when it loads (its manifest, options and class
    /// are read on the window's thread); 0: no limit. Running a program has no time limit: it
    /// is cancelled through its CancelToken.
    std::chrono::milliseconds loadTime{5000};
};

struct PostResult {
    std::string text;
    std::vector<std::string> warnings;
    /// Byte ranges [first, second) of `text` the `raw` handler wrote for G-code inserts (DL-0122):
    /// the user's own code, which verification does not read (BackplotOptions::skip).
    std::vector<std::pair<std::size_t, std::size_t>> rawText;
};

/// A compiled post: its source, manifest and options. Cheap to copy and safe to share between
/// threads; every load() and run() evaluates the module in a runtime of its own.
class PostScript {
public:
    /// Compiles `source` (an ES module) and reads its exports. `name` is the file name shown in
    /// messages ("my-post.js"). Throws Error(Parse) for syntax errors, failing top-level code,
    /// and a missing or invalid manifest, options or default export; OperationCancelled when
    /// `cancel` is set.
    static PostScript load(std::string source, std::string name, CancelToken& cancel,
                           const EngineLimits& limits = {});

    const std::string& name() const noexcept { return name_; }
    /// The JavaScript module it was loaded from.
    const std::string& source() const noexcept { return source_; }
    const PostManifest& manifest() const noexcept { return manifest_; }
    const std::vector<PostOption>& options() const noexcept { return options_; }

    /// The values of the program options: `values` (option id -> value) checked against the
    /// definitions, with the definitions' defaults for the options it leaves out. Throws
    /// Error(InvalidArgument) for unknown options and values of the wrong type or range.
    Json optionValues(const Json& values) const;
    /// The same for the per-operation options of one operation.
    Json operationOptionValues(const Json& values) const;

    /// Runs the post over `program` and returns the text. Throws Error(InvalidArgument) naming
    /// the post's file, line and message when the post fails or calls error(), and
    /// OperationCancelled when `cancel` is set.
    PostResult run(const NcProgram& program, const Json& optionValues, CancelToken& cancel) const;

private:
    Json checkedOptions(const Json& values, PostOption::Scope scope) const;

    std::string source_;
    std::string name_;
    EngineLimits limits_;
    PostManifest manifest_;
    std::vector<PostOption> options_;
};

/// How OxCAM lowers a program for a post (its declarations): the canned cycle types it takes,
/// tool centre point control or machine positions, the arc planes it takes, helical arcs, the
/// longest arc sweep and the tolerance of arcs made into lines.
LowerOptions lowerOptionsFor(const PostManifest& manifest);

/// The code a post writes for work offset `n` (WorkOffsetRange), or nullopt when it has none.
std::optional<std::string> workOffsetCode(const PostManifest& manifest, int n);
/// The highest work offset number the post declares.
int lastWorkOffset(const PostManifest& manifest);
/// The post's work offsets in words: "G54-G59 (1-6), G54.1 P1-P48 (7-54)".
std::string describeWorkOffsets(const PostManifest& manifest);

/// `source` with the string values of its manifest's `id` and `name` replaced: the first
/// `id: "..."` and `name: "..."` properties after `export const manifest`, each changed in place,
/// and nothing else in the text (copying and renaming a post, #262). Throws
/// Error(InvalidArgument) when either is not written as a quoted string there, is set more than
/// once, or may be set by a spread (`...other`) in the manifest.
std::string withIdAndName(std::string_view source, std::string_view id, std::string_view name);

/// How to read a program the post wrote back, to verify it (backplot()): its dialect, and the
/// machine's geometry. Without a machine, a lathe's when every machine the post declares is a
/// lathe. nullopt when the post declares no dialect.
std::optional<BackplotOptions> backplotOptionsFor(const PostManifest& manifest,
                                                  const machine::Machine* machine);

/// The built-in posts: the *.js files of <data>/posts (ocam::dataDirectory()), loaded on first
/// use, by id. Throws Error(Io) naming the folder when it is missing or a post in it does not
/// load, and Error(InvalidArgument) for an unknown id.
const PostScript& builtinPost(std::string_view id);
/// The ids of the built-in posts, alphabetically.
std::vector<std::string> builtinPostIds();

} // namespace ocam::post
