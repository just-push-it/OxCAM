// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "Sandbox.hpp"

#include "OutputLibrary.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

namespace ocam::post::detail {
namespace {

/// Each block starts with its size, so the usable size needs no platform function. 16 bytes
/// keep the blocks as aligned as malloc's.
constexpr std::size_t kBlockHeader = 16;

void* heapAllocate(void* opaque, std::size_t size) {
    auto& heap = *static_cast<Heap*>(opaque);
    if (size > heap.limit - std::min(heap.limit, heap.used) ||
        size > std::numeric_limits<std::size_t>::max() - kBlockHeader) {
        heap.exhausted = true;
        return nullptr;
    }
    auto* block = static_cast<unsigned char*>(std::malloc(kBlockHeader + size));
    if (!block) {
        heap.exhausted = true;
        return nullptr;
    }
    std::memcpy(block, &size, sizeof size);
    heap.used += size;
    return block + kBlockHeader;
}

std::size_t heapBlockSize(const void* ptr) {
    std::size_t size = 0;
    std::memcpy(&size, static_cast<const unsigned char*>(ptr) - kBlockHeader, sizeof size);
    return size;
}

void* heapCalloc(void* opaque, std::size_t count, std::size_t size) {
    if (size != 0 && count > std::numeric_limits<std::size_t>::max() / size) {
        static_cast<Heap*>(opaque)->exhausted = true;
        return nullptr;
    }
    void* ptr = heapAllocate(opaque, count * size);
    if (ptr) {
        std::memset(ptr, 0, count * size);
    }
    return ptr;
}

void heapFree(void* opaque, void* ptr) {
    if (ptr) {
        static_cast<Heap*>(opaque)->used -= heapBlockSize(ptr);
        std::free(static_cast<unsigned char*>(ptr) - kBlockHeader);
    }
}

void* heapRealloc(void* opaque, void* ptr, std::size_t size) {
    if (!ptr) {
        return heapAllocate(opaque, size);
    }
    auto& heap = *static_cast<Heap*>(opaque);
    const std::size_t old = heapBlockSize(ptr);
    if ((size > old && size - old > heap.limit - std::min(heap.limit, heap.used)) ||
        size > std::numeric_limits<std::size_t>::max() - kBlockHeader) {
        heap.exhausted = true;
        return nullptr;
    }
    auto* block = static_cast<unsigned char*>(
        std::realloc(static_cast<unsigned char*>(ptr) - kBlockHeader, kBlockHeader + size));
    if (!block) {
        heap.exhausted = true; // the old block stays valid
        return nullptr;
    }
    std::memcpy(block, &size, sizeof size);
    heap.used = heap.used - old + size;
    return block + kBlockHeader;
}

constexpr JSMallocFunctions kHeapFunctions{&heapCalloc, &heapAllocate, &heapFree, &heapRealloc,
                                           &heapBlockSize};

} // namespace

Sandbox::Sandbox(std::string name, std::size_t memory, std::size_t stack, CancelToken& cancel,
                 const SandboxWords& words)
    : name_(std::move(name)), words_(words), cancel_(cancel) {
    const std::string failed = fmt::format("the {} engine could not start", words_.engine);
    heap_.limit = memory;
    rt_.reset(JS_NewRuntime2(&kHeapFunctions, &heap_));
    if (!rt_) {
        throw Error(ErrorCode::Internal, failed);
    }
    JS_SetMaxStackSize(rt_.get(), stack);
    JS_SetInterruptHandler(rt_.get(), &Sandbox::interrupt, this);
    JS_SetModuleLoaderFunc(rt_.get(), &Sandbox::normalizeModule, &Sandbox::loadModuleFunc, this);
    ctx_.reset(JS_NewContextRaw(rt_.get()));
    if (!ctx_) {
        throw Error(ErrorCode::Internal, failed);
    }
    JS_SetContextOpaque(ctx_.get(), this);
    // The language without anything that reads the clock or depends on the garbage collector
    // (Date, performance, WeakRef): the same program and input give the same output.
    if (JS_AddIntrinsicBaseObjects(ctx_.get()) < 0 || JS_AddIntrinsicEval(ctx_.get()) < 0 ||
        JS_AddIntrinsicRegExp(ctx_.get()) < 0 || JS_AddIntrinsicJSON(ctx_.get()) < 0 ||
        JS_AddIntrinsicProxy(ctx_.get()) < 0 || JS_AddIntrinsicMapSet(ctx_.get()) < 0 ||
        JS_AddIntrinsicTypedArrays(ctx_.get()) < 0 || JS_AddIntrinsicPromise(ctx_.get()) < 0) {
        throw Error(ErrorCode::Internal, failed);
    }
    const Value global(ctx(), JS_GetGlobalObject(ctx()));
    const Value math(ctx(), JS_GetPropertyStr(ctx(), global.get(), "Math"));
    JS_SetPropertyStr(ctx(), math.get(), "random",
                      JS_NewCFunction(ctx(), &Sandbox::noRandom, "random", 0));
}

Sandbox::~Sandbox() {
    if (ctx_) {
        for (const auto& [key, atom] : atoms_) {
            JS_FreeAtom(ctx(), atom);
        }
    }
}

void Sandbox::fail(ErrorCode code) {
    const Value exception(ctx(), JS_GetException(ctx()));
    if (cancel_.isCancelled()) {
        throw OperationCancelled();
    }
    if (heap_.exhausted) {
        throw Error(code, fmt::format("{}: the {} ran out of memory (limit {} MiB)", name_,
                                      words_.program, heap_.limit >> 20));
    }
    throw Error(code, describe(exception.get()));
}

Value Sandbox::evaluate(const std::string& source, const std::string& moduleName) {
    JS_UpdateStackTop(rt_.get());
    // JS_Eval reads up to the terminating NUL, which std::string keeps.
    Value compiled = check(JS_Eval(ctx(), source.c_str(), source.size(), moduleName.c_str(),
                                   JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY),
                           ErrorCode::Parse);
    auto* module = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled.get()));
    if (JS_ResolveModule(ctx(), compiled.get()) < 0) {
        fail(ErrorCode::Parse);
    }
    const Value result = check(JS_EvalFunction(ctx(), compiled.release()), ErrorCode::Parse);
    runJobs(ErrorCode::Parse);
    switch (JS_PromiseState(ctx(), result.get())) {
    case JS_PROMISE_REJECTED:
        JS_Throw(ctx(), JS_PromiseResult(ctx(), result.get()));
        fail(ErrorCode::Parse);
    case JS_PROMISE_PENDING:
        throw Error(ErrorCode::Parse,
                    fmt::format("{}: the module's top-level code did not finish ({} cannot wait "
                                "for anything)",
                                name_, words_.plural));
    default:
        break;
    }
    return check(JS_GetModuleNamespace(ctx(), module), ErrorCode::Parse);
}

std::optional<Json> Sandbox::toJson(const Value& value, ErrorCode code) {
    const Value text =
        check(JS_JSONStringify(ctx(), value.get(), JS_UNDEFINED, JS_UNDEFINED), code);
    if (JS_IsUndefined(text.get())) {
        return std::nullopt;
    }
    const auto s = toText(ctx(), text.get());
    if (!s) {
        fail(code);
    }
    return parseJson(*s, name_);
}

JSValue Sandbox::toValue(JSContext* ctx, const Json& json) {
    switch (json.type()) {
    case Json::value_t::null:
    case Json::value_t::discarded:
        return JS_NULL;
    case Json::value_t::boolean:
        return JS_NewBool(ctx, json.get<bool>());
    case Json::value_t::number_integer:
        return JS_NewInt64(ctx, json.get<std::int64_t>());
    case Json::value_t::number_unsigned:
        return JS_NewNumber(ctx, static_cast<double>(json.get<std::uint64_t>()));
    case Json::value_t::number_float:
        return JS_NewFloat64(ctx, json.get<double>());
    case Json::value_t::string: {
        const auto& s = json.get_ref<const std::string&>();
        return JS_NewStringLen(ctx, s.data(), s.size());
    }
    case Json::value_t::array: {
        const JSValue array = JS_NewArray(ctx);
        if (JS_IsException(array)) {
            return array;
        }
        std::uint32_t index = 0;
        for (const Json& item : json) {
            const JSValue value = toValue(ctx, item);
            if (JS_IsException(value) ||
                JS_DefinePropertyValueUint32(ctx, array, index++, value, JS_PROP_C_W_E) < 0) {
                JS_FreeValue(ctx, array);
                return JS_EXCEPTION;
            }
        }
        return array;
    }
    case Json::value_t::object:
    case Json::value_t::binary:
        break;
    }
    const JSValue object = JS_NewObject(ctx);
    if (JS_IsException(object)) {
        return object;
    }
    for (const auto& [key, item] : json.items()) {
        const JSValue value = toValue(ctx, item);
        if (JS_IsException(value) ||
            JS_DefinePropertyValueStr(ctx, object, key.c_str(), value, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, object);
            return JS_EXCEPTION;
        }
    }
    return object;
}

JSAtom Sandbox::atom(const char* key) {
    if (const auto it = atoms_.find(key); it != atoms_.end()) {
        return it->second;
    }
    const JSAtom atom = JS_NewAtom(ctx(), key);
    if (atom != JS_ATOM_NULL) {
        atoms_.emplace(key, atom);
    }
    return atom;
}

void Sandbox::runJobs(ErrorCode code) {
    JSContext* jobContext = nullptr;
    int status = 0;
    while ((status = JS_ExecutePendingJob(rt_.get(), &jobContext)) > 0) {
    }
    if (status < 0) {
        fail(code);
    }
}

JSModuleDef* Sandbox::compileModule(JSContext* ctx, const char* name, std::string_view source) {
    try {
        const std::string text(source); // JS_Eval reads up to a terminating NUL
        const JSValue compiled = JS_Eval(ctx, text.c_str(), text.size(), name,
                                         JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(compiled)) {
            return nullptr;
        }
        auto* module = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(compiled));
        JS_FreeValue(ctx, compiled);
        return module;
    } catch (const std::bad_alloc&) {
        JS_ThrowOutOfMemory(ctx);
        return nullptr;
    }
}

int Sandbox::interrupt(JSRuntime*, void* opaque) {
    auto* box = static_cast<Sandbox*>(opaque);
    if (box->cancel_.isCancelled()) {
        return 1;
    }
    if (box->deadline_ && std::chrono::steady_clock::now() > *box->deadline_) {
        box->timedOut_ = true;
        return 1;
    }
    return 0;
}

char* Sandbox::normalizeModule(JSContext* ctx, const char*, const char* name, void* opaque) {
    const auto* box = static_cast<const Sandbox*>(opaque);
    std::string refusal;
    try {
        if (box->importable(name, refusal)) {
            return js_strdup(ctx, name);
        }
    } catch (const std::bad_alloc&) {
        JS_ThrowOutOfMemory(ctx);
        return nullptr;
    }
    JS_ThrowReferenceError(ctx, "%s", refusal.c_str());
    return nullptr;
}

JSModuleDef* Sandbox::loadModuleFunc(JSContext*, const char* name, void* opaque) {
    return static_cast<Sandbox*>(opaque)->loadModule(name);
}

JSValue Sandbox::noRandom(JSContext* ctx, JSValueConst, int, JSValueConst*) {
    const std::string message(Sandbox::of(ctx).words().random);
    return JS_ThrowTypeError(ctx, "%s", message.c_str());
}

std::string Sandbox::errorProperty(JSValueConst error, const char* key) {
    const JSValue value = JS_GetPropertyStr(ctx(), error, key);
    if (JS_IsException(value)) {
        JS_FreeValue(ctx(), JS_GetException(ctx()));
        return {};
    }
    const Value owned(ctx(), value);
    if (JS_IsUndefined(value) || JS_IsNull(value)) {
        return {};
    }
    auto text = toText(ctx(), value);
    if (!text) {
        JS_FreeValue(ctx(), JS_GetException(ctx()));
        return {};
    }
    return std::move(*text);
}

std::string Sandbox::location(const std::string& stack) const {
    // QuickJS frames read "    at f (post.js:12:5)" or "    at post.js:12:5".
    const std::string key = name_ + ":";
    for (std::size_t pos = stack.find(key); pos != std::string::npos;
         pos = stack.find(key, pos + 1)) {
        if (pos > 0 && stack[pos - 1] != '(' && stack[pos - 1] != ' ') {
            continue;
        }
        std::size_t end = pos + key.size();
        auto digits = [&] {
            const std::size_t start = end;
            while (end < stack.size() && std::isdigit(static_cast<unsigned char>(stack[end]))) {
                ++end;
            }
            return stack.substr(start, end - start);
        };
        const std::string line = digits();
        if (line.empty()) {
            continue;
        }
        std::string column;
        if (end < stack.size() && stack[end] == ':') {
            ++end;
            column = digits();
        }
        return column.empty() ? fmt::format("{}:{}", name_, line)
                              : fmt::format("{}:{}:{}", name_, line, column);
    }
    return name_;
}

std::string Sandbox::describe(JSValueConst exception) {
    if (JS_IsError(exception)) {
        const std::string message = errorProperty(exception, "message");
        const Value tag(ctx(), JS_GetPropertyStr(ctx(), exception, kPostErrorTag));
        if (JS_IsException(tag.get())) {
            JS_FreeValue(ctx(), JS_GetException(ctx()));
        } else if (JS_ToBool(ctx(), tag.get()) > 0) {
            return fmt::format("{}: {}", name_, message);
        }
        const std::string type = errorProperty(exception, "name");
        return fmt::format("{}: {}: {}", location(errorProperty(exception, "stack")),
                           type.empty() ? "Error" : type, message);
    }
    auto text = toText(ctx(), exception);
    if (!text) {
        JS_FreeValue(ctx(), JS_GetException(ctx()));
    }
    return fmt::format("{}: uncaught {}", name_, text.value_or("exception"));
}

} // namespace ocam::post::detail
