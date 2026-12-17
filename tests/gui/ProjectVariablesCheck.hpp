// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Project variables (issue #302): Enter on a formula with a variable the project does not have
// asks for its value, and the project's page lists them.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --project-variables-test, on a project whose first operation has a field that takes a
/// formula. In one of the operation's fields:
/// - Enter on "#wall * 2" asks for #wall; Cancel sets the formula, which cannot be evaluated, and
///   makes no variable;
/// - Enter on it again asks again; Submit with 1.5 makes #wall and the field gets 3, one undo step;
/// - a formula with an unknown variable left by the focus asks nothing;
/// - with two unknown variables both are asked for in turn: cancelling the second makes neither,
///   submitting both makes both;
/// and on the project's page, the list of variables: a value changed there recomputes the field,
/// a rename or a delete leaves the formula unchanged and unable to be evaluated, a row added
/// makes a variable. With `screenshots` (a folder), the question and the project's page are saved
/// there. Returns the exit code: 0 when every check passed; each check is printed.
int checkProjectVariables(MainWindow& window, const QString& screenshots);

} // namespace ocam::gui
