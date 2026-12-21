// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// libFuzzer target: STEP model import from memory (as a project's embedded model is read). Seed
// it with data/fittings.

#include <ocam/cad/Model.hpp>
#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Progress.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    try {
        ocam::CancelToken cancel;
        ocam::NullProgress progress;
        (void)ocam::cad::Model::importStepData(
            std::string_view(reinterpret_cast<const char*>(data), size), "fuzz.step", cancel,
            progress);
    } catch (const ocam::Error&) {
    }
    return 0;
}
