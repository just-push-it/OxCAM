// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What oxcam-cli's subcommands do, shared by its text output, its --json output and the MCP
// server (ADR-0010), which oxcam-cli and the GUI both run. Each returns its exit code and a JSON
// report; the text for people is printed to stdout only when a program asks for it
// (setJsonOutput(false): oxcam-cli without --json). Log messages go to stderr either way.

#pragma once

#include <ocam/document/Document.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ocam::agent {

/// Exit codes (ADR-0010 section 3).
inline constexpr int kExitOk = 0;       ///< Done.
inline constexpr int kExitProblems = 1; ///< Done, but problems were found.
inline constexpr int kExitRefused = 2;  ///< Refused: bad arguments, a file that does not read.
inline constexpr int kExitInternal = 3; ///< An internal error.

/// A path from UTF-8 text: the command line (UTF-8 on every platform, CLI::App::ensure_utf8) and
/// JSON arguments. A std::string path would be read in the ANSI code page on Windows.
std::filesystem::path pathFromUtf8(const std::string& text);
/// A path as UTF-8 text.
std::string utf8(const std::filesystem::path& path);

/// JSON text for stdout: invalid UTF-8 in a string (a name from an old file) is replaced, not an
/// exception.
std::string jsonText(const Json& j);

/// With JSON output (the default, so that a program that does not ask prints nothing), the
/// subcommands print nothing to stdout themselves.
void setJsonOutput(bool json);
bool jsonOutput();

struct Report {
    int exitCode = kExitOk;
    Json json = Json::object();
    Json error; ///< {code, message}: why it was refused (exit code 2); null otherwise.
};

/// What a subcommand prints with --json: {"ok", "exit_code", "result"}.
Json envelope(const Report& report);
/// An error with --json: {"ok": false, "exit_code", "error": {code, message, ...}}.
Json errorEnvelope(int exitCode, const Json& error);

Report info();
Report checkToolLibrary(const std::filesystem::path& path);
Report projectInfo(const document::Document& doc);

/// Generates the toolpaths of every enabled operation, or of one setup's, or of one operation.
/// `jsonDir`: also write each toolpath there. Without `operation`, each setup also has its
/// estimated "time": its operations' times and its program's tool changes ("tool_changes" of
/// "tool_change_time" each, document::toolChangeEstimate). Setup and operation by id or name.
/// `cancel` and `progress` (optional) stop it and follow it; stopped, it throws OperationCancelled.
Report projectToolpaths(const document::Document& doc, const std::string& jsonDir,
                        const std::string& setup = {}, const std::string& operation = {},
                        CancelToken* cancel = nullptr, ProgressSink* progress = nullptr);

struct PostArgs {
    std::string file;
    std::string setup;
    std::string post;
    std::vector<std::string> options;   ///< name=value
    Json optionValues = Json::object(); ///< {name: value}, over `options`.
    std::string machine;
    /// Post only these operations of the setup (ids or names), in program order (#140); the
    /// ones turned off are not posted. Empty: every enabled operation.
    std::vector<std::string> operations;
    /// And the operations of these folders of the setup (ids or names, #194).
    std::vector<std::string> folders;
    std::string output;
    std::string ir;
    bool verify = false;
    /// The largest deviation --verify accepts [mm]. Unset: post::defaultVerifyTolerance, from
    /// the units the program is read in.
    std::optional<double> tolerance;
    bool includeProgram = false; ///< Put the NC program in the report.
    /// `output` must end in the post's own extension (an attached agent's).
    bool outputOfPost = false;
    /// The post library folder whose defaults for the post's options (post::readPostDefaults)
    /// are used under the setup's and the machine's values (#315). Empty: none.
    std::filesystem::path postLibrary;
};
Report projectPost(const document::Document& doc, const PostArgs& args,
                   CancelToken* cancel = nullptr, ProgressSink* progress = nullptr);

struct SimulateArgs {
    std::string file;
    std::string setup;
    double resolution = 0.0;
    double tolerance = 0.02;
    double maxExcess = -1.0;
    std::string json; ///< Write the report to this file.
};
Report projectSimulate(const document::Document& doc, const SimulateArgs& args,
                       CancelToken* cancel = nullptr, ProgressSink* progress = nullptr);

/// Back-plots a G-code file as `post` (a built-in post's id or a post file, *.js) reads it: its
/// dialect (PostManifest::verify), without a machine.
Report backplotFile(const std::string& file, const std::string& post = "fanuc-generic-mill");

/// A PNG of the project (ADR-0010 section 5): `args` as view::renderArgsSchema, written to
/// `output` when it is given; `png` gets the picture. No display or OpenGL is refused with the
/// error code NoDisplay or NoOpenGL.
Report projectRender(const document::Document& doc, const Json& args, const std::string& output,
                     std::vector<std::uint8_t>* png = nullptr, CancelToken* cancel = nullptr);

} // namespace ocam::agent
