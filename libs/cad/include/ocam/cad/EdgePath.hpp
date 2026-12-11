// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Walking a model's edges from edge to edge: an open chain of edges joined to another edge by the
// shortest run of edges between them, for picking an open contour (#212).

#pragma once

#include "ocam/cad/Model.hpp"
#include "ocam/cad/Section.hpp"

#include <ocam/foundation/Math.hpp>

#include <vector>

namespace ocam::cad {

/// What joining an edge to an open chain of edges gave (openChainJoin).
struct OpenChainJoin {
    enum class Result {
        Joined, ///< `chain` holds the chain with the edge, and the edges between them.
        Closes, ///< Every way of joining it closes the chain into a loop (or it is closed itself).
        NoPath, ///< No run of edges joins it to an end of the chain.
        Invalid ///< The edge cannot be joined (degenerate, or in `chain`), or the chain is not
                ///< one open run of edges.
    };
    Result result = Result::Invalid;
    /// Joined: every edge (1-based) of the new chain, end to end from one end to the other.
    std::vector<int> chain;
    int added = 0; ///< Joined: how many edges it added, the edge clicked among them.
};

/// The open chain of edges `chain` (1-based indices of the model's edges, end to end, in any
/// order; empty to start one) with edge `edge` joined to one of its ends, by the edges of the
/// shortest run of the model's edges from that end to `edge` when it does not touch it.
///
/// One edge goes on from another where their ends are within `tolerance` of each other, measured
/// between those two ends (never through a third end near both): edgeChains' rule,
/// chainJoinTolerance of its curve tolerance. The edges walked are none of
/// `chain` or `excluded`, and none that runs straight along `axis` (model coordinates), closes on
/// itself or is degenerate. The run never passes through a point of the chain other than the end it
/// starts from, nor through the far end of `edge`; and `edge`'s far end is no point of the chain:
/// the chain stays open.
///
/// Shortest means the least total length; runs within 1e-6 mm per edge of one another go to the
/// one with fewer edges. When the chain and `edge` all lie across `axis` at one height (all of
/// each within `tolerance` of it), a run of edges at that height is taken when there is one,
/// however long; only when there is none may the run leave that plane.
OpenChainJoin openChainJoin(const Model& model, const std::vector<int>& chain, int edge,
                            const std::vector<int>& excluded, const Vec3& axis,
                            double tolerance = chainJoinTolerance(1e-3));

} // namespace ocam::cad
