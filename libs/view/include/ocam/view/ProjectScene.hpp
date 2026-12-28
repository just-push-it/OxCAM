// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the 3D view shows of a project for a setup: its models (the setup's fixtures, its stock
// model as stock, its workholding and lathe supports), its stock, the WCS triad, the selected
// operation's tool axis and the frame standard views are taken in. The GUI's view and render() both
// build their scene from it.

#pragma once

#include "ocam/view/Scene.hpp"

#include <ocam/document/Document.hpp>
#include <ocam/machine/Machine.hpp>

#include <V3d_TypeOfOrientation.hxx>
#include <optional>
#include <vector>

namespace ocam::view {

struct ProjectSceneOptions {
    std::optional<Uuid> setup; ///< The current setup; none shows the models alone.
    /// Every model, to place one against any other (a model's page, DL-0096): other setups'
    /// fixtures too, stock models drawn as stock, finished soft jaws where they were cut.
    bool allModels = false;
    /// The selected operation: its own tool axis shows, if it has an orientation.
    std::optional<Uuid> operation;
    bool workholdingPickable = false; ///< Workholding bodies take picks (a WCS origin on them).
    /// Does not wait for the stock earlier setups left (document::shownWorkholdingPose).
    bool onlyKeptStock = false;
};

struct ProjectScene {
    std::vector<SceneModel> models;
    std::optional<document::StockShape> stock;
    /// Drawn in its place: what earlier setups left of it (document::shownStockLeft).
    std::optional<document::StockLeft> stockLeft;
    std::optional<document::Frame> wcs; ///< The triad: the setup's WCS.
    /// The selected operation's own tool axis (operationSetup's WCS, #118): a frame to compute
    /// the toolpath in, shown as a tool axis (Scene::setToolAxis), never as a moved WCS.
    std::optional<document::Frame> toolAxis;
    /// The frame standard views are taken in (the setup's WCS axes) and how its machine stands
    /// in it (DL-0077).
    Mat3 frame = Mat3::Identity();
    Mat3 standing = Mat3::Identity();
    /// The side its isometric view looks from (DL-0107).
    machine::IsometricSide isometric = machine::IsometricSide::FrontRight;
};

ProjectScene projectScene(const document::Document& doc, const ProjectSceneOptions& options);

/// Turns a camera to look from `worldEye`, a direction in the world as the machine stands (x
/// right, y away from the operator, z up; `world` = frame * standing), with up up the view:
/// looking down or up, away from the operator is up.
void lookFromWorld(Graphic3d_Camera& camera, const Mat3& world, const Vec3& worldEye);

/// The isometric view of a machine that looks from `side` (DL-0107), as the machine stands: from
/// top, front and right (V3d_XposYnegZpos) or top, front and left (V3d_XnegYnegZpos). `rear` gives
/// the opposite corner behind it (V3d_XnegYposZpos or V3d_XposYposZpos). The one place the
/// isometric views are chosen: Alt+7 and Alt+8, the view on a change of machine, the workholding
/// preview.
V3d_TypeOfOrientation isometricView(machine::IsometricSide side, bool rear = false) noexcept;

} // namespace ocam::view
