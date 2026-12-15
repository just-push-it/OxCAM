// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The labels of a rotary operation's Front and Back limit rings (#272): drawn like the height
// labels, with their positions.

#pragma once

#include <QString>

namespace ocam::gui {

class MainWindow;

/// --ring-labels-test (#272), on the rotary project: on its wrapped pocket's Heights tab the view
/// labels the Front and Back rings as it labels the heights (white text on an opaque box, the
/// height and padding of a height's label), in the ring's colour, each with its position in the
/// project's unit ("Front 12.500"). The Back moved and made a stop: its label follows, in the
/// stop's colour. `screenshot`: the window as first shown on the tab is saved there (none when
/// empty). Returns the exit code: 0 when every check passed; each check is printed.
int checkRingLabels(MainWindow& window, const QString& screenshot);

} // namespace ocam::gui
