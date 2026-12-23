// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The post engine (DL-0039): every load and run gets a QuickJS-ng runtime of its own with a bare
// context (no std/os modules, no Date, no Math.random), a module loader that resolves only
// oxcam: modules, memory and stack limits, and cancellation through the interrupt handler.

#include "ocam/post/Engine.hpp"

#include "NcFields.hpp"
#include "OutputLibrary.hpp"
#include "Sandbox.hpp"
#include "ocam/post/PostFolder.hpp"

#include <ocam/foundation/DataDirectory.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Units.hpp>

#include <fmt/format.h>
#include <fmt/ranges.h>
#include <quickjs.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace ocam::embedded {
extern const std::string_view postManifestSchemaV1;
extern const std::string_view fanucModule;
} // namespace ocam::embedded

namespace ocam::post {
namespace {

using detail::kPostErrorTag;
using detail::toText;

constexpr std::string_view kModulePrefix = "oxcam:";

std::string handlerName(std::string_view op) {
    // NC program ops are snake_case ("tool_change"); handlers are camelCase ("toolChange").
    std::string name;
    bool upper = false;
    for (const char c : op) {
        if (c == '_') {
            upper = true;
        } else {
            name += upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
            upper = false;
        }
    }
    return name;
}

using detail::Value;

constexpr detail::SandboxWords kPostWords{
    "post", "posts", "post",
    "Math.random is not available in posts: the same program must give the same output"};

/// The sandbox of one load or run of a post: oxcam:post and oxcam:fanuc, the output library, and
/// the program the handlers walk.
class PostSandbox final : public detail::Sandbox {
public:
    PostSandbox(std::string name, const EngineLimits& limits, CancelToken& cancel)
        : detail::Sandbox(std::move(name), limits.memory, limits.stack, cancel, kPostWords) {
        if (!detail::registerOutputLibrary(ctx(), output)) {
            throw Error(ErrorCode::Internal, "the post engine could not start");
        }
    }

    ~PostSandbox() override {
        if (ctx()) {
            detail::releaseOutputLibrary(ctx(), output);
        }
    }

    /// The JavaScript object of an instruction, built from its JSON fields directly
    /// (JS_EXCEPTION on failure).
    JSValue instructionValue(const NcInstr& instruction) {
        class Sink final : public detail::FieldSink {
        public:
            Sink(PostSandbox& box, JSValue object) : box_(box) { stack_.push_back(object); }
            void number(const char* key, double v) override {
                define(key, JS_NewFloat64(box_.ctx(), v));
            }
            void integer(const char* key, int v) override {
                define(key, JS_NewInt32(box_.ctx(), v));
            }
            void boolean(const char* key, bool v) override {
                define(key, JS_NewBool(box_.ctx(), v));
            }
            void text(const char* key, std::string_view v) override {
                const JSValue value = JS_NewStringLen(box_.ctx(), v.data(), v.size());
                if (key) {
                    define(key, value);
                } else {
                    append(value); // the next element of an array
                }
            }
            void null(const char* key) override { define(key, JS_NULL); }
            void beginObject(const char* key) override { open(key, JS_NewObject(box_.ctx())); }
            void endObject() override { close(); }
            void beginArray(const char* key) override { open(key, JS_NewArray(box_.ctx())); }
            void endArray() override { close(); }
            bool failed = false;

        private:
            /// Adds `value` (an object or array) under `key`, or as the next element of the
            /// array being built when `key` is null, and builds it next.
            void open(const char* key, JSValue value) {
                const JSValue held = JS_IsException(value) ? value : JS_DupValue(box_.ctx(), value);
                if (key) {
                    define(key, held);
                } else {
                    append(held);
                }
                stack_.push_back(value);
                next_.push_back(0);
            }
            void close() {
                JS_FreeValue(box_.ctx(), stack_.back());
                stack_.pop_back();
                next_.pop_back();
            }
            void append(JSValue value) {
                if (failed || JS_IsException(value) || JS_IsException(stack_.back())) {
                    JS_FreeValue(box_.ctx(), value);
                    failed = true;
                    return;
                }
                if (JS_SetPropertyUint32(box_.ctx(), stack_.back(), next_.back()++, value) < 0) {
                    failed = true;
                }
            }
            void define(const char* key, JSValue value) {
                if (failed || JS_IsException(value) || JS_IsException(stack_.back())) {
                    JS_FreeValue(box_.ctx(), value);
                    failed = true;
                    return;
                }
                const JSAtom a = box_.atom(key);
                if (a == JS_ATOM_NULL || JS_DefinePropertyValue(box_.ctx(), stack_.back(), a, value,
                                                                JS_PROP_C_W_E) < 0) {
                    failed = true;
                }
            }
            PostSandbox& box_;
            std::vector<JSValue> stack_;         ///< [0] is the caller's
            std::vector<std::uint32_t> next_{0}; ///< The next element's index, per level
        };
        const JSValue object = JS_NewObject(ctx());
        if (JS_IsException(object)) {
            return object;
        }
        Sink sink(*this, object);
        detail::instructionFields(instruction, sink);
        if (sink.failed) {
            JS_FreeValue(ctx(), object);
            return JS_EXCEPTION;
        }
        return object;
    }

    /// The program program.peek() looks into, and the index of the instruction after the one
    /// being handled (0 in programBegin).
    const NcProgram* program = nullptr;
    std::size_t next = 0;

    /// program.peek(k): the k-th instruction after the one being handled (in programBegin: the
    /// k-th of the program), or null past the end and in programEnd.
    static JSValue peek(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
        auto& box = static_cast<PostSandbox&>(detail::Sandbox::of(ctx));
        double k = 1.0;
        if (argc > 0 && !JS_IsUndefined(argv[0]) &&
            (!JS_IsNumber(argv[0]) || JS_ToFloat64(ctx, &k, argv[0]) < 0)) {
            return JS_ThrowTypeError(ctx, "program.peek: expected a whole number of 1 or more");
        }
        if (!(k >= 1.0) || k != std::floor(k)) {
            return JS_ThrowTypeError(ctx, "program.peek: expected a whole number of 1 or more");
        }
        if (!box.program || k > static_cast<double>(box.program->instrs.size())) {
            return JS_NULL;
        }
        const std::size_t index = box.next + static_cast<std::size_t>(k) - 1;
        if (index >= box.program->instrs.size()) {
            return JS_NULL;
        }
        try {
            return box.instructionValue(box.program->instrs[index]);
        } catch (const std::bad_alloc&) {
            return JS_ThrowOutOfMemory(ctx);
        }
    }

    /// Calls `self.method(arg)`, which must exist.
    void call(const Value& self, const std::string& method, const Value& arg) {
        const JSAtom handler = JS_NewAtom(ctx(), method.c_str());
        if (handler == JS_ATOM_NULL) {
            fail(ErrorCode::InvalidArgument);
        }
        try {
            callAtom(self, handler, method, arg);
        } catch (...) {
            JS_FreeAtom(ctx(), handler);
            throw;
        }
        JS_FreeAtom(ctx(), handler);
    }

    /// Whether `self[handler]` is a function.
    bool hasFunction(const Value& self, JSAtom handler) {
        const Value function =
            check(JS_GetProperty(ctx(), self.get(), handler), ErrorCode::InvalidArgument);
        return JS_IsFunction(ctx(), function.get());
    }

    /// Calls `self[handler](arg)`; `method` names it in messages.
    void callAtom(const Value& self, JSAtom handler, std::string_view method, const Value& arg) {
        const Value function =
            check(JS_GetProperty(ctx(), self.get(), handler), ErrorCode::InvalidArgument);
        if (!JS_IsFunction(ctx(), function.get())) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: the post has no handler '{}'", name(), method));
        }
        JSValue args[] = {arg.get()};
        const Value result =
            check(JS_Call(ctx(), function.get(), self.get(), 1, args), ErrorCode::InvalidArgument);
        if (JS_IsPromise(result.get())) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: handler '{}' is async; handlers must finish before "
                                    "they return",
                                    name(), method));
        }
    }

    /// What the post writes (oxcam:post).
    detail::Output output;

protected:
    bool importable(std::string_view name, std::string& refusal) const override {
        if (name.starts_with(kModulePrefix)) {
            return true;
        }
        refusal = fmt::format("posts can import only oxcam: modules, not '{}'", name);
        return false;
    }

    JSModuleDef* loadModule(std::string_view name) override {
        if (name == "oxcam:post") {
            return detail::createPostModule(ctx());
        }
        if (name == "oxcam:fanuc") {
            return compileModule(ctx(), "oxcam:fanuc", embedded::fanucModule);
        }
        const std::string text(name);
        JS_ThrowReferenceError(ctx(), "there is no module '%s'", text.c_str());
        return nullptr;
    }
};

} // namespace

detail::Output& detail::outputOf(JSContext* ctx) {
    return static_cast<PostSandbox&>(detail::Sandbox::of(ctx)).output;
}

namespace {
// -- Manifest and options -------------------------------------------------------------------

const SchemaValidator& exportsSchema() {
    static const SchemaValidator schema(
        parseJson(embedded::postManifestSchemaV1, "post-manifest.v1.schema.json"));
    return schema;
}

PostManifest manifestFromJson(const Json& j, const std::string& name) {
    PostManifest m;
    m.id = j.at("id").get<std::string>();
    m.name = j.at("name").get<std::string>();
    m.version = j.at("version").get<std::string>();
    m.description = j.value("description", std::string());
    m.control = j.value("control", std::string());
    m.engine = j.at("engine").get<int>();
    if (m.engine > kPostEngineVersion) {
        throw Error(ErrorCode::Unsupported,
                    fmt::format("{}: the post needs post engine version {}; this OxCAM has "
                                "version {}",
                                name, m.engine, kPostEngineVersion));
    }
    m.machines = j.at("machines").get<std::vector<std::string>>();
    m.extension = j.value("extension", "nc");
    const Json arcs = j.value("arcs", Json::object());
    m.maxArcSweep = degToRad(arcs.value("maxSweep", 180.0));
    m.arcPlanes = arcs.value("planes", std::vector<std::string>{"xy", "zx", "yz"});
    m.helicalArcs = arcs.value("helical", true);
    m.tolerance = j.value("tolerance", 0.002);
    m.cycles = j.value("cycles", std::vector<std::string>{"drill", "dwell", "peck", "chip_break",
                                                          "tap", "tap_left", "bore"});
    m.cycleFeatures = j.value("cycleFeatures", std::vector<std::string>{});
    m.tcp = j.value("multiAxis", "tcp") == "tcp";
    if (const auto it = j.find("verify"); it != j.end() && it->is_object()) {
        m.verify = backplotDialectFromJson(*it, name);
    }
    m.encoding = j.value("encoding", "ascii");
    m.subSpindle = j.value("subSpindle", false);
    if (const auto it = j.find("workOffsets"); it != j.end()) {
        for (const Json& r : *it) {
            m.workOffsets.push_back({r.at("from").get<int>(), r.at("to").get<int>(),
                                     r.at("code").get<std::string>(), r.value("start", 1),
                                     r.value("name", std::string())});
        }
    } else {
        m.workOffsets = {{1, 6, "G{}", 54, "Standard"}, {7, 54, "G54.1 P{}", 1, "Extended"}};
    }
    // Unnamed ranges: the first is the standard one, the others extended.
    for (std::size_t i = 0; i < m.workOffsets.size(); ++i) {
        std::string& rangeName = m.workOffsets[i].name;
        if (rangeName.empty()) {
            rangeName = i == 0   ? std::string("Standard")
                        : i == 1 ? std::string("Extended")
                                 : fmt::format("Extended {}", i);
        }
    }
    for (std::size_t i = 0; i < m.workOffsets.size(); ++i) {
        const WorkOffsetRange& r = m.workOffsets[i];
        if (r.to < r.from) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: manifest: workOffsets[{}] ends ({}) before it starts ({})",
                                    name, i, r.to, r.from));
        }
        for (std::size_t k = 0; k < i; ++k) {
            if (r.from <= m.workOffsets[k].to && m.workOffsets[k].from <= r.to) {
                throw Error(
                    ErrorCode::InvalidArgument,
                    fmt::format("{}: manifest: workOffsets[{}] and [{}] overlap", name, k, i));
            }
        }
    }
    return m;
}

PostOption::Type parseOptionType(const std::string& type) {
    return type == "number"   ? PostOption::Type::Number
           : type == "choice" ? PostOption::Type::Choice
           : type == "text"   ? PostOption::Type::Text
                              : PostOption::Type::Bool;
}

/// Why `value` cannot be the value of `option`; empty when it can.
std::string optionProblem(const PostOption& option, const Json& value) {
    switch (option.type) {
    case PostOption::Type::Bool:
        return value.is_boolean() ? std::string() : "must be true or false";
    case PostOption::Type::Number: {
        if (!value.is_number()) {
            return "must be a number";
        }
        const double v = value.get<double>();
        if (option.min && v < *option.min) {
            return fmt::format("must be at least {}", *option.min);
        }
        if (option.max && v > *option.max) {
            return fmt::format("must be at most {}", *option.max);
        }
        return {};
    }
    case PostOption::Type::Choice:
        if (value.is_string() &&
            std::ranges::find(option.choices, value.get<std::string>()) != option.choices.end()) {
            return {};
        }
        return fmt::format("must be one of: {}", fmt::join(option.choices, ", "));
    case PostOption::Type::Text:
        return value.is_string() ? std::string() : "must be text";
    }
    return {};
}

std::vector<PostOption> optionsFromJson(const Json& j, const std::string& name) {
    std::vector<PostOption> options;
    for (const Json& o : j) {
        PostOption option;
        option.id = o.at("id").get<std::string>();
        option.label = o.at("label").get<std::string>();
        option.type = parseOptionType(o.at("type").get<std::string>());
        option.scope = o.value("scope", "program") == "operation" ? PostOption::Scope::Operation
                                                                  : PostOption::Scope::Program;
        option.defaultValue = o.at("default");
        option.choices = o.value("choices", std::vector<std::string>{});
        if (o.contains("min")) {
            option.min = o.at("min").get<double>();
        }
        if (o.contains("max")) {
            option.max = o.at("max").get<double>();
        }
        option.holeOperations = o.value("holes", true);
        option.limitedByMaxFeed = o.contains("limit"); // "max_feed", the only one
        auto invalid = [&](const std::string& why) {
            return Error(ErrorCode::Parse,
                         fmt::format("{}: option '{}': {}", name, option.id, why));
        };
        if (std::ranges::any_of(options, [&](const PostOption& p) { return p.id == option.id; })) {
            throw invalid("defined twice");
        }
        if (option.type == PostOption::Type::Choice && option.choices.empty()) {
            throw invalid("a choice option needs 'choices'");
        }
        if (option.type != PostOption::Type::Choice && !option.choices.empty()) {
            throw invalid("only choice options have 'choices'");
        }
        if (option.type != PostOption::Type::Number && (option.min || option.max)) {
            throw invalid("only number options have 'min' and 'max'");
        }
        if (option.limitedByMaxFeed && (option.type != PostOption::Type::Number ||
                                        option.scope != PostOption::Scope::Program)) {
            throw invalid("only number options of the program have a 'limit'");
        }
        if (option.min && option.max && *option.min > *option.max) {
            throw invalid("'min' is larger than 'max'");
        }
        if (o.contains("holes") && option.scope != PostOption::Scope::Operation) {
            throw invalid("only operation options have 'holes'");
        }
        if (const std::string problem = optionProblem(option, option.defaultValue);
            !problem.empty()) {
            throw invalid("the default " + problem);
        }
        options.push_back(std::move(option));
    }
    return options;
}

} // namespace

PostScript PostScript::load(std::string source, std::string name, CancelToken& cancel,
                            const EngineLimits& limits) {
    PostScript script;
    script.source_ = std::move(source);
    script.name_ = std::move(name);
    script.limits_ = limits;

    PostSandbox box(script.name_, limits, cancel);
    if (limits.loadTime.count() > 0) {
        box.setDeadline(limits.loadTime);
    }
    const auto readExports = [&] {
        const Value exports = box.evaluate(script.source_);
        Json doc = Json::object();
        for (const char* key : {"manifest", "options"}) {
            const Value value = box.property(exports, key, ErrorCode::Parse);
            if (JS_IsUndefined(value.get())) {
                throw Error(ErrorCode::Parse,
                            fmt::format("{}: the post does not export '{}'", script.name_, key));
            }
            if (auto json = box.toJson(value, ErrorCode::Parse)) {
                doc[key] = std::move(*json);
            }
        }
        exportsSchema().validate(doc, script.name_);
        if (Json& verify = doc["manifest"]["verify"]; verify.is_string()) {
            // The names of oxcam:fanuc's dialects, from before posts declared their own: a lathe's
            // with the live tooling codes the reader knew then, and G94 feed per minute as it read
            // it on a lathe (G-code system B).
            const Value fanuc = box.evaluate(
                "import { millVerify, latheLiveVerify, verifyDialect } from \"oxcam:fanuc\";\n"
                "export const mill = millVerify;\n"
                "export const lathe = verifyDialect(latheLiveVerify, { codes: { \"94\": "
                "\"feed_per_minute\" } });\n",
                "oxcam:verify-names");
            const Value dialect =
                box.property(fanuc, verify.get<std::string>() == "fanuc-lathe" ? "lathe" : "mill",
                             ErrorCode::Parse);
            verify = box.toJson(dialect, ErrorCode::Parse).value_or(Json());
        }
        const Value constructor = box.property(exports, "default", ErrorCode::Parse);
        if (!JS_IsConstructor(box.ctx(), constructor.get())) {
            throw Error(ErrorCode::Parse,
                        fmt::format("{}: the post's default export must be a class", script.name_));
        }
        script.manifest_ = manifestFromJson(doc.at("manifest"), script.name_);
        script.options_ = optionsFromJson(doc.at("options"), script.name_);
    };
    try {
        readExports();
    } catch (const Error&) {
        if (box.timedOut()) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: the post's top level ran longer than {} ms when it "
                                    "loaded, and was stopped: it should only declare the "
                                    "manifest, the options and the post's class",
                                    script.name_, limits.loadTime.count()));
        }
        throw;
    }
    return script;
}

Json PostScript::optionValues(const Json& values) const {
    return checkedOptions(values, PostOption::Scope::Program);
}

Json PostScript::operationOptionValues(const Json& values) const {
    return checkedOptions(values, PostOption::Scope::Operation);
}

Json PostScript::checkedOptions(const Json& values, PostOption::Scope scope) const {
    if (!values.is_null() && !values.is_object()) {
        throw Error(ErrorCode::InvalidArgument,
                    fmt::format("{}: option values must be an object", name_));
    }
    Json out = Json::object();
    for (const PostOption& option : options_) {
        if (option.scope == scope) {
            out[option.id] = option.defaultValue;
        }
    }
    if (values.is_null()) {
        return out;
    }
    for (const auto& [id, value] : values.items()) {
        const auto it = std::ranges::find(options_, id, &PostOption::id);
        if (it == options_.end()) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: the post has no option '{}'", name_, id));
        }
        if (it->scope != scope) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: option '{}' is set {}", name_, id,
                                    scope == PostOption::Scope::Program ? "per operation"
                                                                        : "for the program"));
        }
        if (const std::string problem = optionProblem(*it, value); !problem.empty()) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: option '{}' {}", name_, id, problem));
        }
        out[id] = value;
    }
    return out;
}

PostResult PostScript::run(const NcProgram& program, const Json& optionValues,
                           CancelToken& cancel) const {
    constexpr ErrorCode kFailed = ErrorCode::InvalidArgument;
    PostSandbox box(name_, limits_, cancel);
    // A fresh evaluation, so nothing a load or an earlier run left behind reaches this one.
    const Value exports = box.evaluate(source_);
    const Value constructor = box.property(exports, "default", kFailed);

    // The program as the post sees it: the NC program JSON without its instructions (handed to
    // the handlers one by one, and to program.peek()), with the post, the options and peek().
    Json doc = detail::programHeaderJson(program);
    Json workOffsets = Json::array();
    for (const WorkOffsetRange& r : manifest_.workOffsets) {
        workOffsets.push_back({{"from", r.from},
                               {"to", r.to},
                               {"code", r.code},
                               {"start", r.start},
                               {"name", r.name}});
    }
    doc["post"] = {{"id", manifest_.id},
                   {"name", manifest_.name},
                   {"version", manifest_.version},
                   {"work_offsets", std::move(workOffsets)}};
    doc["options"] = optionValues;
    const Value programInfo = box.fromJson(doc, kFailed);
    if (JS_SetPropertyStr(box.ctx(), programInfo.get(), "peek",
                          JS_NewCFunction(box.ctx(), &PostSandbox::peek, "peek", 1)) < 0) {
        box.fail(kFailed);
    }
    box.program = &program;

    const Value context = box.check(JS_NewObject(box.ctx()), kFailed);
    const Value options = box.property(programInfo, "options", kFailed);
    const Value operations = box.property(programInfo, "operations", kFailed);
    const JSValue out = detail::outObject(box.ctx());
    if (JS_SetPropertyStr(box.ctx(), context.get(), "program",
                          JS_DupValue(box.ctx(), programInfo.get())) < 0 ||
        JS_SetPropertyStr(box.ctx(), context.get(), "options",
                          JS_DupValue(box.ctx(), options.get())) < 0 ||
        JS_IsException(out) || JS_SetPropertyStr(box.ctx(), context.get(), "out", out) < 0) {
        box.fail(kFailed);
    }
    JSValue args[] = {context.get()};
    const Value post =
        box.check(JS_CallConstructor(box.ctx(), constructor.get(), 1, args), kFailed);

    // The handler of each op: its name in camelCase, as an atom made once.
    struct Handler {
        std::string name;
        JSAtom atom = JS_ATOM_NULL;
    };
    std::vector<Handler> handlers(static_cast<std::size_t>(NcOp::Raw) + 1); // the last op
    for (std::size_t op = 0; op < handlers.size(); ++op) {
        handlers[op].name = handlerName(toString(static_cast<NcOp>(op)));
    }
    for (Handler& handler : handlers) {
        handler.atom = box.atom(handler.name.c_str()); // the names outlive the run
    }

    std::vector<std::pair<std::size_t, std::size_t>> rawText;
    box.call(post, "programBegin", programInfo);
    for (std::size_t index = 0; index < program.instrs.size(); ++index) {
        cancel.throwIfCancelled();
        box.next = index + 1;
        const NcInstr& instruction = program.instrs[index];
        // Operation handlers get the operation itself (program.operations[i]).
        const bool operation =
            instruction.op == NcOp::OperationBegin || instruction.op == NcOp::OperationEnd;
        const Value arg = box.check(
            operation ? JS_GetPropertyUint32(box.ctx(), operations.get(),
                                             static_cast<std::uint32_t>(instruction.operation))
                      : box.instructionValue(instruction),
            kFailed);
        const Handler& handler = handlers[static_cast<std::size_t>(instruction.op)];
        if (!instruction.insert.empty() && !box.hasFunction(post, handler.atom)) {
            // An NC insert is never dropped (DL-0122): the post refuses, naming it.
            const char* what = instruction.op == NcOp::Stop
                                   ? (instruction.optionalStop ? "optional stop" : "program stop")
                               : instruction.op == NcOp::Raw   ? "raw G-code"
                               : instruction.op == NcOp::Dwell ? "dwell"
                                                               : "comment";
            throw Error(kFailed,
                        fmt::format("{}: the post has no handler '{}' for the {} of the "
                                    "G-code insert '{}': add a '{}' method to the post, "
                                    "or turn the insert off",
                                    name_, handler.name, what, instruction.insert, handler.name));
        }
        const std::size_t before = box.output.text.size();
        box.callAtom(post, handler.atom, handler.name, arg);
        if (instruction.op == NcOp::Raw) {
            // Only the user's code is left out of the verification: the post's own blocks after
            // it (forgetModes: the safe start again) are its modes from then on.
            if (box.output.text.size() > before) {
                rawText.emplace_back(before, box.output.text.size());
            }
            if (const JSAtom forget = box.atom("forgetModes"); box.hasFunction(post, forget)) {
                box.callAtom(post, forget, "forgetModes", arg);
            }
        }
    }
    box.program = nullptr;
    box.call(post, "programEnd", programInfo);
    if (manifest_.encoding == "ascii") {
        if (const auto problem = detail::asciiProblem(box.output.text)) {
            throw Error(kFailed, fmt::format("{}: {}", name_, *problem));
        }
    }
    return PostResult{std::move(box.output.text), std::move(box.output.warnings),
                      std::move(rawText)};
}

std::optional<std::string> workOffsetCode(const PostManifest& manifest, int n) {
    for (const WorkOffsetRange& r : manifest.workOffsets) {
        if (n >= r.from && n <= r.to) {
            std::string code = r.code;
            if (const auto at = code.find("{}"); at != std::string::npos) {
                code.replace(at, 2, std::to_string(r.start + n - r.from));
            }
            return code;
        }
    }
    return std::nullopt;
}

int lastWorkOffset(const PostManifest& manifest) {
    int last = 0;
    for (const WorkOffsetRange& r : manifest.workOffsets) {
        last = std::max(last, r.to);
    }
    return last;
}

std::string describeWorkOffsets(const PostManifest& manifest) {
    std::vector<std::string> parts;
    for (const WorkOffsetRange& r : manifest.workOffsets) {
        const std::string first = *workOffsetCode(manifest, r.from);
        // "G54.1 P1-P48": of a code of several words, the range's end repeats the last one.
        std::string last = *workOffsetCode(manifest, r.to);
        if (const auto space = r.code.substr(0, r.code.find("{}")).rfind(' ');
            space != std::string::npos) {
            last.erase(0, space + 1);
        }
        parts.push_back(r.from == r.to ? fmt::format("{} ({})", first, r.from)
                                       : fmt::format("{}-{} ({}-{})", first, last, r.from, r.to));
    }
    return fmt::format("{}", fmt::join(parts, ", "));
}

LowerOptions lowerOptionsFor(const PostManifest& manifest) {
    LowerOptions options;
    options.cannedCycles = !manifest.cycles.empty();
    for (const std::string& type : manifest.cycles) {
        if (const auto t = toolpath::parseCycleType(type)) {
            options.cycleTypes.push_back(*t);
        }
    }
    options.cycleFeatures.emplace();
    for (const std::string& feature : manifest.cycleFeatures) {
        if (const auto f = toolpath::parseCycleFeature(feature)) {
            options.cycleFeatures->push_back(*f);
        }
    }
    options.tcp = manifest.tcp;
    options.arcPlanes.clear();
    for (const std::string& plane : manifest.arcPlanes) {
        options.arcPlanes.push_back(plane == "zx"   ? toolpath::ArcPlane::ZX
                                    : plane == "yz" ? toolpath::ArcPlane::YZ
                                                    : toolpath::ArcPlane::XY);
    }
    options.helicalArcs = manifest.helicalArcs;
    options.maxArcSweep = manifest.maxArcSweep;
    options.tolerance = manifest.tolerance;
    return options;
}

std::optional<BackplotOptions> backplotOptionsFor(const PostManifest& manifest,
                                                  const machine::Machine* machine) {
    if (!manifest.verify) {
        return std::nullopt;
    }
    BackplotOptions options;
    options.dialect = *manifest.verify;
    options.machine = machine;
    // Without a machine, the post's: a lathe when every kinematics it declares is a lathe's. A
    // post for mills and lathes alike reads as a mill; give it the machine to read it as a lathe.
    options.lathe =
        machine ? machine->isLathe()
                : !manifest.machines.empty() &&
                      std::ranges::all_of(manifest.machines, [](const std::string& id) {
                          return id == ocam::machine::toString(ocam::machine::Kinematics::Lathe2);
                      });
    return options;
}

namespace {

/// A quoted string in the text: where its opening quote is, where its closing quote is.
struct QuotedValue {
    std::size_t open = 0;
    std::size_t close = 0;
};

bool isIdentifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '$';
}

/// When `i` starts a comment, a string or a template literal: the index of its last character
/// (npos when it does not end). Otherwise nothing.
std::optional<std::size_t> skippedEnd(std::string_view text, std::size_t i) {
    const std::size_t n = text.size();
    const char c = text[i];
    if (c == '/' && i + 1 < n && text[i + 1] == '/') {
        const std::size_t eol = text.find('\n', i);
        return eol == std::string_view::npos ? n - 1 : eol;
    }
    if (c == '/' && i + 1 < n && text[i + 1] == '*') {
        const std::size_t close = text.find("*/", i + 2);
        return close == std::string_view::npos ? std::string_view::npos : close + 1;
    }
    if (c == '"' || c == '\'' || c == '`') {
        for (std::size_t j = i + 1; j < n; ++j) {
            if (text[j] == '\\') {
                ++j;
            } else if (text[j] == c) {
                return j;
            } else if (text[j] == '\n' && c != '`') {
                return std::string_view::npos;
            }
        }
        return std::string_view::npos;
    }
    return std::nullopt;
}

/// Whether a '/' at `i` (not a comment) starts a regular expression literal rather than being a
/// division: it does after an operator, an opening bracket, a ',', ';' or ':', a keyword such as
/// `return`, or at the start of the text; not after a name, a number or a closing bracket.
bool regexMayStart(std::string_view text, std::size_t i) {
    std::size_t k = i;
    while (k > 0 && std::isspace(static_cast<unsigned char>(text[k - 1])) != 0) {
        --k;
    }
    if (k == 0) {
        return true;
    }
    const char before = text[k - 1];
    if (before == ')' || before == ']' || before == '}') {
        return false;
    }
    if (!isIdentifierChar(before)) {
        return true; // an operator or punctuation
    }
    std::size_t start = k;
    while (start > 0 && isIdentifierChar(text[start - 1])) {
        --start;
    }
    static constexpr std::array<std::string_view, 14> kKeywords = {
        "return", "typeof", "instanceof", "in",   "of",    "new",   "delete",
        "void",   "throw",  "case",       "else", "yield", "await", "do"};
    return std::ranges::find(kKeywords, text.substr(start, k - start)) != kKeywords.end();
}

/// When `i` starts a regular expression literal: the index of its last character (its last
/// flag, or the closing '/'). Otherwise nothing, also when no '/' closes it on its line (then it
/// was a division after all, such as `i++ / 2`).
std::optional<std::size_t> regexEnd(std::string_view text, std::size_t i) {
    const std::size_t n = text.size();
    if (text[i] != '/' || (i + 1 < n && (text[i + 1] == '/' || text[i + 1] == '*')) ||
        !regexMayStart(text, i)) {
        return std::nullopt;
    }
    bool inClass = false;
    for (std::size_t j = i + 1; j < n; ++j) {
        const char c = text[j];
        if (c == '\\') {
            ++j;
        } else if (c == '\n' || c == '\r') {
            return std::nullopt;
        } else if (c == '[') {
            inClass = true;
        } else if (c == ']') {
            inClass = false;
        } else if (c == '/' && !inClass) {
            while (j + 1 < n && isIdentifierChar(text[j + 1])) {
                ++j; // the flags
            }
            return j;
        }
    }
    return std::nullopt;
}

/// skippedEnd, or regexEnd: what the scanners pass over without looking inside.
std::optional<std::size_t> opaqueEnd(std::string_view text, std::size_t i) {
    if (auto end = skippedEnd(text, i)) {
        return end;
    }
    return regexEnd(text, i);
}

/// The first character at or after `i` that is not white space or in a comment (n at the end).
std::size_t nextCode(std::string_view text, std::size_t i) {
    const std::size_t n = text.size();
    while (i < n) {
        if (std::isspace(static_cast<unsigned char>(text[i])) != 0) {
            ++i;
        } else if (text[i] == '/' && i + 1 < n && (text[i + 1] == '/' || text[i + 1] == '*')) {
            const std::size_t end = *skippedEnd(text, i);
            if (end == std::string_view::npos) {
                return n;
            }
            i = end + 1;
        } else {
            break;
        }
    }
    return i;
}

/// Where the object literal of `export const manifest = {` starts (its '{'), in the code itself
/// (not in a comment or a string), or npos.
std::size_t manifestObject(std::string_view text) {
    const std::size_t n = text.size();
    /// The end of `word` when it starts at `k` as a whole word, or npos.
    auto word = [&](std::size_t k, std::string_view w) {
        if (k >= n || text.substr(k, w.size()) != w ||
            (k + w.size() < n && isIdentifierChar(text[k + w.size()]))) {
            return std::string_view::npos;
        }
        return k + w.size();
    };
    for (std::size_t i = 0; i < n; ++i) {
        if (const auto end = opaqueEnd(text, i)) {
            if (*end == std::string_view::npos) {
                return std::string_view::npos;
            }
            i = *end;
            continue;
        }
        if (i > 0 && isIdentifierChar(text[i - 1])) {
            continue;
        }
        std::size_t k = word(i, "export");
        if (k != std::string_view::npos) {
            k = word(nextCode(text, k), "const");
        }
        if (k != std::string_view::npos) {
            k = word(nextCode(text, k), "manifest");
        }
        if (k != std::string_view::npos && (k = nextCode(text, k)) < n && text[k] == '=') {
            if (k = nextCode(text, k + 1); k < n && text[k] == '{') {
                return k;
            }
        }
    }
    return std::string_view::npos;
}

/// What the manifest object says about its `id` or `name`.
struct ManifestKey {
    int definitions = 0;              ///< how many times the object defines it
    std::optional<QuotedValue> value; ///< the first definition's value, when a quoted string
};

/// The properties `id` and `name` of the object literal that starts at `begin` ('{'), at its own
/// level only (not those of nested objects such as work offsets), and whether the object has a
/// spread (`...other`), which may define either. Strings, template literals, regular
/// expressions and comments are skipped as such. A value that is more than one quoted string
/// ("a" + "b", a template, a name) is not a string here.
struct ManifestKeys {
    ManifestKey id;
    ManifestKey name;
    bool spread = false;
};

ManifestKeys manifestIdAndName(std::string_view text, std::size_t begin) {
    ManifestKeys keys;
    int depth = 0;
    const std::size_t n = text.size();
    /// The key `key` ends before `k`: when it is id or name followed by ':', counts it and reads
    /// its value.
    auto property = [&](std::string_view key, std::size_t k) {
        k = nextCode(text, k);
        if ((key != "id" && key != "name") || k >= n || text[k] != ':') {
            return;
        }
        ManifestKey& slot = key == "id" ? keys.id : keys.name;
        if (++slot.definitions > 1) {
            return;
        }
        k = nextCode(text, k + 1);
        if (k < n && (text[k] == '"' || text[k] == '\'')) {
            const std::size_t close = *skippedEnd(text, k);
            // The whole value: the property ends right after the string.
            if (close != std::string_view::npos) {
                if (const std::size_t after = nextCode(text, close + 1);
                    after < n && (text[after] == ',' || text[after] == '}')) {
                    slot.value = QuotedValue{k, close};
                }
            }
        }
    };
    for (std::size_t i = begin; i < n; ++i) {
        const char c = text[i];
        if (const auto skipped = opaqueEnd(text, i)) {
            if (*skipped == std::string_view::npos) {
                break;
            }
            // A quoted key ("id": ...) defines the property as a name does.
            if (depth == 1 && (c == '"' || c == '\'')) {
                property(text.substr(i + 1, *skipped - i - 1), *skipped + 1);
            }
            i = *skipped;
        } else if (c == '{' || c == '[' || c == '(') {
            ++depth;
        } else if (c == '}' || c == ']' || c == ')') {
            if (--depth == 0) {
                break;
            }
        } else if (depth == 1 && text.substr(i, 3) == "...") {
            keys.spread = true;
            i += 2;
        } else if (depth == 1 && isIdentifierChar(c) && !isIdentifierChar(text[i - 1])) {
            std::size_t end = i;
            while (end < n && isIdentifierChar(text[end])) {
                ++end;
            }
            property(text.substr(i, end - i), end);
            i = end - 1;
        }
    }
    return keys;
}

/// `value` as the text of a JavaScript string between `quote`s.
std::string quoted(std::string_view value, char quote) {
    std::string out;
    for (const char c : value) {
        if (c == '\\' || c == quote) {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else {
            out += c;
        }
    }
    return out;
}

} // namespace

std::string withIdAndName(std::string_view source, std::string_view id, std::string_view name) {
    const std::size_t begin = manifestObject(source);
    if (begin == std::string_view::npos) {
        throw Error(ErrorCode::InvalidArgument,
                    "the post has no 'export const manifest = {...}' whose id and name OxCAM "
                    "can change");
    }
    const ManifestKeys keys = manifestIdAndName(source, begin);
    if (keys.spread) {
        throw Error(ErrorCode::InvalidArgument,
                    "the post's manifest has a spread (...), which may set its id or name: "
                    "OxCAM changes only an id and a name written once, as quoted strings");
    }
    for (const auto& [slot, key] : {std::pair{&keys.id, "id"}, std::pair{&keys.name, "name"}}) {
        if (slot->definitions > 1) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the post's manifest sets its {0} more than once: OxCAM "
                                    "changes only a {0} written once",
                                    key));
        }
        if (!slot->value) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("the post's manifest has no {0}: \"...\" that OxCAM can "
                                    "change: write its {0} as a quoted string",
                                    key));
        }
    }
    const QuotedValue* idValue = &*keys.id.value;
    const QuotedValue* nameValue = &*keys.name.value;
    // The later one first, so the earlier one's offsets stay right.
    std::string out(source);
    auto replace = [&](const QuotedValue& v, std::string_view text) {
        out.replace(v.open + 1, v.close - v.open - 1, quoted(text, out[v.open]));
    };
    if (idValue->open > nameValue->open) {
        replace(*idValue, id);
        replace(*nameValue, name);
    } else {
        replace(*nameValue, name);
        replace(*idValue, id);
    }
    return out;
}

namespace {

/// The built-in posts: the files of <data>/posts, by id. Loaded once; a missing folder or a post
/// that does not load is an error each time it is asked for.
const std::vector<PostScript>& builtinPosts() {
    static const std::vector<PostScript> posts = [] {
        const std::filesystem::path folder = dataPath("posts");
        std::vector<PostScript> loaded;
        for (PostFile& file : loadPostFolder(folder)) {
            loaded.push_back(std::move(file.post));
        }
        if (loaded.empty()) {
            const std::u8string text = folder.u8string();
            throw Error(ErrorCode::Io, fmt::format("there are no posts in {}",
                                                   std::string(text.begin(), text.end())));
        }
        return loaded;
    }();
    return posts;
}

} // namespace

const PostScript& builtinPost(std::string_view id) {
    for (const PostScript& post : builtinPosts()) {
        if (post.manifest().id == id) {
            return post;
        }
    }
    // Named with the folder the built-in posts come from: a post file missing from the install
    // reads as missing there, not as a post that never was (#261).
    const std::u8string folder = dataPath("posts").u8string();
    throw Error(ErrorCode::InvalidArgument, fmt::format("there is no built-in post '{}' in {}", id,
                                                        std::string(folder.begin(), folder.end())));
}

std::vector<std::string> builtinPostIds() {
    std::vector<std::string> ids;
    for (const PostScript& post : builtinPosts()) {
        ids.push_back(post.manifest().id);
    }
    return ids;
}

} // namespace ocam::post
