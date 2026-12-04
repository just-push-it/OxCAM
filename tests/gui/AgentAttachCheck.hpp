// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// AI agents attached to OxCAM's window (ADR-0010 section 5; --agent-attach-test): drives
// `oxcam-cli mcp --attach` against the window as an agent does and checks what the window does
// with it: the refusal while Preferences does not allow it, the question to the user, queries,
// edits as "Agent: ..." undo steps, undo, select, screenshots, progress and cancellation, an
// agent that goes away in the middle of a request, a malformed message, the status bar's
// Disconnect and a refusal by the user.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// Runs the checks on the window's project (a copy of the test's own: the checks change and save
/// it) with `cli` (oxcam-cli). Each check is printed. Returns the exit code: 0 when all hold, 16
/// otherwise.
int agentAttachTest(MainWindow& window, const QString& cli);

} // namespace ocam::gui
