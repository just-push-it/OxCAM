// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the cache keys leave out (#239): toolpathInputKey, simulationInputKey and stockInputKeys
// hash parts of the project as JSON, and one rule says which of its fields they leave out:
// those that change nothing generated or simulated. Renaming a setup, an operation, a model or a
// tool then keeps every toolpath and every in-process stock.

#pragma once

#include "ocam/document/Project.hpp"

#include <ocam/machine/Machine.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <string>

namespace ocam::document {

/// Clears, in tools copied for a cache key, what the keys leave out: names, comments, where a
/// tool is bought and the folders of the library. Every size, the profile, the material and
/// coating, the number and the presets' values stay.
void leaveOutOfKey(tooling::ToolLibrary& tools);

/// Clears, in a copy of (parts of) a project made for a cache key, what the keys leave out:
/// the names of the setups, operations and models, the operations' comments, where a model was
/// imported from, the folders of the project tree (#219), the setups' posts and post options
/// (#316), and in its tools what
/// leaveOutOfKey(ToolLibrary&) does. Everything else stays, the workholding, fittings and
/// machines whole: their part names are how members and datums are found, and their colours are
/// drawn in the simulation. A setup's worked-out stock stays where its settings do not say it.
void leaveOutOfKey(Project& subset);

/// The text a cache key hashes of (part of) a project, leaveOutOfKey done. The format versions in
/// it are fixed ones, of the project and of all it embeds: a new version of a format alone changes
/// no key.
std::string keyText(const Project& subset);
/// The same for tools or a machine that a key hashes on their own.
std::string keyText(const tooling::ToolLibrary& tools);
std::string keyText(const machine::Machine& machine);

} // namespace ocam::document
