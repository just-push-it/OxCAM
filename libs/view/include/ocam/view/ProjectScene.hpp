// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the 3D view shows of a project for a setup: its models (the setup's fixtures, its stock
// model as stock, its workholding and lathe supports), its stock, the WCS triad and the frame
// standard views are taken in. The GUI's view and render() both build their scene from it.

#pragma once

#include "ocam/view/Scene.hpp"

#include <ocam/document/Document.hpp>

#include <optional>
#include <vector>

namespace ocam::view {

struct ProjectSceneOptions {
    std::optional<Uuid> setup; ///< The current setup; none shows the models alone.
    /// Every model, to place one against any other (a model's page, DL-0096): other setups'
    /// fixtures too, stock models drawn as stock.
    bool allModels = false;
    /// The selected operation: the triad shows its own orientation, if it has one.
    std::optional<Uuid> operation;
    bool workholdingPickable = false; ///< Workholding bodies take picks (a WCS origin on them).
};

struct ProjectScene {
    std::vector<SceneModel> models;
    std::optional<document::StockShape> stock;
    std::optional<document::Frame> wcs; ///< The triad: the tool axis's frame.
    /// The frame standard views are taken in (the setup's WCS axes) and how its machine stands
    /// in it (DL-0077).
    Mat3 frame = Mat3::Identity();
    Mat3 standing = Mat3::Identity();
};

ProjectScene projectScene(const document::Document& doc, const ProjectSceneOptions& options);

/// Turns a camera to look from `worldEye`, a direction in the world as the machine stands (x
/// right, y away from the operator, z up; `world` = frame * standing), with up up the view:
/// looking down or up, away from the operator is up.
void lookFromWorld(Graphic3d_Camera& camera, const Mat3& world, const Vec3& worldEye);

} // namespace ocam::view
