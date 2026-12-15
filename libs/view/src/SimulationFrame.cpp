// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/view/SimulationFrame.hpp"

#include <ocam/document/Simulate.hpp>
#include <ocam/sim/Lathe.hpp>
#include <ocam/sim/Simulate.hpp>

#include <algorithm>

namespace ocam::view {
namespace {

/// The axisymmetric stock with `move` moves of a turning operation done and `fraction` of the
/// next, from `before`: the stock with `from` moves done and `fromFraction` of the next.
sim::LatheStock turnedTo(const document::OperationSimulation& op, const sim::LatheStock& before,
                         std::size_t from, double fromFraction, std::size_t move, double fraction) {
    sim::LatheStock lathe = before;
    if (!op.holeProfile.empty()) {
        // A live tool's holes: as far as the moves go, and the move it is in as far as it got.
        sim::cutHoles(lathe, op.holeProfile, op.toolpath, from, move);
        if (fraction > 0.0 && move < op.toolpath.moves.size()) {
            toolpath::Toolpath piece;
            piece.start = sim::toolPositionAt(op.toolpath, move);
            if (const auto part =
                    toolpath::partialMove(piece.start, toolpath::axisBefore(op.toolpath, move),
                                          op.toolpath.moves[move], fraction)) {
                piece.moves.push_back(*part);
                sim::cutHoles(lathe, op.holeProfile, piece);
            }
        }
        return lathe;
    }
    // Cuts move `k` from fraction t0 of it to t1.
    auto cutPart = [&](std::size_t k, double t0, double t1) {
        const toolpath::Move& m = op.toolpath.moves[k];
        toolpath::Toolpath piece;
        piece.start = sim::toolPositionAt(op.toolpath, k);
        if (m.pitch > 0.0 && op.toolpath.isTurning()) {
            lathe.cutThread(op.insert, Vec2(piece.start.z(), piece.start.x()),
                            Vec2(m.end.z(), m.end.x()), m.pitch, t0, t1);
            return;
        }
        // The rest of a threading toolpath takes nothing off.
        if (std::any_of(op.toolpath.moves.begin(), op.toolpath.moves.end(),
                        [](const toolpath::Move& t) { return t.pitch > 0.0; })) {
            return;
        }
        Vec3 axis = toolpath::axisBefore(op.toolpath, k);
        if (t0 > 0.0) {
            const auto head = toolpath::partialMove(piece.start, axis, m, t0);
            if (!head) {
                return;
            }
            piece.start = head->end;
            axis = head->axis;
        }
        // The rest of a move is the same move from where it got to.
        if (const auto rest = toolpath::partialMove(piece.start, axis, m, (t1 - t0) / (1.0 - t0))) {
            piece.moves.push_back(*rest);
            sim::simulateTurning(lathe, op.insert, piece);
        }
    };
    std::size_t next = from;
    if (fromFraction > 0.0 && next < move) {
        cutPart(next, fromFraction, 1.0);
        ++next;
    }
    if (move > next) {
        sim::simulateTurning(lathe, op.insert, op.toolpath, next, move);
    }
    if (fraction > 0.0) {
        cutPart(move, next == move ? fromFraction : 0.0, fraction);
    }
    return lathe;
}

} // namespace

sim::DisplayOptions simulationDisplayOptions(const sim::Rgb& stockColour) {
    sim::DisplayOptions options;
    options.maxCells = 800; // fine rays show as a fine lattice
    options.stockColour = stockColour;
    return options;
}

std::vector<Vec3> moveStarts(const toolpath::Toolpath& path) {
    std::vector<Vec3> tips{path.start};
    for (const toolpath::Move& m : path.moves) {
        tips.push_back(m.kind == toolpath::MoveKind::Dwell ? tips.back() : m.end);
    }
    return tips;
}

std::pair<Vec3, Vec3> toolPoseAt(const document::OperationSimulation& op,
                                 const std::vector<Vec3>& startTips, const SimPosition& at) {
    Vec3 tip = startTips[std::min(at.move, startTips.size() - 1)];
    Vec3 axis = toolpath::axisBefore(op.toolpath, at.move);
    if (at.fraction > 0.0 && at.move < op.toolpath.moves.size()) {
        if (const auto part =
                toolpath::partialMove(tip, axis, op.toolpath.moves[at.move], at.fraction)) {
            tip = part->end;
            axis = part->axis;
        }
    }
    return {tip, axis};
}

SimFrame simulationFrame(const SimFrameRequest& request, sim::StockDisplay& display) {
    SimFrame frame;
    const auto& sim = request.sim;
    const SimPosition& target = request.target;
    const bool hasOps = !sim->operations.empty();
    const bool compare = request.compare;
    const auto& base = request.base;
    const auto& baseLathe = request.baseLathe;
    const std::size_t from = request.from;
    const double fromFraction = request.fromFraction;
    const auto& cutBase = request.cutBase;
    const bool continuing = request.continuing;
    const sim::Rgb stockColour = request.stockColour;
    if (sim->playsOnProfile(hasOps ? static_cast<std::size_t>(target.op) : 0)) {
        // Turning, drawn as this frame's exact profile revolved and compared in the
        // lathe plane: the dexel stock plays no part.
        std::shared_ptr<const sim::LatheStock> lathe = sim->latheInitial;
        if (hasOps) {
            const auto& op = sim->operations[static_cast<std::size_t>(target.op)];
            if (op.toolpath.strategy == "bar_pull" && op.latheAfter &&
                target.move < op.toolpath.moves.size()) {
                // The bar as far as it has come (DL-0091), as document::simulatePartialLathe.
                const auto before = sim->latheBefore(static_cast<std::size_t>(target.op));
                lathe = std::make_shared<const sim::LatheStock>(
                    (before ? *before : *sim->latheInitial)
                        .pulled(sim::barPulledBy(op.toolpath, target.move, target.fraction)));
            } else if (target.move >= op.toolpath.moves.size() ||
                       (op.insert.isEmpty() && op.holeProfile.empty())) {
                lathe = op.latheAfter;
            } else {
                const auto before =
                    baseLathe ? baseLathe : sim->latheBefore(static_cast<std::size_t>(target.op));
                lathe = std::make_shared<const sim::LatheStock>(
                    turnedTo(op, *before, baseLathe ? from : 0, baseLathe ? fromFraction : 0.0,
                             target.move, target.fraction));
            }
        }
        frame.baseLathe = lathe;
        frame.chunks = {std::make_shared<const sim::DisplayMesh>(document::latheDisplayMesh(
            *sim, static_cast<std::size_t>(target.op), *lathe, compare, stockColour))};
        if (compare) {
            frame.comparison = document::latheComparison(*sim, *lathe);
        }
        frame.volume = lathe->volume();
        frame.initialVolume = sim->latheInitial->volume();
        return frame;
    }
    sim::Stock stock;
    if (!hasOps) {
        stock = sim->initialStock;
    } else {
        const auto& op = sim->operations[static_cast<std::size_t>(target.op)];
        if (target.move >= op.toolpath.moves.size()) {
            stock = op.stockAfter;
        } else {
            stock = base ? *base : sim->stockBefore(static_cast<std::size_t>(target.op));
            // Turning what a live tool has milled: the stock before it, clipped to
            // this frame's profile.
            if (!op.insert.isEmpty()) {
                const auto index = static_cast<std::size_t>(target.op);
                stock = sim->stockBefore(index);
                const sim::LatheStock& before = *sim->latheBefore(index);
                // Only where this frame has turned: the rest of the stock is as it was (#281).
                sim::clipTurned(stock, before,
                                turnedTo(op, before, 0, 0.0, target.move, target.fraction));
            } else if (op.tool && target.move > from && op.toolpath.strategy != "tap") {
                sim::SimulateOptions options;
                options.checkCollisions = false;
                sim::simulateMoves(stock, *op.tool, op.toolpath, base ? from : 0, target.move,
                                   options);
            }
        }
    }
    frame.base = std::make_shared<const sim::Stock>(stock);
    if (hasOps && target.fraction > 0.0) {
        // Part of the next move, so the stock follows the tool between moves.
        const auto& op = sim->operations[static_cast<std::size_t>(target.op)];
        if (op.tool && target.move < op.toolpath.moves.size() && op.toolpath.strategy != "tap") {
            toolpath::Toolpath piece;
            piece.start = sim::toolPositionAt(op.toolpath, target.move);
            if (const auto part = toolpath::partialMove(
                    piece.start, toolpath::axisBefore(op.toolpath, target.move),
                    op.toolpath.moves[target.move], target.fraction)) {
                piece.moves.push_back(*part);
                sim::SimulateOptions options;
                options.checkCollisions = false;
                sim::simulateMoves(stock, *op.tool, piece, 0, 1, options);
            }
        }
    }
    // The part was rasterised on the stock grid once by the simulation.
    const sim::PartReference* part =
        compare && sim->partReference && sim->partReference->matches(stock.grid(2))
            ? sim->partReference.get()
            : nullptr;
    const int cutting = hasOps ? target.op : -1;
    // The display colours each point by the operation that cut it, from
    // the stocks before each operation.
    std::vector<const sim::Stock*> starts;
    for (int j = 0; hasOps && j <= target.op; ++j) {
        starts.push_back(&sim->stockBefore(static_cast<std::size_t>(j)));
    }
    if (continuing) {
        // Forward from the previous frame: only what was cut since.
        display.update(stock, part, cutting, false, nullptr, &starts);
    } else {
        // A new starting point: which operation last cut each ray, from scratch.
        std::vector<std::uint8_t> cutBy;
        if (hasOps) {
            std::shared_ptr<const std::vector<std::uint8_t>> earlier = cutBase;
            if (!earlier) {
                auto made = std::make_shared<std::vector<std::uint8_t>>();
                for (std::size_t j = 0; j < static_cast<std::size_t>(target.op); ++j) {
                    const auto changed =
                        sim::changedRays(sim->stockBefore(j), sim->operations[j].stockAfter, true);
                    if (made->empty()) {
                        made->assign(changed.size(), 0);
                    }
                    if (changed.size() == made->size()) {
                        for (std::size_t k = 0; k < changed.size(); ++k) {
                            if (changed[k]) {
                                (*made)[k] =
                                    static_cast<std::uint8_t>(std::min<std::size_t>(j + 1, 255));
                            }
                        }
                    }
                }
                earlier = made;
                frame.cutBase = made;
            }
            const auto changed = sim::changedRays(
                sim->stockBefore(static_cast<std::size_t>(target.op)), stock, true);
            cutBy = earlier->size() == changed.size()
                        ? *earlier
                        : std::vector<std::uint8_t>(changed.size(), 0);
            for (std::size_t k = 0; k < changed.size(); ++k) {
                if (changed[k]) {
                    cutBy[k] = static_cast<std::uint8_t>(std::min(target.op + 1, 255));
                }
            }
        }
        display.update(stock, part, cutting, true, hasOps ? &cutBy : nullptr, &starts);
    }
    frame.chunks = display.chunks();
    frame.comparison = display.comparison();
    frame.volume = stock.volume();
    frame.initialVolume = sim->initialStock.volume();

    return frame;
}

} // namespace ocam::view
