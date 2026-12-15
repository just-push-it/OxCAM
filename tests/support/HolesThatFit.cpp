// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "HolesThatFit.hpp"

#include "DocumentProbe.hpp"

#include <ocam/cad/SubShape.hpp>
#include <ocam/document/Generate.hpp>
#include <ocam/document/HoleSelection.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/strategies/Strategies.hpp>

#include <cmath>
#include <functional>
#include <map>

namespace ocam::document {

std::vector<ShapeRef> holesThatFit(const Document& doc, const Setup& owner, const Operation& op) {
    const Project& project = doc.project();
    const tooling::Tool* tool = op.toolId ? project.tools.findTool(*op.toolId) : nullptr;
    const Setup setup = operationSetup(owner, op);
    if (!tool || !setup.modelId) {
        return {};
    }
    const ModelEntry* entry = project.findModel(*setup.modelId);
    const cad::Model* model = doc.model(*setup.modelId);
    if (!entry || !model) {
        return {};
    }
    const double d = tool->mill.diameter;
    const double pitch = tooling::madePitch(*tool);
    std::function<bool(double)> fits;
    if (op.type == "drill") {
        fits = [d](double hole) {
            return std::abs(hole - d) <= kHoleSizeTolerance;
        };
    } else if (op.type == "tap") {
        // Tap drill holes: about one pitch smaller than the tap.
        fits = [d, pitch](double hole) {
            return pitch > 0.0 && hole >= d - 1.5 * pitch && hole <= d - 0.5 * pitch;
        };
    } else if (op.type == "threadmill") {
        const strategies::ThreadMillParams params = strategies::threadMillParams(op.parameters);
        const double major = params.majorDiameter;
        const double p = params.pitch > 0.0 ? params.pitch : pitch;
        if (params.external) {
            fits = [major](double boss) {
                return major > 0.0 && std::abs(boss - major) <= 0.2;
            };
        } else {
            fits = [major, p](double hole) {
                return major > 0.0 && p > 0.0 && hole >= major - 1.5 * p && hole <= major - 0.5 * p;
            };
        }
    } else if (op.type == "bore") {
        const bool sized =
            tool->type == tooling::ToolType::Reamer || tool->type == tooling::ToolType::BoringBar;
        fits = [d, sized](double hole) {
            return sized ? std::abs(hole - d) <= kHoleSizeTolerance : hole > d + kHoleSizeTolerance;
        };
    } else {
        return {};
    }
    const Transform3 toWcs = modelToWcs(*entry, setup);
    const Vec3 axisInModel = toWcs.linear().transpose() * Vec3::UnitZ();
    std::vector<ShapeRef> refs;
    for (const cad::Hole& hole : holesAlongToolAxis(*model, axisInModel, picksBosses(op))) {
        if (fits(hole.diameter) && !hole.faces.empty()) {
            const int wall = hole.faces.front();
            refs.push_back({*setup.modelId, cad::SubShapeType::Face, wall,
                            cad::signatureOf(*model, cad::SubShapeType::Face, wall)});
        }
    }
    return refs;
}

void selectHolesThatFit(Document& doc) {
    std::map<Uuid, std::vector<ShapeRef>> picks;
    for (const Setup& setup : doc.project().setups) {
        const machine::Machine* onMachine = findMachineFor(doc.project(), setup);
        const bool onLathe = onMachine && onMachine->isLathe();
        for (const Operation& op : setup.operations) {
            const bool holes = op.type == "drill" || op.type == "tap" || op.type == "threadmill" ||
                               op.type == "bore";
            if (!holes || !op.geometry.empty() || (onLathe && !liveDrive(doc.project(), op))) {
                continue;
            }
            std::vector<ShapeRef> refs = holesThatFit(doc, setup, op);
            if (!refs.empty()) {
                picks[op.id] = std::move(refs);
            }
        }
    }
    if (picks.empty()) {
        return;
    }
    ::ocam::test::edit(doc).modify("Select the holes that fit", [&](Project& p) {
        for (auto& [id, refs] : picks) {
            if (Operation* op = p.findOperation(id)) {
                op->geometry = refs;
            }
        }
    });
}

} // namespace ocam::document
