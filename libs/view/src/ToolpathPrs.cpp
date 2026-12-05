// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/view/ToolpathPrs.hpp"

#include "ocam/view/Occt.hpp"

#include <Graphic3d_ArrayOfPoints.hxx>
#include <Graphic3d_ArrayOfSegments.hxx>
#include <Graphic3d_AspectLine3d.hxx>
#include <Graphic3d_AspectMarker3d.hxx>
#include <Graphic3d_Group.hxx>
#include <Prs3d_Presentation.hxx>
#include <algorithm>
#include <map>

namespace ocam::view {

ToolpathPrs::ToolpathPrs(const toolpath::Toolpath& path, const Transform3& wcsToProject,
                         bool emphasized, const Colors& colors)
    : emphasized_(emphasized), colors_(colors) {
    runs_ = toolpath::sampleRuns(path, 0.01);
    for (auto& run : runs_) {
        for (Vec3& p : run.points) {
            p = wcsToProject * p;
        }
    }
    for (const toolpath::FixtureHit& h : path.fixtureHits) {
        if (h.firstMove >= path.moves.size()) {
            continue;
        }
        // Its moves alone, from where the move before it ended.
        toolpath::Toolpath part;
        part.cycles = path.cycles;
        part.start = path.start;
        for (std::size_t k = h.firstMove; k-- > 0;) {
            if (path.moves[k].kind != toolpath::MoveKind::Dwell) {
                part.start = path.moves[k].end;
                break;
            }
        }
        const std::size_t last = std::min(h.lastMove, path.moves.size() - 1);
        part.moves.assign(path.moves.begin() + static_cast<std::ptrdiff_t>(h.firstMove),
                          path.moves.begin() + static_cast<std::ptrdiff_t>(last) + 1);
        Hit hit;
        hit.contact = h.contact;
        hit.tip = wcsToProject * h.tip;
        for (const toolpath::PathRun& run : toolpath::sampleRuns(part, 0.01)) {
            for (std::size_t i = 0; i + 1 < run.points.size(); ++i) {
                hit.points.push_back(wcsToProject * run.points[i]);
                hit.points.push_back(wcsToProject * run.points[i + 1]);
            }
        }
        hits_.push_back(std::move(hit));
    }
}

void ToolpathPrs::Compute(const occ::handle<PrsMgr_PresentationManager>& /*manager*/,
                          const occ::handle<Prs3d_Presentation>& prs, const int /*mode*/) {
    // One primitive array per feed class.
    std::map<toolpath::FeedClass, std::vector<const toolpath::PathRun*>> byClass;
    for (const auto& run : runs_) {
        if (run.points.size() >= 2) {
            byClass[run.feedClass].push_back(&run);
        }
    }
    for (const auto& [feedClass, runs] : byClass) {
        int vertices = 0;
        for (const auto* run : runs) {
            vertices += 2 * (static_cast<int>(run->points.size()) - 1);
        }
        occ::handle<Graphic3d_ArrayOfSegments> segments = new Graphic3d_ArrayOfSegments(vertices);
        for (const auto* run : runs) {
            for (std::size_t i = 0; i + 1 < run->points.size(); ++i) {
                const Vec3& a = run->points[i];
                const Vec3& b = run->points[i + 1];
                segments->AddVertex(a.x(), a.y(), a.z());
                segments->AddVertex(b.x(), b.y(), b.z());
            }
        }
        const bool rapid = feedClass == toolpath::FeedClass::Rapid;
        occ::handle<Graphic3d_Group> group = prs->NewGroup();
        group->SetPrimitivesAspect(new Graphic3d_AspectLine3d(
            quantity(colors_.forMove(feedClass)), rapid ? Aspect_TOL_DASH : Aspect_TOL_SOLID,
            emphasized_ && !rapid ? 2.0 : 1.0));
        group->AddPrimitiveArray(segments);
    }
    // Fixture hits over the path: red where it touches, amber where it is only closer than the
    // clearance, a ball at each start.
    for (const bool contact : {false, true}) {
        int vertices = 0;
        int balls = 0;
        for (const Hit& h : hits_) {
            if (h.contact == contact) {
                vertices += static_cast<int>(h.points.size());
                ++balls;
            }
        }
        if (balls == 0) {
            continue;
        }
        const Quantity_Color colour = contact ? Quantity_Color(0.95, 0.10, 0.10, Quantity_TOC_sRGB)
                                              : Quantity_Color(0.98, 0.62, 0.05, Quantity_TOC_sRGB);
        if (vertices > 0) {
            occ::handle<Graphic3d_ArrayOfSegments> segments =
                new Graphic3d_ArrayOfSegments(vertices);
            for (const Hit& h : hits_) {
                if (h.contact == contact) {
                    for (const Vec3& p : h.points) {
                        segments->AddVertex(p.x(), p.y(), p.z());
                    }
                }
            }
            occ::handle<Graphic3d_Group> group = prs->NewGroup();
            group->SetPrimitivesAspect(new Graphic3d_AspectLine3d(colour, Aspect_TOL_SOLID, 4.0));
            group->AddPrimitiveArray(segments);
        }
        occ::handle<Graphic3d_ArrayOfPoints> points = new Graphic3d_ArrayOfPoints(balls);
        for (const Hit& h : hits_) {
            if (h.contact == contact) {
                points->AddVertex(h.tip.x(), h.tip.y(), h.tip.z());
            }
        }
        occ::handle<Graphic3d_Group> group = prs->NewGroup();
        group->SetGroupPrimitivesAspect(new Graphic3d_AspectMarker3d(Aspect_TOM_BALL, colour, 5.0));
        group->AddPrimitiveArray(points);
    }
}

} // namespace ocam::view
