// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Setup sheet generators (DL-0124): the posts' sandbox with oxcam:sheet as the only module.

#include "ocam/post/SheetGenerator.hpp"

#include "OutputLibrary.hpp"
#include "Sandbox.hpp"
#include "ScriptFolder.hpp"

#include <ocam/foundation/DataDirectory.hpp>
#include <ocam/foundation/Error.hpp>

#include <fmt/format.h>
#include <quickjs.h>

#include <algorithm>
#include <cstdint>
#include <new>
#include <utility>

namespace ocam::embedded {
extern const std::string_view sheetManifestSchemaV1;
} // namespace ocam::embedded

namespace ocam::post {
namespace {

using detail::Value;

constexpr std::string_view kSheetModule = "oxcam:sheet";

constexpr detail::SandboxWords kSheetWords{
    "setup sheet generator", "setup sheet generators", "setup sheet",
    "Math.random is not available in setup sheet generators: the same project must give the "
    "same sheet"};

/// The sandbox of one load or run of a generator: oxcam:sheet, and what its functions collect.
/// What a JSON value keeps in native memory, at least: each value, each object entry's key and
/// node, each string's characters. An estimate for the memory budget, not an exact count.
std::size_t retainedBytes(const Json& j) {
    constexpr std::size_t kNode = 64; // a map node's own pointers and colour, rounded up
    std::size_t bytes = sizeof(Json);
    if (j.is_string()) {
        bytes += j.get_ref<const std::string&>().capacity();
    } else if (j.is_object()) {
        for (const auto& [key, value] : j.items()) {
            bytes += kNode + sizeof(std::string) + key.size() + retainedBytes(value);
        }
    } else if (j.is_array()) {
        for (const Json& value : j) {
            bytes += retainedBytes(value);
        }
    }
    return bytes;
}

class SheetSandbox final : public detail::Sandbox {
public:
    SheetSandbox(std::string name, const EngineLimits& limits, CancelToken& cancel,
                 const PictureCheck* check = nullptr)
        : detail::Sandbox(std::move(name), limits.memory, limits.stack, cancel, kSheetWords),
          check_(check), budget_(limits.memory) {}

    static SheetSandbox& of(JSContext* ctx) {
        return static_cast<SheetSandbox&>(detail::Sandbox::of(ctx));
    }

    std::vector<Json> pictures;
    std::vector<std::string> warnings;
    const PictureCheck* check_ = nullptr;

    /// Counts `bytes` kept outside the JavaScript heap (warnings, picture requests: each entry's
    /// own storage too) against the run's memory limit; false, keeping nothing, when they would
    /// go over it.
    bool keep(std::size_t bytes) {
        if (bytes > budget_ - kept_) {
            return false;
        }
        kept_ += bytes;
        return true;
    }

private:
    std::size_t budget_;
    std::size_t kept_ = 0;

protected:
    bool importable(std::string_view name, std::string& refusal) const override {
        if (name == kSheetModule) {
            return true;
        }
        refusal = fmt::format("setup sheet generators can import only oxcam:sheet, not '{}'", name);
        return false;
    }

    JSModuleDef* loadModule(std::string_view name) override;
};

/// Runs `f`, turning C++ exceptions into JavaScript ones (nothing may unwind through QuickJS).
template <typename F> JSValue guarded(JSContext* ctx, F&& f) {
    try {
        return f();
    } catch (const std::bad_alloc&) {
        return JS_ThrowOutOfMemory(ctx);
    } catch (const std::exception& e) {
        return JS_ThrowInternalError(ctx, "%s", e.what());
    }
}

JSValue jsPicture(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    return guarded(ctx, [&]() -> JSValue {
        if (argc < 1 || !JS_IsObject(argv[0]) || JS_IsArray(argv[0]) ||
            JS_IsFunction(ctx, argv[0])) {
            return JS_ThrowTypeError(ctx, "picture: expected a request such as { setup: "
                                          "sheet.setups[0].id, view: \"iso\" }");
        }
        SheetSandbox& box = SheetSandbox::of(ctx);
        const Value text(ctx, JS_JSONStringify(ctx, argv[0], JS_UNDEFINED, JS_UNDEFINED));
        if (JS_IsException(text.get())) {
            return JS_EXCEPTION;
        }
        const auto json = detail::toText(ctx, text.get());
        if (!json) {
            return JS_EXCEPTION;
        }
        const Json request = parseJson(*json, box.name());
        auto it = std::ranges::find(box.pictures, request);
        if (it == box.pictures.end()) {
            if (box.check_ && *box.check_) {
                try {
                    (*box.check_)(request);
                } catch (const Error& e) {
                    return JS_ThrowTypeError(ctx, "picture: %s", e.what());
                }
            }
            if (!box.keep(retainedBytes(request))) {
                return JS_ThrowRangeError(ctx, "picture: out of memory");
            }
            box.pictures.push_back(request);
            it = box.pictures.end() - 1;
        }
        const std::string url =
            fmt::format("{}{}", kPictureScheme, std::distance(box.pictures.begin(), it));
        return JS_NewStringLen(ctx, url.data(), url.size());
    });
}

JSValue jsEscape(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    return guarded(ctx, [&]() -> JSValue {
        if (argc < 1 || !JS_IsString(argv[0])) {
            return JS_ThrowTypeError(ctx, "escape: expected text");
        }
        const auto text = detail::toText(ctx, argv[0]);
        if (!text) {
            return JS_EXCEPTION;
        }
        std::string out;
        out.reserve(text->size());
        for (const char c : *text) {
            switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            case '\'':
                out += "&#39;";
                break;
            default:
                out += c;
            }
        }
        return JS_NewStringLen(ctx, out.data(), out.size());
    });
}

JSValue jsWarning(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    return guarded(ctx, [&]() -> JSValue {
        const auto text = argc > 0 ? detail::toText(ctx, argv[0]) : std::optional<std::string>("");
        if (!text) {
            return JS_EXCEPTION;
        }
        SheetSandbox& box = SheetSandbox::of(ctx);
        if (!box.keep(sizeof(std::string) + text->capacity())) {
            return JS_ThrowRangeError(ctx, "warning: out of memory");
        }
        box.warnings.push_back(*text);
        return JS_UNDEFINED;
    });
}

JSValue jsError(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    return guarded(ctx, [&]() -> JSValue {
        const auto message = argc > 0 ? detail::toText(ctx, argv[0])
                                      : std::optional<std::string>("the generator stopped");
        if (!message) {
            return JS_EXCEPTION;
        }
        const JSValue error = JS_NewError(ctx);
        if (JS_IsException(error)) {
            return error;
        }
        JS_SetPropertyStr(ctx, error, "message",
                          JS_NewStringLen(ctx, message->data(), message->size()));
        JS_SetPropertyStr(ctx, error, detail::kPostErrorTag, JS_TRUE);
        return JS_Throw(ctx, error);
    });
}

struct Function {
    const char* name;
    JSCFunction* function;
    int length;
};

constexpr Function kFunctions[] = {{"picture", &jsPicture, 1},
                                   {"escape", &jsEscape, 1},
                                   {"warning", &jsWarning, 1},
                                   {"error", &jsError, 1}};

int initSheetModule(JSContext* ctx, JSModuleDef* module) {
    for (const Function& f : kFunctions) {
        if (JS_SetModuleExport(ctx, module, f.name,
                               JS_NewCFunction(ctx, f.function, f.name, f.length)) < 0) {
            return -1;
        }
    }
    return 0;
}

JSModuleDef* SheetSandbox::loadModule(std::string_view name) {
    if (name == kSheetModule) {
        JSModuleDef* module = JS_NewCModule(ctx(), "oxcam:sheet", &initSheetModule);
        if (!module) {
            return nullptr;
        }
        for (const Function& f : kFunctions) {
            if (JS_AddModuleExport(ctx(), module, f.name) < 0) {
                return nullptr;
            }
        }
        return module;
    }
    const std::string text(name);
    JS_ThrowReferenceError(ctx(), "there is no module '%s'", text.c_str());
    return nullptr;
}

const SchemaValidator& manifestSchema() {
    static const SchemaValidator schema(
        parseJson(embedded::sheetManifestSchemaV1, "sheet-manifest.v1.schema.json"));
    return schema;
}

/// A JavaScript copy of `json` frozen to the bottom (JS_EXCEPTION on failure): `freeze` is
/// Object.freeze.
JSValue frozenValue(JSContext* ctx, const Json& json, JSValueConst freeze) {
    if (!json.is_object() && !json.is_array()) {
        return detail::Sandbox::toValue(ctx, json);
    }
    const JSValue container = json.is_array() ? JS_NewArray(ctx) : JS_NewObject(ctx);
    if (JS_IsException(container)) {
        return container;
    }
    std::uint32_t index = 0;
    for (const auto& [key, item] : json.items()) {
        const JSValue value = frozenValue(ctx, item, freeze);
        const int defined =
            JS_IsException(value) ? -1
            : json.is_array()
                ? JS_DefinePropertyValueUint32(ctx, container, index++, value, JS_PROP_C_W_E)
                : JS_DefinePropertyValueStr(ctx, container, key.c_str(), value, JS_PROP_C_W_E);
        if (defined < 0) {
            JS_FreeValue(ctx, container);
            return JS_EXCEPTION;
        }
    }
    JSValue args[] = {container};
    const JSValue frozen = JS_Call(ctx, freeze, JS_UNDEFINED, 1, args);
    if (JS_IsException(frozen)) {
        JS_FreeValue(ctx, container);
        return JS_EXCEPTION;
    }
    JS_FreeValue(ctx, frozen); // freeze returns its argument
    return container;
}

} // namespace

SheetGenerator SheetGenerator::load(std::string source, std::string name, CancelToken& cancel,
                                    const EngineLimits& limits) {
    SheetGenerator generator;
    generator.source_ = std::move(source);
    generator.name_ = std::move(name);
    generator.limits_ = limits;

    SheetSandbox box(generator.name_, limits, cancel);
    if (limits.loadTime.count() > 0) {
        box.setDeadline(limits.loadTime);
    }
    try {
        const Value exports = box.evaluate(generator.source_);
        const Value manifest = box.property(exports, "manifest", ErrorCode::Parse);
        if (JS_IsUndefined(manifest.get())) {
            throw Error(ErrorCode::Parse, fmt::format("{}: the setup sheet generator does not "
                                                      "export 'manifest'",
                                                      generator.name_));
        }
        const Json j = box.toJson(manifest, ErrorCode::Parse).value_or(Json());
        manifestSchema().validate(j, generator.name_);
        SheetManifest& m = generator.manifest_;
        m.id = j.at("id").get<std::string>();
        m.name = j.at("name").get<std::string>();
        m.version = j.at("version").get<std::string>();
        m.description = j.value("description", std::string());
        // Compared before it is narrowed to an int, which could wrap a large one round.
        const auto engine = j.at("engine").get<std::int64_t>();
        if (engine > kSheetEngineVersion) {
            throw Error(ErrorCode::Unsupported,
                        fmt::format("{}: the generator needs setup sheet engine version {}; this "
                                    "OxCAM has version {}",
                                    generator.name_, engine, kSheetEngineVersion));
        }
        m.engine = static_cast<int>(engine);
        if (const auto page = j.find("page"); page != j.end()) {
            m.pageSize = page->value("size", std::string());
            m.landscape = page->value("orientation", std::string("portrait")) == "landscape";
            m.margin = page->value("margin", m.margin);
        }
        const Value function = box.property(exports, "default", ErrorCode::Parse);
        if (!JS_IsFunction(box.ctx(), function.get())) {
            throw Error(ErrorCode::Parse,
                        fmt::format("{}: the generator's default export must be a function that "
                                    "returns the sheet's HTML",
                                    generator.name_));
        }
    } catch (const Error&) {
        if (box.timedOut()) {
            throw Error(ErrorCode::InvalidArgument,
                        fmt::format("{}: the generator's top level ran longer than {} ms when it "
                                    "loaded, and was stopped: it should only declare the manifest "
                                    "and the generator's function",
                                    generator.name_, limits.loadTime.count()));
        }
        throw;
    }
    return generator;
}

SheetResult SheetGenerator::run(const Json& data, CancelToken& cancel,
                                const PictureCheck& check) const {
    constexpr ErrorCode kFailed = ErrorCode::InvalidArgument;
    SheetSandbox box(name_, limits_, cancel, &check);
    const Value exports = box.evaluate(source_);
    const Value function = box.property(exports, "default", kFailed);
    if (!JS_IsFunction(box.ctx(), function.get())) {
        throw Error(kFailed,
                    fmt::format("{}: the generator's default export must be a function", name_));
    }
    const Value global(box.ctx(), JS_GetGlobalObject(box.ctx()));
    const Value object = box.property(global, "Object", kFailed);
    const Value freeze = box.property(object, "freeze", kFailed);
    const Value sheet = box.check(frozenValue(box.ctx(), data, freeze.get()), kFailed);
    JSValue args[] = {sheet.get()};
    const Value result =
        box.check(JS_Call(box.ctx(), function.get(), JS_UNDEFINED, 1, args), kFailed);
    if (JS_IsPromise(result.get())) {
        throw Error(kFailed, fmt::format("{}: the generator is async; it must return the sheet's "
                                         "HTML, not a promise",
                                         name_));
    }
    if (!JS_IsString(result.get())) {
        throw Error(kFailed,
                    fmt::format("{}: the generator must return the sheet's HTML as text", name_));
    }
    auto html = detail::toText(box.ctx(), result.get());
    if (!html) {
        box.fail(kFailed);
    }
    return SheetResult{std::move(*html), std::move(box.pictures), std::move(box.warnings)};
}

namespace {

const std::string& idOf(const SheetFile& f) {
    return f.generator.manifest().id;
}

} // namespace

std::vector<SheetFile> loadSheetFolder(const std::filesystem::path& folder,
                                       std::vector<std::string>* problems, CancelToken* cancel) {
    return detail::loadScriptFolder<SheetFile>(
        folder, problems, "setup sheet",
        [cancel](std::string source, std::string name) {
            CancelToken own;
            SheetGenerator generator =
                SheetGenerator::load(source, std::move(name), cancel ? *cancel : own);
            return SheetFile{std::move(generator), std::move(source), {}};
        },
        idOf);
}

namespace {

/// The built-in generators: the files of <data>/setup-sheets, by id. Loaded once; a missing
/// folder or a generator that does not load is an error each time it is asked for.
const std::vector<SheetGenerator>& builtinGenerators() {
    static const std::vector<SheetGenerator> generators = [] {
        const std::filesystem::path folder = dataPath("setup-sheets");
        std::vector<SheetGenerator> loaded;
        for (SheetFile& file : loadSheetFolder(folder)) {
            loaded.push_back(std::move(file.generator));
        }
        if (loaded.empty()) {
            throw Error(ErrorCode::Io, fmt::format("there are no setup sheet generators in {}",
                                                   detail::pathText(folder)));
        }
        return loaded;
    }();
    return generators;
}

} // namespace

void dropBuiltinSheetIds(std::vector<SheetFile>& generators, std::vector<std::string>* problems) {
    detail::dropReservedIds(generators, builtinSheetGeneratorIds(), problems,
                            "setup sheet generator", idOf);
}

const SheetGenerator& builtinSheetGenerator(std::string_view id) {
    for (const SheetGenerator& generator : builtinGenerators()) {
        if (generator.manifest().id == id) {
            return generator;
        }
    }
    throw Error(ErrorCode::InvalidArgument,
                fmt::format("there is no built-in setup sheet generator '{}'", id));
}

std::vector<std::string> builtinSheetGeneratorIds() {
    std::vector<std::string> ids;
    for (const SheetGenerator& generator : builtinGenerators()) {
        ids.push_back(generator.manifest().id);
    }
    return ids;
}

} // namespace ocam::post
