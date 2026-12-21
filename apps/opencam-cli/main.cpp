// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Headless entry point.
//   oxcam-cli info
//   oxcam-cli toollib check <file.ocamtools>
//   oxcam-cli toollib edit <file.ocamtools> <command> [<args-json>]
//   oxcam-cli project info <file.ocam>
//   oxcam-cli project toolpaths <file.ocam> [--json <dir>]
//   oxcam-cli project post <file.ocam> [--setup S] [--post ID|P.js] [--option name=value]...
//                                        [--machine M.json] [-o out.nc] [--verify]
//                                        [--tolerance T] [--ir program.json]
//                                        [--post-library DIR]
//   oxcam-cli project simulate <file.ocam> [--setup S] [--resolution R] [--tolerance T]
//                                            [--max-excess E] [--json report.json]
//   oxcam-cli backplot <file.nc> [--post ID|post.js]
//   oxcam-cli commands
//   oxcam-cli query <file.ocam> <query> [<args-json>]
//   oxcam-cli edit <file.ocam> <command> [<args-json>] [-o out.ocam] [--ignore-lock]
//   oxcam-cli edit <file.ocam> --batch <edits.json | -> [-o out.ocam] [--ignore-lock]
//   oxcam-cli project new <out.ocam> [--name N] [--model part.step] [--ignore-lock]
//   oxcam-cli render <file.ocam> -o <out.png> [--setup S] [--view iso|top|bottom|front|back|
//                    left|right] [--width W] [--height H] [--toolpaths all|none|<operation>]
//                    [--no-part] [--no-stock] [--no-fixtures]
//                    [--sim-operation <operation> [--sim-move N] [--no-tool]]
//   oxcam-cli mcp [--attach [--window <project path | process id>]]
//
// Every subcommand prints text for people; with --json (before the subcommand, or after it where
// the subcommand has no --json option of its own) it prints exactly one JSON object instead:
// {"ok", "exit_code", "result"} or {"ok": false, "exit_code", "error"}. Exit codes: 0 done,
// 1 done but problems found, 2 refused, 3 internal error (ADR-0010).

#include <ocam/agent/McpServer.hpp>
#include <ocam/agent/Reports.hpp>
#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/ProjectLock.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Log.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/post/PostFolder.hpp>

#include <CLI/CLI.hpp>
#include <fmt/format.h>

#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#endif

namespace {

namespace cli = ocam::agent;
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

struct RenderArgs {
    std::string file;
    std::string output;
    std::string setup;
    std::string view;
    std::optional<long long> width;
    std::optional<long long> height;
    std::string toolpaths;
    bool noPart = false;
    bool noStock = false;
    bool noFixtures = false;
    std::string simOperation;
    std::optional<long long> simMove;
    bool noTool = false;
};

/// The render arguments the options give (view::renderArgsSchema), and the picture.
int runRender(const RenderArgs& r) {
    ocam::Json args = ocam::Json::object();
    if (!r.setup.empty()) {
        args["setup"] = r.setup;
    }
    if (!r.view.empty()) {
        args["view"] = r.view;
    }
    // Every value given goes on, to be checked with the arguments (0 or less is refused).
    if (r.width) {
        args["width"] = *r.width;
    }
    if (r.height) {
        args["height"] = *r.height;
    }
    if (!r.toolpaths.empty()) {
        args["toolpaths"] = r.toolpaths;
    }
    if (r.noPart) {
        args["part"] = false;
    }
    if (r.noStock) {
        args["stock"] = false;
    }
    if (r.noFixtures) {
        args["fixtures"] = false;
    }
    if (!r.simOperation.empty()) {
        ocam::Json sim{{"operation", r.simOperation}};
        if (r.simMove) {
            sim["move"] = *r.simMove;
        }
        if (r.noTool) {
            sim["tool"] = false;
        }
        args["simulation"] = sim;
    } else if (r.simMove || r.noTool) {
        throw ocam::Error(ocam::ErrorCode::InvalidArgument,
                          "--sim-move and --no-tool go with --sim-operation");
    }
    const ocam::document::Document doc = ocam::document::Document::open(cli::pathFromUtf8(r.file));
    return finish(cli::projectRender(doc, args, r.output));
}

struct EditArgs {
    std::string file;
    std::string command;
    std::string args;
    std::string batch;
    std::string output;
    bool ignoreLock = false;
};

/// Opens the project, runs one edit or a batch as one change, and saves only when it succeeds.
int runEdit(const EditArgs& e) {
    if (e.command.empty() == e.batch.empty()) {
        throw ocam::Error(ocam::ErrorCode::InvalidArgument,
                          "edit needs a command or --batch, not both");
    }
    if (!e.batch.empty() && !e.args.empty()) {
        throw ocam::Error(ocam::ErrorCode::InvalidArgument,
                          "with --batch, the arguments are in the batch");
    }
    const std::filesystem::path in = cli::pathFromUtf8(e.file);
    const std::filesystem::path out = e.output.empty() ? in : cli::pathFromUtf8(e.output);
    // Not behind the back of an OxCAM window that has it open (ADR-0010 section 3).
    ocam::document::checkLockForWrite(out, e.ignoreLock);
    ocam::document::Document doc = ocam::document::Document::open(in);
    cli::Report report;
    if (e.batch.empty()) {
        const ocam::Json args =
            e.args.empty() ? ocam::Json::object() : ocam::parseJson(e.args, "the arguments");
        const cmd::CommandInfo* info = cmd::findCommand(e.command);
        if (info && info->kind == cmd::Kind::Query) {
            throw cmd::CommandError(ocam::ErrorCode::InvalidArgument, e.command, "",
                                    fmt::format("{} is a query: run it with 'query'", e.command));
        }
        if (info && info->kind == cmd::Kind::DocumentAction) {
            throw cmd::CommandError(
                ocam::ErrorCode::InvalidArgument, e.command, "",
                fmt::format("{} has no meaning across calls: edit saves the project itself",
                            e.command));
        }
        report.json = cmd::run(doc, e.command, args);
    } else {
        std::string text;
        if (e.batch == "-") {
            text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
        } else {
            std::ifstream file(cli::pathFromUtf8(e.batch), std::ios::binary);
            if (!file) {
                throw ocam::Error(ocam::ErrorCode::Io,
                                  fmt::format("cannot read the batch file {}", e.batch));
            }
            text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        report.json = cmd::runBatch(doc, ocam::parseJson(text, "the batch"));
    }
    // Again just before writing: a window may have opened the project meanwhile, or another
    // program saved it (an import can take a while).
    if (out == in && doc.fileChangedOnDisk()) {
        throw ocam::Error(ocam::ErrorCode::InvalidArgument,
                          fmt::format("{} changed on disk while it was being edited: run the edit "
                                      "again",
                                      cli::utf8(in)));
    }
    ocam::document::checkLockForWrite(out, e.ignoreLock);
    doc.save(out);
    if (!cli::jsonOutput()) {
        printJson(report.json);
        fmt::print("saved {}\n", cli::utf8(out));
    }
    return finish(report);
}

/// Runs a tool-library command on a library file (toollib.new makes it); the file is saved by the
/// command, only when it succeeds.
int runToolLibraryEdit(const std::string& file, const std::string& command,
                       const std::string& argsText) {
    const ocam::Json args =
        argsText.empty() ? ocam::Json::object() : ocam::parseJson(argsText, "the arguments");
    const std::filesystem::path path = cli::pathFromUtf8(file);
    cli::Report report;
    report.json = cmd::runLibrary(path, command, args);
    if (!cli::jsonOutput()) {
        printJson(report.json);
        fmt::print("saved {}\n", cli::utf8(path));
    }
    return finish(report);
}

int projectNew(const std::string& file, const std::string& name, const std::string& model,
               bool ignoreLock) {
    const std::filesystem::path out = cli::pathFromUtf8(file);
    ocam::document::checkLockForWrite(out, ignoreLock);
    ocam::Json args = ocam::Json::object();
    if (!name.empty()) {
        args["name"] = name;
    }
    if (!model.empty()) {
        args["model"] = model;
    }
    ocam::document::Document doc = cmd::newProject(args);
    doc.save(out);
    cli::Report report;
    report.json = cmd::query(doc, "project.get", ocam::Json::object());
    report.json["saved"] = cli::utf8(out);
    if (!cli::jsonOutput()) {
        fmt::print("{}: new project '{}'", cli::utf8(out), doc.project().name);
        for (const ocam::Json& m : report.json.at("models")) {
            fmt::print(", model {}@{}", m.at("ref").get<std::string>(),
                       m.at("revision").get<std::string>());
        }
        fmt::print("\n");
    }
    return finish(report);
}

int runMcpServer(bool attach, const std::string& window) {
#if defined(_WIN32)
    // One "\n" per message, not "\r\n".
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    return attach ? cli::runMcpAttached(std::cin, std::cout, window)
                  : cli::runMcp(std::cin, std::cout);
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
    CLI::Option* jsonFlag = app.add_flag(
        "--json", json, "Print one JSON object on stdout instead of text (logs stay on stderr)");

    auto* info = app.add_subcommand("info", "Print version and build information");

    auto* toollib = app.add_subcommand("toollib", "Tool library files");
    toollib->require_subcommand(1);
    std::string toolLibraryFile;
    auto* check = toollib->add_subcommand("check", "Validate a tool library and list its tools");
    check->add_option("file", toolLibraryFile, "Tool library (*.ocamtools)")->required();
    std::string toolLibraryEditFile;
    std::string toolLibraryCommand;
    std::string toolLibraryArgs;
    auto* toollibEdit = toollib->add_subcommand(
        "edit", "Run a tool-library command on a library file, and save it (see 'commands')");
    toollibEdit->add_option("file", toolLibraryEditFile, "Tool library (*.ocamtools)")->required();
    toollibEdit->add_option("command", toolLibraryCommand, "The command, e.g. toollib.add")
        ->required();
    toollibEdit->add_option("args", toolLibraryArgs, "Its arguments as a JSON object");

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
    postCmd->add_option("--operation", postArgs.operations,
                        "Post only this operation of the setup (name or id; repeat for more): a "
                        "complete program of them, in program order; those turned off are not "
                        "posted");
    postCmd->add_option("--folder", postArgs.folders,
                        "Post only the operations of this folder of the setup (name or id; repeat "
                        "for more), as --operation does");
    postCmd->add_option("-o,--output", postArgs.output, "Output file (default: standard output)");
    postCmd->add_option("--ir", postArgs.ir,
                        "Also write the NC program (post API JSON) for external post processors");
    postCmd->add_flag("--verify", postArgs.verify,
                      "Back-plot the G-code and compare it with the toolpaths");
    postCmd->add_option(
        "--tolerance", postArgs.tolerance,
        "Largest deviation --verify accepts, in mm (default 0.0015, 3 decimals; in an "
        "inch program 0.00381, 0.00015 in)");
    std::optional<std::string> postLibrary;
    postCmd->add_option("--post-library", postLibrary,
                        "Post library folder with your defaults for the post's options "
                        "(<post id>.defaults.json; default: OxCAM's posts folder; \"\": none)");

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
    std::string backplotPost = "fanuc-generic-mill";
    backplotCmd->add_option("--post", backplotPost,
                            "The post that wrote it, whose dialect reads it: a built-in post's id "
                            "or a post file (*.js); default fanuc-generic-mill");

    auto* commandsCmd = app.add_subcommand("commands", "List the commands and their arguments");

    std::string queryFile;
    std::string queryName;
    std::string queryArgs;
    auto* queryCmd = app.add_subcommand("query", "Run a query on a project (see 'commands')");
    queryCmd->add_option("file", queryFile, "Project (*.ocam)")->required();
    queryCmd->add_option("query", queryName, "The query, e.g. model.holes")->required();
    queryCmd->add_option("args", queryArgs, "Its arguments as a JSON object");

    EditArgs editArgs;
    auto* editCmd = app.add_subcommand(
        "edit", "Run an edit or a batch of edits on a project, and save it (see 'commands')");
    editCmd->add_option("file", editArgs.file, "Project (*.ocam)")->required();
    editCmd->add_option("command", editArgs.command, "The edit, e.g. operation.add");
    editCmd->add_option("args", editArgs.args, "Its arguments as a JSON object");
    editCmd->add_option("--batch", editArgs.batch,
                        "A JSON array of {\"command\", \"args\"}, from a file or - (stdin): "
                        "one change, all or none");
    editCmd->add_option("-o,--output", editArgs.output, "Save to this file instead");
    const char* ignoreLockHelp = "Write even though another OxCAM holds the file's lock (one "
                                 "that crashed on another computer)";
    editCmd->add_flag("--ignore-lock", editArgs.ignoreLock, ignoreLockHelp);

    std::string newFile;
    std::string newName;
    std::string newModel;
    auto* newCmd = project->add_subcommand("new", "Make a new project file");
    newCmd->add_option("file", newFile, "The new project (*.ocam)")->required();
    newCmd->add_option("--name", newName, "Its name");
    newCmd->add_option("--model", newModel, "A STEP file to import into it");
    bool newIgnoreLock = false;
    newCmd->add_flag("--ignore-lock", newIgnoreLock, ignoreLockHelp);

    RenderArgs renderArgs;
    auto* renderCmd = app.add_subcommand(
        "render", "Draw a PNG of a project as the 3D view shows it, without a window");
    renderCmd->add_option("file", renderArgs.file, "Project (*.ocam)")->required();
    renderCmd->add_option("-o,--output", renderArgs.output, "The PNG to write")->required();
    renderCmd->add_option("--setup", renderArgs.setup, "Setup id or name (default: the first)");
    renderCmd->add_option("--view", renderArgs.view,
                          "iso (default), top, bottom, front, back, left or right, as the "
                          "setup's machine is oriented");
    renderCmd->add_option("--width", renderArgs.width, "Width in pixels (default 1200)");
    renderCmd->add_option("--height", renderArgs.height, "Height in pixels (default 800)");
    renderCmd->add_option("--toolpaths", renderArgs.toolpaths,
                          "all (default), none, or one operation's id or name");
    renderCmd->add_flag("--no-part", renderArgs.noPart, "Leave out the part");
    renderCmd->add_flag("--no-stock", renderArgs.noStock, "Leave out the stock");
    renderCmd->add_flag("--no-fixtures", renderArgs.noFixtures,
                        "Leave out fixtures and workholding");
    renderCmd->add_option("--sim-operation", renderArgs.simOperation,
                          "Show the simulated stock after this operation (id or name)");
    renderCmd->add_option("--sim-move", renderArgs.simMove,
                          "With --sim-operation: after this many of its moves (default: all)");
    renderCmd->add_flag("--no-tool", renderArgs.noTool, "With --sim-operation: leave out the tool");

    auto* mcpCmd = app.add_subcommand("mcp", "Serve the Model Context Protocol on stdin/stdout");
    bool mcpAttach = false;
    std::string mcpWindow;
    auto* attachFlag = mcpCmd->add_flag(
        "--attach", mcpAttach,
        "Act on the project open in OxCAM's window (it must let AI agents connect: Preferences)");
    mcpCmd
        ->add_option("--window", mcpWindow,
                     "With --attach, when several windows are open: the window's project path "
                     "or process id")
        ->needs(attachFlag);

    for (CLI::App* sub :
         {info, toollib, check, toollibEdit, project, projectInfoCmd, toolpathsCmd, postCmd,
          simulateCmd, backplotCmd, commandsCmd, queryCmd, editCmd, newCmd, renderCmd, mcpCmd}) {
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
        // The program's --json, as parsed (a subcommand's own --json <file> is not it).
        if (jsonFlag->count() > 0) {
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
            return runMcpServer(mcpAttach, mcpWindow);
        }
        if (check->parsed()) {
            return finish(cli::checkToolLibrary(cli::pathFromUtf8(toolLibraryFile)));
        }
        if (toollibEdit->parsed()) {
            return runToolLibraryEdit(toolLibraryEditFile, toolLibraryCommand, toolLibraryArgs);
        }
        if (postCmd->parsed()) {
            const ocam::document::Document doc =
                ocam::document::Document::open(cli::pathFromUtf8(postArgs.file));
            postArgs.postLibrary =
                postLibrary ? cli::pathFromUtf8(*postLibrary) : ocam::post::userPostFolder();
            return finish(cli::projectPost(doc, postArgs));
        }
        if (simulateCmd->parsed()) {
            const ocam::document::Document doc =
                ocam::document::Document::open(cli::pathFromUtf8(simArgs.file));
            return finish(cli::projectSimulate(doc, simArgs));
        }
        if (backplotCmd->parsed()) {
            return finish(cli::backplotFile(backplotPath, backplotPost));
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
        if (editCmd->parsed()) {
            return runEdit(editArgs);
        }
        if (newCmd->parsed()) {
            return projectNew(newFile, newName, newModel, newIgnoreLock);
        }
        if (renderCmd->parsed()) {
            return runRender(renderArgs);
        }
        if (info->parsed() || app.get_subcommands().empty()) {
            return finish(cli::info());
        }
    } catch (const ocam::Error& e) {
        ocam::logError("{}: {}", ocam::toString(e.code()), e.what());
        // A broken invariant is a bug, not a refusal of what was asked.
        const int code =
            e.code() == ocam::ErrorCode::Internal ? cli::kExitInternal : cli::kExitRefused;
        if (json) {
            printJson(cli::errorEnvelope(code, cmd::errorJson(e)));
        }
        return code;
    } catch (const std::exception& e) {
        ocam::logError("unexpected error: {}", e.what());
        if (json) {
            printJson(cli::errorEnvelope(cli::kExitInternal, cmd::errorJson(e)));
        }
        return cli::kExitInternal;
    }
    return cli::kExitOk;
}
