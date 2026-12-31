// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// How an operation's Settings tab orders and groups the strategy's parameters (#372): the same
// groups in the same order for every operation, each where the operation has it. Only the
// interface: the parameters, their keys and their values are the strategy's.

#pragma once

#include <string_view>
#include <vector>

namespace ocam::gui {

/// Rows of the Settings tab under one heading, or without one (`id` empty).
struct SettingsGroup {
    std::string_view id;                ///< Where its folded state is kept; empty: no heading.
    const char* title;                  ///< The heading (context "ocam::gui::PropertyPanel").
    std::vector<std::string_view> keys; ///< Its parameters, in this order.
};

/// The groups of operation type `type`'s Settings tab, in order; empty for a type without a
/// layout (its parameters in the strategy's order). A parameter of the strategy that no group
/// names comes after the groups, in the strategy's order.
const std::vector<SettingsGroup>& settingsGroups(std::string_view type);

/// The Heights tab's collision detection rows, under a heading of their own.
bool isCollisionParam(std::string_view key);

} // namespace ocam::gui
