// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The test chuck's jaw sets (DL-0069), for the GUI checks that put jaws on it.

#pragma once

#include <ocam/document/Project.hpp>

#include <utility>

namespace ocam::gui {

/// The test chuck taking jaw sets (DL-0069), and a hard and a soft jaw set made of one of its jaws:
/// placeholder shapes, as in the unit tests. The chuck is changed in place; the sets come back.
std::pair<document::WorkholdingTemplate, document::WorkholdingTemplate>
testJawSets(document::WorkholdingTemplate& chuck);

} // namespace ocam::gui
