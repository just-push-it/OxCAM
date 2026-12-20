// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The data a setup sheet generator receives (ADR-0012, DL-0124): the project, its setups with
// their machine, work offset, stock, workholding, tools and operations, the operations' speeds
// and feeds as the editors show them, and the estimated times. docs/user/setup-sheets/data.md
// documents every field.

#pragma once

#include "ocam/document/Document.hpp"

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Json.hpp>
#include <ocam/foundation/Progress.hpp>

#include <string>

namespace ocam::document {

/// The version of the sheet data (`version`): raised when a field is removed or changes meaning.
inline constexpr int kSetupSheetDataVersion = 1;

struct SetupSheetOptions {
    /// When the sheet is made, ISO 8601 UTC ("2026-12-17T14:03:07Z"); empty: now.
    std::string time;
};

/// The sheet data of the project: generates the toolpaths it has no cached ones of (for their
/// times), so it can take a while; `cancel` stops it (OperationCancelled). An operation whose
/// toolpath does not generate has no time, and says why; nothing else of the project stops it.
Json setupSheetData(const Document& doc, const SetupSheetOptions& options, CancelToken& cancel,
                    ProgressSink& progress);

/// `value` written with `decimals` decimals, as a field shows it: rounded half away from zero,
/// never "-0".
std::string shownNumber(double value, int decimals);

} // namespace ocam::document
