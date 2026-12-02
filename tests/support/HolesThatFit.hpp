// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Test support (ocam_test_support_document): the holes a hole operation took by itself before it
// machined only the holes selected (#19), as a selection. The fixture projects and tests made
// under the old rule select them, so they keep cutting the same holes.

#pragma once

#include <ocam/document/Document.hpp>

#include <vector>

namespace ocam::document {

/// Every hole of the setup's model that fits `op`'s tool by the rule hole operations without a
/// selection followed before #19, one wall face of each (empty when none does): a drill's or a
/// reamer's or boring bar's own size (within kHoleSizeTolerance), a tap's or an internal thread's
/// tap drill size, an external thread's boss at the major diameter (within 0.2 mm), and holes
/// larger than an end mill boring them. `owner` is the operation's setup.
std::vector<ShapeRef> holesThatFit(const Document& doc, const Setup& owner, const Operation& op);

/// Selects holesThatFit for every drilling, tapping, thread milling and boring operation with
/// nothing selected that goes into holes it has to find: on a mill, or a live tool on a lathe
/// (where it fits none, it is left as it is: on the spindle's axis).
void selectHolesThatFit(Document& doc);

} // namespace ocam::document
