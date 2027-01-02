// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OperationGroups.hpp"

#include <ocam/strategies/Common.hpp>

#include <QtGlobal>
#include <map>
#include <string>

namespace ocam::gui {

namespace {

// The headings, in the order every operation shows those it has (#372): Stock to leave, Levels,
// Passes (Clearing in 3D roughing), Entry, Linking, the operation's own (Chamfer, Feature,
// Thread, Position, Tabs, Tool axis), Accuracy. An operation with six rows or fewer has none.
constexpr const char* kStock = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Stock to leave");
constexpr const char* kLevels = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Levels");
constexpr const char* kPasses = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Passes");
constexpr const char* kClearing = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Clearing");
constexpr const char* kEntry = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Entry");
constexpr const char* kLinking = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Linking");
constexpr const char* kChamfer = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Chamfer");
constexpr const char* kFeature = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Feature");
constexpr const char* kThread = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Thread");
constexpr const char* kPosition = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Position");
constexpr const char* kTabs = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Tabs");
constexpr const char* kToolAxis = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Tool axis");
constexpr const char* kAccuracy = QT_TRANSLATE_NOOP("ocam::gui::PropertyPanel", "Accuracy");

using Keys = std::vector<std::string_view>;

// Rest machining's rows and smoothing's, the same in every operation that has them.
const Keys kRest = {"rest_machining", "rest_min_thickness", "rest_resolution"};
const Keys kSmoothing = {"smoothing", "smoothing_tolerance"};

/// `front`, then `more`.
Keys with(Keys front, const Keys& more) {
    front.insert(front.end(), more.begin(), more.end());
    return front;
}

SettingsGroup stock(Keys keys) {
    return {"stock", kStock, std::move(keys)};
}
SettingsGroup levels(Keys keys) {
    return {"levels", kLevels, std::move(keys)};
}
SettingsGroup passes(Keys keys) {
    return {"passes", kPasses, std::move(keys)};
}
SettingsGroup entry(Keys keys) {
    return {"entry", kEntry, std::move(keys)};
}
SettingsGroup linking(Keys keys) {
    return {"linking", kLinking, std::move(keys)};
}
SettingsGroup accuracy(Keys keys) {
    return {"accuracy", kAccuracy, std::move(keys)};
}
SettingsGroup toolAxis(Keys keys) {
    return {"toolAxis", kToolAxis, std::move(keys)};
}
/// Rows without a heading.
SettingsGroup plain(Keys keys) {
    return {{}, nullptr, std::move(keys)};
}

const Keys kFinishLeads = {"lead_in_radius", "vertical_lead_in", "lead_out_radius",
                           "vertical_lead_out"};

std::map<std::string, std::vector<SettingsGroup>, std::less<>> buildLayouts() {
    std::map<std::string, std::vector<SettingsGroup>, std::less<>> l;
    // Milling, 2D.
    l["facing"] = {plain({"stock_to_leave", "multiple_step_downs", "pattern", "angle", "overrun"})};
    l["pocket2d"] = {stock({"stock_to_leave_xy", "stock_to_leave_z"}),
                     levels({"multiple_step_downs", "order", "stay_down", "fine_step_down"}),
                     passes(with({"direction"}, kRest)),
                     entry({"entry", "ramp_angle", "helix_radius", "min_helix_radius"}),
                     accuracy(kSmoothing)};
    l["contour2d"] = {
        stock({"stock_to_leave_xy", "stock_to_leave_z"}),
        levels({"multiple_step_downs"}),
        passes({"passes", "pass_spacing", "spring_pass", "direction", "compensation"}),
        linking({"lead_radius", "lead_length", "vertical_lead_in", "vertical_lead_out"}),
        {"tabs",
         kTabs,
         {"tabs", "tab_placement", "tab_count", "tab_spacing", "tab_width", "tab_height",
          "tab_shape"}},
        accuracy(kSmoothing)};
    l["chamfer2d"] = {{"chamfer", kChamfer, {"width", "tip_offset", "direction"}},
                      linking({"lead_radius", "vertical_lead_in", "vertical_lead_out"}),
                      accuracy(kSmoothing)};
    l["trace2d"] = {passes({"side", "offset", "passes", "pass_spacing", "depth",
                            "multiple_step_downs", "follow_surface", "sample_step", "reverse"}),
                    entry({"entry", "ramp_angle"}), accuracy(kSmoothing)};
    l["plunge_rough"] = {
        plain({"stock_to_leave_xy", "stock_to_leave_z", "plunge_spacing", "stagger", "wall"})};
    l["bore"] = {plain({"stock_to_leave", "helix_pitch", "direction"})};
    l["threadmill"] = {
        {"thread", kThread, {"side", "hand", "pitch", "major_diameter", "radial_depth"}},
        passes({"form", "passes", "spring_pass", "direction"}),
        linking({"lead_radius"})};
    l["backbore_interpolated"] = {
        {"feature", kFeature, {"feature", "depth", "diameter", "chamfer_width", "chamfer_angle"}},
        passes({"helix_pitch", "direction", "clearance_below"})};
    l["backbore"] = {plain({"feature", "depth", "chamfer_width", "clearance_below", "shift",
                            "shift_direction", "orient_angle", "dwell"})};
    // Milling, 3D.
    l["zlevel_rough"] = {stock({"stock_to_leave_xy", "stock_to_leave_z"}),
                         levels({"fine_step_down", "flat_levels", "order"}),
                         {"clearing", kClearing,
                          with({"direction", "max_engagement", "load_limit", "min_path_radius",
                                "wall_pass", "min_piece_area"},
                               kRest)},
                         entry({"entry", "ramp_angle", "helix_radius", "min_helix_radius"}),
                         linking({"lead_radius", "max_stay_down", "retract_type"}),
                         accuracy(with({"resolution"}, kSmoothing))};
    l["parallel3d"] = {stock({"stock_to_leave"}),
                       passes(with({"pattern", "angle", "scallop_height"}, kRest)),
                       linking(kFinishLeads), accuracy(with({"sample_step"}, kSmoothing))};
    l["contour3d"] = {
        stock({"stock_to_leave"}),
        passes(with({"scallop_height", "max_step_down", "min_slope", "direction"}, kRest)),
        linking(kFinishLeads), accuracy(with({"resolution"}, kSmoothing))};
    l["waterline3d"] = {stock({"stock_to_leave"}), passes({"direction"}), linking(kFinishLeads),
                        accuracy(with({"resolution"}, kSmoothing))};
    l["pencil3d"] = {
        stock({"stock_to_leave"}),
        passes(
            with({"reference_diameter", "corner_angle", "offset_passes", "scallop_height"}, kRest)),
        linking(kFinishLeads), accuracy(with({"resolution"}, kSmoothing))};
    l["flat3d"] = {stock({"stock_to_leave_xy", "stock_to_leave_z"}),
                   passes(with({"max_slope", "direction", "bridge_openings", "bridge_max"}, kRest)),
                   entry({"entry", "ramp_angle"}), accuracy(with({"resolution"}, kSmoothing))};
    l["steep_shallow3d"] = {stock({"stock_to_leave"}),
                            passes(with({"threshold_angle", "overlap", "order", "steep_scallop",
                                         "shallow_scallop", "pattern", "angle", "direction"},
                                        kRest)),
                            linking(kFinishLeads),
                            accuracy(with({"resolution", "sample_step"}, kSmoothing))};
    l["edgebreak3d"] = {
        plain({"width", "tip_offset", "lead_length", "gouge_tolerance", "point_spacing"})};
    // Multi-axis.
    l["rotary_pocket"] = {plain({"stock_to_leave_xy", "stock_to_leave_z", "direction", "entry",
                                 "ramp_angle", "resolution"})};
    l["rotary_contour"] = {stock({"stock_to_leave_xy", "stock_to_leave_z"}),
                           passes({"side", "depth", "direction"}), entry({"entry", "ramp_angle"}),
                           linking({"lead_radius", "lead_length"})};
    l["multiaxis_finish"] = {
        stock({"stock_to_leave"}), passes({"pattern", "angle", "scallop_height"}),
        toolAxis({"axis_mode", "lead_angle", "tilt_angle", "fixed_azimuth", "fixed_tilt", "point_x",
                  "point_y", "point_z", "max_tilt", "clearance"}),
        accuracy({"sample_step"})};
    l["swarf5x"] = {stock({"stock_to_leave"}), passes({"depth_passes", "axis_offset", "direction"}),
                    toolAxis({"max_tilt", "clearance"}), linking({"lead_distance"}),
                    accuracy({"tolerance"})};
    // Probing: what is probed and where, then how.
    const Keys probe = {"feature",  "direction",  "axis",        "corner",   "x",
                        "y",        "z",          "width",       "diameter", "inset",
                        "approach", "overtravel", "work_offset", "tolerance"};
    for (const char* id :
         {"probe_surface", "probe_width", "probe_circle", "probe_corner", "probe_check"}) {
        l[id] = {plain(probe)};
    }
    // Turning.
    const Keys turning = {"side",         "pattern",          "compensation",     "direction",
                          "stock",        "stock_to_leave_x", "stock_to_leave_z", "retract",
                          "profile_pass", "spring_pass",      "back_limit"};
    for (const char* id : {"turn_rough", "turn_finish", "turn_soft_jaws"}) {
        l[id] = {plain(turning)};
    }
    l["turn_thread"] = {{"thread",
                         kThread,
                         {"side", "hand", "pitch", "starts", "major_diameter", "depth", "taper"}},
                        {"position", kPosition, {"start_offset", "length", "lead_in"}},
                        passes({"passes", "spring_passes", "stock"})};
    return l;
}

} // namespace

const std::vector<SettingsGroup>& settingsGroups(std::string_view type) {
    static const auto layouts = buildLayouts();
    static const std::vector<SettingsGroup> none;
    const auto it = layouts.find(type);
    return it == layouts.end() ? none : it->second;
}

bool isCollisionParam(std::string_view key) {
    return key == strategies::kCollisionKey || key == strategies::kHolderClearanceKey ||
           key == strategies::kCheckShankKey;
}

} // namespace ocam::gui
