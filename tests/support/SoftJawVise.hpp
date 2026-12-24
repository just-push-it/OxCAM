// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Test support (ocam_test_support_document): a made-up 6 in vise with a pair of aluminium soft jaw
// blanks (DL-0145), and a part to hold in them.

#pragma once

#include <ocam/document/Document.hpp>
#include <ocam/document/Workholding.hpp>

#include <string>

namespace ocam::test {

/// Closes along template Y, the fixed jaw at -Y; its blanks 150 x 25 x 45 mm, their tops at Z 45.
/// Opens from 0 to 150 mm. A grip depth of 6 mm.
document::WorkholdingPackage softJawVise();

/// A round-nosed plate, 60 x 40 and 25 mm tall, with a 4 mm step round its bottom 6 mm and two
/// holes, its lowest face at Z 0.
cad::Model softJawPart();

/// A solid as an imported file.
document::ImportedModel imported(const std::string& name, const cad::Model& model);

} // namespace ocam::test
