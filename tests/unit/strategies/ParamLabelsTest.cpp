// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// One wording per setting (#142): a parameter key is shown under one label in every strategy,
// and each of its choices under one label, so the same value reads the same in every toolpath.

#include <ocam/strategies/Common.hpp>

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using ocam::strategies::ParamDef;
using ocam::strategies::StrategyInfo;

namespace {

/// A key (or one choice of it) that means something else in some strategies: those strategies
/// have a label of their own, the same among them. With no strategies, the key is not checked
/// at all. Not for wording that merely drifted apart: give the key one label instead.
struct Exception {
    std::string_view key;
    std::string_view choice; ///< empty: the parameter's own label
    std::set<std::string_view> strategies;
    std::string_view reason;
};

const std::vector<Exception>& exceptions() {
    static const std::vector<Exception> list{
        // Renamed in every strategy by #141 ("Radial stock to leave", "Axial stock to leave");
        // left to it so that the two changes merge cleanly. Remove once #141 has landed.
        {"stock_to_leave_xy", {}, {}, "renamed by #141"},
        {"stock_to_leave_z", {}, {}, "renamed by #141"},
        // On the line next to one #141 renames: "Surface resolution" and "Ramp along path" as
        // everywhere else once #141 has landed.
        {"resolution", {}, {"rotary_pocket"}, "next to a line #141 changes"},
        {"entry", "ramp", {"rotary_contour"}, "next to a line #141 changes"},
        // Keys that mean something else in these strategies.
        {"angle", {}, {"spindle_transfer"}, "the sub-spindle's angle, not the passes'"},
        {"clearance",
         {},
         {"multiaxis_finish", "swarf5x"},
         "the gap the shank keeps from the part, not an air gap for moves"},
        {"depth",
         {},
         {"backbore", "backbore_interpolated"},
         "the counterbore's, beside the hole's"},
        {"depth", {}, {"turn_thread"}, "the thread's radial depth"},
        {"diameter", {}, {"backbore_interpolated"}, "the counterbore's, beside the hole's"},
        {"direction", {}, {"probe_check", "probe_surface"}, "where the probe moves, not a cut"},
        {"side", {}, {"trace2d", "rotary_contour"}, "beside a line, not inside or outside"},
        {"tolerance", {}, {"swarf5x"}, "how closely the walls are ruled, not a measurement's"},
        {"x", {}, {}, "each probing cycle names its own point: touch point, centre, corner"},
        {"y", {}, {}, "each probing cycle names its own point: touch point, centre, corner"},
        {"z", {}, {}, "each probing cycle names its own point or its measuring height"},
        {"cycle", "peck", {"tap"}, "peck tapping, not peck drilling"},
        {"feature", "bore", {"probe_check"}, "what the check measures, not how it touches"},
        {"feature", "boss", {"probe_check"}, "what the check measures, not how it touches"},
        {"feature", "pocket", {"probe_check"}, "what the check measures, not how it touches"},
        {"feature", "web", {"probe_check"}, "what the check measures, not how it touches"},
    };
    return list;
}

/// The exception that puts `strategy`'s `key` (or its choice) in a group of its own; nullptr
/// when none does (the strategy is compared with all the others).
const Exception* exceptionFor(std::string_view key, std::string_view choice,
                              std::string_view strategy) {
    for (const Exception& e : exceptions()) {
        if (e.key == key && e.choice == choice &&
            (e.strategies.empty() || e.strategies.contains(strategy))) {
            return &e;
        }
    }
    return nullptr;
}

/// key or key/choice -> group (an exception, or nullptr) -> label -> strategies.
using Labels =
    std::map<std::string, std::map<const Exception*, std::map<std::string, std::set<std::string>>>>;

std::string describe(const std::map<std::string, std::set<std::string>>& byLabel) {
    std::string text;
    for (const auto& [label, ids] : byLabel) {
        text += "\n  \"" + label + "\":";
        for (const std::string& id : ids) {
            text += " " + id;
        }
    }
    return text;
}

} // namespace

TEST_CASE("a parameter key has one label in every strategy", "[strategies][params]") {
    Labels labels;
    const auto add = [&](std::string_view key, std::string_view choice, const std::string& label,
                         const std::string& strategy) {
        const std::string name = choice.empty()
                                     ? std::string(key)
                                     : "choice " + std::string(choice) + " of " + std::string(key);
        labels[name][exceptionFor(key, choice, strategy)][label].insert(strategy);
    };
    for (const StrategyInfo& info : ocam::strategies::strategies()) {
        for (const ParamDef& def : info.params) {
            add(def.key, {}, def.label, info.id);
            for (const auto& [value, label] : def.choices) {
                add(def.key, value, label, info.id);
            }
        }
    }
    std::set<const Exception*> used;
    for (const auto& [name, groups] : labels) {
        for (const auto& [exception, byLabel] : groups) {
            used.insert(exception);
            if (exception && exception->strategies.empty()) {
                continue; // not checked
            }
            INFO(name << (exception ? " (" + std::string(exception->reason) + ")" : std::string())
                      << ":" << describe(byLabel));
            CHECK(byLabel.size() == 1);
        }
        // A group of its own only while its label is another than the others'.
        const auto others = groups.find(nullptr);
        for (const auto& [exception, byLabel] : groups) {
            if (!exception || exception->strategies.empty() || others == groups.end()) {
                continue;
            }
            INFO(name << ": the exception (" << exception->reason
                      << ") has the others' label; remove it");
            CHECK(byLabel.begin()->first != others->second.begin()->first);
        }
    }
    for (const Exception& e : exceptions()) {
        INFO("exception for " << e.key << " " << e.choice << " (" << e.reason
                              << ") matches nothing; remove it");
        CHECK(used.contains(&e));
    }
}
