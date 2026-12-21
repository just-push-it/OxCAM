// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// libFuzzer target: post processor loader (a .js post's module, manifest and options). Seed it
// with data/posts.

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/post/Engine.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    try {
        ocam::CancelToken cancel;
        ocam::post::EngineLimits limits;
        limits.memory = std::size_t{256} << 20;
        limits.loadTime = std::chrono::milliseconds(2000);
        const auto post = ocam::post::PostScript::load(
            std::string(reinterpret_cast<const char*>(data), size), "fuzz.js", cancel, limits);
        (void)post.optionValues(ocam::Json::object());
        (void)ocam::post::lowerOptionsFor(post.manifest());
        (void)ocam::post::backplotOptionsFor(post.manifest(), nullptr);
    } catch (const ocam::Error&) {
    }
    return 0;
}
