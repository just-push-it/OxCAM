// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The sandbox the JavaScript programs of OxCAM run in (DL-0039, DL-0124): posts and setup sheet
// generators. One QuickJS-ng runtime and context per load or run, with a counted heap, a stack
// limit, cancellation and a load deadline through the interrupt handler, no clock or random
// numbers, and a module loader that resolves only the modules the kind of program may import.
// Internal to libs/post.

#pragma once

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>

#include <quickjs.h>

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace ocam::post::detail {

/// Owns one reference to a JSValue.
class Value {
public:
    Value() = default;
    Value(JSContext* ctx, JSValue value) : ctx_(ctx), value_(value) {}
    ~Value() {
        if (ctx_) {
            JS_FreeValue(ctx_, value_);
        }
    }
    Value(Value&& other) noexcept
        : ctx_(std::exchange(other.ctx_, nullptr)), value_(other.value_) {}
    Value& operator=(Value&& other) noexcept {
        if (this != &other) {
            if (ctx_) {
                JS_FreeValue(ctx_, value_);
            }
            ctx_ = std::exchange(other.ctx_, nullptr);
            value_ = other.value_;
        }
        return *this;
    }
    Value(const Value&) = delete;
    Value& operator=(const Value&) = delete;

    JSValue get() const noexcept { return value_; }
    /// Gives up ownership (for functions that take it).
    JSValue release() noexcept {
        ctx_ = nullptr;
        return value_;
    }

private:
    JSContext* ctx_ = nullptr;
    JSValue value_ = JS_UNDEFINED;
};

/// The memory of one runtime, with its limit. QuickJS checks its own limit before it calls the
/// allocator and then fails with nothing to report (it cannot allocate the error either);
/// counting here tells a program that ran out of memory from any other failure.
struct Heap {
    std::size_t limit = 0;
    std::size_t used = 0;
    bool exhausted = false;
};

/// What the messages call a kind of program.
struct SandboxWords {
    std::string_view program; ///< "post": "the post ran out of memory"
    std::string_view plural;  ///< "posts": "posts cannot wait for anything"
    std::string_view engine;  ///< "post": "the post engine could not start"
    /// Why Math.random throws.
    std::string_view random;
};

struct RuntimeDeleter {
    void operator()(JSRuntime* rt) const { JS_FreeRuntime(rt); }
};
struct ContextDeleter {
    void operator()(JSContext* ctx) const { JS_FreeContext(ctx); }
};

/// One QuickJS runtime and context for one load or run of a program. A kind of program derives
/// from it, says which modules it may import, and adds its own state; the context's opaque
/// pointer is the Sandbox.
class Sandbox {
public:
    Sandbox(std::string name, std::size_t memory, std::size_t stack, CancelToken& cancel,
            const SandboxWords& words);
    virtual ~Sandbox();

    Sandbox(const Sandbox&) = delete;
    Sandbox& operator=(const Sandbox&) = delete;

    /// The sandbox of a context.
    static Sandbox& of(JSContext* ctx) { return *static_cast<Sandbox*>(JS_GetContextOpaque(ctx)); }

    JSContext* ctx() const noexcept { return ctx_.get(); }
    const std::string& name() const noexcept { return name_; }
    const SandboxWords& words() const noexcept { return words_; }

    /// Takes a returned value: throws the pending exception as an Error with `code`.
    Value check(JSValue value, ErrorCode code) {
        if (JS_IsException(value)) {
            fail(code);
        }
        return Value(ctx(), value);
    }

    /// Throws the pending JavaScript exception as an Error with `code` (OperationCancelled when
    /// the run was cancelled).
    [[noreturn]] void fail(ErrorCode code);

    /// Compiles and evaluates the program's module; returns its namespace.
    Value evaluate(const std::string& source) { return evaluate(source, name_); }
    /// The same for a module of OxCAM's own named `moduleName`.
    Value evaluate(const std::string& source, const std::string& moduleName);

    /// The export `key` of a module namespace (undefined when missing).
    Value property(const Value& object, const char* key, ErrorCode code) {
        return check(JS_GetPropertyStr(ctx(), object.get(), key), code);
    }

    /// A JSON copy of a JavaScript value; nullopt for values JSON cannot hold (undefined,
    /// functions).
    std::optional<Json> toJson(const Value& value, ErrorCode code);
    Value fromJson(const Json& json, ErrorCode code) { return check(toValue(ctx(), json), code); }
    /// A JavaScript copy of a JSON value (JS_EXCEPTION on failure), built directly.
    static JSValue toValue(JSContext* ctx, const Json& json);

    /// The atom of a key, made once per run. Keys are string literals or names that live as long
    /// as the run.
    JSAtom atom(const char* key);

    /// Stops what runs after `time` from now (the host's clock: the program cannot read it).
    void setDeadline(std::chrono::milliseconds time) {
        deadline_ = std::chrono::steady_clock::now() + time;
    }
    bool timedOut() const noexcept { return timedOut_; }

    /// Runs the promise jobs queued so far.
    void runJobs(ErrorCode code);

    /// One of OxCAM's JavaScript modules, compiled into the context (nullptr with an exception
    /// pending on failure).
    static JSModuleDef* compileModule(JSContext* ctx, const char* name, std::string_view source);

protected:
    /// The module `name` resolves to, created in the context; nullptr with an exception pending
    /// when there is none.
    virtual JSModuleDef* loadModule(std::string_view name) = 0;
    /// Whether the program may import `name`; when it may not, `refusal` says why.
    virtual bool importable(std::string_view name, std::string& refusal) const = 0;

private:
    static int interrupt(JSRuntime*, void* opaque);
    static char* normalizeModule(JSContext* ctx, const char*, const char* name, void* opaque);
    static JSModuleDef* loadModuleFunc(JSContext* ctx, const char* name, void* opaque);
    static JSValue noRandom(JSContext* ctx, JSValueConst, int, JSValueConst*);

    /// A string property of an error object, "" when it has none (or reading it fails).
    std::string errorProperty(JSValueConst error, const char* key);
    /// "<file>:<line>:<column>" of the program's first frame in a stack trace, else "<file>".
    std::string location(const std::string& stack) const;
    std::string describe(JSValueConst exception);

    std::string name_;
    SandboxWords words_;
    CancelToken& cancel_;
    std::optional<std::chrono::steady_clock::time_point> deadline_;
    bool timedOut_ = false;
    Heap heap_; // declared before rt_: outlives the runtime that allocates from it
    std::unique_ptr<JSRuntime, RuntimeDeleter> rt_;
    std::unique_ptr<JSContext, ContextDeleter> ctx_; // declared after rt_: freed first
    std::unordered_map<const char*, JSAtom> atoms_;
};

} // namespace ocam::post::detail
