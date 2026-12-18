// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Python bindings (nanobind). The surface is deliberately small and data-oriented: documents
// are opened from files or made new, edited and queried through the command layer (ADR-0010:
// the same commands, arguments and results as the CLI and MCP), and results come back as plain
// Python dicts and lists in the same shapes as OxCAM's JSON formats (toolpaths, NC programs,
// simulation reports). See docs/design-log/0015.

#include <ocam/document/Commands.hpp>
#include <ocam/document/Document.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/foundation/DataDirectory.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>
#include <ocam/post/PostFolder.hpp>
#include <ocam/tooling/ToolLibrary.hpp>
#include <ocam/view/Render.hpp>

#include <nanobind/nanobind.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace nb = nanobind;
using namespace nb::literals;

namespace {

using ocam::Json;

nb::object toPy(const Json& j) {
    switch (j.type()) {
    case Json::value_t::null:
        return nb::none();
    case Json::value_t::boolean:
        return nb::bool_(j.get<bool>());
    case Json::value_t::number_integer:
        return nb::int_(j.get<std::int64_t>());
    case Json::value_t::number_unsigned:
        return nb::int_(j.get<std::uint64_t>());
    case Json::value_t::number_float:
        return nb::float_(j.get<double>());
    case Json::value_t::string:
        return nb::str(j.get_ref<const std::string&>().c_str());
    case Json::value_t::array: {
        nb::list list;
        for (const Json& item : j) {
            list.append(toPy(item));
        }
        return std::move(list);
    }
    case Json::value_t::object: {
        nb::dict dict;
        for (const auto& [key, value] : j.items()) {
            dict[nb::str(key.c_str())] = toPy(value);
        }
        return std::move(dict);
    }
    default:
        return nb::none();
    }
}

Json fromPy(nb::handle h) {
    if (h.is_none()) {
        return nullptr;
    }
    if (nb::isinstance<nb::bool_>(h)) {
        return nb::cast<bool>(h);
    }
    if (nb::isinstance<nb::int_>(h)) {
        return nb::cast<std::int64_t>(h);
    }
    if (nb::isinstance<nb::float_>(h)) {
        return nb::cast<double>(h);
    }
    if (nb::isinstance<nb::str>(h)) {
        return nb::cast<std::string>(h);
    }
    if (nb::isinstance<nb::dict>(h)) {
        Json obj = Json::object();
        for (auto [key, value] : nb::borrow<nb::dict>(h)) {
            obj[nb::cast<std::string>(nb::str(key))] = fromPy(value);
        }
        return obj;
    }
    if (nb::isinstance<nb::list>(h) || nb::isinstance<nb::tuple>(h)) {
        Json arr = Json::array();
        for (nb::handle item : h) {
            arr.push_back(fromPy(item));
        }
        return arr;
    }
    throw nb::type_error("expected JSON-compatible data (dict, list, str, number, bool, None)");
}

Json toolJson(const ocam::tooling::Tool& t) {
    return Json{{"id", t.id.toString()},
                {"number", t.number},
                {"name", t.name},
                {"type", std::string(ocam::tooling::displayName(t.type))},
                {"diameter", t.mill.diameter},
                {"flute_length", t.mill.fluteLength},
                {"thread_pitch", t.mill.threadPitch}};
}

namespace cmd = ocam::document::commands;

/// Keyword arguments as a command's JSON arguments.
Json argsOf(const nb::kwargs& kwargs) {
    Json args = Json::object();
    for (auto [key, value] : kwargs) {
        args[nb::cast<std::string>(nb::str(key))] = fromPy(value);
    }
    return args;
}

/// A tool library file (*.ocamtools), edited by the tool-library commands: each edit loads the
/// file, changes it and saves it back (ADR-0010).
class PyToolLibrary {
public:
    explicit PyToolLibrary(std::string path) : path_(std::move(path)) {}

    nb::object edit(const std::string& command, const nb::kwargs& kwargs) {
        return toPy(cmd::runLibrary(file(), command, argsOf(kwargs)));
    }
    const std::string& path() const { return path_; }
    /// The file as it is now, in its own form (mm).
    nb::object data() const { return toPy(ocam::tooling::toJson(load())); }
    std::string name() const { return load().name; }
    std::vector<std::string> problems() const { return load().validate(); }
    std::filesystem::path file() const { return std::filesystem::u8path(path_); }

private:
    ocam::tooling::ToolLibrary load() const { return ocam::tooling::loadToolLibrary(file()); }
    std::string path_;
};

class PyDocument {
public:
    explicit PyDocument(const std::string& path)
        : doc_(ocam::document::Document::open(std::filesystem::u8path(path))) {}
    explicit PyDocument(ocam::document::Document doc) : doc_(std::move(doc)) {}

    /// A project edit: one undo step; a refusal (CommandError) changes nothing.
    nb::object edit(const std::string& command, const nb::kwargs& kwargs) {
        const cmd::CommandInfo* info = cmd::findCommand(command);
        if (info && info->kind != cmd::Kind::ProjectEdit) {
            throw cmd::CommandError(ocam::ErrorCode::InvalidArgument, command, "",
                                    command + " is not an edit" +
                                        (info->kind == cmd::Kind::Query
                                             ? std::string(": use Document.query")
                                         : info->kind == cmd::Kind::LibraryCommand
                                             ? std::string(": it is a command of a tool library "
                                                           "file, run with ToolLibrary(path).edit")
                                             : std::string(": it is a method of Document")));
        }
        return toPy(cmd::run(doc_, command, argsOf(kwargs)));
    }

    /// Project edits as one undo step, all or none: [{"command": ..., "args": {...}}, ...] or
    /// [(command, {args}), ...].
    nb::object batch(nb::handle commands, const std::optional<std::string>& label) {
        Json list = Json::array();
        for (nb::handle item : commands) {
            if (nb::isinstance<nb::tuple>(item) && nb::len(item) == 2) {
                list.push_back(
                    Json{{"command", nb::cast<std::string>(item[0])}, {"args", fromPy(item[1])}});
            } else {
                list.push_back(fromPy(item));
            }
        }
        return toPy(cmd::runBatch(doc_, list, label.value_or(std::string())));
    }

    nb::object query(const std::string& name, const nb::kwargs& kwargs) const {
        return toPy(cmd::query(doc_, name, argsOf(kwargs)));
    }

    nb::object action(const std::string& name, const Json& args) {
        return toPy(cmd::runAction(doc_, name, args));
    }

    nb::object save(const std::optional<std::string>& path, bool ignoreLock, bool overwrite) {
        Json args = path ? Json{{"path", *path}} : Json::object();
        if (ignoreLock) {
            args["ignore_lock"] = true;
        }
        if (overwrite) {
            args["overwrite"] = true;
        }
        return action("save", args);
    }

    /// A PNG of the project (ADR-0010 section 5), with render's arguments; written to path too
    /// when given.
    nb::bytes render(const std::optional<std::string>& path, const nb::kwargs& kwargs) const {
        // Drawn without the GIL: on a snapshot with shapes of its own, which another thread's
        // edit() cannot change meanwhile.
        const ocam::document::Document snap = doc_.drawingSnapshot();
        const auto options = ocam::view::renderOptionsFromJson(snap, argsOf(kwargs));
        ocam::view::RenderResult result;
        {
            nb::gil_scoped_release unlocked;
            result = ocam::view::render(snap, options);
        }
        if (path) {
            // Whole or not at all, as the CLI writes it.
            ocam::writeFileAtomic(std::filesystem::u8path(*path),
                                  std::string_view(reinterpret_cast<const char*>(result.png.data()),
                                                   result.png.size()));
        }
        return nb::bytes(reinterpret_cast<const char*>(result.png.data()), result.png.size());
    }

    bool modified() const { return doc_.isModified(); }

    std::string name() const { return doc_.project().name; }

    nb::object setups() const {
        Json out = Json::array();
        for (const auto& s : doc_.project().setups) {
            Json ops = Json::array();
            for (const auto& op : s.operations) {
                const auto* tool = op.toolId ? doc_.project().tools.findTool(*op.toolId) : nullptr;
                ops.push_back({{"id", op.id.toString()},
                               {"name", op.name},
                               {"type", op.type},
                               {"enabled", op.enabled},
                               {"tool", tool ? Json(tool->number) : Json(nullptr)},
                               {"parameters", op.parameters}});
            }
            out.push_back({{"id", s.id.toString()},
                           {"name", s.name},
                           {"work_offset", ocam::document::workOffsetName(s.workOffset)},
                           {"machine", s.machine},
                           {"operations", std::move(ops)}});
        }
        return toPy(out);
    }

    nb::object tools() const {
        Json out = Json::array();
        for (const auto& t : doc_.project().tools.tools) {
            out.push_back(toolJson(t));
        }
        return toPy(out);
    }

    nb::object toolpaths(const std::optional<std::string>& setupName) const {
        // Worked out without the GIL: on a snapshot, which another thread's edit() cannot
        // change meanwhile.
        const ocam::document::Document snap = doc_.snapshot();
        const auto& setup = findSetup(snap, setupName);
        Json out = Json::array();
        {
            nb::gil_scoped_release release;
            for (const auto& op : setup.operations) {
                if (!op.enabled) {
                    continue;
                }
                Json entry{{"operation", op.name}, {"type", op.type}};
                try {
                    ocam::CancelToken cancel;
                    ocam::NullProgress progress;
                    const auto tp =
                        ocam::document::generateToolpath(snap, setup, op, cancel, progress);
                    const auto stats = ocam::toolpath::computeStats(tp);
                    entry["tool_number"] = tp.toolNumber;
                    entry["warnings"] = tp.warnings;
                    entry["stats"] = {{"moves", stats.moveCount},
                                      {"cut_length", stats.cutLength},
                                      {"rapid_length", stats.rapidLength},
                                      {"time", stats.totalTime}};
                    entry["toolpath"] = ocam::toolpath::toJson(tp);
                } catch (const ocam::OperationCancelled&) {
                    throw;
                } catch (const ocam::Error& e) {
                    entry["error"] = e.what();
                }
                out.push_back(std::move(entry));
            }
        }
        return toPy(out);
    }

    nb::object simulate(const std::optional<std::string>& setupName, double resolution,
                        double tolerance) const {
        // Worked out without the GIL: on a snapshot, which another thread's edit() cannot
        // change meanwhile.
        const ocam::document::Document snap = doc_.snapshot();
        const auto& setup = findSetup(snap, setupName);
        Json report;
        {
            nb::gil_scoped_release release;
            ocam::document::SimulationOptions options;
            options.resolution = resolution;
            options.tolerance = tolerance;
            ocam::CancelToken cancel;
            ocam::NullProgress progress;
            const auto sim =
                ocam::document::simulateSetup(snap, setup.id, options, cancel, progress);
            report = {{"setup", setup.name},
                      {"resolution", sim.resolution},
                      {"initial_volume", sim.initialStock.volume()},
                      {"final_volume", sim.finalStock().volume()},
                      {"warnings", sim.warnings},
                      {"operations", Json::array()}};
            for (const auto& op : sim.operations) {
                Json entry{{"name", op.name},
                           {"removed_volume", op.removedVolume},
                           {"collisions", Json::array()}};
                if (!op.error.empty()) {
                    entry["error"] = op.error;
                }
                for (const auto& c : op.collisions) {
                    entry["collisions"].push_back(
                        {{"kind", std::string(ocam::sim::toString(c.kind))},
                         {"first_move", c.firstMove},
                         {"last_move", c.lastMove},
                         {"position", {c.position.x(), c.position.y(), c.position.z()}},
                         {"depth", c.depth}});
                }
                report["operations"].push_back(std::move(entry));
            }
            if (!sim.part.isEmpty()) {
                report["part_volume"] = sim.part.signedVolume();
            }
            if (sim.comparison) {
                const auto& c = *sim.comparison;
                report["comparison"] = {{"tolerance", c.tolerance},
                                        {"excess_volume", c.excessVolume},
                                        {"max_excess", c.maxExcess},
                                        {"gouge_volume", c.gougeVolume},
                                        {"max_gouge", c.maxGouge}};
            }
        }
        return toPy(report);
    }

    std::string post(const std::optional<std::string>& setupName,
                     const std::optional<std::string>& postName,
                     const std::optional<std::string>& machinePath, nb::handle options,
                     const std::optional<std::string>& postLibrary) const {
        // Worked out without the GIL: on a snapshot, which another thread's edit() cannot
        // change meanwhile.
        const ocam::document::Document snap = doc_.snapshot();
        const auto& setup = findSetup(snap, setupName);
        const ocam::machine::Machine machine =
            machinePath ? ocam::machine::loadMachine(std::filesystem::u8path(*machinePath))
                        : ocam::document::machineFor(snap.project(), setup);
        const Json optionValues = options.is_none() ? Json::object() : fromPy(options);
        ocam::document::PostOutput out;
        {
            nb::gil_scoped_release release;
            ocam::CancelToken cancel;
            ocam::NullProgress progress;
            // A built-in post by id, or a post file (*.js).
            std::optional<ocam::post::PostScript> loaded;
            if (postName && (postName->ends_with(".js") ||
                             std::filesystem::exists(std::filesystem::u8path(*postName)))) {
                const auto path = std::filesystem::u8path(*postName);
                const std::u8string file = path.filename().u8string();
                loaded = ocam::post::PostScript::load(
                    ocam::readFileBytes(path), std::string(file.begin(), file.end()), cancel);
            }
            if (!loaded && !postName) {
                loaded = ocam::document::postFor(snap.project(), setup, machine);
            }
            const ocam::post::PostScript& post =
                loaded ? *loaded : ocam::post::builtinPost(*postName);
            // The setup's and the machine's option values over the user's defaults (#315), with
            // the given program options over them.
            const std::filesystem::path library =
                postLibrary ? std::filesystem::u8path(*postLibrary) : ocam::post::userPostFolder();
            Json values = ocam::document::postOptionsFor(
                snap.project(), setup, machine, post,
                ocam::post::readPostDefaults(library, post.manifest().id));
            for (const auto& [id, value] : optionValues.items()) {
                values["program"][id] = value;
            }
            out =
                ocam::document::postSetup(snap, setup.id, machine, post, cancel, progress, values);
        }
        if (!out.ok()) {
            throw ocam::Error(ocam::ErrorCode::InvalidArgument, out.errors.front());
        }
        return out.gcode;
    }

    nb::object ncProgram(const std::optional<std::string>& setupName, bool cannedCycles,
                         const std::optional<std::string>& machinePath, bool tcp) const {
        // Worked out without the GIL: on a snapshot, which another thread's edit() cannot
        // change meanwhile.
        const ocam::document::Document snap = doc_.snapshot();
        const auto& setup = findSetup(snap, setupName);
        const ocam::machine::Machine machine =
            machinePath ? ocam::machine::loadMachine(std::filesystem::u8path(*machinePath))
                        : ocam::document::machineFor(snap.project(), setup);
        ocam::document::LoweredSetup lowered;
        {
            nb::gil_scoped_release release;
            ocam::CancelToken cancel;
            ocam::NullProgress progress;
            lowered = ocam::document::lowerSetup(snap, setup.id, machine,
                                                 ocam::post::LowerOptions{cannedCycles, tcp},
                                                 cancel, progress);
        }
        if (!lowered.ok()) {
            throw ocam::Error(ocam::ErrorCode::InvalidArgument, lowered.errors.front());
        }
        Json program = ocam::post::toJson(lowered.program);
        for (const auto& w : lowered.warnings) {
            program["warnings"].push_back(w);
        }
        return toPy(program);
    }

private:
    static const ocam::document::Setup& findSetup(const ocam::document::Document& doc,
                                                  const std::optional<std::string>& name) {
        for (const auto& s : doc.project().setups) {
            if (!name || s.name == *name) {
                return s;
            }
        }
        throw ocam::Error(ocam::ErrorCode::InvalidArgument,
                          name ? "no setup named '" + *name + "'"
                               : std::string("the project has no setups"));
    }

    ocam::document::Document doc_;
};

} // namespace

NB_MODULE(_oxcam, m) {
    m.doc() = "OxCAM: open-source CAM (GPL-3.0-or-later)";
    m.attr("__version__") = std::string(ocam::kVersionString);
    nb::object error = nb::exception<ocam::Error>(m, "Error");
    // A refused command: oxcam.CommandError (an oxcam.Error) with .error, the structured error
    // the CLI and MCP give ({code, command, path, index, message}).
    // The type lives as long as the module (a handle: nothing to release at exit).
    const nb::handle commandError =
        nb::exception<cmd::CommandError>(m, "CommandError", error.ptr()).release();
    nb::register_exception_translator(
        [](const std::exception_ptr& p, void* type) {
            try {
                std::rethrow_exception(p);
            } catch (const cmd::CommandError& e) {
                const nb::handle errorType(static_cast<PyObject*>(type));
                nb::object value = errorType(nb::str(e.what()));
                value.attr("error") = toPy(cmd::errorJson(e));
                PyErr_SetObject(errorType.ptr(), value.ptr());
            }
        },
        commandError.ptr());
    // No display or OpenGL to render with: oxcam.RenderUnavailable (an oxcam.Error) with .code,
    // "NoDisplay", "NoOpenGL" or "Unsupported", as the CLI and MCP name it.
    const nb::handle renderUnavailable =
        nb::exception<ocam::view::RenderUnavailable>(m, "RenderUnavailable", error.ptr()).release();
    nb::register_exception_translator(
        [](const std::exception_ptr& p, void* type) {
            try {
                std::rethrow_exception(p);
            } catch (const ocam::view::RenderUnavailable& e) {
                const nb::handle errorType(static_cast<PyObject*>(type));
                nb::object value = errorType(nb::str(e.what()));
                value.attr("code") = nb::str(e.name().data(), e.name().size());
                PyErr_SetObject(errorType.ptr(), value.ptr());
            }
        },
        renderUnavailable.ptr());

    nb::class_<PyDocument>(m, "Document", "An OxCAM project (*.ocam).")
        .def_static(
            "open", [](const std::string& path) { return new PyDocument(path); }, "path"_a,
            nb::rv_policy::take_ownership, "Opens a project file.")
        .def_static(
            "new",
            [](const std::optional<std::string>& name, const std::optional<std::string>& model) {
                Json args = Json::object();
                if (name) {
                    args["name"] = *name;
                }
                if (model) {
                    args["model"] = *model;
                }
                return new PyDocument(cmd::newProject(args));
            },
            "name"_a = nb::none(), "model"_a = nb::none(), nb::rv_policy::take_ownership,
            "A new project, with a STEP file imported when given. Nothing is written until "
            "save(path).")
        .def("edit", &PyDocument::edit, "command"_a, "kwargs"_a,
             "Runs a project edit, e.g. doc.edit('operation.add', setup='Op 1', type='drill'), "
             "as one undo step, and returns its result. A refusal raises oxcam.CommandError and "
             "changes nothing. oxcam.commands() lists the edits and their arguments.")
        .def("batch", &PyDocument::batch, "commands"_a, "label"_a = nb::none(),
             "Runs project edits as one undo step, all or none: [(command, {args}), ...] or "
             "[{'command': ..., 'args': {...}}, ...]. Returns {'results': [...]}.")
        .def("query", &PyDocument::query, "name"_a, "kwargs"_a,
             "Runs a query, e.g. doc.query('model.holes', setup='Op 1').")
        .def(
            "undo", [](PyDocument& d) { return d.action("undo", Json::object()); },
            "Undoes the last change; returns what it undid.")
        .def(
            "redo", [](PyDocument& d) { return d.action("redo", Json::object()); },
            "Redoes the change last undone.")
        .def("save", &PyDocument::save, "path"_a = nb::none(), "ignore_lock"_a = false,
             "overwrite"_a = false,
             "Writes the project to its file, or to path (which it then is). Refused "
             "(CommandError) while another OxCAM has the file open, unless ignore_lock, and "
             "over a file it did not write (another file, or its own saved by another program "
             "since it was opened), unless overwrite.")
        .def("render", &PyDocument::render, "path"_a = nb::none(), "kwargs"_a,
             "A PNG of the project as bytes, written to path too when given: "
             "doc.render(view='top', width=800, height=600, toolpaths='Pocket', "
             "simulation={'operation': 'Pocket', 'move': 40}). The arguments are those of "
             "oxcam-cli render and the MCP render tool. Raises oxcam.RenderUnavailable when "
             "there is no display or OpenGL to draw with.")
        .def_prop_ro("modified", &PyDocument::modified, "Changed since it was opened or saved.")
        .def_prop_ro("name", &PyDocument::name)
        .def_prop_ro("setups", &PyDocument::setups, "Setups with their operations.")
        .def_prop_ro("tools", &PyDocument::tools, "The project's tools.")
        .def("toolpaths", &PyDocument::toolpaths, "setup"_a = nb::none(),
             "Generates every enabled operation of a setup (default: the first).")
        .def("simulate", &PyDocument::simulate, "setup"_a = nb::none(), "resolution"_a = 0.0,
             "tolerance"_a = 0.02, "Simulates a setup and compares the result with the part.")
        .def("post", &PyDocument::post, "setup"_a = nb::none(), "post"_a = nb::none(),
             "machine"_a = nb::none(), "options"_a = nb::none(), "post_library"_a = nb::none(),
             "Posts a setup to G-code with a built-in post or a JavaScript post file, with your "
             "defaults for its options from a post library folder (post_library; default: "
             "OxCAM's posts folder; \"\": none).")
        .def("nc_program", &PyDocument::ncProgram, "setup"_a = nb::none(), "canned_cycles"_a = true,
             "machine"_a = nb::none(), "tcp"_a = true,
             "The setup lowered to the NC program form (post API) for custom post processors. "
             "Multi-axis toolpaths give tool tips with tool centre point control (tcp=True) or "
             "machine positions with inverse-time feeds (tcp=False).");

    nb::class_<PyToolLibrary>(m, "ToolLibrary",
                              "A tool library file (*.ocamtools), edited by the tool-library "
                              "commands (toollib.add, toollib.set, toollib.remove).")
        .def_static(
            "open",
            [](const std::string& path) {
                auto* lib = new PyToolLibrary(path);
                (void)lib->name(); // read now: a file that cannot be read is refused here
                return lib;
            },
            "path"_a, nb::rv_policy::take_ownership, "Opens a tool library file.")
        .def_static(
            "new",
            [](const std::string& path, const std::optional<std::string>& name) {
                Json args = Json::object();
                if (name) {
                    args["name"] = *name;
                }
                (void)cmd::runLibrary(std::filesystem::u8path(path), "toollib.new", args);
                return new PyToolLibrary(path);
            },
            "path"_a, "name"_a = nb::none(), nb::rv_policy::take_ownership,
            "Makes a tool library file with no tools (refused when the file exists).")
        .def("edit", &PyToolLibrary::edit, "command"_a, "kwargs"_a,
             "Runs a tool-library command on the file and saves it, e.g. "
             "lib.edit('toollib.add', type='flat_end_mill', diameter=6), and returns its result. "
             "A refusal raises oxcam.CommandError and changes nothing.")
        .def_prop_ro("path", &PyToolLibrary::path)
        .def_prop_ro("name", &PyToolLibrary::name)
        .def_prop_ro("data", &PyToolLibrary::data,
                     "The library as its file has it: {'name', 'tools', 'holders', ...}.")
        .def_prop_ro("problems", &PyToolLibrary::problems, "What is wrong with it, if anything.");

    m.def(
        "commands", [] { return toPy(cmd::catalogJson()); },
        "The command catalog: every query and edit with its arguments' JSON Schema.");
    m.def(
        "builtin_posts", [] { return ocam::post::builtinPostIds(); },
        "The ids of the built-in posts (for Document.post(post=...)).");
    m.def(
        "data_directory",
        [] {
            const std::u8string text = ocam::dataDirectory().u8string();
            return std::string(text.begin(), text.end());
        },
        "OxCAM's data folder, where the built-in posts, machines and fittings are read from.");
    m.def(
        "load_tool_library",
        [](const std::string& path) {
            const auto lib = ocam::tooling::loadToolLibrary(std::filesystem::u8path(path));
            Json tools = Json::array();
            for (const auto& t : lib.tools) {
                tools.push_back(toolJson(t));
            }
            return toPy(Json{{"name", lib.name}, {"tools", tools}, {"problems", lib.validate()}});
        },
        "path"_a, "Reads a tool library (*.ocamtools).");
    m.def(
        "backplot",
        [](const std::string& gcode, const std::string& postName) {
            // Read as the post that wrote it reads its programs: a built-in post or a file.
            std::optional<ocam::post::PostScript> loaded;
            if (postName.ends_with(".js") ||
                std::filesystem::exists(std::filesystem::u8path(postName))) {
                ocam::CancelToken cancel;
                const auto path = std::filesystem::u8path(postName);
                const std::u8string file = path.filename().u8string();
                loaded = ocam::post::PostScript::load(
                    ocam::readFileBytes(path), std::string(file.begin(), file.end()), cancel);
            }
            const ocam::post::PostScript& post =
                loaded ? *loaded : ocam::post::builtinPost(postName);
            const auto options = ocam::post::backplotOptionsFor(post.manifest(), nullptr);
            if (!options) {
                throw ocam::Error(ocam::ErrorCode::InvalidArgument,
                                  post.name() + " declares no back-plot dialect");
            }
            const auto result = ocam::post::backplot(gcode, *options);
            const auto stats = ocam::toolpath::computeStats(result.path);
            return toPy(Json{{"tools", result.toolChanges},
                             {"warnings", result.warnings},
                             {"stats",
                              {{"moves", stats.moveCount},
                               {"cut_length", stats.cutLength},
                               {"rapid_length", stats.rapidLength},
                               {"time", stats.totalTime}}},
                             {"toolpath", ocam::toolpath::toJson(result.path)}});
        },
        "gcode"_a, "post"_a = "fanuc-generic-mill",
        "Parses G-code into motion, as `post` (a built-in post's id or a post file, *.js) reads "
        "its programs.");
}
