// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// OCCT presentation of a toolpath: polylines coloured by feed class (rapids dashed), and the
// places where it reaches the fixtures or workholding (DL-0106) drawn over it and marked.

#pragma once

#include "ocam/view/Colors.hpp"

#include <ocam/toolpath/Toolpath.hpp>

#include <AIS_InteractiveObject.hxx>
#include <vector>

namespace ocam::view {

class ToolpathPrs : public AIS_InteractiveObject {
    DEFINE_STANDARD_RTTI_INLINE(ToolpathPrs, AIS_InteractiveObject)

public:
    /// `wcsToProject` maps the toolpath's WCS coordinates into the viewer's project frame.
    /// `copies`: where a pattern folder machines it again (#220, DL-0121), the transforms from
    /// instance 1 to its other instances in the WCS, in patternCopies' order: drawn dimmer, with
    /// the fixture hits found at each (FixtureHit::copy) there.
    ToolpathPrs(const toolpath::Toolpath& path, const Transform3& wcsToProject, bool emphasized,
                const Colors& colors, const std::vector<Transform3>& copies = {});

    bool AcceptDisplayMode(const int mode) const override { return mode == 0; }

protected:
    void Compute(const occ::handle<PrsMgr_PresentationManager>& manager,
                 const occ::handle<Prs3d_Presentation>& prs, const int mode) override;
    void ComputeSelection(const occ::handle<SelectMgr_Selection>& /*selection*/,
                          const int /*mode*/) override {}

private:
    std::vector<toolpath::PathRun> runs_;
    std::vector<toolpath::PathRun> copyRuns_; ///< The copies' (project frame).
    /// A fixture hit's moves (project frame) and the tool tip where it starts.
    struct Hit {
        bool contact = false;
        std::vector<Vec3> points;
        Vec3 tip = Vec3::Zero();
    };
    std::vector<Hit> hits_;
    bool emphasized_;
    Colors colors_;
};

} // namespace ocam::view
