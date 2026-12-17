// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <ocam/foundation/DataDirectory.hpp>
#include <ocam/foundation/Error.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>

using namespace ocam;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("the data folder is found next to the program, as installed", "[data]") {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "oxcam-test-data-directory";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "bin");
    std::filesystem::create_directories(root / "python" / "oxcam");
    // No data folder: none, and the places looked in.
    CHECK_FALSE(findDataDirectory(root / "bin"));
    const auto places = dataDirectoryCandidates(root / "bin");
    REQUIRE_FALSE(places.empty());
    CHECK(places.front() == (root / "share" / "oxcam").lexically_normal());
    // <prefix>/share/oxcam: from bin/, and from the Python module's python/oxcam/.
    std::filesystem::create_directories(root / "share" / "oxcam");
    CHECK(findDataDirectory(root / "bin") == (root / "share" / "oxcam").lexically_normal());
    CHECK(findDataDirectory(root / "python" / "oxcam") ==
          (root / "share" / "oxcam").lexically_normal());
    std::filesystem::remove_all(root);
}

TEST_CASE("this build's programs find its data folder; a missing item is named", "[data]") {
    const std::filesystem::path& data = dataDirectory();
    CHECK(std::filesystem::is_directory(data / "posts"));
    CHECK(std::filesystem::is_directory(data / "machines"));
    CHECK(dataPath("posts") == data / "posts");
    CHECK_THROWS_WITH(dataPath("posts/no-such-post.js"), ContainsSubstring("no-such-post.js"));
}
