// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/agent/McpServer.hpp"

#include "ocam/agent/Reports.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/GeometryIds.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Log.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/post/PostFolder.hpp>
#include <ocam/view/Render.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <istream>
#include <list>
#include <map>
#include <mutex>
#include <ostream>
#include <thread>

namespace ocam::agent {

namespace cmd = document::commands;

namespace {

/// The protocol versions this server speaks, newest first.
// Not 2025-03-26: it requires JSON-RPC batches, which this server refuses (2025-06-18 dropped
// them).
const std::vector<std::string> kProtocolVersions{"2025-06-18", "2024-11-05"};

constexpr const char* kInstructions =
    "OxCAM projects (*.ocam): open one (or make one with new), query it, edit it, then "
    "generate toolpaths, simulate a setup and post G-code. list_commands names the queries and "
    "edits; describe_command gives one's arguments (for operation.add, every strategy's "
    "parameters). An edit, or a batch of them, is one undo step, all or none, and changes only "
    "the project in memory: save writes it. Lengths are mm. Geometry ids look like "
    "bracket@3f9a1c:f12 (from model.faces, model.edges, model.holes) and are bound to the model "
    "file's revision: query again after a model changes. Speeds and feeds are never filled in: "
    "what an edit leaves unset is shown in its result, and generation refuses a zero.";

constexpr const char* kAttachedInstructions =
    " Attached to OxCAM's window: the tools act on the project open there, which the user sees "
    "and edits too. Each edit is one step on the window's undo stack, labelled \"Agent: ...\". "
    "get_selection tells what the user has selected, select shows your picks in the window, "
    "screenshot shows the window as the user sees it.";

cmd::Arg arg(std::string name, cmd::ArgType type, bool required, std::string help) {
    return cmd::Arg{std::move(name), type, required, std::move(help), {}};
}

cmd::Arg overwriteArg() {
    return arg("overwrite", cmd::ArgType::Boolean, false,
               "Replace a file that is there (default false: refused).");
}

cmd::Arg projectArg() {
    return arg("project", cmd::ArgType::String, false,
               "The open project's path (default: the only one open).");
}

/// The tools, declared like commands so that their input schemas and checks come from one
/// declaration. `attached`: with the window's own.
std::vector<cmd::CommandInfo> makeTools(bool attached) {
    using T = cmd::ArgType;
    std::vector<cmd::CommandInfo> t;
    const auto tool = [&](std::string name, std::string help, std::vector<cmd::Arg> args) {
        cmd::CommandInfo c;
        c.name = std::move(name);
        c.label = c.name;
        c.help = std::move(help);
        c.args = std::move(args);
        t.push_back(std::move(c));
    };
    tool("open",
         "Opens a project file (*.ocam) and returns its summary (as project.get). A project "
         "already open is read again, unless it has unsaved changes.",
         {arg("path", T::String, true, "The project file.")});
    tool("new",
         "Makes a new project, to be saved at path (nothing is written until save), with a STEP "
         "file imported when given. Returns its summary (as project.get).",
         {arg("path", T::String, true, "Where it will be saved (*.ocam)."),
          arg("name", T::String, false, "Its name."),
          arg("model", T::String, false, "A STEP file to import.")});
    tool("close", "Closes an open project (unsaved changes are dropped).", {projectArg()});
    tool("list_commands",
         "The command catalog: every command with its kind, help and argument schema.", {});
    tool("describe_command", "One command's kind, help and argument schema.",
         {arg("name", T::String, true, "The command, e.g. model.holes.")});
    tool("query",
         "Runs a query on an open project: project.get, project.check, variable.list, "
         "sketch.get, inspection.get, setup.get, operation.get, model.faces, model.edges, "
         "model.holes. Changes nothing.",
         {projectArg(), arg("command", T::String, true, "The query's name."),
          arg("args", T::Object, false, "Its arguments (see describe_command).")});
    tool("edit",
         "Runs a project edit (command and args), or a batch of them (commands), as one undo "
         "step: all or none. A refusal says which command (index), which argument (path) and "
         "why, and changes nothing. Never saves.",
         {projectArg(), arg("command", T::String, false, "The edit, e.g. operation.add."),
          arg("args", T::Object, false, "Its arguments (see describe_command)."),
          arg("commands", T::ObjectList, false,
              "A batch: [{\"command\": name, \"args\": {...}}, ...]. Later commands see what "
              "earlier ones made, by name or by the ids their results give."),
          arg("label", T::String, false, "The undo step's label (default: the first change's).")});
    // args belongs to command; with commands, each command has its own.
    t.back().oneOf = {"command", "commands"};
    tool("undo",
         attached ? "Undoes the last change of the project in OxCAM's window, when it is an "
                    "agent's (labelled \"Agent: ...\"): the user's own steps are theirs."
                  : "Undoes the last change of an open project.",
         {projectArg()});
    tool("redo",
         attached ? "Redoes the change last undone in OxCAM's window, when it is an agent's."
                  : "Redoes the change last undone.",
         {projectArg()});
    tool("save",
         attached ? "Writes the window's project to its file, or to path (*.ocam, which it then "
                    "is). A path outside the project's folder is written only if the user allows "
                    "it. Refused while the file is open in another OxCAM, and over a file that "
                    "is there, unless overwrite."
                  : "Writes an open project to its file, or to path (which it then is). Refused "
                    "while the file is open in another OxCAM, and over a file this project did "
                    "not write (another file, or its own saved by another program since it was "
                    "opened), unless overwrite.",
         {projectArg(), arg("path", T::String, false, "Another file to save to."),
          arg("ignore_lock", T::Boolean, false,
              "Write even though another OxCAM holds the file's lock (one that crashed on "
              "another computer). Default false."),
          overwriteArg()});
    tool("toollib_edit",
         "Runs a tool-library command (toollib.new, toollib.add, toollib.set, toollib.remove: see "
         "describe_command) on a tool library file (*.ocamtools), outside any project, and saves "
         "the file. A refusal changes nothing.",
         {arg("path", T::String, true,
              attached ? "The tool library file (*.ocamtools): in the project's folder, or where "
                         "the user allows."
                       : "The tool library file."),
          arg("command", T::String, true, "The command, e.g. toollib.add."),
          arg("args", T::Object, false, "Its arguments (see describe_command).")});
    tool("generate",
         "Generates the toolpaths of every enabled operation, or of one setup or operation: "
         "moves, lengths, times, warnings and errors per operation. Reports progress and can be "
         "cancelled.",
         {projectArg(), arg("setup", T::String, false, "Only this setup (id or name)."),
          arg("operation", T::String, false, "Only this operation (id or name).")});
    tool("simulate",
         "Simulates a setup's material removal and compares the result with the part: removed "
         "volume, collisions, gouges and stock left per operation. Reports progress and can be "
         "cancelled.",
         {projectArg(), arg("setup", T::String, false, "The setup (default: the first)."),
          arg("resolution", T::Number, false, "Ray spacing in mm (default: from the stock)."),
          arg("tolerance", T::Number, false, "Comparison tolerance in mm (default 0.02)."),
          arg("max_excess", T::Number, false,
              "Report a problem when more stock than this is left on the part [mm].")});
    tool("post",
         "Posts a setup to G-code with its post (or another), returning the program text or "
         "writing it to a file. Reports progress and can be cancelled.",
         {projectArg(), arg("setup", T::String, false, "The setup (default: the first)."),
          arg("post", T::String, false, "A built-in post id or a post file (*.js)."),
          arg("options", T::Object, false, "Post option values for the program, {name: value}."),
          arg("operations", T::StringList, false,
              "Post only these operations of the setup (ids or names): a complete program of "
              "them, in program order. Those turned off are not posted. Default: every enabled "
              "operation."),
          arg("folders", T::StringList, false,
              "Post only the operations of these folders of the setup (ids or names), as "
              "operations does (with them)."),
          arg("machine", T::String, false, "A machine definition file (default: the setup's)."),
          arg("output", T::String, false,
              attached ? "Write the G-code to this file (with the post's extension) instead of "
                         "returning it: in the project's folder, or where the user allows."
                       : "Write the G-code to this file instead of returning it."),
          overwriteArg(),
          arg("nc_program", T::Boolean, false, "Also return the NC program the post receives."),
          arg("verify", T::Boolean, false,
              "Back-plot the G-code and compare it with the "
              "toolpaths."),
          arg("tolerance", T::Number, false,
              "The largest deviation verify accepts [mm] (default 0.0015, 0.00381 for an inch "
              "program).")});
    tool("render",
         "A PNG of the project as the GUI's 3D view shows it, drawn without a window: the part, "
         "the stock, fixtures and workholding, toolpaths, or the simulated stock at a position. "
         "The picture comes back as image content (and is written to path when given).",
         {projectArg(),
          arg("path", T::String, false,
              attached ? "Also write the PNG to this file (*.png): in the project's folder, or "
                         "where the user allows."
                       : "Also write the PNG to this file."),
          overwriteArg(),
          arg("setup", T::String, false, "The setup (id or name; default: the first)."),
          arg("view", T::String, false,
              "iso (default), top, bottom, front, back, left or right, relative to the setup's "
              "machine."),
          arg("width", T::Integer, false, "Width in pixels, 16 to 4096 (default 1200)."),
          arg("height", T::Integer, false, "Height in pixels, 16 to 4096 (default 800)."),
          arg("part", T::Boolean, false, "Show the part (default true)."),
          arg("stock", T::Boolean, false, "Show the stock (default true)."),
          arg("fixtures", T::Boolean, false, "Show fixtures and workholding (default true)."),
          arg("toolpaths", T::String, false,
              "all (default: every enabled operation of the setup), none, or one operation (id "
              "or name), drawn emphasized."),
          arg("simulation", T::Object, false,
              "Show the simulated stock instead of the stock: {\"operation\": id or name, "
              "\"move\": moves of it done (default: all), \"tool\": show the tool (default "
              "true)}.")});
    if (attached) {
        tool("get_selection",
             "What the user has selected in OxCAM's window: the item of the project tree "
             "(kind, id, name; with several operations selected, items lists them all) and the "
             "faces, edges and vertices picked in the 3D view, as "
             "geometry ids.",
             {});
        tool("select",
             "Selects in OxCAM's window, to show the user what you mean: an item of the project "
             "tree (a setup, operation, folder, model or tool, by id or name) and faces, edges, "
             "vertices "
             "or holes in the 3D view, by geometry id. What is not given is cleared: no item "
             "leaves none selected in the tree, no geometry none in the view.",
             {arg("item", T::String, false,
                  "A setup, operation, folder, model or tool (id or name)."),
              arg("geometry", T::StringList, false, "Geometry ids, e.g. bracket@3f9a1c:f12.")});
        tool("screenshot",
             "A PNG of OxCAM's window as the user sees it, or of its 3D view alone, at most 4096 "
             "pixels a side. The picture comes back as image content (and is written to path "
             "when given).",
             {arg("view", T::Boolean, false, "Only the 3D view (default false: the window)."),
              arg("path", T::String, false,
                  "Also write the PNG to this file (*.png): in the project's folder, or where "
                  "the user allows."),
              overwriteArg()});
    }
    return t;
}

const std::vector<cmd::CommandInfo>& tools(bool attached) {
    static const std::vector<cmd::CommandInfo> headless = makeTools(false);
    static const std::vector<cmd::CommandInfo> window = makeTools(true);
    return attached ? window : headless;
}

Json toolList(bool attached) {
    Json list = Json::array();
    for (const cmd::CommandInfo& t : tools(attached)) {
        Json schema = t.schema();
        schema.erase("$schema");
        list.push_back(Json{{"name", t.name}, {"description", t.help}, {"inputSchema", schema}});
    }
    return list;
}

Json rpcError(const Json& id, int code, const std::string& message) {
    return Json{{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}

Json rpcResult(const Json& id, Json result) {
    return Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}};
}

std::string dump(const Json& j) {
    return j.dump(-1, ' ', false, Json::error_handler_t::replace);
}

/// A tool's answer: the structured content, and the same as text for clients that read only
/// text.
Json toolResult(const Json& content, bool isError) {
    return Json{{"content", Json::array({Json{{"type", "text"}, {"text", dump(content)}}})},
                {"structuredContent", content},
                {"isError", isError}};
}

std::string base64(const std::vector<std::uint8_t>& bytes) {
    static constexpr char kDigits[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string text;
    text.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const std::uint32_t n = (std::uint32_t{bytes[i]} << 16) |
                                (i + 1 < bytes.size() ? std::uint32_t{bytes[i + 1]} << 8 : 0u) |
                                (i + 2 < bytes.size() ? std::uint32_t{bytes[i + 2]} : 0u);
        text += kDigits[(n >> 18) & 63];
        text += kDigits[(n >> 12) & 63];
        text += i + 1 < bytes.size() ? kDigits[(n >> 6) & 63] : '=';
        text += i + 2 < bytes.size() ? kDigits[n & 63] : '=';
    }
    return text;
}

/// Copies an optional argument into `field`, which keeps its default (the CLI's too) when the
/// argument is absent. checkArgs has checked its type.
template <typename T> void readArg(const Json& args, const char* key, T& field) {
    if (args.contains(key)) {
        field = args.at(key).get<T>();
    }
}

/// A tool's successful result, in the CLI's --json envelope.
Json okEnvelope(Json result) {
    Report r;
    r.json = std::move(result);
    return envelope(r);
}

std::string pathKey(const std::string& path) {
    // Absolute first: weakly_canonical keeps a relative path none of whose parts exists yet, and
    // the key of a new project would change once it is saved.
    std::error_code ec;
    std::filesystem::path given = std::filesystem::absolute(pathFromUtf8(path), ec);
    if (ec) {
        given = pathFromUtf8(path);
    }
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(given, ec);
    return utf8(ec ? given : canonical);
}

/// Open projects by path: on Windows, as its file system does, whatever the letters' case.
struct PathLess {
    bool operator()(const std::string& a, const std::string& b) const {
#if defined(_WIN32)
        const auto lower = [](unsigned char c) {
            return static_cast<unsigned char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
        };
        return std::lexicographical_compare(
            a.begin(), a.end(), b.begin(), b.end(), [&](char x, char y) {
                return lower(static_cast<unsigned char>(x)) < lower(static_cast<unsigned char>(y));
            });
#else
        return a < b;
#endif
    }
};

bool samePath(const std::string& a, const std::string& b) {
    return !PathLess{}(a, b) && !PathLess{}(b, a);
}

using Documents = std::map<std::string, document::Document, PathLess>;

/// `object[key]` when it is a string; empty when absent or of another type.
std::string stringField(const Json& object, const char* key) {
    const auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
}

/// A request's id when it is one JSON-RPC allows (a string or a number); null otherwise.
Json requestId(const Json& message) {
    if (!message.is_object()) {
        return Json();
    }
    const auto it = message.find("id");
    return it != message.end() && (it->is_string() || it->is_number()) ? *it : Json();
}

/// The tool error of an exception, in the CLI's --json envelope.
Json errorAnswer(const std::exception& e, const std::string& tool) {
    const bool internal = dynamic_cast<const Error*>(&e) == nullptr;
    return toolResult(
        errorEnvelope(internal ? kExitInternal : kExitRefused, cmd::errorJson(e, tool)), true);
}

/// The tools that work on a snapshot, on a thread of their own.
bool isLong(const std::string& tool) {
    return tool == "generate" || tool == "simulate" || tool == "post" || tool == "render";
}

/// A file an edit imports: a STEP model, or a workholding library file and its bodies.
struct FileToImport {
    bool workholding = false;
    std::string path;
};

/// The files an edit (one command or a batch) imports, which an attached window imports off
/// its thread before the edit runs (the edit then takes them from the document).
std::vector<FileToImport> filesToImport(const Json& args) {
    std::vector<FileToImport> files;
    const auto add = [&](const Json& command, const Json& commandArgs) {
        if (!command.is_string() || !commandArgs.is_object()) {
            return;
        }
        const std::string name = command.get<std::string>();
        const auto text = [&](const char* key) {
            const auto it = commandArgs.find(key);
            return it != commandArgs.end() && it->is_string() ? it->get<std::string>()
                                                              : std::string();
        };
        if ((name == "model.import" || name == "model.replace") && !text("path").empty()) {
            files.push_back({false, text("path")});
        }
        if ((name == "setup.workholding" || name == "workholding.add" ||
             name == "workholding.set") &&
            !text("library").empty()) {
            files.push_back({true, text("library")});
        }
    };
    if (const auto batch = args.find("commands"); batch != args.end() && batch->is_array()) {
        for (const Json& c : *batch) {
            if (c.is_object()) {
                add(c.value("command", Json()), c.value("args", Json::object()));
            }
        }
    } else if (args.contains("command")) {
        add(args.at("command"), args.value("args", Json::object()));
    }
    return files;
}

/// What a worker imported for an edit, for the documents to keep.
struct Imported {
    std::vector<document::ImportedModel> models;
    std::vector<std::pair<document::WorkholdingPackage, std::map<std::string, cad::Model>>>
        workholdings;
};

/// notifications/progress for a request's progressToken: at most one per percent, or when the
/// stage changes; the progress always increases, as MCP requires. Thread-safe.
class McpProgress final : public ProgressSink {
public:
    McpProgress(McpServer::Send send, Json token)
        : send_(std::move(send)), token_(std::move(token)) {}

    void report(double fraction, std::string_view stage) override {
        const double progress = std::clamp(fraction, 0.0, 1.0) * 100.0;
        std::lock_guard lock(mutex_);
        const bool nextPercent = static_cast<int>(progress) > static_cast<int>(last_);
        const bool newStage = stage != stage_ && progress > last_;
        if (last_ >= 0.0 && !nextPercent && !newStage) {
            return;
        }
        last_ = progress;
        stage_ = std::string(stage);
        Json params{{"progressToken", token_},
                    {"progress", std::round(last_ * 1000.0) / 1000.0},
                    {"total", 100}};
        if (!stage_.empty()) {
            params["message"] = stage_;
        }
        send_(Json{{"jsonrpc", "2.0"}, {"method", "notifications/progress"}, {"params", params}});
    }

private:
    McpServer::Send send_;
    Json token_;
    std::mutex mutex_;
    double last_ = -1.0;
    std::string stage_;
};

/// Runs posted tasks one after another on a thread of its own (oxcam-cli's documents).
class TaskQueue {
public:
    TaskQueue() : thread_([this] { loop(); }) {}
    ~TaskQueue() {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_all();
        thread_.join();
    }
    void post(std::function<void()> task) {
        {
            std::lock_guard lock(mutex_);
            tasks_.push_back(std::move(task));
        }
        ready_.notify_all();
    }

private:
    void loop() {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [&] { return stopping_ || !tasks_.empty(); });
                if (tasks_.empty()) {
                    return;
                }
                task = std::move(tasks_.front());
                tasks_.pop_front();
            }
            task();
        }
    }

    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::function<void()>> tasks_;
    bool stopping_ = false;
    std::thread thread_;
};

} // namespace

struct McpServer::State : std::enable_shared_from_this<State> {
    Send send;
    Post post;
    AttachedWindow* window = nullptr;
    Documents documents; ///< Headless only; touched only where the documents live.

    mutable std::mutex mutex;
    std::condition_variable idle;
    struct Running {
        std::shared_ptr<CancelToken> cancel;
        bool cancelled = false;
        /// A change that has begun: it runs to its end and is answered, whatever the client
        /// cancels (an edit or a save half done is never left unanswered).
        bool committed = false;
    };
    std::map<std::string, Running> running; ///< By the request id's JSON text.
    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };
    std::list<Worker> workers;

    bool attached() const { return window != nullptr; }

    /// Answers request `id` (unless it was cancelled) and takes it off the pending ones.
    /// A request that gets no answer.
    void forget(const Json& id) {
        {
            std::lock_guard lock(mutex);
            running.erase(dump(id));
        }
        idle.notify_all();
    }

    void answer(const Json& id, const Json& message) {
        const std::string key = dump(id);
        bool cancelled = false;
        {
            std::lock_guard lock(mutex);
            const auto it = running.find(key);
            cancelled = it != running.end() && it->second.cancelled;
        }
        if (!cancelled) {
            send(message);
        }
        // Done only once answered: waitIdle() must not return before the answer is sent.
        {
            std::lock_guard lock(mutex);
            running.erase(key);
        }
        idle.notify_all();
    }

    /// The open project the arguments name (or the only one), with its key: its path.
    Documents::iterator find(const Json& args, std::string_view tool) {
        if (args.contains("project")) {
            const auto it = documents.find(pathKey(args.at("project").get<std::string>()));
            if (it == documents.end()) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, std::string(tool), "/project",
                                        fmt::format("'{}' is not open: open it first",
                                                    args.at("project").get<std::string>()));
            }
            return it;
        }
        if (documents.size() != 1) {
            throw cmd::CommandError(ErrorCode::InvalidArgument, std::string(tool), "/project",
                                    documents.empty()
                                        ? std::string("no project is open: open one first")
                                        : std::string("several projects are open: name one"));
        }
        return documents.begin();
    }

    document::Document& documentFor(const Json& args, std::string_view tool) {
        if (!window) {
            return find(args, tool)->second;
        }
        document::Document& doc = window->document();
        if (args.contains("project")) {
            const std::string asked = pathKey(args.at("project").get<std::string>());
            const std::string open = doc.path() ? pathKey(utf8(*doc.path())) : std::string();
            if (!samePath(asked, open)) {
                throw cmd::CommandError(
                    ErrorCode::InvalidArgument, std::string(tool), "/project",
                    fmt::format("OxCAM's window has {} open, not {}",
                                open.empty() ? std::string("an unsaved project") : open, asked));
            }
        }
        return doc;
    }

    /// The file a tool may write, given as `text` at `at`. Headless, any (the CLI's rights).
    /// Attached: an absolute path with one of `extensions` (none: any), inside the project's
    /// folder or allowed by the user, and not over a file that is there without overwrite
    /// (`replaces`: a tool that edits the file it names) or the project's own file.
    std::filesystem::path writable(const std::string& tool, const std::string& at,
                                   const std::string& text,
                                   std::initializer_list<std::string_view> extensions,
                                   const std::string& what, bool overwrite, bool replaces = false) {
        std::filesystem::path path = pathFromUtf8(text);
        if (!window) {
            return path;
        }
        const auto refuseWrite = [&](const std::string& why) {
            throw cmd::CommandError(ErrorCode::InvalidArgument, tool, at, why);
        };
        if (!path.is_absolute()) {
            refuseWrite(fmt::format("give an absolute path, not {}", text));
        }
        path = path.lexically_normal();
        const auto lower = [](std::string s) {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
                return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
            });
            return s;
        };
        if (extensions.size() > 0) {
            const std::string ext = lower(utf8(path.extension()));
            if (std::find(extensions.begin(), extensions.end(), ext) == extensions.end()) {
                std::string list;
                for (const std::string_view e : extensions) {
                    list += list.empty() ? std::string(e) : " or " + std::string(e);
                }
                refuseWrite(fmt::format("{} must end in {}", text, list));
            }
        }
        const document::Document& doc = window->document();
        std::error_code ec;
        const bool own = doc.path() && std::filesystem::equivalent(path, *doc.path(), ec);
        if (own) {
            return path; // the window's own file: saved as the window saves it
        }
        if (!overwrite && !replaces && std::filesystem::exists(path, ec)) {
            refuseWrite(fmt::format("{} exists: give overwrite: true to replace it", text));
        }
        bool inside = false;
        if (doc.path()) {
            const auto folder = std::filesystem::weakly_canonical(doc.path()->parent_path(), ec);
            const auto target = std::filesystem::weakly_canonical(path, ec);
            const auto relative = target.lexically_relative(folder);
            inside = !ec && !folder.empty() && !relative.empty() && relative.is_relative() &&
                     *relative.begin() != "..";
        }
        if (!inside && !window->allowWrite(what, path)) {
            refuseWrite(fmt::format("the user did not allow writing {}: write in the project's "
                                    "folder, or ask them",
                                    text));
        }
        return path;
    }

    /// Edits are refused while the window cannot take them.
    void checkEditable(const std::string& tool) {
        if (window) {
            const std::string why = window->editBlocked();
            if (!why.empty()) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, tool, "", why);
            }
        }
    }

    /// Runs a tool where the documents live: its structured result (`picture` gets an image to
    /// send with it), or throws.
    Json call(const cmd::CommandInfo& tool, const Json& args, std::vector<std::uint8_t>& picture) {
        cmd::checkArgs(tool, args);
        const std::string& name = tool.name;
        if (window && (name == "open" || name == "new" || name == "close")) {
            throw cmd::CommandError(ErrorCode::InvalidArgument, name, "",
                                    "attached to OxCAM's window, which has its own project: "
                                    "open, make and close projects there");
        }
        if (name == "open") {
            // Opened and summarised aside: a project already open stays as it is if this fails.
            std::string key = pathKey(args.at("path").get<std::string>());
            if (const auto open = documents.find(key);
                open != documents.end() && open->second.isModified()) {
                throw cmd::CommandError(
                    ErrorCode::InvalidArgument, name, "/path",
                    fmt::format("{} is open with unsaved changes: save or close it first",
                                open->first));
            }
            document::Document doc = document::Document::open(pathFromUtf8(key));
            if (const auto open = documents.find(key); open != documents.end()) {
                // Keyed by the file opened (in a case-sensitive folder, another than the one open)
                documents.erase(open);
            }
            Json summary = cmd::query(doc, "project.get", Json::object());
            summary["project"] = key;
            documents.emplace(key, std::move(doc));
            return okEnvelope(std::move(summary));
        }
        if (name == "new") {
            const std::string key = pathKey(args.at("path").get<std::string>());
            if (documents.contains(key)) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, name, "/path",
                                        fmt::format("{} is open: close it first", key));
            }
            Json given = Json::object();
            for (const char* k : {"name", "model"}) {
                if (args.contains(k)) {
                    given[k] = args.at(k);
                }
            }
            document::Document doc = cmd::newProject(given);
            Json summary = cmd::query(doc, "project.get", Json::object());
            summary["project"] = key;
            documents.insert_or_assign(key, std::move(doc));
            return okEnvelope(std::move(summary));
        }
        if (name == "close") {
            const auto it = find(args, name);
            const std::string key = it->first;
            documents.erase(it);
            return okEnvelope(Json{{"closed", key}});
        }
        if (name == "edit") {
            document::Document& doc = documentFor(args, name);
            checkEditable(name);
            std::string label = args.value("label", std::string());
            if (args.contains("commands")) {
                if (args.contains("args")) {
                    throw cmd::CommandError(ErrorCode::InvalidArgument, name, "/args",
                                            "args goes with command; in a batch each of the "
                                            "commands has its own");
                }
                if (window) {
                    // One step on the window's undo stack, said to be the agent's.
                    if (label.empty()) {
                        const Json& first = args.at("commands");
                        const std::string command =
                            first.empty() ? std::string() : stringField(first.at(0), "command");
                        const cmd::CommandInfo* info = cmd::findCommand(command);
                        label = info ? info->label : command;
                    }
                    label = "Agent: " + label;
                }
                return okEnvelope(cmd::runBatch(doc, args.at("commands"), label));
            }
            const std::string command = args.at("command").get<std::string>();
            const cmd::CommandInfo* info = cmd::findCommand(command);
            if (info && info->kind != cmd::Kind::ProjectEdit) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, command, "",
                                        fmt::format("{} is not an edit: {}", command,
                                                    info->kind == cmd::Kind::Query
                                                        ? "run it with query"
                                                        : "it is a tool of its own"));
            }
            if (window) {
                label = "Agent: " + (label.empty() ? (info ? info->label : command) : label);
            }
            return okEnvelope(cmd::run(doc, command, args.value("args", Json::object()), label));
        }
        if (name == "undo" || name == "redo") {
            document::Document& doc = documentFor(args, name);
            checkEditable(name);
            if (window) {
                // Attached, an agent takes back (or does again) its own steps, not the user's.
                const bool undo = name == "undo";
                const bool can = undo ? doc.canUndo() : doc.canRedo();
                const std::string step = undo ? doc.undoLabel() : doc.redoLabel();
                if (can && !step.starts_with("Agent: ")) {
                    throw cmd::CommandError(
                        ErrorCode::InvalidArgument, name, "",
                        fmt::format("the step to {} in OxCAM's window is the user's (\"{}\"), not "
                                    "an agent's: an agent may only {} its own steps",
                                    name, step, name));
                }
            }
            return okEnvelope(cmd::runAction(doc, name, Json::object()));
        }
        if (name == "save") {
            if (window) {
                // Not while a dialog edits a copy of the project, nor under the simulation.
                checkEditable(name);
                document::Document& doc = documentFor(args, name);
                std::optional<std::string> path;
                if (args.contains("path")) {
                    path = pathKey(args.at("path").get<std::string>());
                    (void)writable(name, "/path", *path, {".ocam"}, "the project",
                                   args.value("overwrite", false));
                }
                window->save(path, args.value("ignore_lock", false));
                return okEnvelope(Json{{"saved", doc.path() ? utf8(*doc.path()) : std::string()}});
            }
            const auto it = find(args, name);
            // No path: the document's own file (its key may name it in other letters' case).
            const std::string key = args.contains("path")
                                        ? pathKey(args.at("path").get<std::string>())
                                    : it->second.path() ? pathKey(utf8(*it->second.path()))
                                                        : it->first;
            const bool same = samePath(key, it->first);
            if (!same && documents.contains(key)) {
                throw cmd::CommandError(ErrorCode::InvalidArgument, name, "/path",
                                        fmt::format("{} is open: close it first", key));
            }
            // Refused while another OxCAM has it open (ADR-0010 section 3).
            Json saveArgs{{"path", key}};
            for (const char* k : {"ignore_lock", "overwrite"}) {
                if (args.contains(k)) {
                    saveArgs[k] = args.at(k);
                }
            }
            Json result;
            try {
                result = cmd::runAction(it->second, "save", saveArgs);
            } catch (const cmd::CommandError& c) {
                throw cmd::CommandError(c.code(), name, args.contains("path") ? c.path() : "",
                                        c.what());
            }
            if (!same) {
                // Saved as another file: it is now that one.
                auto node = documents.extract(it);
                node.key() = key;
                documents.insert(std::move(node));
            }
            return okEnvelope(std::move(result));
        }
        if (name == "toollib_edit") {
            // The tool library window edits a library and saves it when the user closes it: not
            // while it, or any dialog, is open.
            checkEditable(name);
            const std::string text = args.at("path").get<std::string>();
            return okEnvelope(cmd::runLibrary(
                writable(name, "/path", text, {".ocamtools"}, "a tool library", false, true),
                args.at("command").get<std::string>(), args.value("args", Json::object())));
        }
        if (name == "list_commands") {
            return okEnvelope(cmd::catalogJson());
        }
        if (name == "describe_command") {
            const cmd::CommandInfo* c = cmd::findCommand(args.at("name").get<std::string>());
            if (!c) {
                throw cmd::CommandError(
                    ErrorCode::InvalidArgument, name, "/name",
                    fmt::format("no command '{}'", args.at("name").get<std::string>()));
            }
            return okEnvelope(cmd::describe(*c));
        }
        if (name == "query") {
            const document::Document& doc = documentFor(args, name);
            return okEnvelope(cmd::query(doc, args.at("command").get<std::string>(),
                                         args.value("args", Json::object())));
        }
        if (name == "get_selection") {
            return okEnvelope(selectionJson(window->document(), window->selection()));
        }
        if (name == "select") {
            checkEditable(name); // a selection changes the panels a dialog may be editing
            const document::Document& doc = window->document();
            WindowSelection wanted;
            if (args.contains("item")) {
                std::tie(wanted.kind, wanted.id) = findItem(doc.project(), args.at("item"));
            }
            if (args.contains("geometry")) {
                const Json& ids = args.at("geometry");
                for (std::size_t i = 0; i < ids.size(); ++i) {
                    const auto g = document::resolveGeometryId(
                        doc, ids.at(i).get<std::string>(), name, fmt::format("/geometry/{}", i));
                    wanted.shapes.push_back(
                        {g.model->id,
                         g.kind == document::GeometryKind::Edge     ? cad::SubShapeType::Edge
                         : g.kind == document::GeometryKind::Vertex ? cad::SubShapeType::Vertex
                                                                    : cad::SubShapeType::Face,
                         g.index});
                }
            }
            window->select(wanted);
            return okEnvelope(selectionJson(doc, window->selection()));
        }
        if (name == "screenshot") {
            const bool view = args.value("view", false);
            picture = window->screenshot(view);
            Json result{{"what", view ? "view" : "window"}, {"bytes", picture.size()}};
            if (args.contains("path")) {
                const std::string path = args.at("path").get<std::string>();
                writeFileAtomic(writable(name, "/path", path, {".png"}, "a screenshot",
                                         args.value("overwrite", false)),
                                std::string_view(reinterpret_cast<const char*>(picture.data()),
                                                 picture.size()));
                result["path"] = path;
            }
            return okEnvelope(std::move(result));
        }
        throw Error(ErrorCode::Internal, fmt::format("tool {} has no handler", name));
    }

    /// generate, simulate, post and render, on a snapshot (`picture` gets render's PNG).
    static Json callLong(const std::string& name, const document::Document& doc, const Json& args,
                         CancelToken& cancel, ProgressSink& progress, bool& isError,
                         std::vector<std::uint8_t>& picture) {
        Report report;
        if (name == "render") {
            Json options = args;
            for (const char* key : {"project", "path", "overwrite"}) {
                options.erase(key);
            }
            std::string output;
            readArg(args, "path", output);
            report = projectRender(doc, options, output, &picture, &cancel);
        } else if (name == "generate") {
            std::string setup;
            std::string operation;
            readArg(args, "setup", setup);
            readArg(args, "operation", operation);
            report = projectToolpaths(doc, {}, setup, operation, &cancel, &progress);
        } else if (name == "simulate") {
            SimulateArgs s;
            readArg(args, "setup", s.setup);
            readArg(args, "resolution", s.resolution);
            readArg(args, "tolerance", s.tolerance);
            readArg(args, "max_excess", s.maxExcess);
            report = projectSimulate(doc, s, &cancel, &progress);
        } else {
            PostArgs p;
            readArg(args, "setup", p.setup);
            readArg(args, "post", p.post);
            readArg(args, "options", p.optionValues);
            readArg(args, "operations", p.operations);
            readArg(args, "folders", p.folders);
            readArg(args, "machine", p.machine);
            readArg(args, "output", p.output);
            p.outputOfPost = args.value("output_of_post", false);
            p.postLibrary = pathFromUtf8(args.value("post_library", std::string()));
            readArg(args, "nc_program", p.includeProgram);
            readArg(args, "verify", p.verify);
            if (args.contains("tolerance")) {
                p.tolerance = args.at("tolerance").get<double>();
            }
            report = projectPost(doc, p, &cancel, &progress);
        }
        cancel.throwIfCancelled();
        // A post that made no program failed, as a refusal does (not so a simulation that found
        // collisions).
        isError = !report.error.is_null() || (name == "post" && report.exitCode != kExitOk);
        return envelope(report);
    }

    /// A tree item by id or name: its kind and id.
    static std::pair<std::string, Uuid> findItem(const document::Project& p, const Json& ref) {
        const std::string text = ref.get<std::string>();
        const auto id = Uuid::parse(text);
        std::vector<std::pair<std::string, Uuid>> found;
        const auto match = [&](const std::string& kind, const Uuid& itemId,
                               const std::string& itemName) {
            if ((id && itemId == *id) || itemName == text) {
                found.emplace_back(kind, itemId);
            }
        };
        for (const auto& s : p.setups) {
            match("setup", s.id, s.name);
            for (const auto& op : s.operations) {
                match("operation", op.id, op.name);
            }
            for (const auto& f : s.folders) {
                match("folder", f.id, f.name);
            }
        }
        for (const auto& m : p.models) {
            match("model", m.id, m.name);
        }
        for (const auto& t : p.tools.tools) {
            match("tool", t.id, t.name);
        }
        if (found.empty()) {
            throw cmd::CommandError(
                ErrorCode::InvalidArgument, "select", "/item",
                fmt::format("no setup, operation, folder, model or tool '{}'", text));
        }
        if (found.size() > 1) {
            throw cmd::CommandError(
                ErrorCode::InvalidArgument, "select", "/item",
                fmt::format("more than one item is named '{}': use its id", text));
        }
        return found.front();
    }

    /// A window's selection with names and geometry ids.
    static Json selectionJson(const document::Document& doc, const WindowSelection& s) {
        const document::Project& p = doc.project();
        Json item = nullptr;
        if (!s.kind.empty()) {
            item = Json{{"kind", s.kind}, {"id", s.id.toString()}};
            std::string itemName;
            if (s.kind == "project") {
                itemName = p.name;
                item.erase("id");
            } else if (s.kind == "inspection") {
                item.erase("id"); // the project's one plan (DL-0124)
            } else if (const auto* setup = p.findSetup(s.id)) {
                itemName = setup->name;
            } else if (const auto* op = p.findOperation(s.id)) {
                itemName = op->name;
            } else if (const auto* model = p.findModel(s.id)) {
                itemName = model->name;
            } else if (const auto* tool = p.tools.findTool(s.id)) {
                itemName = tool->name;
            } else if (s.kind == "folder") {
                for (const auto& each : p.setups) {
                    if (const auto* folder = document::findFolder(each, s.id)) {
                        itemName = folder->name;
                    }
                }
            }
            item["name"] = itemName;
        }
        // Several operations selected (#140): all of them, `item` the current one.
        Json items = Json::array();
        for (const Uuid& id : s.ids) {
            const auto* op = p.findOperation(id);
            items.push_back(
                Json{{"kind", s.kind}, {"id", id.toString()}, {"name", op ? op->name : ""}});
        }
        Json geometry = Json::array();
        for (const WindowShape& shape : s.shapes) {
            if (const document::ModelEntry* model = p.findModel(shape.model)) {
                const document::GeometryKind kind =
                    shape.type == cad::SubShapeType::Edge     ? document::GeometryKind::Edge
                    : shape.type == cad::SubShapeType::Vertex ? document::GeometryKind::Vertex
                                                              : document::GeometryKind::Face;
                geometry.push_back(document::geometryId(p, *model, kind, shape.index));
            }
        }
        Json answer{{"item", item}, {"geometry", geometry}};
        if (items.size() > 1) {
            answer["items"] = items;
        }
        return answer;
    }

    /// A tool result with a PNG after it, as image content.
    static Json withPicture(Json answer, const std::vector<std::uint8_t>& picture) {
        if (!picture.empty()) {
            answer["content"].push_back(
                Json{{"type", "image"}, {"data", base64(picture)}, {"mimeType", "image/png"}});
        }
        return answer;
    }

    /// Imports an edit's files on a thread of its own, keeps them in the window's document,
    /// then runs the edit where the documents live (it takes them from there). A file that does
    /// not import is left to the edit, which reports it.
    void importThenRun(const Json& id, const cmd::CommandInfo& tool, const Json& args,
                       std::shared_ptr<CancelToken> cancel, const Json& progressToken,
                       std::vector<FileToImport> files) {
        auto done = std::make_shared<std::atomic<bool>>(false);
        auto self = shared_from_this();
        const cmd::CommandInfo* command = &tool;
        std::lock_guard lock(mutex);
        reapWorkers();
        workers.push_back(Worker{
            std::thread([self, id, command, args, cancel, progressToken, files, done] {
                auto imported = std::make_shared<Imported>();
                NullProgress progress;
                try {
                    for (const FileToImport& f : files) {
                        if (f.workholding) {
                            document::WorkholdingPackage package =
                                document::loadWorkholdingFile(pathFromUtf8(f.path));
                            auto bodies =
                                document::importWorkholdingBodies(package, *cancel, progress);
                            imported->workholdings.emplace_back(std::move(package),
                                                                std::move(bodies));
                        } else {
                            imported->models.push_back(
                                document::importModelFile(pathFromUtf8(f.path), *cancel, progress));
                        }
                    }
                } catch (const OperationCancelled& e) {
                    self->answer(id, rpcResult(id, errorAnswer(e, command->name)));
                    done->store(true);
                    return;
                } catch (const std::exception&) {
                    // The edit reads it again and says what is wrong, in its own terms.
                }
                const std::weak_ptr<State> weak = self;
                self->post([weak, id, command, args, cancel, progressToken, imported] {
                    if (const auto s = weak.lock()) {
                        s->keep(*imported);
                        s->runCall(id, *command, args, cancel, progressToken, true);
                    }
                });
                done->store(true);
            }),
            done});
    }

    /// Keeps what a worker imported in the window's document (runtime caches, not changes).
    void keep(Imported& imported) {
        if (!window) {
            return;
        }
        document::Document& doc = window->document();
        for (document::ImportedModel& m : imported.models) {
            doc.keepImported(std::move(m));
        }
        for (auto& [package, bodies] : imported.workholdings) {
            try {
                doc.keepWorkholdingFiles(package, std::move(bodies));
            } catch (const Error&) {
                // An invalid template: the edit refuses it, naming the argument.
            }
        }
    }

    /// Reaps the worker threads that are done.
    void reapWorkers() {
        for (auto it = workers.begin(); it != workers.end();) {
            if (it->done->load()) {
                it->thread.join();
                it = workers.erase(it);
            } else {
                ++it;
            }
        }
    }

    /// Runs a tool call where the documents live; generate, simulate and post go on to a thread
    /// of their own with a snapshot.
    void runCall(const Json& id, const cmd::CommandInfo& tool, const Json& args,
                 std::shared_ptr<CancelToken> cancel, const Json& progressToken,
                 bool imported = false) {
        const std::string name = tool.name;
        try {
            if (cancel->isCancelled()) {
                forget(id); // cancelled before it ran: nobody waits for an answer
                return;
            }
            if (window && name == "edit" && !imported) {
                // The window stays responsive while the files are imported.
                if (auto files = filesToImport(args); !files.empty()) {
                    cmd::checkArgs(tool, args);
                    checkEditable(name);
                    importThenRun(id, tool, args, cancel, progressToken, std::move(files));
                    return;
                }
            }
            if (!isLong(name)) {
                // From here it runs to its end: a cancellation that came first still stops it.
                std::lock_guard lock(mutex);
                const auto it = running.find(dump(id));
                if (it == running.end() || it->second.cancelled) {
                    if (it != running.end()) {
                        running.erase(it);
                    }
                    idle.notify_all();
                    return;
                }
                it->second.committed = true;
            }
            if (isLong(name)) {
                cmd::checkArgs(tool, args);
                Json longArgs = args;
                if (name == "post" && args.contains("output")) {
                    longArgs["output"] =
                        utf8(writable(name, "/output", args.at("output").get<std::string>(), {},
                                      "G-code", args.value("overwrite", false)));
                    longArgs["output_of_post"] = attached();
                }
                if (name == "post") {
                    // The user's defaults for the post's options (#315): the window's post
                    // library, else the user's.
                    longArgs["post_library"] =
                        utf8(window ? window->postLibraryFolder() : post::userPostFolder());
                }
                if (name == "render" && args.contains("path")) {
                    longArgs["path"] =
                        utf8(writable(name, "/path", args.at("path").get<std::string>(), {".png"},
                                      "a picture of the project", args.value("overwrite", false)));
                }
                // Render draws the models: a window may draw (and triangulate) the same shapes
                // meanwhile, so it draws copies of its own, made here on the documents' thread.
                const document::Document& source = documentFor(args, name);
                auto snapshot = std::make_shared<const document::Document>(
                    name == "render" ? source.drawingSnapshot() : source.snapshot());
                auto done = std::make_shared<std::atomic<bool>>(false);
                auto self = shared_from_this();
                std::lock_guard lock(mutex);
                reapWorkers();
                workers.push_back(Worker{
                    std::thread([self, id, name, args = std::move(longArgs), cancel, progressToken,
                                 snapshot, done] {
                        std::unique_ptr<ProgressSink> progress;
                        if (progressToken.is_null()) {
                            progress = std::make_unique<NullProgress>();
                        } else {
                            progress = std::make_unique<McpProgress>(self->send, progressToken);
                        }
                        try {
                            bool isError = false;
                            std::vector<std::uint8_t> picture;
                            const Json result = callLong(name, *snapshot, args, *cancel, *progress,
                                                         isError, picture);
                            self->answer(id, rpcResult(id, withPicture(toolResult(result, isError),
                                                                       picture)));
                        } catch (const OperationCancelled& e) {
                            self->answer(id, rpcResult(id, errorAnswer(e, name)));
                        } catch (const std::exception& e) {
                            self->answer(id, rpcResult(id, errorAnswer(e, name)));
                        }
                        done->store(true);
                    }),
                    done});
                return;
            }
            std::vector<std::uint8_t> picture;
            const Json result = call(tool, args, picture);
            answer(id, rpcResult(id, withPicture(toolResult(result, false), picture)));
        } catch (const std::exception& e) {
            answer(id, rpcResult(id, errorAnswer(e, name)));
        }
    }

    void receive(const Json& message) {
        if (!message.is_object() || stringField(message, "jsonrpc") != "2.0" ||
            stringField(message, "method").empty()) {
            send(rpcError(requestId(message), -32600, "invalid request"));
            return;
        }
        const std::string method = stringField(message, "method");
        const Json params = message.value("params", Json::object());
        if (!message.contains("id")) {
            // A notification: only a cancellation needs anything done.
            if (method == "notifications/cancelled" && params.is_object() &&
                params.contains("requestId")) {
                std::lock_guard lock(mutex);
                const auto it = running.find(dump(params.at("requestId")));
                if (it != running.end() && !it->second.committed) {
                    it->second.cancelled = true;
                    it->second.cancel->requestCancel();
                }
            }
            return;
        }
        const Json& id = message.at("id");
        if (!id.is_string() && !id.is_number()) {
            send(rpcError(Json(), -32600, "invalid request: the id must be a string or a number"));
            return;
        }
        if (!params.is_object()) {
            send(rpcError(id, -32602, "invalid params: an object is expected"));
            return;
        }
        if (method == "initialize") {
            const std::string asked = stringField(params, "protocolVersion");
            const bool known = std::find(kProtocolVersions.begin(), kProtocolVersions.end(),
                                         asked) != kProtocolVersions.end();
            send(rpcResult(id,
                           Json{{"protocolVersion", known ? asked : kProtocolVersions.front()},
                                {"capabilities", {{"tools", {{"listChanged", false}}}}},
                                {"serverInfo", {{"name", "oxcam"}, {"version", kVersionString}}},
                                {"instructions", std::string(kInstructions) +
                                                     (attached() ? kAttachedInstructions : "")}}));
            return;
        }
        if (method == "ping") {
            send(rpcResult(id, Json::object()));
            return;
        }
        if (method == "tools/list") {
            send(rpcResult(id, Json{{"tools", toolList(attached())}}));
            return;
        }
        if (method != "tools/call") {
            send(rpcError(id, -32601, fmt::format("method '{}' not found", method)));
            return;
        }
        const std::string name = stringField(params, "name");
        const auto& all = tools(attached());
        const auto it = std::find_if(all.begin(), all.end(),
                                     [&](const cmd::CommandInfo& t) { return t.name == name; });
        if (it == all.end()) {
            send(rpcError(id, -32602, fmt::format("unknown tool '{}'", name)));
            return;
        }
        const Json args = params.value("arguments", Json::object());
        if (!args.is_object()) {
            send(rpcError(id, -32602, "invalid params: the arguments must be an object"));
            return;
        }
        Json progressToken;
        if (const auto meta = params.find("_meta"); meta != params.end() && meta->is_object()) {
            const auto token = meta->find("progressToken");
            if (token != meta->end() && (token->is_string() || token->is_number())) {
                progressToken = *token;
            }
        }
        auto cancel = std::make_shared<CancelToken>();
        {
            std::lock_guard lock(mutex);
            if (!running.emplace(dump(id), Running{cancel, false}).second) {
                send(rpcError(id, -32600, "invalid request: a request with this id is running"));
                return;
            }
        }
        const cmd::CommandInfo* tool = &*it;
        std::weak_ptr<State> weak = weak_from_this();
        post([weak, id, tool, args, cancel, progressToken] {
            if (const auto self = weak.lock()) {
                self->runCall(id, *tool, args, cancel, progressToken);
            }
        });
    }
};

McpServer::McpServer(Send send, Post onDocuments, AttachedWindow* window)
    : state_(std::make_shared<State>()) {
    state_->send = std::move(send);
    state_->post = std::move(onDocuments);
    state_->window = window;
    // Render runs on a worker: OpenCASCADE's printers are set up here, on this thread, first.
    view::sendMessagesToStderr();
}

McpServer::~McpServer() {
    cancelAll();
    std::list<State::Worker> workers;
    {
        std::lock_guard lock(state_->mutex);
        workers.swap(state_->workers);
    }
    for (auto& w : workers) {
        w.thread.join();
    }
}

void McpServer::receive(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.remove_suffix(1);
    }
    if (line.find_first_not_of(" \t") == std::string_view::npos) {
        return;
    }
    Json message;
    try {
        message = Json::parse(line);
    } catch (const Json::exception& e) { // not JSON, or a number out of range (4e720)
        state_->send(rpcError(Json(), -32700, fmt::format("parse error: {}", e.what())));
        return;
    }
    // Nothing a client sends may end the session: what receive() does not answer itself is an
    // internal error of that request.
    try {
        state_->receive(message);
    } catch (const std::exception& e) {
        state_->send(
            rpcError(requestId(message), -32603, fmt::format("internal error: {}", e.what())));
    }
}

std::size_t McpServer::pending() const {
    std::lock_guard lock(state_->mutex);
    return state_->running.size();
}

void McpServer::waitIdle() {
    std::unique_lock lock(state_->mutex);
    state_->idle.wait(lock, [&] { return state_->running.empty(); });
}

void McpServer::cancelAll() {
    // Whoever asked is gone: what runs stops, and nothing is answered.
    std::lock_guard lock(state_->mutex);
    for (auto& [id, r] : state_->running) {
        r.cancelled = true;
        r.cancel->requestCancel();
    }
}

std::optional<Json> refusalAnswer(const Json& message, std::string_view code,
                                  const std::string& text, bool attached) {
    const Json id = requestId(message);
    if (!message.is_object() || !message.contains("id")) {
        return std::nullopt;
    }
    const std::string method = stringField(message, "method");
    if (method == "initialize") {
        const Json params = message.value("params", Json::object());
        const std::string asked = params.is_object() ? stringField(params, "protocolVersion") : "";
        const bool known = std::find(kProtocolVersions.begin(), kProtocolVersions.end(), asked) !=
                           kProtocolVersions.end();
        return rpcResult(id, Json{{"protocolVersion", known ? asked : kProtocolVersions.front()},
                                  {"capabilities", {{"tools", {{"listChanged", false}}}}},
                                  {"serverInfo", {{"name", "oxcam"}, {"version", kVersionString}}},
                                  {"instructions", text}});
    }
    if (method == "ping") {
        return rpcResult(id, Json::object());
    }
    if (method == "tools/list") {
        return rpcResult(id, Json{{"tools", toolList(attached)}});
    }
    if (method == "tools/call") {
        return rpcResult(
            id,
            toolResult(errorEnvelope(kExitRefused, Json{{"code", code}, {"message", text}}), true));
    }
    return rpcError(id, -32001, text);
}

std::string messageLine(const Json& message) {
    return dump(message) + '\n';
}

int runMcp(std::istream& in, std::ostream& out) {
    // stdout belongs to the protocol: the subcommands print no text.
    setJsonOutput(true);
    std::mutex outMutex;
    const auto send = [&](const Json& message) {
        const std::string line = messageLine(message);
        std::lock_guard lock(outMutex);
        out << line;
        out.flush();
    };
    TaskQueue documents;
    {
        McpServer server(send,
                         [&](std::function<void()> task) { documents.post(std::move(task)); });
        std::string line;
        while (std::getline(in, line)) {
            server.receive(line);
        }
        // The input has ended: what was asked is still answered.
        server.waitIdle();
    }
    return kExitOk;
}

} // namespace ocam::agent
