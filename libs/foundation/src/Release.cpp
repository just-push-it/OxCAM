// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/foundation/Release.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>

namespace ocam {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

std::string_view withoutV(std::string_view s) {
    if (!s.empty() && (s.front() == 'v' || s.front() == 'V')) {
        s.remove_prefix(1);
    }
    return s;
}

} // namespace

std::optional<ReleaseVersion> ReleaseVersion::parse(std::string_view text) {
    text = withoutV(trim(text));
    ReleaseVersion v;
    if (const auto dash = text.find('-'); dash != std::string_view::npos) {
        v.preRelease = std::string(text.substr(dash + 1));
        if (v.preRelease.empty()) {
            return std::nullopt;
        }
        text = text.substr(0, dash);
    }
    while (true) {
        const auto dot = text.find('.');
        const std::string_view part = text.substr(0, dot);
        int n = 0;
        const auto [end, ec] = std::from_chars(part.data(), part.data() + part.size(), n);
        if (part.empty() || ec != std::errc{} || end != part.data() + part.size() || n < 0) {
            return std::nullopt;
        }
        v.numbers.push_back(n);
        if (dot == std::string_view::npos) {
            break;
        }
        text.remove_prefix(dot + 1);
    }
    return v;
}

int ReleaseVersion::compare(const ReleaseVersion& other) const {
    const std::size_t n = std::max(numbers.size(), other.numbers.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int a = i < numbers.size() ? numbers[i] : 0;
        const int b = i < other.numbers.size() ? other.numbers[i] : 0;
        if (a != b) {
            return a < b ? -1 : 1;
        }
    }
    // The same numbers: a pre-release comes before the release.
    if (preRelease.empty() != other.preRelease.empty()) {
        return preRelease.empty() ? 1 : -1;
    }
    const int c = preRelease.compare(other.preRelease);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

bool isNewerRelease(std::string_view candidate, std::string_view current) {
    const auto a = ReleaseVersion::parse(candidate);
    const auto b = ReleaseVersion::parse(current);
    return a && b && a->compare(*b) > 0;
}

std::optional<PublishedRelease> parseGitHubRelease(std::string_view json) {
    const nlohmann::json doc = nlohmann::json::parse(json, nullptr, /*allow_exceptions=*/false);
    if (!doc.is_object()) {
        return std::nullopt;
    }
    const auto tag = doc.find("tag_name");
    const auto url = doc.find("html_url");
    if (tag == doc.end() || !tag->is_string() || url == doc.end() || !url->is_string()) {
        return std::nullopt;
    }
    const auto& tagText = tag->get_ref<const std::string&>();
    // The page opens in the browser: only a web page will do.
    if (!ReleaseVersion::parse(tagText) ||
        !url->get_ref<const std::string&>().starts_with("https://")) {
        return std::nullopt;
    }
    PublishedRelease release{
        std::string(withoutV(trim(tagText))), url->get_ref<const std::string&>(), {}};
    if (const auto assets = doc.find("assets"); assets != doc.end() && assets->is_array()) {
        for (const auto& asset : *assets) {
            if (!asset.is_object()) {
                continue;
            }
            const auto name = asset.find("name");
            const auto link = asset.find("browser_download_url");
            if (name != asset.end() && name->is_string() && link != asset.end() &&
                link->is_string() && link->get_ref<const std::string&>().starts_with("https://")) {
                release.files.push_back({name->get<std::string>(), link->get<std::string>()});
            }
        }
    }
    return release;
}

std::string changelogSection(std::string_view changelog, std::string_view version) {
    const std::string_view wanted = withoutV(trim(version));
    std::string out;
    bool inside = false;
    while (!changelog.empty()) {
        const auto eol = changelog.find('\n');
        std::string_view line = changelog.substr(0, eol);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        changelog.remove_prefix(eol == std::string_view::npos ? changelog.size() : eol + 1);
        if (line.starts_with("## ")) {
            if (inside) {
                break;
            }
            const std::string_view title = trim(line.substr(3));
            const std::string_view first = title.substr(0, title.find(' '));
            inside = withoutV(first) == wanted;
            continue;
        }
        if (inside) {
            out.append(line);
            out.push_back('\n');
        }
    }
    // Without the blank lines around it.
    const auto begin = out.find_first_not_of('\n');
    if (begin == std::string::npos) {
        return {};
    }
    const auto end = out.find_last_not_of('\n');
    return out.substr(begin, end - begin + 1);
}

} // namespace ocam
