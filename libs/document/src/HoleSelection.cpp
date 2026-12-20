// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/HoleSelection.hpp"

#include "ocam/document/Generate.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/foundation/Tolerance.hpp>
#include <ocam/strategies/Strategies.hpp>

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace ocam::document {

std::vector<cad::Hole> holesAlongToolAxis(const cad::Model& model, const Vec3& axisInModel,
                                          bool bosses) {
    std::vector<cad::Hole> found;
    if (bosses) {
        // Bosses (external threads) stand where holes go in: from their free end, its length.
        for (const cad::Boss& boss : cad::findBosses(model, axisInModel)) {
            found.push_back({boss.entry, boss.direction, boss.diameter, boss.length,
                             cad::HoleBottom::Flat, 0.0, boss.faces});
        }
    } else {
        found = cad::findHoles(model, axisInModel);
    }
    // Not drillable from the top of this setup.
    std::erase_if(found, [&](const cad::Hole& h) { return h.direction.dot(axisInModel) > -0.999; });
    return found;
}

std::vector<cad::Hole> selectedHolesAlongToolAxis(const cad::Model& model, const Vec3& axisInModel,
                                                  const std::set<int>& selected, bool bosses) {
    std::vector<cad::Hole> holes;
    std::set<int> taken;
    for (cad::Hole& hole : holesAlongToolAxis(model, axisInModel, bosses)) {
        if (std::any_of(hole.faces.begin(), hole.faces.end(),
                        [&](int f) { return selected.contains(f); })) {
            taken.insert(hole.faces.begin(), hole.faces.end());
            holes.push_back(std::move(hole));
        }
    }
    if (bosses) {
        return holes;
    }
    for (const int face : selected) {
        if (taken.contains(face)) {
            continue;
        }
        if (std::optional<cad::Hole> part = cad::partialHole(model, face, axisInModel)) {
            taken.insert(part->faces.begin(), part->faces.end());
            holes.push_back(std::move(*part));
        }
    }
    return holes;
}

bool picksBosses(const Operation& op) {
    return op.type == "threadmill" && strategies::threadMillParams(op.parameters).external;
}

std::vector<ShapeRef> sameSizeHoles(const Document& doc, const Setup& setup, const ShapeRef& picked,
                                    bool bosses, bool sameZ,
                                    const std::vector<ShapeRef>& selected) {
    if (picked.type != cad::SubShapeType::Face) {
        return {};
    }
    const ModelEntry* entry = doc.project().findModel(picked.modelId);
    const cad::Model* model = doc.model(picked.modelId);
    if (!entry || !model) {
        return {};
    }
    const std::optional<int> face =
        cad::matchSubShape(*model, picked.type, picked.signature, picked.index);
    if (!face) {
        return {};
    }
    const Transform3 toWcs = modelToWcs(*entry, setup);
    // The tool axis (WCS +Z) in model coordinates.
    const Vec3 axisInModel = toWcs.linear().transpose() * Vec3::UnitZ();
    const std::vector<cad::Hole> holes = holesAlongToolAxis(*model, axisInModel, bosses);
    const auto own = std::find_if(holes.begin(), holes.end(), [&](const cad::Hole& h) {
        return std::find(h.faces.begin(), h.faces.end(), *face) != h.faces.end();
    });
    if (own == holes.end()) {
        return {};
    }
    const double top = (toWcs * own->entry).z();
    // Exactly the same Z: equal to modelling precision, no looser.
    const double precision = Tolerance{}.linear;
    std::vector<ShapeRef> refs;
    for (auto it = holes.begin(); it != holes.end(); ++it) {
        if (std::abs(it->diameter - own->diameter) > kHoleSizeTolerance || it->faces.empty()) {
            continue;
        }
        if (sameZ && std::abs((toWcs * it->entry).z() - top) > precision) {
            continue;
        }
        if (it == own) {
            refs.push_back(picked);
            continue;
        }
        const bool already = std::any_of(selected.begin(), selected.end(), [&](const ShapeRef& r) {
            return r.modelId == picked.modelId && r.type == cad::SubShapeType::Face &&
                   std::find(it->faces.begin(), it->faces.end(), r.index) != it->faces.end();
        });
        if (already) {
            continue;
        }
        const int wall = it->faces.front();
        refs.push_back({picked.modelId, cad::SubShapeType::Face, wall,
                        cad::signatureOf(*model, cad::SubShapeType::Face, wall)});
    }
    return refs;
}

} // namespace ocam::document
