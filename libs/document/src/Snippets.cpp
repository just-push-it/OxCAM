// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Snippets.hpp"

#include <ocam/foundation/DataDirectory.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/strategies/Common.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <filesystem>

namespace ocam::document {
namespace {

Error userError(const std::string& message) {
    return Error(ErrorCode::InvalidArgument, message);
}

bool identifierStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_';
}
bool identifierChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}
bool isIdentifier(std::string_view s) {
    return !s.empty() && identifierStart(s.front()) &&
           std::all_of(s.begin(), s.end(), identifierChar);
}

/// Each `{identifier}` of `text`: (position of '{', the identifier).
template <typename F> void forEachPlaceholder(std::string_view text, F&& f) {
    for (std::size_t at = text.find('{'); at != std::string_view::npos;
         at = text.find('{', at + 1)) {
        const std::size_t close = text.find('}', at + 1);
        if (close == std::string_view::npos) {
            return;
        }
        const std::string_view key = text.substr(at + 1, close - at - 1);
        if (isIdentifier(key)) {
            f(at, key);
        }
    }
}

/// Whether `at` in `text` is inside a comment of its line: after an unclosed '(' or a ';'.
bool inComment(std::string_view text, std::size_t at) {
    const std::size_t lineStart = text.rfind('\n', at == 0 ? 0 : at - 1);
    bool open = false;
    for (std::size_t k = lineStart == std::string_view::npos ? 0 : lineStart + 1; k < at; ++k) {
        if (text[k] == ';' && !open) {
            return true;
        }
        if (text[k] == '(') {
            open = true;
        } else if (text[k] == ')') {
            open = false;
        }
    }
    return open;
}

/// `text` without '\r', without trailing empty lines and trailing blanks of its lines.
std::string normalizedLines(std::string_view text) {
    std::string out;
    std::string line;
    std::vector<std::string> lines;
    for (const char c : text) {
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            lines.push_back(std::move(line));
            line.clear();
            continue;
        }
        line.push_back(c);
    }
    lines.push_back(std::move(line));
    for (std::string& l : lines) {
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t')) {
            l.pop_back();
        }
    }
    while (!lines.empty() && lines.back().empty()) {
        lines.pop_back();
    }
    for (std::size_t k = 0; k < lines.size(); ++k) {
        if (k > 0) {
            out.push_back('\n');
        }
        out += lines[k];
    }
    return out;
}

bool isNumber(std::string_view text) {
    if (text.empty()) {
        return false;
    }
    // As typed: digits, an optional sign and decimal point (no exponent: G-code has none).
    std::size_t k = 0;
    if (text[k] == '-' || text[k] == '+') {
        ++k;
    }
    bool digit = false;
    bool point = false;
    for (; k < text.size(); ++k) {
        if (std::isdigit(static_cast<unsigned char>(text[k])) != 0) {
            digit = true;
        } else if (text[k] == '.' && !point) {
            point = true;
        } else {
            return false;
        }
    }
    return digit;
}

std::string formatSeconds(double s) {
    std::string text = fmt::format("{:.3f}", s);
    while (!text.empty() && text.back() == '0') {
        text.pop_back();
    }
    if (!text.empty() && text.back() == '.') {
        text.pop_back();
    }
    return text;
}

std::string firstLine(std::string_view text) {
    const std::string lines = normalizedLines(text);
    const std::size_t end = lines.find('\n');
    std::string line = lines.substr(0, end);
    if (end != std::string::npos) {
        line += " ...";
    }
    return line;
}

std::string textField(const Json& params, const char* key) {
    if (!params.is_object() || !params.contains(key) || !params.at(key).is_string()) {
        return {};
    }
    return params.at(key).get<std::string>();
}

Snippet exampleFrom(std::string_view text, std::string_view id) {
    Snippet s = snippetFromJson(parseJson(text, id), id);
    s.id = std::string(id);
    return s;
}

} // namespace

std::string_view toString(InsertKind kind) noexcept {
    switch (kind) {
    case InsertKind::OptionalStop:
        return "optional_stop";
    case InsertKind::Stop:
        return "stop";
    case InsertKind::Dwell:
        return "dwell";
    case InsertKind::Comment:
        return "comment";
    case InsertKind::Raw:
        return "raw";
    case InsertKind::Snippet:
        return "snippet";
    }
    return "optional_stop";
}

std::optional<InsertKind> parseInsertKind(std::string_view text) noexcept {
    for (const InsertKind k : {InsertKind::OptionalStop, InsertKind::Stop, InsertKind::Dwell,
                               InsertKind::Comment, InsertKind::Raw, InsertKind::Snippet}) {
        if (toString(k) == text) {
            return k;
        }
    }
    return std::nullopt;
}

ResolvedInsert resolveInsert(const Project& project, const Operation& op) {
    const strategies::StrategyInfo* info = strategies::findStrategy(kNcInsertType);
    if (!info) {
        throw Error(ErrorCode::Internal, "no nc_insert strategy");
    }
    const strategies::ParamReader r(*info, op.parameters);
    ResolvedInsert out;
    const auto kind = parseInsertKind(r.choice("kind"));
    if (!kind) {
        throw userError("the insert's kind is unknown");
    }
    out.kind = *kind;
    switch (out.kind) {
    case InsertKind::OptionalStop:
    case InsertKind::Stop:
        out.message = normalizedLines(textField(op.parameters, "message"));
        if (out.message.find('\n') != std::string::npos) {
            throw userError("a stop's message is one line");
        }
        break;
    case InsertKind::Comment:
        out.message = normalizedLines(textField(op.parameters, "message"));
        if (out.message.empty()) {
            throw userError("the comment has no text: type it on the insert's page");
        }
        if (out.message.find('\n') != std::string::npos) {
            throw userError("a comment is one line: use raw G-code for more");
        }
        break;
    case InsertKind::Dwell:
        out.seconds = r.number("seconds");
        if (!(out.seconds > 0.0)) {
            throw userError("the dwell's time is 0: set its seconds on the insert's page");
        }
        break;
    case InsertKind::Raw:
        out.text = normalizedLines(textField(op.parameters, "text"));
        if (out.text.empty()) {
            throw userError("the raw G-code is empty: type it on the insert's page");
        }
        break;
    case InsertKind::Snippet: {
        const std::string id = textField(op.parameters, "snippet");
        if (id.empty()) {
            throw userError("choose a snippet for the insert");
        }
        const Snippet* snippet = project.findSnippet(id);
        if (!snippet) {
            throw userError(fmt::format("the project has no snippet '{}': choose one from the "
                                        "snippet library again",
                                        id));
        }
        const Json none = Json::object();
        const Json& values =
            op.parameters.contains("values") && op.parameters.at("values").is_object()
                ? op.parameters.at("values")
                : none;
        out.text = normalizedLines(fillSnippet(*snippet, values));
        if (out.text.empty()) {
            throw userError(fmt::format("the snippet '{}' writes nothing", snippet->name));
        }
        break;
    }
    }
    return out;
}

std::string insertSummary(const Project& project, const Operation& op) {
    const strategies::StrategyInfo* info = strategies::findStrategy(kNcInsertType);
    if (!info) {
        return {};
    }
    try {
        const strategies::ParamReader r(*info, op.parameters);
        const auto kind = parseInsertKind(r.choice("kind"));
        if (!kind) {
            return {};
        }
        const std::string message = firstLine(textField(op.parameters, "message"));
        switch (*kind) {
        case InsertKind::OptionalStop:
            return message.empty() ? std::string("M01") : fmt::format("M01: {}", message);
        case InsertKind::Stop:
            return message.empty() ? std::string("M00") : fmt::format("M00: {}", message);
        case InsertKind::Dwell:
            return fmt::format("Dwell {} s", formatSeconds(r.number("seconds")));
        case InsertKind::Comment:
            return fmt::format("({})", message);
        case InsertKind::Raw:
            return firstLine(textField(op.parameters, "text"));
        case InsertKind::Snippet: {
            const Snippet* s = project.findSnippet(textField(op.parameters, "snippet"));
            return s ? s->name : std::string("(no snippet)");
        }
        }
    } catch (const Error&) {
    }
    return {};
}

std::vector<std::string> placeholdersIn(std::string_view text) {
    std::vector<std::string> keys;
    forEachPlaceholder(text, [&](std::size_t, std::string_view key) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            keys.emplace_back(key);
        }
    });
    return keys;
}

std::string fillSnippet(const Snippet& snippet, const Json& values) {
    std::string out;
    std::size_t from = 0;
    const std::string_view text = snippet.text;
    forEachPlaceholder(text, [&](std::size_t at, std::string_view key) {
        const auto p = std::find_if(snippet.parameters.begin(), snippet.parameters.end(),
                                    [&](const SnippetParameter& q) { return q.key == key; });
        if (p == snippet.parameters.end() || at < from) {
            return; // not a parameter's: written as it is
        }
        std::string value = p->defaultValue;
        if (values.is_object() && values.contains(p->key)) {
            const Json& v = values.at(p->key);
            value = v.is_string() ? v.get<std::string>() : v.is_number() ? v.dump() : value;
        }
        const std::string label = p->label.empty() ? p->key : p->label;
        if (value.empty()) {
            throw userError(fmt::format("snippet '{}': '{}' has no value: set it on the insert's "
                                        "page",
                                        snippet.name, label));
        }
        // A value in a comment stays in it: no parenthesis to close it and put words outside,
        // no new line. Values outside comments are G-code, written as typed.
        if (inComment(text, at) && value.find_first_of("()\n\r") != std::string::npos) {
            throw userError(fmt::format("snippet '{}': '{}' is in a comment: it cannot have "
                                        "parentheses or line breaks",
                                        snippet.name, label));
        }
        if (p->number && !isNumber(value)) {
            throw userError(fmt::format("snippet '{}': '{}' is a number, not '{}'", snippet.name,
                                        label, value));
        }
        out.append(text.substr(from, at - from));
        out += value;
        from = at + key.size() + 2;
    });
    out.append(text.substr(std::min(from, text.size())));
    return out;
}

std::string snippetProblem(const Snippet& snippet) {
    if (snippet.id.empty() || !std::all_of(snippet.id.begin(), snippet.id.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        })) {
        return fmt::format("a snippet's id is lower-case letters, digits, '-' and '_', not '{}'",
                           snippet.id);
    }
    if (snippet.name.empty()) {
        return fmt::format("snippet '{}' has no name", snippet.id);
    }
    for (std::size_t k = 0; k < snippet.parameters.size(); ++k) {
        const SnippetParameter& p = snippet.parameters[k];
        if (!isIdentifier(p.key)) {
            return fmt::format("snippet '{}': a parameter's key is letters, digits and '_', not "
                               "starting with a digit, not '{}'",
                               snippet.name, p.key);
        }
        for (std::size_t j = 0; j < k; ++j) {
            if (snippet.parameters[j].key == p.key) {
                return fmt::format("snippet '{}' has two parameters '{}'", snippet.name, p.key);
            }
        }
        if (p.number && !p.defaultValue.empty() && !isNumber(p.defaultValue)) {
            return fmt::format("snippet '{}': the default of '{}' is not a number", snippet.name,
                               p.key);
        }
    }
    return {};
}

Json toJson(const Snippet& snippet) {
    Json params = Json::array();
    for (const SnippetParameter& p : snippet.parameters) {
        params.push_back({{"key", p.key},
                          {"label", p.label},
                          {"type", p.number ? "number" : "text"},
                          {"default", p.defaultValue}});
    }
    Json j = {{"id", snippet.id}, {"name", snippet.name}, {"text", snippet.text}};
    if (!snippet.description.empty()) {
        j["description"] = snippet.description;
    }
    if (!snippet.parameters.empty()) {
        j["parameters"] = std::move(params);
    }
    if (snippet.machineSpecific) {
        j["machine_specific"] = true;
    }
    if (!snippet.modified.empty()) {
        j["modified"] = snippet.modified;
    }
    return j;
}

Json snippetFileJson(const Snippet& snippet) {
    Json j = {{"format", "oxcam-snippet"}, {"version", kSnippetFileVersion}};
    const Json fields = toJson(snippet); // kept alive: items() only refers to it
    for (const auto& [key, value] : fields.items()) {
        if (key != "id") { // the file name is the id
            j[key] = value;
        }
    }
    return j;
}

Snippet snippetFromJson(const Json& j, std::string_view source) {
    const auto bad = [&](const std::string& what) {
        return Error(ErrorCode::Parse, fmt::format("{}: {}", source, what));
    };
    if (!j.is_object()) {
        throw bad("a snippet is an object");
    }
    if (j.contains("format") && j.at("format") != "oxcam-snippet") {
        throw bad("not an oxcam-snippet file");
    }
    if (j.contains("version") && (!j.at("version").is_number_integer() ||
                                  j.at("version").get<int>() > kSnippetFileVersion)) {
        throw bad("a snippet file of a newer OxCAM");
    }
    static const std::vector<std::string> known{
        "format",     "version",          "id",      "name", "text", "description",
        "parameters", "machine_specific", "modified"};
    for (const auto& [key, value] : j.items()) {
        if (std::find(known.begin(), known.end(), key) == known.end()) {
            throw bad(fmt::format("a snippet has no field '{}'", key));
        }
    }
    const auto text = [&](const Json& o, const char* key) {
        if (!o.contains(key)) {
            return std::string();
        }
        if (!o.at(key).is_string()) {
            throw bad(fmt::format("'{}' is text", key));
        }
        return o.at(key).get<std::string>();
    };
    Snippet s;
    s.id = text(j, "id");
    s.name = text(j, "name");
    s.text = text(j, "text");
    s.description = text(j, "description");
    s.modified = text(j, "modified");
    if (j.contains("machine_specific")) {
        if (!j.at("machine_specific").is_boolean()) {
            throw bad("'machine_specific' is true or false");
        }
        s.machineSpecific = j.at("machine_specific").get<bool>();
    }
    if (j.contains("parameters")) {
        if (!j.at("parameters").is_array()) {
            throw bad("'parameters' is a list");
        }
        for (const Json& p : j.at("parameters")) {
            if (!p.is_object()) {
                throw bad("a parameter is an object");
            }
            SnippetParameter q;
            q.key = text(p, "key");
            q.label = text(p, "label");
            const std::string type = p.contains("type") ? text(p, "type") : "text";
            if (type != "text" && type != "number") {
                throw bad(
                    fmt::format("a parameter's type is \"text\" or \"number\", not '{}'", type));
            }
            q.number = type == "number";
            if (p.contains("default") && p.at("default").is_number()) {
                q.defaultValue = p.at("default").dump();
            } else {
                q.defaultValue = text(p, "default");
            }
            s.parameters.push_back(std::move(q));
        }
    }
    return s;
}

std::vector<Snippet> loadSnippetFolder(const std::filesystem::path& folder,
                                       std::vector<std::string>* problems) {
    std::vector<Snippet> out;
    const auto say = [&](const std::string& what) {
        if (problems) {
            problems->push_back(what);
        }
    };
    const auto pathText = [](const std::filesystem::path& p) {
        const std::u8string text = p.u8string();
        return std::string(text.begin(), text.end());
    };
    std::error_code ec;
    std::filesystem::directory_iterator it(folder, ec);
    if (ec) {
        say(fmt::format("{}: {}", pathText(folder), ec.message()));
        return out;
    }
    for (; it != std::filesystem::directory_iterator(); it.increment(ec)) {
        if (ec) {
            break;
        }
        const std::filesystem::directory_entry& item = *it;
        std::error_code statusError;
        if (!item.is_regular_file(statusError) || item.path().extension() != ".json") {
            if (statusError && item.path().extension() == ".json") {
                say(fmt::format("{}: {}", pathText(item.path().filename()), statusError.message()));
            }
            continue;
        }
        const std::u8string stem = item.path().stem().u8string();
        const std::string id(stem.begin(), stem.end());
        const std::u8string fileName = item.path().filename().u8string();
        const std::string name(fileName.begin(), fileName.end());
        try {
            Snippet s = snippetFromJson(parseJson(readFileBytes(item.path()), name), name);
            s.id = id;
            if (const std::string problem = snippetProblem(s); !problem.empty()) {
                throw Error(ErrorCode::Parse, fmt::format("{}: {}", name, problem));
            }
            out.push_back(std::move(s));
        } catch (const Error& e) {
            say(e.what());
        }
    }
    if (ec) {
        say(fmt::format("{}: {}", pathText(folder), ec.message()));
    }
    std::sort(out.begin(), out.end(), [](const Snippet& a, const Snippet& b) {
        return a.name != b.name ? a.name < b.name : a.id < b.id;
    });
    return out;
}

void saveSnippetFile(const std::filesystem::path& folder, const Snippet& snippet) {
    if (const std::string problem = snippetProblem(snippet); !problem.empty()) {
        throw userError(problem);
    }
    std::filesystem::path file = folder;
    file /= std::filesystem::path(std::u8string(snippet.id.begin(), snippet.id.end()) + u8".json");
    writeFileAtomic(file, dumpJson(snippetFileJson(snippet)));
}

void removeSnippetFile(const std::filesystem::path& folder, std::string_view id) {
    std::filesystem::path file = folder;
    file /= std::filesystem::path(std::u8string(id.begin(), id.end()) + u8".json");
    std::error_code ec;
    std::filesystem::remove(file, ec); // a file that is not there: false, and no error
    if (ec) {
        const std::u8string text = file.u8string();
        throw Error(ErrorCode::Io,
                    fmt::format("cannot delete {}: {}", std::string(text.begin(), text.end()),
                                ec.message()));
    }
}

std::vector<Snippet> exampleSnippets() {
    // The *.json files of <data>/snippets (#261), by id: their file names.
    const std::filesystem::path folder = dataPath("snippets");
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it->path().extension() != ".json") {
            continue;
        }
        std::error_code entry;
        const bool regular = it->is_regular_file(entry);
        if (entry) {
            const std::u8string text = it->path().u8string();
            throw Error(ErrorCode::Io,
                        fmt::format("cannot read the example snippet {}: {}",
                                    std::string(text.begin(), text.end()), entry.message()));
        }
        if (regular) {
            files.push_back(it->path());
        }
    }
    if (ec) {
        const std::u8string text = folder.u8string();
        throw Error(ErrorCode::Io,
                    fmt::format("cannot read the example snippets in {}: {}",
                                std::string(text.begin(), text.end()), ec.message()));
    }
    std::sort(files.begin(), files.end());
    std::vector<Snippet> out;
    for (const std::filesystem::path& file : files) {
        const std::u8string stem = file.stem().u8string();
        Snippet example = exampleFrom(readFileBytes(file), std::string(stem.begin(), stem.end()));
        // One that could not be saved to a library is a broken data folder, not a lost example.
        if (const std::string problem = snippetProblem(example); !problem.empty()) {
            const std::u8string text = file.u8string();
            throw Error(ErrorCode::Io, fmt::format("the example snippet {} is not valid: {}",
                                                   std::string(text.begin(), text.end()), problem));
        }
        out.push_back(std::move(example));
    }
    return out;
}

std::string snippetIdFor(std::string_view name, const std::vector<Snippet>& taken) {
    std::string base;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) != 0 && u < 128) {
            base.push_back(static_cast<char>(std::tolower(u)));
        } else if (!base.empty() && base.back() != '-') {
            base.push_back('-');
        }
    }
    while (!base.empty() && base.back() == '-') {
        base.pop_back();
    }
    if (base.empty()) {
        base = "snippet";
    }
    const auto used = [&](const std::string& id) {
        return std::any_of(taken.begin(), taken.end(),
                           [&](const Snippet& s) { return s.id == id; });
    };
    std::string id = base;
    for (int n = 2; used(id); ++n) {
        id = fmt::format("{}-{}", base, n);
    }
    return id;
}

bool libraryIsNewer(const Snippet& library, const Snippet& inProject) {
    Snippet a = library;
    Snippet b = inProject;
    a.modified.clear();
    b.modified.clear();
    // Saved in the same second as the project's copy but different: the library's is the later
    // one, as the project's copy only changes by copying the library's.
    return library.modified >= inProject.modified && !(a == b);
}

} // namespace ocam::document
