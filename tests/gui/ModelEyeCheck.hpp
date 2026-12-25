// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The eye on each model's line in the project tree (#570): it hides the model in the 3D view and
// shows it again.

#pragma once

class QString;

namespace ocam::gui {

class MainWindow;

/// --model-eye-test <step> (#570), on the fixture project (a part held by a fixture model). A click
/// on a model's eye takes the model out of the view and its picks, and the next brings it back,
/// with the selection, the camera, the project and the operations' input keys as they were. A
/// hidden model can be selected in the tree, and stays hidden through edits. The setup's stock
/// model (made of the model imported from `step`) stays drawn, without picks. Another document
/// starts with every model shown. With `screenshot`, saves the window there with the fixture
/// hidden. On a project whose first setup has a vise from the library (the vise project), checks
/// instead that its eye hides the part and leaves the vise and the stock. Returns the exit code: 0
/// when every check passed; each is printed.
int checkModelEye(MainWindow& window, const QString& step, const QString& screenshot);

} // namespace ocam::gui
