// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/Release.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace ocam;

TEST_CASE("release versions parse with or without v and a pre-release", "[release]") {
    const auto v = ReleaseVersion::parse("v1.2.3");
    REQUIRE(v);
    CHECK(v->numbers == std::vector<int>{1, 2, 3});
    CHECK(v->preRelease.empty());
    const auto rc = ReleaseVersion::parse("0.3.0-rc1");
    REQUIRE(rc);
    CHECK(rc->numbers == std::vector<int>{0, 3, 0});
    CHECK(rc->preRelease == "rc1");
    CHECK_FALSE(ReleaseVersion::parse(""));
    CHECK_FALSE(ReleaseVersion::parse("v"));
    CHECK_FALSE(ReleaseVersion::parse("1..2"));
    CHECK_FALSE(ReleaseVersion::parse("1.2."));
    CHECK_FALSE(ReleaseVersion::parse("1.x"));
    CHECK_FALSE(ReleaseVersion::parse("1.2-"));
    CHECK_FALSE(ReleaseVersion::parse("nightly"));
}

TEST_CASE("release versions compare number by number", "[release]") {
    CHECK(isNewerRelease("0.3.0", "0.2.0"));
    CHECK(isNewerRelease("v0.10.0", "0.9.9"));
    CHECK(isNewerRelease("1.0", "0.99.99"));
    CHECK_FALSE(isNewerRelease("0.2.0", "0.2.0"));
    CHECK_FALSE(isNewerRelease("v0.2", "0.2.0"));
    CHECK_FALSE(isNewerRelease("0.1.9", "0.2.0"));
    // A pre-release comes before its release, after the one before.
    CHECK(isNewerRelease("0.3.0", "0.3.0-rc1"));
    CHECK_FALSE(isNewerRelease("0.3.0-rc1", "0.3.0"));
    CHECK(isNewerRelease("0.3.0-rc1", "0.2.0"));
    CHECK(isNewerRelease("0.3.0-rc2", "0.3.0-rc1"));
    // What does not parse is never newer.
    CHECK_FALSE(isNewerRelease("latest", "0.2.0"));
    CHECK_FALSE(isNewerRelease("0.3.0", "dev"));
}

TEST_CASE("GitHub's latest release answer gives its version and page", "[release]") {
    const auto r = parseGitHubRelease(R"({"tag_name": "v0.3.0", "name": "OxCAM 0.3.0",
        "html_url": "https://github.com/just-push-it/OxCAM/releases/tag/v0.3.0",
        "prerelease": false})");
    REQUIRE(r);
    CHECK(r->version == "0.3.0");
    CHECK(r->url == "https://github.com/just-push-it/OxCAM/releases/tag/v0.3.0");
    // Not found, rate limited, a tag that is not a version, not JSON.
    CHECK_FALSE(parseGitHubRelease(R"({"message": "Not Found"})"));
    CHECK_FALSE(parseGitHubRelease(R"({"tag_name": "nightly", "html_url": "https://x"})"));
    CHECK_FALSE(parseGitHubRelease(R"({"tag_name": 3, "html_url": "https://x"})"));
    CHECK_FALSE(parseGitHubRelease(R"({"tag_name": "v0.3.0", "html_url": "file:///etc"})"));
    CHECK_FALSE(parseGitHubRelease("<html>"));
    CHECK_FALSE(parseGitHubRelease(""));
}

TEST_CASE("a release's downloads", "[release]") {
    const auto r = parseGitHubRelease(R"({"tag_name": "v0.6.0", "html_url": "https://x",
        "assets": [{"name": "SHA256SUMS", "browser_download_url": "https://x/SHA256SUMS"},
                   {"name": "plain", "browser_download_url": "http://x/plain"},
                   {"name": 3, "browser_download_url": "https://x/3"}, {}, 7]})");
    REQUIRE(r);
    REQUIRE(r->files.size() == 1);
    CHECK(r->files[0].name == "SHA256SUMS");
    CHECK(r->files[0].url == "https://x/SHA256SUMS");
    // None at all is still a release.
    const auto none =
        parseGitHubRelease(R"({"tag_name": "v0.6.0", "html_url": "https://x", "assets": null})");
    REQUIRE(none);
    CHECK(none->files.empty());
}

TEST_CASE("the changelog section of a version", "[release]") {
    const std::string changelog = "# Changelog\n"
                                  "\n"
                                  "## Unreleased\n"
                                  "\n"
                                  "- Not yet\n"
                                  "\n"
                                  "## v0.3.0 (2027-01-15)\r\n"
                                  "\r\n"
                                  "### Fixes\r\n"
                                  "\r\n"
                                  "- Three\r\n"
                                  "\r\n"
                                  "## 0.2.0\n"
                                  "\n"
                                  "- Two\n"
                                  "- Two more\n";
    CHECK(changelogSection(changelog, "0.3.0") == "### Fixes\n\n- Three");
    CHECK(changelogSection(changelog, "v0.2.0") == "- Two\n- Two more");
    CHECK(changelogSection(changelog, "0.2") == "");
    CHECK(changelogSection(changelog, "0.1.0") == "");
    CHECK(changelogSection("", "0.2.0") == "");
}
