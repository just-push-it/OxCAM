// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// libFuzzer target: the G-code reader that verifies posted programs (backplot), with the
// built-in Fanuc mill and lathe posts' dialects. The first byte picks the dialect.

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/post/Engine.hpp>
#include <ocam/post/Post.hpp>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace {

ocam::post::BackplotOptions optionsOf(const char* file) {
    std::ifstream in(std::string(OCAM_FUZZ_POSTS) + "/" + file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    ocam::CancelToken cancel;
    const auto post = ocam::post::PostScript::load(text.str(), file, cancel);
    return ocam::post::backplotOptionsFor(post.manifest(), nullptr).value();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static const ocam::post::BackplotOptions mill = optionsOf("fanuc-generic-mill.js");
    static const ocam::post::BackplotOptions lathe = optionsOf("fanuc-generic-lathe.js");
    if (size == 0) {
        return 0;
    }
    try {
        const std::string_view gcode(reinterpret_cast<const char*>(data) + 1, size - 1);
        (void)ocam::post::backplot(gcode, (data[0] & 1) != 0 ? lathe : mill);
    } catch (const ocam::Error&) {
    }
    return 0;
}
