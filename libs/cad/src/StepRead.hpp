// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Reading STEP data for Model and the assembly import, refusing damaged data before OpenCASCADE
// crashes on it (#506). Private to libs/cad.

#include <ocam/foundation/Cancel.hpp>

#include <filesystem>
#include <string_view>

class DESTEP_Parameters;
class STEPControl_Reader;

namespace ocam::cad {

/// Reads a STEP file into `reader`, as its ReadFile does, with `params` (null: the defaults).
/// Throws Error(Parse) for a file that cannot be read or is damaged.
void readStepFile(STEPControl_Reader& reader, const std::filesystem::path& path,
                  const DESTEP_Parameters* params, CancelToken& cancel);

/// Reads STEP text into `reader`, as its ReadStream does. Throws as readStepFile.
void readStepText(STEPControl_Reader& reader, std::string_view text, std::string_view sourceName,
                  CancelToken& cancel);

} // namespace ocam::cad
