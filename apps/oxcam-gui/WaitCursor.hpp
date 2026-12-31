// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <Qt>

namespace ocam::gui {

/// The cursor while OxCAM is working. On macOS Qt 6.11.1 crashes making Qt::WaitCursor from its own
/// picture (QTBUG-147602, fixed in 6.11.2); Qt::BusyCursor there is the system's.
#if defined(__APPLE__)
inline constexpr Qt::CursorShape kWaitCursor = Qt::BusyCursor;
#else
inline constexpr Qt::CursorShape kWaitCursor = Qt::WaitCursor;
#endif

} // namespace ocam::gui
