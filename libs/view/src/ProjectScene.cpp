// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/view/ProjectScene.hpp"

#include <ocam/document/Generate.hpp>
#include <ocam/document/PostSetup.hpp>
#include <ocam/document/Workholding.hpp>
#include <ocam/foundation/Error.hpp>

#include <Graphic3d_Camera.hxx>
#include <algorithm>
#include <cmath>
#include <set>

namespace ocam::view {

ProjectScene projectScene(const document::Document& doc, const ProjectSceneOptions& options) {
    ProjectScene scene;
    const document::Project& project = doc.project();
    const document::Setup* setup = options.setup ? project.findSetup(*options.setup) : nullptr;
    // Fixtures show with the current setup only (each setup holds the part its own way).
    std::set<Uuid> fixtures;
    for (const auto& s : project.setups) {
        fixtures.insert(s.fixtures.begin(), s.fixtures.end());
    }
    // The setup's stock model shows as its stock, other setups' stock models not at all. A
    // model's page shows every model, to place it against any other (DL-0096).
    const bool all = options.allModels;
    std::optional<Uuid> stockModel;
    if (setup) {
        if (const auto stock = doc.stockShape(setup->id)) {
            stockModel = stock->model;
        }
    }
    for (const auto& entry : project.models) {
        // Another setup's fixture may be this setup's part: it shows, and as the part.
        const bool fixture = fixtures.contains(entry.id);
        const bool ownFixture = setup && std::find(setup->fixtures.begin(), setup->fixtures.end(),
                                                   entry.id) != setup->fixtures.end();
        const bool ownPart = setup && setup->modelId == entry.id;
        if (!all && fixture && !ownFixture && !ownPart) {
            continue;
        }
        const bool anyStock = document::isStockModel(project, entry.id);
        if (!all && anyStock && stockModel != entry.id) {
            continue;
        }
        if (const cad::Model* m = doc.model(entry.id)) {
            SceneModel shown{entry.id, *m, entry.placement.toParent(),
                             all || !setup ? fixture : ownFixture};
            shown.stock = stockModel == entry.id || (all && anyStock);
            scene.models.push_back(std::move(shown));
        }
    }
    // The current setup's vise, placed around its stock (pickable only for a WCS origin on it:
    // its parts are no project models).
    if (setup) {
        try {
            // Stock beyond its reach: the jaws as far as they go, in red (the setup page says why).
            if (const auto pose =
                    document::shownWorkholdingPose(doc, *setup, options.onlyKeptStock)) {
                const Transform3 wcsToProject = setup->wcs.toParent();
                for (const document::PosedPart& body : pose->parts) {
                    if (!body.shown) {
                        continue;
                    }
                    if (all && body.jawsModel && doc.model(*body.jawsModel)) {
                        continue; // on a model's page, where its placement has it: added above
                    }
                    if (const cad::Model* m = document::posedPartModel(doc, body)) {
                        scene.models.push_back({body.id, *m, wcsToProject * body.toWcs, true,
                                                options.workholdingPickable,
                                                body.outOfReach
                                                    ? std::optional<std::uint32_t>(0xD03A2Fu)
                                                    : std::nullopt});
                        // A finished soft jaw is one of the project's models: drawn where the
                        // vise holds it, not also where it was cut, and picked as that model. One
                        // held off where it was cut takes picks for the WCS only: a position
                        // picked on the model for anything else is where it was cut.
                        const cad::Model* jaws =
                            body.jawsModel ? doc.model(*body.jawsModel) : nullptr;
                        if (jaws) {
                            scene.models.back().of = {*body.jawsModel, *jaws};
                            const Transform3 cut =
                                project.findModel(*body.jawsModel)->placement.toParent();
                            const Transform3& held = scene.models.back().placement;
                            scene.models.back().selectable =
                                options.workholdingPickable ||
                                (cut.inverse() * held).isApprox(Transform3::Identity(), 1e-6);
                            std::erase_if(scene.models, [&](const SceneModel& shown) {
                                return shown.id == *body.jawsModel;
                            });
                        }
                    }
                }
            }
        } catch (const Error&) {
            // the setup page says why the vise cannot be placed
        }
        try {
            for (const document::LatheSupport& support : document::latheSupports(doc, *setup)) {
                scene.models.push_back(
                    {support.id, support.model, setup->wcs.toParent(), true, false});
            }
        } catch (const Error&) {
            // the simulation and the toolpaths say why
        }
        scene.stock = doc.stockShape(setup->id);
        try {
            scene.stockLeft = document::shownStockLeft(doc, *setup, options.onlyKeptStock);
        } catch (const Error&) {
            // the first setup's stock shows; the simulation says why
        }
        // The triad is the setup's WCS. An orientation turns the work, not the WCS (#118): the
        // selected operation's own one shows as its tool axis.
        scene.wcs = setup->wcs;
        const document::Operation* op =
            options.operation ? project.findOperation(*options.operation) : nullptr;
        if (op && op->orientation) {
            try {
                scene.toolAxis = document::operationSetup(*setup, *op).wcs;
            } catch (const Error&) {
                // an invalid orientation shows no tool axis
            }
        }
        // Standard views follow the setup's WCS, and how its machine stands (DL-0077): a lathe's
        // spindle across the view, a mill's or a vertical lathe's Z up.
        try {
            scene.frame = setup->wcs.normalized().toParent().linear();
        } catch (const Error&) {
            // an invalid WCS keeps the project axes
        }
        if (const machine::Machine* m = document::findMachineFor(project, *setup)) {
            scene.standing = m->standing().worldAxes();
            scene.isometric = m->standing().isometric;
        }
    }
    return scene;
}

void lookFromWorld(Graphic3d_Camera& camera, const Mat3& world, const Vec3& worldEye) {
    const Vec3 direction = worldEye.normalized();
    const Vec3 localUp = std::abs(direction.z()) > 0.999 ? Vec3::UnitY() : Vec3::UnitZ();
    const Vec3 eye = (world * direction).normalized();
    Vec3 up = world * localUp;
    up = (up - up.dot(eye) * eye).normalized();
    camera.SetDirection(gp_Dir(-eye.x(), -eye.y(), -eye.z()));
    camera.SetUp(gp_Dir(up.x(), up.y(), up.z()));
}

V3d_TypeOfOrientation isometricView(machine::IsometricSide side, bool rear) noexcept {
    if (side == machine::IsometricSide::FrontLeft) {
        return rear ? V3d_XposYposZpos : V3d_XnegYnegZpos;
    }
    return rear ? V3d_XnegYposZpos : V3d_XposYnegZpos;
}

} // namespace ocam::view
