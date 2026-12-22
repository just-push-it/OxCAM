// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Releases: comparing version numbers, reading GitHub's answer about the newest release, and
// the part of CHANGELOG.md that describes one version. The GUI's update check and start hub
// use these; they hold no Qt and do no networking.

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ocam {

/// A release's version: "0.3.0", "v1.2", "1.0.0-rc1". A pre-release ("-rc1") comes before
/// the release of the same numbers.
struct ReleaseVersion {
    std::vector<int> numbers;
    std::string preRelease;

    /// Parses an optional leading "v", dot-separated numbers and an optional "-suffix".
    static std::optional<ReleaseVersion> parse(std::string_view text);

    /// Negative, zero or positive as this version is older, the same or newer than other.
    /// Missing numbers count as 0 ("1.2" is "1.2.0").
    [[nodiscard]] int compare(const ReleaseVersion& other) const;
};

/// Whether candidate is a newer version than current. False when either does not parse.
[[nodiscard]] bool isNewerRelease(std::string_view candidate, std::string_view current);

/// A release published on GitHub.
struct PublishedRelease {
    /// The tag without a leading "v" ("0.3.0").
    std::string version;
    /// The release's web page.
    std::string url;
    /// Its downloads.
    struct File {
        std::string name;
        std::string url;
    };
    std::vector<File> files;
};

/// Reads GitHub's answer to GET /repos/{owner}/{repo}/releases/latest (its "tag_name",
/// "html_url" and "assets"). nullopt when the answer is not that, the tag is not a version or the
/// page is not an https:// address; downloads without one are left out.
[[nodiscard]] std::optional<PublishedRelease> parseGitHubRelease(std::string_view json);

/// The text of a Markdown changelog under the "## <version>" heading, up to the next "## "
/// heading, without the heading itself. A heading matches when its first word is the version,
/// with or without a "v" ("## 0.3.0", "## v0.3.0 (2027-01-15)"). Empty when there is none.
[[nodiscard]] std::string changelogSection(std::string_view changelog, std::string_view version);

} // namespace ocam
