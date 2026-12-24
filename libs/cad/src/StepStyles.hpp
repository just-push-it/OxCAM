// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// The entries of a STEP file that only say how something looks: styles, colours, layers, views,
// annotations. One that could not be read costs a colour, never the file (#555). Private to
// libs/cad.

#include <ocam/foundation/Cancel.hpp>

#include <Standard_Handle.hxx>
#include <unordered_set>

class Interface_Graph;
class StepData_StepModel;
class Standard_Transient;

namespace ocam::cad {

/// True for an entity that only says how something looks. False for one that OpenCASCADE may build
/// a shape from, though its schema files it under presentation (a tessellated face).
bool onlyPresentation(const occ::handle<Standard_Transient>& entity);

/// Makes the presentation entities of `model` safe for STEPCAFControl_Reader to take colours from.
/// It follows some links without checking them, and an entity in `unread` (it could not be read, or
/// only in part) has them empty: each such link gets a harmless value or loses its colour. The
/// colours that could be read stay. `graph` is the model's, with its references as they were read.
/// Throws OperationCancelled.
void repairStyles(const occ::handle<StepData_StepModel>& model, const Interface_Graph& graph,
                  const std::unordered_set<const Standard_Transient*>& unread, CancelToken& cancel);

} // namespace ocam::cad
