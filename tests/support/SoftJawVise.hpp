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

/// How the vise's file has its jaws.
enum class JawsAre {
    OwnModels, ///< Each a model of its own.
    InBodies,  ///< Solids of the vise's two bodies, which have the base, the slide and the bolts.
    OneSolid,  ///< The fixed jaw and the vise's body are one solid.
};

/// Closes along template Y, the fixed jaw at -Y; its blanks 150 x 25 x 45 mm, their tops at Z 45.
/// Opens from 0 to 150 mm. A grip depth of 6 mm. With the jaws in the bodies each is bolted on
/// from its face, the bolts at +/-`boltX`, `boltZ` up from the jaw's bottom. The moving jaw is
/// `longer` at its +X end, so the middle of its face is half that further along than the fixed
/// jaw's, and it closes on the line between the two middles, at a slant. Its file has the jaws
/// `apart`.
document::WorkholdingPackage softJawVise(JawsAre jaws = JawsAre::OwnModels, double boltX = 55.0,
                                         double boltZ = 15.0, double longer = 0.0,
                                         double apart = 60.0);

/// A round-nosed plate, 60 x 40 and 25 mm tall, with a 4 mm step round its bottom 6 mm and two
/// holes, its lowest face at Z 0.
cad::Model softJawPart();

/// A lever along X, 89 mm long and flat underneath at Z 0: a 36 mm boss at -X and a 22 mm one at
/// +X, 16 mm high and bored through, and a 12 mm arm between them with tapered sides.
cad::Model softJawLever();

/// The lever with a square notch turned into the big boss at its -X end, on the side of `side`
/// (+1: +Y, -1: -Y): the notch's short wall is behind the corner of the boss next to it.
cad::Model softJawNotchedLever(double side);

/// A solid as an imported file.
document::ImportedModel imported(const std::string& name, const cad::Model& model);

} // namespace ocam::test
