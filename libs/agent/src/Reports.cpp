// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/agent/Reports.hpp"

#include <ocam/document/Commands.hpp>
#include <ocam/document/FixtureHits.hpp>
#include <ocam/document/Folders.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/MachineImport.hpp>
#include <ocam/document/Patterns.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Simulate.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Log.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/foundation/Version.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>
#include <ocam/post/PostFolder.hpp>
#include <ocam/tooling/ToolLibrary.hpp>
#include <ocam/view/Render.hpp>

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <optional>

namespace ocam::agent {

namespace {

/// Set once before any work; read by worker threads (MCP's long tools) as well.
std::atomic<bool> gJson{true};

/// Text for people: printed only without --json.
template <typename... Args> void say(fmt::format_string<Args...> format, Args&&... args) {
    if (!gJson) {
        fmt::print(format, std::forward<Args>(args)...);
    }
}

Json vec(const Vec3& v) {
    return Json::array({v.x(), v.y(), v.z()});
}

/// A refusal: logged as before, and reported.
Report refused(const std::string& message) {
    logError("{}", message);
    Report r;
    r.exitCode = kExitRefused;
    r.error = Json{{"code", "InvalidArgument"}, {"message", message}};
    return r;
}

/// A setup by id or name; the first setup for an empty name.
const document::Setup* findSetup(const document::Document& doc, const std::string& name) {
    if (const auto id = Uuid::parse(name)) {
        if (const document::Setup* s = doc.project().findSetup(*id)) {
            return s;
        }
    }
    for (const auto& s : doc.project().setups) {
        if (name.empty() || s.name == name) {
            return &s;
        }
    }
    return nullptr;
}

/// A --option value: true, false, a number, or text.
Json optionValue(const std::string& text) {
    if (text == "true" || text == "false") {
        return text == "true";
    }
    try {
        std::size_t used = 0;
        const double number = std::stod(text, &used);
        if (used == text.size()) {
            return number;
        }
    } catch (const std::exception&) {
    }
    return text;
}

} // namespace

void setJsonOutput(bool json) {
    gJson = json;
}

bool jsonOutput() {
    return gJson;
}

std::filesystem::path pathFromUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::string utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string jsonText(const Json& j) {
    return j.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

Json envelope(const Report& report) {
    if (!report.error.is_null()) {
        return errorEnvelope(report.exitCode, report.error);
    }
    return Json{{"ok", report.exitCode == kExitOk},
                {"exit_code", report.exitCode},
                {"commands_version", document::commands::kCommandsVersion},
                {"result", report.json}};
}

Json errorEnvelope(int exitCode, const Json& error) {
    return Json{{"ok", false},
                {"exit_code", exitCode},
                {"commands_version", document::commands::kCommandsVersion},
                {"error", error}};
}

Report info() {
    Report r;
    say("{} {}\n", kProductName, kVersionString);
    say("license: GPL-3.0-or-later\n");
    say("internal units: mm, rad, s\n");
    std::string compiler;
#if defined(_MSC_VER)
    compiler = fmt::format("MSVC {}", _MSC_VER);
#elif defined(__clang__)
    compiler =
        fmt::format("Clang {}.{}.{}", __clang_major__, __clang_minor__, __clang_patchlevel__);
#elif defined(__GNUC__)
    compiler = fmt::format("GCC {}.{}.{}", __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__);
#endif
    if (!compiler.empty()) {
        say("compiler: {}\n", compiler);
    }
    r.json = Json{{"product", kProductName},
                  {"version", kVersionString},
                  {"license", "GPL-3.0-or-later"},
                  {"internal_units", "mm, rad, s"},
                  {"compiler", compiler},
                  {"commands_version", document::commands::kCommandsVersion}};
    return r;
}

Report checkToolLibrary(const std::filesystem::path& path) {
    Report r;
    const tooling::ToolLibrary lib = tooling::loadToolLibrary(path);
    say("{}\n", lib.name.empty() ? "(unnamed library)" : lib.name);
    Json tools = Json::array();
    for (const auto& t : lib.tools) {
        const bool turning = tooling::isTurningTool(t.type);
        say("  T{:<4} {:<22} {:>9}  {}\n", t.number, tooling::displayName(t.type),
            turning ? std::string() : fmt::format("Ø{:g}", t.mill.diameter), t.name);
        Json tool{{"id", t.id.toString()},
                  {"number", t.number},
                  {"name", t.name},
                  {"type", tooling::toString(t.type)}};
        if (!turning) {
            tool["diameter"] = t.mill.diameter;
        }
        tools.push_back(tool);
    }
    const auto issues = lib.validate(tooling::ToolNumbers::Optional); // a library file
    if (issues.empty()) {
        say("{} tools, {} holders, no problems\n", lib.tools.size(), lib.holders.size());
    } else {
        say("{} problem(s):\n", issues.size());
        for (const auto& issue : issues) {
            say("  - {}\n", issue);
        }
    }
    r.exitCode = issues.empty() ? kExitOk : kExitProblems;
    r.json = Json{{"name", lib.name},
                  {"tools", tools},
                  {"holders", lib.holders.size()},
                  {"problems", issues}};
    return r;
}

Report projectInfo(const document::Document& doc) {
    const document::Project& p = doc.project();
    say("project: {}\n", p.name);
    say("models: {}\n", p.models.size());
    for (const auto& m : p.models) {
        const auto bounds = doc.modelBounds(m.id);
        const Vec3 size = bounds ? bounds->size() : Vec3::Zero();
        say("  {} [{}] {:.3f} x {:.3f} x {:.3f} mm\n", m.name, m.sha256.substr(0, 12), size.x(),
            size.y(), size.z());
    }
    say("tools: {}\n", p.tools.tools.size());
    say("setups: {}\n", p.setups.size());
    for (const auto& s : p.setups) {
        const auto stock = doc.stockShape(s.id);
        const Vec3 size = !stock                                           ? Vec3::Zero()
                          : stock->kind == document::StockShape::Kind::Box ? stock->box.size()
                                                                           : stock->bounds().size();
        say("  {} ({}), stock {:.3f} x {:.3f} x {:.3f} mm, {} operation(s)\n", s.name,
            document::workOffsetName(p, s, s.workOffset), size.x(), size.y(), size.z(),
            s.operations.size());
        if (s.workholding) {
            const auto* w = p.findWorkholding(s.workholding->templateId);
            try {
                const auto pose = document::setupWorkholdingPose(doc, s);
                say("    workholding: {}, jaws {:.3f} mm apart\n", w ? w->name : "?",
                    pose ? pose->opening : 0.0);
                if (s.workholding->parallelHeight.value_or(0.0) > 0.0) {
                    say("      on parallels {:.3f} mm high, {:.3f} mm thick; grip depth {:.3f} "
                        "mm\n",
                        *s.workholding->parallelHeight, s.workholding->parallelThickness,
                        s.workholding->gripDepth.value_or(0.0));
                }
            } catch (const Error& e) {
                say("    workholding: {} cannot be placed: {}\n", w ? w->name : "?", e.what());
            }
        }
        for (const auto& op : s.operations) {
            say("    - {} [{}]{}\n", op.name, op.type, op.enabled ? "" : " (disabled)");
        }
    }
    Report r;
    if (gJson) { // the text above never needs it; exactly project.get's result (ADR-0010)
        r.json = document::commands::query(doc, "project.get", Json::object());
    }
    const auto issues = p.validate();
    if (!issues.empty()) {
        say("{} problem(s):\n", issues.size());
        for (const auto& issue : issues) {
            say("  - {}\n", issue);
        }
    }
    r.exitCode = issues.empty() ? kExitOk : kExitProblems;
    return r;
}

Report projectToolpaths(const document::Document& doc, const std::string& jsonDir,
                        const std::string& setupRef, const std::string& operationRef,
                        CancelToken* cancelGiven, ProgressSink* progressGiven) {
    CancelToken ownCancel;
    NullProgress noProgress;
    CancelToken& cancel = cancelGiven ? *cancelGiven : ownCancel;
    ProgressSink& overall = progressGiven ? *progressGiven : noProgress;
    // Setups and operations by id (in either case, as the commands take them), else by name.
    const auto setupId = Uuid::parse(setupRef);
    const bool setupById = setupId && doc.project().findSetup(*setupId);
    const auto operationId = Uuid::parse(operationRef);
    const bool operationById = operationId && doc.project().findOperation(*operationId);
    const auto setupChosen = [&](const document::Setup& s) {
        return setupRef.empty() || (setupById ? s.id == *setupId : s.name == setupRef);
    };
    const auto operationChosen = [&](const document::Operation& o) {
        return operationRef.empty() ||
               (operationById ? o.id == *operationId : o.name == operationRef);
    };
    // Progress: a share of the operations to generate.
    int toGenerate = 0;
    for (const auto& setup : doc.project().setups) {
        if (!setupChosen(setup)) {
            continue;
        }
        for (const auto& op : setup.operations) {
            toGenerate += operationChosen(op) && op.enabled ? 1 : 0;
        }
    }
    Report r;
    int total = 0;
    int ok = 0;
    bool foundSetup = setupRef.empty();
    bool foundOperation = operationRef.empty();
    Json setups = Json::array();
    for (const auto& setup : doc.project().setups) {
        if (!setupChosen(setup)) {
            continue;
        }
        foundSetup = true;
        const std::string offset = document::workOffsetName(doc.project(), setup, setup.workOffset);
        say("{} ({})\n", setup.name, offset);
        Json ops = Json::array();
        // The setup's estimate (#172): its operations' times and its program's tool changes,
        // over the operations generated with moves.
        double operationsTime = 0.0;
        std::vector<Uuid> timed;
        for (const auto& op : setup.operations) {
            if (!operationChosen(op)) {
                continue;
            }
            foundOperation = true;
            if (!op.enabled) {
                if (!operationRef.empty()) {
                    return refused(fmt::format(
                        "operation '{}' is disabled: enable it to generate it", op.name));
                }
                continue;
            }
            ++total;
            Json entry{{"id", op.id.toString()}, {"name", op.name}, {"type", op.type}};
            cancel.throwIfCancelled();
            const double share = 1.0 / std::max(toGenerate, 1);
            ProgressRange progress(overall, (total - 1) * share, std::min(total * share, 1.0));
            try {
                const toolpath::Toolpath tp =
                    *document::cachedToolpath(doc, setup, op, cancel, progress);
                const auto stats =
                    toolpath::computeStats(tp, document::machineLimitsFor(doc.project(), setup));
                say("  {:<20} T{:<3} {:>6} moves  {:>9.1f} mm  {:>6.1f} s\n", op.name,
                    tp.toolNumber, stats.moveCount, stats.cutLength, stats.totalTime);
                for (const auto& w : tp.warnings) {
                    say("      warning: {}\n", w);
                }
                // Collision detection (DL-0114).
                entry["collision_detection"] = document::collisionDetection(op);
                // Where it reaches the fixtures, workholding or part (DL-0106, DL-0114): a
                // contact is an error (it is not posted), closer than the clearance a warning.
                const LengthUnit unit = doc.project().displayUnit;
                const std::vector<std::string> fixtureMessages =
                    document::fixtureHitMessages(tp.fixtureHits, unit);
                for (const std::string& m : fixtureMessages) {
                    say("      {}: {}\n", tp.hasFixtureContact() ? "error" : "warning", m);
                }
                if (!tp.fixtureHits.empty()) {
                    Json hits = Json::array();
                    for (const toolpath::FixtureHit& h : tp.fixtureHits) {
                        Json j{{"first_move", h.firstMove},
                               {"last_move", h.lastMove},
                               {"tool_part", h.toolPart},
                               {"body", h.body},
                               {"distance", h.distance},
                               {"clearance", h.clearance},
                               {"contact", h.contact},
                               {"part", h.part},
                               {"position", vec(h.position)},
                               {"tip", vec(h.tip)},
                               {"place", document::fixtureHitPlace(h, unit)}};
                        if (!h.rotary.empty()) {
                            j["rotary"] = h.rotary;
                            j["angle"] = h.angle;
                        }
                        hits.push_back(std::move(j));
                    }
                    entry["fixture_hits"] = std::move(hits);
                    entry["fixture_messages"] = fixtureMessages;
                    entry["fixture_contact"] = tp.hasFixtureContact();
                    // The shank or holder on the part (DL-0114), apart from the fixtures.
                    entry["part_contact"] = std::any_of(
                        tp.fixtureHits.begin(), tp.fixtureHits.end(),
                        [](const toolpath::FixtureHit& h) { return h.contact && h.part; });
                }
                entry["tool_number"] = tp.toolNumber;
                entry["moves"] = stats.moveCount;
                entry["cut_length"] = stats.cutLength;
                entry["rapid_length"] = stats.rapidLength;
                entry["time"] = stats.totalTime;
                // In a pattern folder it is machined at every instance (DL-0121).
                const std::size_t times = document::timesMachined(doc, setup, op);
                if (times > 1) {
                    entry["times_machined"] = times;
                }
                operationsTime += stats.totalTime * static_cast<double>(times);
                if (!tp.moves.empty()) {
                    timed.push_back(op.id);
                }
                if (!stats.bounds.isEmpty()) {
                    entry["bounds"] =
                        Json{{"min", vec(stats.bounds.min)}, {"max", vec(stats.bounds.max)}};
                }
                entry["warnings"] = tp.warnings;
                if (!jsonDir.empty()) {
                    const std::filesystem::path dir = pathFromUtf8(jsonDir); // UTF-8 as given
                    std::filesystem::create_directories(dir);
                    const std::filesystem::path file = dir / (op.id.toString() + ".json");
                    writeFileAtomic(file, jsonText(toolpath::toJson(tp)));
                    const std::u8string name = file.u8string();
                    entry["file"] = std::string(name.begin(), name.end());
                }
                entry["ok"] = true;
                ++ok;
            } catch (const OperationCancelled&) {
                throw;
            } catch (const Error& e) {
                say("  {:<20} FAILED: {}\n", op.name, e.what());
                entry["ok"] = false;
                entry["error"] = e.what();
            }
            ops.push_back(entry);
        }
        Json setupEntry{{"id", setup.id.toString()},
                        {"name", setup.name},
                        {"work_offset", offset},
                        {"operations", ops}};
        if (operationRef.empty()) {
            const document::ToolChangeEstimate changes =
                document::toolChangeEstimate(doc, setup, [&](const document::Operation& o) {
                    return std::ranges::find(timed, o.id) != timed.end();
                });
            const double time = operationsTime + changes.total();
            say("  setup total {:.1f} s, with {} tool changes x {:.1f} s\n", time, changes.count,
                changes.each);
            setupEntry["tool_changes"] = changes.count;
            setupEntry["tool_change_time"] = changes.each;
            setupEntry["time"] = time;
        }
        setups.push_back(std::move(setupEntry));
    }
    if (!foundSetup) {
        return refused(fmt::format("no setup named '{}'", setupRef));
    }
    if (!foundOperation) {
        return refused(fmt::format("no operation named '{}'", operationRef));
    }
    say("{} of {} operations generated\n", ok, total);
    r.exitCode = ok == total ? kExitOk : kExitProblems;
    r.json = Json{{"setups", setups}, {"generated", ok}, {"total", total}};
    return r;
}

Report projectPost(const document::Document& doc, const PostArgs& args, CancelToken* cancelGiven,
                   ProgressSink* progressGiven) {
    Report r;
    const document::Setup* setup = findSetup(doc, args.setup);
    if (!setup) {
        return refused(fmt::format("no setup named '{}'", args.setup));
    }
    const machine::Machine machine = args.machine.empty()
                                         ? document::machineFor(doc.project(), *setup)
                                         : document::loadMachineFile(pathFromUtf8(args.machine));
    CancelToken ownCancel;
    NullProgress noProgress;
    CancelToken& cancel = cancelGiven ? *cancelGiven : ownCancel;
    ProgressSink& progress = progressGiven ? *progressGiven : noProgress;
    // A built-in post by id, or a post file (*.js).
    std::optional<post::PostScript> loaded;
    if (!args.post.empty() &&
        (args.post.ends_with(".js") || std::filesystem::exists(pathFromUtf8(args.post)))) {
        const std::filesystem::path path = pathFromUtf8(args.post);
        loaded = post::PostScript::load(readFileBytes(path), utf8(path.filename()), cancel);
    }
    if (!loaded && args.post.empty()) {
        loaded = document::postFor(doc.project(), *setup, machine); // the setup's post
    }
    const post::PostScript& script = loaded ? *loaded : post::builtinPost(args.post);
    // The user's defaults are those of the post library's post with that id: a post file gets
    // them only if the library lists it as its post for that id, as its loader does (any file
    // name, the first file of an id, never a built-in post's id).
    const std::string& postId = script.manifest().id;
    bool ownDefaults = true;
    if (loaded && !args.post.empty()) {
        ownDefaults = false;
        const std::filesystem::path file = pathFromUtf8(args.post);
        std::error_code ec;
        if (!args.postLibrary.empty() &&
            std::filesystem::equivalent(file.parent_path(), args.postLibrary, ec)) {
            std::vector<std::string> problems;
            try {
                std::vector<post::PostFile> library =
                    post::loadPostFolder(args.postLibrary, &problems);
                post::dropBuiltinIds(library, &problems);
                ownDefaults = std::any_of(library.begin(), library.end(), [&](const auto& p) {
                    std::error_code same;
                    return p.post.manifest().id == postId &&
                           std::filesystem::equivalent(p.file, file, same);
                });
            } catch (const Error&) {
                ownDefaults = false; // no library folder: no defaults
            }
        }
    }
    // The setup's and the machine's option values over the user's defaults, with --option
    // values for the program over them.
    // A defaults file that cannot be read is a warning of the post (#486).
    std::vector<std::string> defaultsProblems;
    Json options = document::postOptionsFor(
        doc.project(), *setup, machine, script,
        ownDefaults ? post::readPostDefaults(args.postLibrary, postId, &defaultsProblems)
                    : Json::object(),
        &defaultsProblems, post::postDefaultsFile(args.postLibrary, postId));
    for (const std::string& option : args.options) {
        const auto equals = option.find('=');
        if (equals == std::string::npos || equals == 0) {
            return refused(fmt::format("--option '{}': expected name=value", option));
        }
        options["program"][option.substr(0, equals)] = optionValue(option.substr(equals + 1));
    }
    for (const auto& [name, value] : args.optionValues.items()) {
        options["program"][name] = value;
    }
    // The operations to post, by id or name (#140).
    std::vector<Uuid> only;
    for (const std::string& ref : args.operations) {
        const auto id = Uuid::parse(ref);
        const document::Operation* found = nullptr;
        int named = 0;
        for (const auto& s : doc.project().setups) {
            for (const auto& o : s.operations) {
                if (id ? o.id == *id : o.name == ref) {
                    found = &o;
                    ++named;
                }
            }
        }
        if (!found) {
            return refused(fmt::format("no operation named '{}'", ref));
        }
        if (named > 1) {
            return refused(fmt::format("more than one operation is named '{}': use its id", ref));
        }
        if (std::ranges::find(only, found->id) == only.end()) {
            only.push_back(found->id);
        }
    }
    // And those of folders of the setup (#194).
    for (const std::string& ref : args.folders) {
        // By id, else by name (a name may look like an id).
        const auto id = Uuid::parse(ref);
        const document::OperationFolder* found = id ? document::findFolder(*setup, *id) : nullptr;
        int named = found ? 1 : 0;
        if (!found) {
            for (const auto& f : setup->folders) {
                if (f.name == ref) {
                    found = &f;
                    ++named;
                }
            }
        }
        if (!found) {
            return refused(fmt::format("no folder named '{}' in setup '{}'", ref, setup->name));
        }
        if (named > 1) {
            return refused(fmt::format("more than one folder is named '{}': use its id", ref));
        }
        const std::vector<Uuid> inFolder = document::folderOperations(*setup, found->id);
        if (inFolder.empty()) {
            return refused(fmt::format("folder '{}' has no operations", ref));
        }
        for (const Uuid& op : inFolder) {
            if (std::ranges::find(only, op) == only.end()) {
                only.push_back(op);
            }
        }
    }
    r.json =
        Json{{"setup", setup->name}, {"machine", machine.name}, {"post", script.manifest().name}};
    if (!only.empty()) {
        Json names = Json::array();
        for (const auto& o : setup->operations) {
            if (std::ranges::find(only, o.id) != only.end() && o.enabled) {
                names.push_back(o.name);
            }
        }
        r.json["operations"] = names;
    }
    // What the post receives (NC program JSON), with each operation's option values: from the
    // post's own run, or lowered alone when nothing is posted.
    const auto giveProgram = [&](const post::NcProgram& lowered) {
        const Json program = post::toJson(lowered);
        if (!args.ir.empty()) {
            writeFileAtomic(pathFromUtf8(args.ir), jsonText(program));
            logInfo("wrote NC program JSON {} ({} instructions)", args.ir, lowered.instrs.size());
            r.json["nc_program_file"] = args.ir;
        }
        if (args.includeProgram) {
            r.json["nc_program"] = program;
        }
    };
    if (!args.ir.empty() && args.output.empty() && !args.verify) {
        // The program alone, not posted (the same with --json: it changes only the printing).
        const auto lowered =
            document::lowerSetup(doc, setup->id, machine, post::lowerOptionsFor(script.manifest()),
                                 cancel, progress, only);
        if (!lowered.ok()) {
            for (const auto& e : lowered.errors) {
                logError("{}", e);
            }
            r.exitCode = kExitProblems;
            r.json["errors"] = lowered.errors;
            return r;
        }
        giveProgram(lowered.program);
        return r;
    }
    // The check against the toolpaths reads the program back: a share of the progress of its own.
    ProgressRange posting(progress, 0.0, args.verify ? 0.9 : 1.0);
    const auto out =
        document::postSetup(doc, setup->id, machine, script, cancel, posting, options, only);
    if ((!args.ir.empty() || args.includeProgram) && !out.program.operations.empty()) {
        giveProgram(out.program);
    }
    std::vector<std::string> warnings = defaultsProblems;
    warnings.insert(warnings.end(), out.warnings.begin(), out.warnings.end());
    for (const auto& w : warnings) {
        logWarn("{}", w);
    }
    r.json["warnings"] = warnings;
    if (!out.ok()) {
        for (const auto& e : out.errors) {
            logError("{}", e);
        }
        r.exitCode = kExitProblems;
        r.json["errors"] = out.errors;
        return r;
    }
    const auto lines = std::count(out.gcode.begin(), out.gcode.end(), '\n');
    r.json["lines"] = lines;
    if (args.output.empty()) {
        say("{}", out.gcode);
        r.json["gcode"] = out.gcode;
    } else {
        if (args.outputOfPost) {
            const auto lower = [](std::string text) {
                std::transform(text.begin(), text.end(), text.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return text;
            };
            const std::string wanted = "." + script.manifest().extension;
            if (lower(utf8(pathFromUtf8(args.output).extension())) != lower(wanted)) {
                throw document::commands::CommandError(
                    ErrorCode::InvalidArgument, "post", "/output",
                    fmt::format("{} must end in {}, the extension of the post {}", args.output,
                                wanted, script.manifest().name));
            }
        }
        writeFileAtomic(pathFromUtf8(args.output), out.gcode);
        logInfo("wrote {} ({} lines) for {} with {}", args.output, lines, machine.name,
                script.manifest().name);
        r.json["output"] = args.output;
    }
    if (args.verify) {
        // The post says how its output is read back (its dialect), if it does.
        if (!out.backplot) {
            logError("{} declares no back-plot dialect: its output cannot be verified",
                     script.name());
            r.exitCode = kExitProblems;
            r.json["verified"] = false;
            r.json["errors"] = Json::array({"the post declares no back-plot dialect"});
            return r;
        }
        progress.report(0.92, "Checking the program against the toolpaths");
        post::BackplotOptions plotOptions = *out.backplot;
        plotOptions.machine = &machine; // rotary words give the tool axis
        const bool lathe = plotOptions.lathe;
        const auto plotted = post::backplot(out.gcode, plotOptions);
        double deviation = 0.0;
        // Unless given, as fine as the program's last decimal allows (#399).
        const double tolerance = args.tolerance.value_or(post::defaultVerifyTolerance(plotted));
        // Lathe feeds per revolution at constant surface speed have no rpm to compare against.
        const auto diff = post::compareBackplot(out.toolpaths, plotted, &machine, tolerance,
                                                &deviation, !lathe, script.manifest().tolerance);
        if (diff) {
            logError("verification failed: {}", *diff);
            r.exitCode = kExitProblems;
            r.json["verified"] = false;
            r.json["errors"] = Json::array({*diff});
            return r;
        }
        logInfo("verified: back-plotted G-code matches the toolpaths (max deviation {:.6f} mm)",
                deviation);
        r.json["verified"] = true;
        r.json["max_deviation"] = deviation;
        r.json["tolerance"] = tolerance;
    }
    return r;
}

Report projectSimulate(const document::Document& doc, const SimulateArgs& args,
                       CancelToken* cancelGiven, ProgressSink* progressGiven) {
    const document::Setup* setup = findSetup(doc, args.setup);
    if (!setup) {
        return refused(fmt::format("no setup named '{}'", args.setup));
    }
    document::SimulationOptions options;
    options.resolution = args.resolution;
    options.tolerance = args.tolerance;
    CancelToken ownCancel;
    NullProgress noProgress;
    CancelToken& cancel = cancelGiven ? *cancelGiven : ownCancel;
    ProgressSink& progress = progressGiven ? *progressGiven : noProgress;
    const auto sim = document::simulateSetup(doc, setup->id, options, cancel, progress);
    for (const auto& w : sim.warnings) {
        logWarn("{}", w);
    }
    // A lathe setup is simulated on its profile, without rays.
    Vec3 size = sim.initialStock.bounds().size() - Vec3::Constant(2.0 * sim.resolution);
    double initialVolume = sim.initialStock.volume();
    double finalVolume = sim.finalStock().volume();
    if (sim.latheInitial) {
        geom2d::Aabb2 profile;
        for (const auto& region : sim.latheInitial->profile()) {
            profile.extend(region.bounds());
        }
        size =
            Vec3(2.0 * profile.max.y(), 2.0 * profile.max.y(), profile.max.x() - profile.min.x());
        initialVolume = sim.latheInitial->volume();
        const auto last = sim.latheBefore(sim.operations.size());
        finalVolume = (last ? *last : *sim.latheInitial).volume();
        say("{} ({}): stock {:.3f} x {:.3f} x {:.3f} mm, lathe profile\n", setup->name,
            document::workOffsetName(doc.project(), *setup, setup->workOffset), size.x(), size.y(),
            size.z());
    } else {
        say("{} ({}): stock {:.3f} x {:.3f} x {:.3f} mm, {:.3f} mm rays{}\n", setup->name,
            document::workOffsetName(doc.project(), *setup, setup->workOffset), size.x(), size.y(),
            size.z(), sim.resolution, sim.initialStock.triDexel() ? " (tri-dexel)" : "");
    }
    Json report{{"setup", setup->name},
                {"resolution", sim.resolution},
                {"initialVolume", initialVolume},
                {"operations", Json::array()},
                {"warnings", sim.warnings}};
    bool failed = false;
    for (const auto& op : sim.operations) {
        Json entry{
            {"name", op.name}, {"removedVolume", op.removedVolume}, {"collisions", Json::array()}};
        if (!op.error.empty()) {
            say("  {:<20} FAILED: {}\n", op.name, op.error);
            entry["error"] = op.error;
            failed = true;
        } else {
            say("  {:<20} removed {:>10.1f} mm3  {} collision(s)", op.name, op.removedVolume,
                op.collisions.size());
            if (!op.machineCollisions.empty()) {
                say(", {} machine collision(s)", op.machineCollisions.size());
            }
            if (!op.fixtureCollisions.empty()) {
                say(", {} workholding collision(s)", op.fixtureCollisions.size());
            }
            say("\n");
        }
        entry["fixtureCollisions"] = Json::array();
        for (const auto& c : op.fixtureCollisions) {
            say("      workholding: {} hits {}, moves {}..{}, near X{:.3f} Y{:.3f} Z{:.3f}\n",
                c.toolPart, c.body, c.firstMove, c.lastMove, c.position.x(), c.position.y(),
                c.position.z());
            entry["fixtureCollisions"].push_back({{"body", c.body},
                                                  {"toolPart", c.toolPart},
                                                  {"firstMove", c.firstMove},
                                                  {"lastMove", c.lastMove},
                                                  {"distance", c.distance}});
            failed = true;
        }
        entry["machineCollisions"] = Json::array();
        for (const auto& c : op.machineCollisions) {
            say("      machine: {} / {}, moves {}..{}, near X{:.3f} Y{:.3f} Z{:.3f} "
                "(distance {:.3f} mm)\n",
                c.first, c.second, c.firstMove, c.lastMove, c.position.x(), c.position.y(),
                c.position.z(), c.distance);
            entry["machineCollisions"].push_back({{"first", c.first},
                                                  {"second", c.second},
                                                  {"firstMove", c.firstMove},
                                                  {"lastMove", c.lastMove},
                                                  {"distance", c.distance}});
            failed = true;
        }
        for (const auto& c : op.collisions) {
            say("      {} collision, moves {}..{}, near X{:.3f} Y{:.3f} Z{:.3f} ({:.3f} mm)\n",
                sim::toString(c.kind), c.firstMove, c.lastMove, c.position.x(), c.position.y(),
                c.position.z(), c.depth);
            entry["collisions"].push_back({{"kind", sim::toString(c.kind)},
                                           {"firstMove", c.firstMove},
                                           {"lastMove", c.lastMove},
                                           {"depth", c.depth}});
            failed = true;
        }
        report["operations"].push_back(entry);
    }
    report["finalVolume"] = finalVolume;
    say("final stock {:.1f} mm3", finalVolume);
    if (!sim.part.isEmpty()) {
        say(", part {:.1f} mm3", sim.part.signedVolume());
        report["partVolume"] = sim.part.signedVolume();
    }
    say("\n");
    if (sim.comparison) {
        const auto& c = *sim.comparison;
        say("comparison (tolerance {:.3f} mm): excess {:.1f} mm3 (max {:.3f} mm), "
            "gouge {:.1f} mm3 (max {:.3f} mm)\n",
            c.tolerance, c.excessVolume, c.maxExcess, c.gougeVolume, c.maxGouge);
        report["comparison"] = {{"tolerance", c.tolerance},
                                {"excessVolume", c.excessVolume},
                                {"maxExcess", c.maxExcess},
                                {"gougeVolume", c.gougeVolume},
                                {"maxGouge", c.maxGouge}};
        if (c.hasGouges()) {
            failed = true;
        }
        if (args.maxExcess >= 0.0 && c.maxExcess > args.maxExcess) {
            logError("stock left on the part exceeds {:.3f} mm", args.maxExcess);
            failed = true;
        }
    }
    report["result"] = failed ? "problems found" : "ok";
    if (!args.json.empty()) {
        Json file = report;
        file.erase("warnings");
        file.erase("result");
        writeFileAtomic(pathFromUtf8(args.json), jsonText(file));
    }
    say("result: {}\n", failed ? "PROBLEMS FOUND" : "ok");
    Report r;
    r.exitCode = failed ? kExitProblems : kExitOk;
    r.json = report;
    return r;
}

Report backplotFile(const std::string& file, const std::string& postName) {
    std::optional<post::PostScript> loaded;
    if (postName.ends_with(".js") || std::filesystem::exists(pathFromUtf8(postName))) {
        CancelToken cancel;
        const std::filesystem::path path = pathFromUtf8(postName);
        loaded = post::PostScript::load(readFileBytes(path), utf8(path.filename()), cancel);
    }
    const post::PostScript& script = loaded ? *loaded : post::builtinPost(postName);
    const auto options = post::backplotOptionsFor(script.manifest(), nullptr);
    if (!options) {
        return refused(
            fmt::format("{} declares no back-plot dialect: it cannot read G-code", script.name()));
    }
    const auto result = post::backplot(readFileBytes(pathFromUtf8(file)), *options);
    const auto stats = toolpath::computeStats(result.path);
    for (const auto& w : result.warnings) {
        logWarn("{}", w);
    }
    say("tools: {}\n", fmt::join(result.toolChanges, ", "));
    say("moves: {}, feed length {:.1f} mm, rapid length {:.1f} mm, estimated {:.1f} s\n",
        stats.moveCount, stats.cutLength, stats.rapidLength, stats.totalTime);
    const Vec3 lo = stats.bounds.min;
    const Vec3 hi = stats.bounds.max;
    say("extent: X {:.3f}..{:.3f}  Y {:.3f}..{:.3f}  Z {:.3f}..{:.3f}\n", lo.x(), hi.x(), lo.y(),
        hi.y(), lo.z(), hi.z());
    Report r;
    r.json = Json{{"tools", result.toolChanges},       {"warnings", result.warnings},
                  {"moves", stats.moveCount},          {"cut_length", stats.cutLength},
                  {"rapid_length", stats.rapidLength}, {"time", stats.totalTime}};
    if (!stats.bounds.isEmpty()) {
        r.json["bounds"] = Json{{"min", vec(lo)}, {"max", vec(hi)}};
    }
    return r;
}

Report projectRender(const document::Document& doc, const Json& args, const std::string& output,
                     std::vector<std::uint8_t>* png, CancelToken* cancel) {
    view::RenderResult picture;
    try {
        view::RenderOptions options = view::renderOptionsFromJson(doc, args);
        options.cancel = cancel;
        picture = view::render(doc, options);
    } catch (const view::RenderUnavailable& e) {
        logError("{}", e.what());
        Report r;
        r.exitCode = kExitRefused;
        r.error = Json{{"code", e.name()}, {"message", e.what()}};
        return r;
    }
    for (const auto& w : picture.warnings) {
        logWarn("{}", w);
    }
    Report r;
    r.json = Json{{"width", picture.width},
                  {"height", picture.height},
                  {"bytes", picture.png.size()},
                  {"warnings", picture.warnings}};
    if (picture.setup) {
        r.json["setup"] = picture.setup->toString();
    }
    if (!output.empty()) {
        writeFileAtomic(pathFromUtf8(output),
                        std::string_view(reinterpret_cast<const char*>(picture.png.data()),
                                         picture.png.size()));
        r.json["path"] = output;
        say("wrote {} ({} x {} pixels)\n", output, picture.width, picture.height);
    }
    if (png) {
        *png = std::move(picture.png);
    }
    return r;
}

} // namespace ocam::agent
