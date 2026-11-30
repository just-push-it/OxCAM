// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Test support (ocam_test_support_document): builds vise workholding templates for the fixture
// generator and the unit tests. It lives here, not in ocam_document, so it is not built into the
// programs.

#pragma once

#include <ocam/document/Project.hpp>
#include <ocam/geom3d/Bounds.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ocam::document {

/// A vise template from its parts and their bounding boxes (template coordinates): the fixed jaw
/// on the base and a moving jaw travelling along `axis` (a self-centring vise: a moving jaw and
/// an opposite jaw linked to it), datums on the jaw faces and tops, one jaw holding, the mount
/// at the bottom centre of all the parts. Nullopt (with the reason in `why`) when the jaws are
/// missing or the moving jaw is not on the `axis` side.
struct ViseParts {
    std::vector<std::pair<WorkholdingPart, geom3d::Aabb3>> parts;
    Uuid fixedJaw; ///< Self-centring: the opposite jaw.
    Uuid movingJaw;
    bool selfCentring = false;
};
std::optional<WorkholdingTemplate> viseTemplate(const std::string& name, const ViseParts& vise,
                                                const Vec3& axis, const Vec3& up, double maxOpening,
                                                std::string* why = nullptr);

} // namespace ocam::document
