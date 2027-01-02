// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ocam/cad/Model.hpp"

#include <ocam/geom2d/Region.hpp>

#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressScope.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

namespace ocam::cad {

/// A face of a meshed copy of a model, with its mesh's points and where they are on its surface.
struct MeasuredFace {
    TopoDS_Face face;
    std::vector<Vec3> points;
    std::vector<Vec2> uv;
};

/// Model::bounds() along the axes it was asked for, kept: a model's shape never changes, and
/// large models take long to measure.
struct TurnedBounds {
    std::mutex mutex;
    std::vector<MeasuredFace> faces;                       ///< Once it was meshed.
    std::map<std::array<double, 9>, geom3d::Aabb3> byAxes; ///< By the axes' numbers.
};

/// axialEnvelope() in the frames it was asked for, kept: each turning operation asks for it several
/// times, and a part with a hole across the axis takes seconds.
struct TurnedOutlines {
    std::mutex mutex;
    /// By the frame's numbers and the tolerance.
    std::map<std::array<double, 13>, geom2d::Regions> byFrame;
};

struct Model::Impl {
    TopoDS_Shape shape;
    /// Model::info(), worked out once: a model's shape never changes, and its exact bounds,
    /// volume and area take long for large models.
    struct InfoCache {
        std::once_flag once;
        ModelInfo info;
    };
    std::shared_ptr<InfoCache> info = std::make_shared<InfoCache>();
    std::shared_ptr<TurnedBounds> turned = std::make_shared<TurnedBounds>();
    std::shared_ptr<TurnedOutlines> outlines = std::make_shared<TurnedOutlines>();
};

using ShapeIndexMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

// Forwards OCCT progress to an ocam::ProgressSink and polls the CancelToken.
class ProgressAdapter : public Message_ProgressIndicator {
public:
    ProgressAdapter(CancelToken& cancel, ProgressSink& sink, double begin, double end)
        : cancel_(cancel), sink_(sink, begin, end) {}

    bool UserBreak() override { return cancel_.isCancelled(); }

    void Show(const Message_ProgressScope& /*scope*/, const bool /*isForce*/) override {
        sink_.report(GetPosition(), "Transferring STEP entities");
    }

private:
    CancelToken& cancel_;
    ProgressRange sink_;
};

// OCCT file APIs take UTF-8 narrow strings.
inline std::string utf8Path(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return {u8.begin(), u8.end()};
}

} // namespace ocam::cad
