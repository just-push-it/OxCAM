// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Headless entry point.
//   oxcam-cli info
//   oxcam-cli toollib check <file.ocamtools>
//   oxcam-cli project info <file.ocam>
//   oxcam-cli project toolpaths <file.ocam> [--json <dir>]
//   oxcam-cli project post <file.ocam> [--setup S] [--post ID|P.js] [--option name=value]...
//                                        [--machine M.json] [-o out.nc] [--verify]
//                                        [--tolerance T] [--ir program.json]
//   oxcam-cli project simulate <file.ocam> [--setup S] [--resolution R] [--tolerance T]
//                                            [--max-excess E] [--json report.json]
//   oxcam-cli backplot <file.nc>
//   oxcam-cli commands
//   oxcam-cli query <file.ocam> <query> [<args-json>]
//   oxcam-cli mcp
//
// Every subcommand prints text for people; with --json (before the subcommand, or after it where
// the subcommand has no --json option of its own) it prints exactly one JSON object instead:
// {"ok", "exit_code", "result"} or {"ok": false, "exit_code", "error"}. Exit codes: 0 done,
// 1 done but problems found, 2 refused, 3 internal error (ADR-0010).

#include "Mcp.hpp"
#include "Reports.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Log.hpp>
#include <ocam/foundation/Version.hpp>

#include <CLI/CLI.hpp>
#include <fmt/format.h>

#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace {

namespace cli = ocam::cli;
namespace cmd = ocam::document::commands;

void printJson(const ocam::Json& j) {
    fmt::print("{}", cli::jsonText(j));
}

/// Prints a report as --json asks, and returns its exit code.
int finish(const cli::Report& report) {
    if (cli::jsonOutput()) {
        printJson(cli::envelope(report));
    }
    return report.exitCode;
}

int listCommands() {
    const ocam::Json catalog = cmd::catalogJson();
    if (cli::jsonOutput()) {
        return finish(cli::Report{cli::kExitOk, catalog, {}});
    }
    fmt::print("commands version {}\n", cmd::kCommandsVersion);
    for (const cmd::CommandInfo& c : cmd::catalog()) {
        std::string args;
        for (const cmd::Arg& a : c.args) {
            args += fmt::format(" {}{}{}", a.required ? "" : "[", a.name, a.required ? "" : "]");
        }
        fmt::print("  {:<15} {}{}\n      {}\n", c.name, cmd::toString(c.kind), args, c.help);
    }
    return cli::kExitOk;
}

int runQuery(const std::string& file, const std::string& name, const std::string& argsText) {
    const ocam::document::Document doc = ocam::document::Document::open(cli::pathFromUtf8(file));
    const ocam::Json args =
        argsText.empty() ? ocam::Json::object() : ocam::parseJson(argsText, "the arguments");
    cli::Report report;
    report.json = cmd::query(doc, name, args);
    if (!cli::jsonOutput()) {
        printJson(report.json);
    }
    return finish(report);
}

int runMcpServer() {
#if defined(_WIN32)
    // One "\n" per message, not "\r\n".
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    return cli::runMcp(std::cin, std::cout);
}

bool argvHas(int argc, char** argv, const char* flag) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], flag) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    CLI::App app{"OxCAM command-line interface", "oxcam-cli"};
    app.set_version_flag("-V,--version", fmt::format("oxcam-cli {}", ocam::kVersionString));
    app.require_subcommand(0, 1);
    app.fallthrough();

    bool verbose = false;
    app.add_flag("-v,--verbose", verbose, "Enable debug logging");
    bool json = false;
    app.add_flag("--json", json,
                 "Print one JSON object on stdout instead of text (logs stay on stderr)");

    auto* info = app.add_subcommand("info", "Print version and build information");

    auto* toollib = app.add_subcommand("toollib", "Tool library files");
    toollib->require_subcommand(1);
    std::string toolLibraryFile;
    auto* check = toollib->add_subcommand("check", "Validate a tool library and list its tools");
    check->add_option("file", toolLibraryFile, "Tool library (*.ocamtools)")->required();

    auto* project = app.add_subcommand("project", "Project files");
    project->require_subcommand(1);
    std::string projectFile;
    auto* projectInfoCmd = project->add_subcommand("info", "Summarize and validate a project");
    projectInfoCmd->add_option("file", projectFile, "Project (*.ocam)")->required();

    std::string toolpathFile;
    std::string toolpathJsonDir;
    auto* toolpathsCmd =
        project->add_subcommand("toolpaths", "Generate every operation's toolpath");
    toolpathsCmd->add_option("file", toolpathFile, "Project (*.ocam)")->required();
    toolpathsCmd->add_option("--json", toolpathJsonDir,
                             "Write each toolpath as JSON into this directory");

    cli::PostArgs postArgs;
    auto* postCmd = project->add_subcommand("post", "Post process a setup to G-code");
    postCmd->add_option("file", postArgs.file, "Project (*.ocam)")->required();
    postCmd->add_option("--setup", postArgs.setup, "Setup name (default: the first setup)");
    postCmd->add_option(
        "--post", postArgs.post,
        "Built-in post id or post file (*.js; default: the machine's built-in post)");
    postCmd->add_option("--option", postArgs.options,
                        "A post option, name=value (repeat for more)");
    postCmd->add_option("--machine", postArgs.machine,
                        "Machine definition (*.json; default: the setup's machine)");
    postCmd->add_option("-o,--output", postArgs.output, "Output file (default: standard output)");
    postCmd->add_option("--ir", postArgs.ir,
                        "Also write the NC program (post API JSON) for external post processors");
    postCmd->add_flag("--verify", postArgs.verify,
                      "Back-plot the G-code and compare it with the toolpaths");
    postCmd->add_option("--tolerance", postArgs.tolerance,
                        "Largest deviation --verify accepts, in mm (default 0.0015: 3 decimals)");

    cli::SimulateArgs simArgs;
    auto* simulateCmd =
        project->add_subcommand("simulate", "Simulate a setup's material removal and compare");
    simulateCmd->add_option("file", simArgs.file, "Project (*.ocam)")->required();
    simulateCmd->add_option("--setup", simArgs.setup, "Setup name (default: the first setup)");
    simulateCmd->add_option("--resolution", simArgs.resolution,
                            "Ray spacing in mm (default: from the stock size)");
    simulateCmd->add_option("--tolerance", simArgs.tolerance,
                            "Comparison tolerance in mm (default: 0.02)");
    simulateCmd->add_option("--max-excess", simArgs.maxExcess,
                            "Fail when more stock than this is left on the part [mm]");
    simulateCmd->add_option("--json", simArgs.json, "Write a JSON report");

    std::string backplotPath;
    auto* backplotCmd = app.add_subcommand("backplot", "Parse a G-code file and report its motion");
    backplotCmd->add_option("file", backplotPath, "G-code file")->required();

    auto* commandsCmd = app.add_subcommand("commands", "List the commands and their arguments");

    std::string queryFile;
    std::string queryName;
    std::string queryArgs;
    auto* queryCmd = app.add_subcommand("query", "Run a query on a project (see 'commands')");
    queryCmd->add_option("file", queryFile, "Project (*.ocam)")->required();
    queryCmd->add_option("query", queryName, "The query, e.g. model.holes")->required();
    queryCmd->add_option("args", queryArgs, "Its arguments as a JSON object");

    auto* mcpCmd = app.add_subcommand("mcp", "Serve the Model Context Protocol on stdin/stdout");

    for (CLI::App* sub : {info, toollib, check, project, projectInfoCmd, toolpathsCmd, postCmd,
                          simulateCmd, backplotCmd, commandsCmd, queryCmd, mcpCmd}) {
        sub->fallthrough();
    }

    // UTF-8 arguments on every platform (paths: cli::pathFromUtf8).
    argv = app.ensure_utf8(argv);
    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        if (e.get_exit_code() == static_cast<int>(CLI::ExitCodes::Success)) {
            return app.exit(e); // --help, --version
        }
        if (argvHas(argc, argv, "--json")) {
            printJson(cli::errorEnvelope(cli::kExitRefused,
                                         ocam::Json{{"code", "Usage"}, {"message", e.what()}}));
        } else {
            (void)app.exit(e);
        }
        return cli::kExitRefused;
    }

    ocam::setLogLevel(verbose ? ocam::LogLevel::Debug : ocam::LogLevel::Info);
    cli::setJsonOutput(json);

    try {
        if (mcpCmd->parsed()) {
            return runMcpServer();
        }
        if (check->parsed()) {
            return finish(cli::checkToolLibrary(cli::pathFromUtf8(toolLibraryFile)));
        }
        if (postCmd->parsed()) {
            const ocam::document::Document doc =
                ocam::document::Document::open(cli::pathFromUtf8(postArgs.file));
            return finish(cli::projectPost(doc, postArgs));
        }
        if (simulateCmd->parsed()) {
            const ocam::document::Document doc =
                ocam::document::Document::open(cli::pathFromUtf8(simArgs.file));
            return finish(cli::projectSimulate(doc, simArgs));
        }
        if (backplotCmd->parsed()) {
            return finish(cli::backplotFile(backplotPath));
        }
        if (toolpathsCmd->parsed()) {
            const ocam::document::Document doc =
                ocam::document::Document::open(cli::pathFromUtf8(toolpathFile));
            return finish(cli::projectToolpaths(doc, toolpathJsonDir));
        }
        if (projectInfoCmd->parsed()) {
            const ocam::document::Document doc =
                ocam::document::Document::open(cli::pathFromUtf8(projectFile));
            return finish(cli::projectInfo(doc));
        }
        if (commandsCmd->parsed()) {
            return listCommands();
        }
        if (queryCmd->parsed()) {
            return runQuery(queryFile, queryName, queryArgs);
        }
        if (info->parsed() || app.get_subcommands().empty()) {
            return finish(cli::info());
        }
    } catch (const ocam::Error& e) {
        ocam::logError("{}: {}", ocam::toString(e.code()), e.what());
        if (json) {
            printJson(cli::errorEnvelope(cli::kExitRefused, cmd::errorJson(e)));
        }
        return cli::kExitRefused;
    } catch (const std::exception& e) {
        ocam::logError("unexpected error: {}", e.what());
        if (json) {
            printJson(cli::errorEnvelope(cli::kExitInternal, cmd::errorJson(e)));
        }
        return cli::kExitInternal;
    }
    return cli::kExitOk;
}
