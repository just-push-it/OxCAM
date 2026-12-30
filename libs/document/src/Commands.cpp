// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ocam/document/Commands.hpp"

#include "Edits.hpp"
#include "Queries.hpp"
#include "ocam/document/Formulas.hpp"
#include "ocam/document/ProjectLock.hpp"

#include <ocam/foundation/Cancel.hpp>
#include <ocam/foundation/Progress.hpp>
#include <ocam/strategies/Common.hpp>
#include <ocam/tooling/ToolLibrary.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>

namespace ocam::document::commands {

namespace {

using QueryFn = std::function<Json(const Document&, const Json&)>;
using EditFn = std::function<Json(Document&, const Json&)>;
using LibraryFn = std::function<Json(tooling::ToolLibrary&, const Json&)>;

struct Entry {
    CommandInfo info;
    QueryFn query;
    EditFn edit;       ///< Project edits and document actions.
    LibraryFn library; ///< Tool-library commands (toollib.new has none: runLibrary makes the file).
};

Arg arg(std::string name, ArgType type, bool required, std::string help,
        std::vector<std::string> choices = {}) {
    return Arg{std::move(name), type, required, std::move(help), std::move(choices)};
}

const std::vector<std::string> kFaceKinds{"plane", "cylinder", "cone", "sphere", "surface"};
const std::vector<std::string> kEdgeKinds{"line", "circle", "curve"};
const std::vector<std::string> kSides{"default", "inside", "outside", "left", "right"};

void addEdit(std::vector<Entry>& r, std::string name, std::string label, std::string help,
             std::vector<Arg> args, EditFn fn, std::vector<std::string> oneOf = {}) {
    r.push_back({{std::move(name), std::move(label), std::move(help), Kind::ProjectEdit,
                  std::move(args), std::move(oneOf)},
                 {},
                 std::move(fn)});
}

// The pattern folder.add and folder.set take (DL-0121).
std::string patternHelp() {
    return "A pattern of its operations (mills only). Linear: {type: \"linear\", direction1: "
           "{axis, flip, count, spacing, spacing_is}, direction2: {...} (optional, a grid)}; "
           "axis is x, y or z (the setup's WCS) or the id of a straight edge or flat face (its "
           "normal), flip goes the other way, count is the instances along it with the first "
           "(default 2), spacing in mm between neighbours (spacing_is \"between\", default) or "
           "from the first to the last (\"total\"). Instances are numbered along direction1 "
           "first. Circular: {type: \"circular\", axis, centre, count, angle, equal_spacing, "
           "direction}; axis is z (the setup's Z through centre [x, y] mm), rotary (the 4th "
           "axis, the WCS X axis: each instance is indexed on A) or the id of a cylindrical "
           "face or circular edge; angle in degrees between neighbours, or with equal_spacing "
           "the total (360: all round); direction clockwise or anticlockwise (default), seen "
           "from the axis's positive end. Both: skip, instance numbers not machined (instance "
           "1 is the operations as they are, always machined); order by_operation (each "
           "operation at every instance, fewer tool changes; default) or by_instance. Pattern "
           "folders nest.";
}

// The arguments operation.add and operation.set share.
std::vector<Arg> operationArgs() {
    return {
        arg("name", ArgType::String, false, "Its name."),
        arg("comment", ArgType::String, false, "A comment (written to the NC program)."),
        arg("enabled", ArgType::Boolean, false, "Whether it is generated and posted."),
        arg("tool", ArgType::String, false,
            "The tool: id, unique name, T<number> or \"T<number> <name>\"; \"\" for none. A new "
            "tool brings its first cutting preset."),
        arg("preset", ArgType::String, false,
            "The tool's cutting preset: id or unique name; \"\" for none."),
        arg("parameters", ArgType::Object, false,
            "Strategy parameters as {key: value}, in the units the editor shows (mm, degrees, "
            "m/min, mm/min); null unsets one (its default applies). Each is checked against "
            "the strategy's definition: see parameters_by_type in describe_command."),
        arg("preset_overrides", ArgType::Object, false,
            "Values of this operation in place of its preset's, as operation.get names them "
            "(surface_speed_m_min, feed_per_tooth_mm, axial_depth_mm, radial_depth_mm, "
            "plunge_feed_mm_min, ramp_feed_mm_min, lead_feed_mm_min, ...); null removes one. "
            "A turning tool's feed is feed_per_rev_mm, any other tool's feed_per_tooth_mm (a "
            "drill's derived feed_per_rev_mm is that times its flutes). Values are 0 or more; "
            "generation refuses a speed or feed of 0 where it needs one. coolant: a name (off, "
            "flood, mist, air, through_tool, air_through_spindle, mql, vacuum) or a set of them "
            "(an array, or names joined with \"+\"), one of the setup's machine's coolant options "
            "(setup.get)."),
        arg("heights", ArgType::Object, false,
            "{clearance|retract|feed|top|bottom: {from, offset, shape}}: from is stock_top, "
            "stock_bottom, part_top, part_bottom, geometry, origin, clearance, retract, "
            "top_height, picked, hole_top or hole_bottom; offset in mm; shape a geometry id for "
            "picked. null puts a height back to the operation's default."),
        arg("limits", ArgType::Object, false,
            "{front|back: {from, offset, end, shape}}: Front and Back limits along the rotary "
            "axis of rotary_pocket, rotary_contour and multiaxis_finish (DL-0108); the Back is "
            "the workholding's end. from is part_front, part_back, stock_front, stock_back, "
            "workholding, origin or picked; offset in mm into the range; end open (the tool runs "
            "out past it) or stop (the tool's edge stays inside); shape a geometry id for picked. "
            "null puts a limit back to a new operation's."),
        arg("start_point", ArgType::String, false,
            "A vertex or edge id where the cut starts; \"\" for none."),
        arg("tool_orientation", ArgType::Object, false,
            "{x_axis, z_axis, work_offset} or {tilt, lean, spin, work_offset}: the setup's WCS "
            "turned about its origin (degrees: tilt about X, then lean about the tilted Y, then "
            "spin about the tool axis); {} for the setup's."),
        arg("boundary_sketch", ArgType::String, false,
            "The sketch (id or unique name) whose closed profiles are the machining boundary "
            "while the boundary parameter is \"sketch\"; \"\" for none."),
        arg("formulas", ArgType::Object, false,
            "Formulas of the operation's numeric fields, {field: formula}; null removes one "
            "(issue #191). A field is a parameter's key, preset_overrides.<surface_speed|"
            "spindle_rpm|feed_per_tooth|feed_per_rev|feed_rate|plunge_feed|ramp_feed|lead_feed|"
            "link_feed|pull_feed|lead_feed_per_rev|part_off_end_feed|axial_depth|radial_depth>, "
            "heights.<clearance|retract|feed|top|bottom> or limits.<front|back> (the offsets). "
            "A formula has numbers, + - * / ^, parentheses, min max abs sqrt round floor ceil "
            "sin cos tan atan (degrees), pi, lengths with a unit (0.01in), and variables: "
            "#tool_diameter, #tool_corner_radius, #tool_flutes, #tool_flute_length, "
            "#tool_length, #tool_tip_angle, #tool_pitch, #tool_width, #spindle_rpm, "
            "#surface_speed, "
            "#feed_per_tooth, #feed_rate, #plunge_feed, #ramp_feed, #axial_depth, "
            "#radial_depth and the operation's numeric parameters by key (#peck_depth). Values "
            "are in the project's display unit, as the fields show them; the field's value is "
            "the result rounded to its decimals, recomputed when an input changes. A value given "
            "for a field with a formula (in parameters or preset_overrides) replaces the "
            "formula. One that cannot be evaluated is listed in formula_problems, and "
            "generation refuses the operation."),
    };
}

std::vector<Arg> geometryArgs() {
    return {
        arg("set", ArgType::StringList, false,
            "Geometry ids to select, in place of what is selected. A hole id (h) selects its "
            "first wall face, as a click does."),
        arg("add", ArgType::StringList, false, "Geometry ids to add to the selection."),
        arg("remove", ArgType::StringList, false, "Geometry ids to take out of the selection."),
        arg("clear", ArgType::Boolean, false, "Clear the selection first."),
        arg("same_size_as", ArgType::String, false,
            "A hole (or a wall face of one): add every hole of its size the tool can enter "
            "along the operation's tool axis, as the GUI's Select same size does."),
        arg("same_z", ArgType::Boolean, false, "With same_size_as: only holes at its height."),
        arg("loop_of", ArgType::String, false,
            "An edge id: add the outline it is on, as a click on it in the GUI does (the loop of "
            "the flat face across the tool axis that has it; for a wrapped operation, first its "
            "loop on a cylinder about the rotary axis)."),
        arg("loop_face", ArgType::String, false,
            "With loop_of: take the loop of this face (a face id) that has the edge instead."),
        arg("side", ArgType::String, false,
            "Which side of the selected geometry the tool cuts (contours): inside or outside a "
            "closed one, left or right of an open one (DL-0109).",
            kSides),
        arg("open", ArgType::Boolean, false,
            "The edges set or added make one open contour, in the order given, as the GUI's "
            "open mode picks them (DL-0109)."),
    };
}

std::vector<std::string> toolTypes() {
    std::vector<std::string> v;
    for (const tooling::ToolType t : tooling::allToolTypes()) {
        v.emplace_back(tooling::toString(t));
    }
    return v;
}

std::vector<Arg> with(std::vector<Arg> front, const std::vector<Arg>& more) {
    front.insert(front.end(), more.begin(), more.end());
    return front;
}

void addEdits(std::vector<Entry>& r) {
    namespace e = edits;
    addEdit(
        r, "project.set", "Edit project",
        "Sets the project's name, display unit, notes, part, material or programmer.",
        {arg("name", ArgType::String, false, "The project's name."),
         arg("display_unit", ArgType::String, false, "The unit the GUI shows lengths in.",
             {"mm", "in"}),
         arg("notes", ArgType::String, false, "Notes kept with the project."),
         arg("part", ArgType::String, false, "The part, as setup sheets show it."),
         arg("material", ArgType::String, false, "The part's material, as setup sheets show it."),
         arg("programmer", ArgType::String, false,
             "Who programmed the project, as setup sheets show it.")},
        e::projectSet);
    // Project variables (issue #302): names its operations' formulas use after '#'. Renaming
    // or deleting one leaves the formulas that use it as they are, with their fields' problem.
    const std::string valueHelp =
        "Its value: a number in the project's display unit, or a length with its unit right "
        "after it (\"0.2mm\", \"0.01in\").";
    const std::string formulaHelp =
        "Its formula (DL-0126), of the other project variables and the models' variables "
        "(#part_size_x, #<model>_size_x, ...); its value is then what it computes. \"\" removes "
        "it.";
    addEdit(r, "variable.add", "Add variable",
            "Adds a variable to the project, for its formulas (#name): a value, or a formula. A "
            "built-in variable's name is refused.",
            {arg("name", ArgType::String, true,
                 "Its name, without '#': a letter or '_', then letters, digits and '_'."),
             arg("value", ArgType::String, false, valueHelp),
             arg("formula", ArgType::String, false, formulaHelp)},
            e::variableAdd);
    addEdit(r, "variable.set", "Edit variable",
            "Renames a project variable or changes its value; the formulas that use it are "
            "evaluated again. Formulas with the old name are not changed.",
            {arg("variable", ArgType::String, true, "Its name."),
             arg("name", ArgType::String, false, "Its new name."),
             arg("value", ArgType::String, false, valueHelp + " A value replaces its formula."),
             arg("formula", ArgType::String, false, formulaHelp)},
            e::variableSet);
    addEdit(r, "variable.remove", "Delete variable",
            "Deletes a project variable. Formulas that use it are not changed: they cannot be "
            "evaluated until it is there again.",
            {arg("variable", ArgType::String, true, "Its name.")}, e::variableRemove);
    addEdit(r, "model.import", "Import model",
            "Imports a STEP (or other CAD) file into the project and returns the model with its "
            "ref and revision, for geometry ids.",
            {arg("path", ArgType::String, true, "The file to import."),
             arg("name", ArgType::String, false, "Its name (default: the file's)."),
             arg("fixture_of", ArgType::String, false,
                 "A setup (id or unique name) to add it to as a fixture.")},
            e::modelImport);
    addEdit(r, "model.replace", "Replace model",
            "Replaces a model's file with a revised one. References picked on it are matched "
            "again (DL-0005): the result lists those that moved to a new id and those not found "
            "(broken). Ids of the old revision are refused afterwards: query again.",
            {arg("model", ArgType::String, true, "The model's id or unique name."),
             arg("path", ArgType::String, true, "The revised file.")},
            e::modelReplace);
    addEdit(r, "model.remove", "Remove model",
            "Removes a model and every reference to it (setup parts, fixtures, stock, operation "
            "geometry, heights and start points picked on it).",
            {arg("model", ArgType::String, true, "The model's id or unique name.")},
            e::modelRemove);
    const std::vector<Arg> blankArgs{
        arg("size", ArgType::Point, false,
            "The stock's box: across the dovetail, along it, and its height with the tenon."),
        arg("tenon_width", ArgType::Number, false, "The tenon's width at the shoulder."),
        arg("tenon_depth", ArgType::Number, false, "From the shoulder down to the tenon's bottom."),
        arg("angle_a_deg", ArgType::Number, false,
            "The dovetail angle of the flank at -X, between the shoulder's plane and the flank: "
            "60 for a 60 degree dovetail (the figure its cutter is named by), 90 for a straight "
            "side."),
        arg("angle_b_deg", ArgType::Number, false,
            "The same for the flank at +X (model.add_dovetail_blank: as angle_a_deg when not "
            "given)."),
        arg("slot_width", ArgType::Number, false, "The locating slots' width along the dovetail."),
        arg("slot_offsets", ArgType::NumberList, false,
            "Each locating pin's centre from the stock's middle along the dovetail; [] for no "
            "slots. A slot is a half circle of slot_width about its pin, running straight out "
            "through the nearer side of the stock."),
        arg("slot_across", ArgType::NumberList, false,
            "Each pin's centre across the dovetail, from the tenon's middle towards +X, one "
            "per slot (default: 0, the middle; the slot then opens to +X).")};
    addEdit(r, "model.add_dovetail_blank", "Add dovetail blank",
            "Adds a model generated from values, not read from a file (DL-0113): a block with "
            "the tenon and the locating slots a dovetail fixture holds it by, the part of the "
            "job that prepares stock for the fixture. Its coordinates: X across the dovetail, Y "
            "along it, Z up, the origin at the middle of the tenon's bottom. With `setup`, the "
            "values and the placement are those of that setup's stock prepared for its dovetail "
            "holding, and the values given here replace them; without it, size, tenon_width, "
            "tenon_depth and angle_a_deg are required. model.set_dovetail_blank changes the "
            "values later.",
            with({arg("name", ArgType::String, false, "Its name (default: Dovetail blank)."),
                  arg("setup", ArgType::String, false,
                      "A setup (id or unique name) whose box stock is prepared for its dovetail "
                      "holding.")},
                 blankArgs),
            e::modelAddDovetailBlank);
    addEdit(
        r, "model.set_dovetail_blank", "Resize dovetail blank",
        "Makes a generated dovetail blank again from other values (those not given stay). "
        "While it keeps the same faces (the same number of slots, no step closing up), "
        "everything picked on it stays picked on the same face, edge or corner, and the "
        "operations follow after generating. Otherwise references are matched as by "
        "model.replace: the result lists those that moved and those not found (broken). Ids "
        "of the old revision are refused afterwards: query again.",
        with({arg("model", ArgType::String, true, "The blank's id or unique name.")}, blankArgs),
        e::modelSetDovetailBlank);
    addEdit(r, "model.set", "Edit model",
            "Renames a model or moves it in the project frame: its placement (origin and axes, "
            "mm; axes not unit or square to each other are made so). formulas sets its "
            "placement's fields from formulas, which can use the project variables and the "
            "models' variables: origin_x, origin_y, origin_z in the display unit, and "
            "rotation_x, rotation_y, rotation_z in degrees (turns about the project X, then Y, "
            "then Z). A field whose value the given origin or axes change loses its formula, "
            "unless that formula is given too.",
            {arg("model", ArgType::String, true, "The model's id or unique name."),
             arg("name", ArgType::String, false, "Its name."),
             arg("origin", ArgType::Point, false, "Where the model's origin goes."),
             arg("x_axis", ArgType::Point, false, "The direction of the model's X axis."),
             arg("z_axis", ArgType::Point, false, "The direction of the model's Z axis."),
             arg("formulas", ArgType::Object, false,
                 "Formulas of its placement's fields, by field key; null removes one.")},
            e::modelSet);

    const std::vector<Arg> setupFields{
        arg("name", ArgType::String, false, "Its name."),
        arg("model", ArgType::String, false, "The part: a model's id or unique name; \"\" none."),
        arg("machine", ArgType::String, false,
            "The machine's id (as the machines list names it); \"\" for none."),
        arg("work_offset", ArgType::Integer, false, "1 = G54, 2 = G55, ..., 7 = G54.1 P1."),
        arg("fixture_clearance", ArgType::Number, false,
            "How far toolpaths keep from fixtures [mm]."),
        arg("stock", ArgType::Object, false,
            "The stock, merged into the setup's (the project file's stock object, schemas/"
            "project.v15.schema.json): e.g. {\"shape\": \"box\", \"size\": \"offset_from_part\", "
            "\"offset_side\": 2, \"offset_top\": 1}."),
        arg("formulas", ArgType::Object, false,
            "Formulas of the setup's numeric fields (DL-0126), {key: formula}, merged in (null "
            "removes one): stock_width, stock_length, stock_offset_side, wcs_offset_x, "
            "fixture_clearance, ... as setup.get lists its formula_fields. A formula may use the "
            "setup's fields by key (#stock_length), its part (#part_size_x, #part_min_z, ...) and "
            "the project's variables. A value given for a field with a formula replaces it."),
        arg("fields", ArgType::Object, false,
            "Any other fields of the setup as the project file has them (wcs, orientation, "
            "stock_axes, origin_from, clearance_height, ...), merged in (RFC 7386: null removes "
            "one). The stock, the workholding and the placement lie along stock_axes, not the "
            "WCS: turning the WCS moves none of them."),
    };
    addEdit(r, "setup.add", "Add setup",
            "Adds a setup, on the first model unless another (or \"\") is given, as the GUI's Add "
            "setup does, and returns it.",
            setupFields, e::setupAdd);
    addEdit(
        r, "setup.set", "Edit setup",
        "Sets a setup's part, machine, work offset, WCS, stock and other fields.",
        with({arg("setup", ArgType::String, true, "The setup's id or unique name.")}, setupFields),
        e::setupSet);
    addEdit(r, "setup.machine_coolant", "Edit machine coolants",
            "Sets the coolants of a setup's machine (DL-0116): the basic coolants it has and its "
            "custom coolant groups, each a name for a set of its basic coolants it runs together. "
            "An operation's coolant (preset_overrides.coolant) must be one of the machine's "
            "options: off, one of its basic coolants, or a group's set. The project's copy of the "
            "machine changes (a built-in machine gets one), and so every setup on it.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("coolants", ArgType::StringList, false,
                 "Its basic coolants: flood, mist, air, through_tool, air_through_spindle, mql, "
                 "vacuum (off it always has)."),
             arg("groups", ArgType::ObjectList, false,
                 "Its groups, in place of the ones it has: [{\"name\": \"Flood + TSC\", "
                 "\"coolants\": [\"flood\", \"through_tool\"]}].")},
            e::setupMachineCoolant);
    addEdit(r, "setup.stock", "Edit stock",
            "Sets a setup's stock: the stock object of the project file, merged into the "
            "setup's.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("stock", ArgType::Object, true,
                 "e.g. {\"shape\": \"box\", \"size\": \"fixed\", \"box_size\": [100, 60, 25]}; "
                 "{\"shape\": \"from_setup\", \"source_setup\": <id>, "
                 "\"workholding_from_source\": true} also keeps that setup's workholding, jaws "
                 "and fixtures where they closed, and starts from its machine and placement.")},
            e::setupStock);
    addEdit(r, "setup.remove", "Delete setup", "Deletes a setup and its operations.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name.")},
            e::setupRemove);
    addEdit(r, "setup.duplicate", "Duplicate setup", "Copies a setup and its operations after it.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("name", ArgType::String, false, "The copy's name (default: \"<name> (copy)\").")},
            e::setupDuplicate);
    addEdit(r, "setup.move", "Move setup", "Moves a setup to another place in the program.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("index", ArgType::Integer, true, "Its new place (0 = first).")},
            e::setupMove);
    addEdit(r, "setup.workholding", "Set up workholding",
            "Chooses a setup's workholding: a template of the project (workholding), a jaw set "
            "for its chuck (jaw_set), or one from a workholding library file (library), and sets "
            "the setup's workholding fields (the project file's setup workholding object, "
            "merged in). \"\" for workholding takes it away, for jaw_set the jaws. Templates "
            "no setup uses any more are dropped.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("workholding", ArgType::String, false,
                 "A workholding template of the project (id or unique name); \"\" none."),
             arg("jaw_set", ArgType::String, false,
                 "A jaw set of the project for the setup's chuck; \"\" none."),
             arg("library", ArgType::String, false,
                 "A workholding library file to take the template (or jaw set) from."),
             arg("fields", ArgType::Object, false,
                 "Fields of the setup's workholding as the project file has them, merged in. In a "
                 "vise that takes parallels, parallel_height (mm, a multiple of its increment; 0 = "
                 "none) and parallel_thickness (mm, one of its) give the grip depth, and "
                 "grip_depth is refused. In a vise with soft jaws, soft_jaws is how they are cut: "
                 "gap (mm between the jaws while they are cut), clearance (mm all round the part) "
                 "and corner_relief (the diameter in mm of the cutter their inside corners are "
                 "relieved for; 0 = sharp), and moving_jaw (part_shape, or flat: one straight wall "
                 "across; not in a self-centring vise). setup.generate_soft_jaws cuts them."),
             arg("stops", ArgType::StringList, false,
                 "Soft jaws: ids of upright faces of the setup's part, at which the fixed jaw's "
                 "wall has the part's own size and so sets it along the jaws. They take the place "
                 "of the ones it has; [] none."),
             arg("keep_solid", ArgType::StringList, false,
                 "Soft jaws: ids of the stops, or of other upright faces of the part, where the "
                 "fixed jaw stays solid behind an overhang. Without this the jaw is cleared there "
                 "to pull straight back past the part, and such a stop is refused. The part then "
                 "goes in and out from above. They take the place of the ones it has; [] none."),
             arg("reliefs", ArgType::ObjectList, false,
                 "Soft jaws: corners relieved otherwise than corner_relief says, each {corner, "
                 "size, into}: the id of the part's upright edge there, or of its round face; the "
                 "cutter diameter in mm, 0 = sharp; and optionally the id of the face beside it "
                 "whose wall alone is cut into. Where the jaw has a point, size is how far along "
                 "each wall it is cut off, straight, and there is no into. They take the place of "
                 "the ones it has; [] none."),
             arg("walls", ArgType::ObjectList, false,
                 "Soft jaws: walls cut deeper, each {face, depth, from, to, start}: the id of the "
                 "part's upright face; the depth in mm, on top of clearance; optionally from and "
                 "to, mm along the face from its end nearest start ([x, y, z] in the part's own "
                 "coordinates; without it the end with the lower X, then Y, then Z), without them "
                 "all of it. They take the place of the ones it has; [] none.")},
            e::setupWorkholding);
    addEdit(
        r, "setup.generate_soft_jaws", "Generate soft jaws",
        "Cuts the part's shape into the soft jaws of the setup's vise (DL-0145), at its grip "
        "depth and with its soft_jaws settings (setup.workholding). The finished jaws and "
        "their blanks become models, the setup holds the part in the finished jaws, and a new "
        "setup before it, without operations, has the blanks as its stock and the jaws as its "
        "part. When the part, the grip depth, the blanks or a setting changes, the jaws stay "
        "as they were cut and are out of date (out_of_date) until this is run again: it makes "
        "them again in place, and the result lists what was picked on them that moved and "
        "that was not found (broken).",
        {arg("setup", ArgType::String, true, "The setup that holds the part (id or unique name).")},
        e::setupGenerateSoftJaws);

    addEdit(r, "tool.add", "Add tool",
            "Adds a tool to the project as the GUI's New tool does: its starting sizes and a "
            "Default cutting preset, all returned. fields sets any of them.",
            {arg("type", ArgType::String, true, "The tool type.", toolTypes()),
             arg("number", ArgType::Integer, false, "Its tool number (default: the next free)."),
             arg("diameter", ArgType::Number, false, "Its diameter [mm]."),
             arg("name", ArgType::String, false, "Its name."),
             arg("fields", ArgType::Object, false,
                 "Fields of the tool as a tool library has them, merged in.")},
            e::toolAdd);
    addEdit(r, "tool.set", "Edit tool",
            "Sets a tool's fields (its tool-library form, merged in: null removes one).",
            {arg("tool", ArgType::String, true, "The tool."),
             arg("name", ArgType::String, false, "Its name."),
             arg("number", ArgType::Integer, false, "Its tool number."),
             arg("fields", ArgType::Object, false, "Fields of the tool, merged in.")},
            e::toolSet);
    addEdit(r, "tool.remove", "Delete tool",
            "Deletes a tool; operations that used it have no tool afterwards.",
            {arg("tool", ArgType::String, true, "The tool.")}, e::toolRemove);
    addEdit(r, "tool.from_library", "Add tool from library",
            "Copies a tool (and its holder) from a tool library file into the project.",
            {arg("library", ArgType::String, true, "The tool library file."),
             arg("tool", ArgType::String, true, "The tool in it: id, name or T<number>."),
             arg("number", ArgType::Integer, false, "Its number in the project.")},
            e::toolFromLibrary);
    addEdit(r, "preset.add", "Add preset",
            "Adds a cutting preset to a tool, starting from the tool's Default values, and "
            "returns the tool.",
            {arg("tool", ArgType::String, true, "The tool."),
             arg("name", ArgType::String, false, "The preset's name."),
             arg("fields", ArgType::Object, false,
                 "Fields of the preset as a tool library has them (surface_speed m/min, "
                 "feed_per_tooth mm, ...), merged in.")},
            e::presetAdd);
    addEdit(r, "preset.set", "Edit preset", "Sets fields of a tool's cutting preset.",
            {arg("tool", ArgType::String, true, "The tool."),
             arg("preset", ArgType::String, true, "The preset's id or unique name."),
             arg("name", ArgType::String, false, "Its name."),
             arg("fields", ArgType::Object, false, "Fields of the preset, merged in.")},
            e::presetSet);

    // What a project carries besides its setups (ADR-0010 phase 5), each in its file's own form.
    const auto items = [&](const std::string& noun, const std::string& key, const std::string& what,
                           std::vector<Arg> addArgs, EditFn add, EditFn set, EditFn remove) {
        addArgs.push_back(arg("fields", ArgType::Object, false,
                              "The " + noun + " in " + what + " form" +
                                  (key == "id" ? " (an id is made when it has none)." : ".")));
        addEdit(r, noun + ".add", "Add " + noun, "Adds a " + noun + " to the project.",
                std::move(addArgs), std::move(add));
        std::vector<Arg> setArgs{
            arg(noun, ArgType::String, true, "The " + noun + " (" + key + " or unique name).")};
        if (key == "id") { // a post is named by its file
            setArgs.push_back(arg("name", ArgType::String, false, "Its name."));
        }
        setArgs.push_back(arg("fields", ArgType::Object, false, "Fields to merge in."));
        addEdit(r, noun + ".set", "Edit " + noun,
                "Sets fields of a " + noun + " of the project: " + what +
                    " form, merged in (RFC 7386).",
                std::move(setArgs), std::move(set));
        addEdit(
            r, noun + ".remove", "Delete " + noun, "Deletes a " + noun + " no setup or tool uses.",
            {arg(noun, ArgType::String, true, "The " + noun + " (" + key + " or unique name).")},
            std::move(remove));
    };
    items("holder", "id", "a tool library file's holders", {}, e::holderAdd, e::holderSet,
          e::holderRemove);
    items("machine", "id", "a machine file's",
          {arg("library", ArgType::String, false, "A machine file to add (with its models).")},
          e::machineAdd, e::machineSet, e::machineRemove);
    items("post", "file", "{\"file\": its file name, \"source\": its JavaScript}",
          {arg("path", ArgType::String, false, "A post file (.js) to copy into the project.")},
          e::postAdd, e::postSet, e::postRemove);
    items("snippet", "id",
          "a snippet library file's (DL-0122; with its \"id\", the library file's name without "
          "\".json\")",
          {}, e::snippetAdd, e::snippetSet, e::snippetRemove);
    items("workholding", "id", "a workholding file's template",
          {arg("library", ArgType::String, false,
               "A workholding library file to add (with its bodies).")},
          e::workholdingAdd, e::workholdingSet, e::workholdingRemove);
    items("fitting", "id", "a lathe fitting file's",
          {arg("source", ArgType::String, false,
               "A fitting (id or name) to add, from library, else from the built-in examples."),
           arg("library", ArgType::String, false, "A folder of lathe fittings.")},
          e::fittingAdd, e::fittingSet, e::fittingRemove);
    {
        // The inspection plan and the parts measured against it (DL-0124).
        const std::string form =
            "{number (from 1; a new one takes the highest + 1), type (diameter, radius, distance, "
            "angle or note), nominal (mm, degrees for an angle), "
            "tolerance: {form: symmetric|deviations|limits, plus (symmetric), upper and lower "
            "(signed deviations, or the limits)}, method}";
        const Arg features =
            arg("features", ArgType::StringList, false,
                "The features measured, as geometry ids (faces, edges or vertices; a hole by its "
                "wall): one, or two for a distance or an angle (a distance on one hole's wall is "
                "its depth). With features or type "
                "changed and no nominal in fields, the nominal is taken from the model where the "
                "type gives one.");
        addEdit(r, "characteristic.add", "Add characteristic",
                "Adds a characteristic to the project's inspection plan. Its fields: " + form + ".",
                {arg("fields", ArgType::Object, false, "Its fields."), features},
                e::characteristicAdd);
        addEdit(r, "characteristic.set", "Edit characteristic",
                "Sets fields of a characteristic of the inspection plan, merged in (RFC 7386): " +
                    form + ".",
                {arg("characteristic", ArgType::String, true,
                     "The characteristic (id or unique number)."),
                 arg("fields", ArgType::Object, false, "Fields to merge in."), features},
                e::characteristicSet);
        addEdit(r, "characteristic.remove", "Delete characteristic",
                "Deletes a characteristic of the inspection plan, and the parts' values for it.",
                {arg("characteristic", ArgType::String, true,
                     "The characteristic (id or unique number).")},
                e::characteristicRemove);
        const std::string partForm =
            "{serial, date (yyyy-mm-dd), inspector, values: [{characteristic: its id, value "
            "(mm, degrees for an angle)} or {characteristic, accepted: true|false} for a note]}";
        addEdit(
            r, "inspected_part.add", "Add inspected part",
            "Records a part measured against the inspection plan. Its fields: " + partForm + ".",
            {arg("fields", ArgType::Object, true, "Its fields (an id is made when it has none).")},
            e::inspectedPartAdd);
        addEdit(r, "inspected_part.set", "Edit inspected part",
                "Sets fields of a recorded part, merged in (RFC 7386; values is replaced as a "
                "whole): " +
                    partForm + ".",
                {arg("inspected_part", ArgType::String, true, "The part (id or unique serial)."),
                 arg("fields", ArgType::Object, false, "Fields to merge in.")},
                e::inspectedPartSet);
        addEdit(r, "inspected_part.remove", "Delete inspected part", "Deletes a recorded part.",
                {arg("inspected_part", ArgType::String, true, "The part (id or unique serial).")},
                e::inspectedPartRemove);
    }
    {
        const std::string what = "the project file's sketches";
        const Arg face = arg("face", ArgType::String, false,
                             "A planar face (a face id) to put the sketch's plane on; the plane "
                             "follows the face when the model changes.");
        addEdit(r, "sketch.add", "Add sketch",
                "Adds a boundary sketch (DL-0105): on a planar face, or on the plane in fields "
                "(the project's XY plane when neither is given), solved. Its fields are {name, "
                "plane: {origin, x_axis, z_axis}, entities: [{id, shape: point|line|circle|arc, "
                "at: [x, y] (a point), points: [point ids] (a line's start and end, a circle's "
                "centre, an arc's centre, start and end counter-clockwise), radius (a circle), "
                "construction}], constraints: [{id, kind, refs: [entity ids], value (a "
                "dimension: mm, or radians for an angle)}]} in mm on the plane; ids from 1, "
                "unique in the sketch.",
                {arg("name", ArgType::String, false, "Its name."), face,
                 arg("fields", ArgType::Object, false, "The sketch in " + what + " form.")},
                e::sketchAdd);
        addEdit(r, "sketch.set", "Edit sketch",
                "Sets fields of a sketch (" + what +
                    " form, merged in, RFC 7386: a list is replaced whole) and solves it.",
                {arg("sketch", ArgType::String, true, "The sketch (id or unique name)."),
                 arg("name", ArgType::String, false, "Its name."), face,
                 arg("fields", ArgType::Object, false, "Fields to merge in.")},
                e::sketchSet);
        addEdit(r, "sketch.remove", "Delete sketch", "Deletes a sketch no operation uses.",
                {arg("sketch", ArgType::String, true, "The sketch (id or unique name).")},
                e::sketchRemove);
    }

    addEdit(
        r, "operation.add", "Add operation",
        "Adds an operation at the end of a setup, as the GUI's Add operation does (the first "
        "suitable tool and its first preset, measured heights) with the values given, and "
        "returns it with every value it uses.",
        with(with({arg("setup", ArgType::String, true, "The setup's id or unique name."),
                   arg("type", ArgType::String, true, "The strategy (see parameters_by_type).")},
                  operationArgs()),
             {arg("geometry", ArgType::Object, false,
                  "Its geometry, as operation.geometry takes it: {set, add, same_size_as, "
                  "same_z, side}.")}),
        e::operationAdd);
    addEdit(
        r, "operation.set", "Edit operation",
        "Sets an operation's name, tool, preset, parameters, overrides, heights and more.",
        with(with({arg("operation", ArgType::String, true, "The operation's id or unique name."),
                   arg("type", ArgType::String, false, "Change its strategy.")},
                  operationArgs()),
             {arg("fields", ArgType::Object, false,
                  "Fields of the operation as the project file has them (internal units: "
                  "mm, mm/s, radians where the file has them; geometry as shape "
                  "references), merged in first (RFC 7386: null removes one). The other "
                  "arguments apply after it.")}),
        e::operationSet);
    addEdit(r, "operation.geometry", "Select geometry",
            "Selects an operation's geometry by ids from model.faces, model.edges and "
            "model.holes.",
            with({arg("operation", ArgType::String, true, "The operation's id or unique name.")},
                 geometryArgs()),
            e::operationGeometry);
    addEdit(r, "operation.move", "Move operation",
            "Moves an operation in front of another operation or folder (before), into a folder "
            "(at its end), or to position index of the setup's operations (from 0, counted before "
            "the move; past the end appends), in its setup or another. In front of an item it "
            "goes into that item's folder; at an index it stays in its folder unless folder is "
            "given (a folder's operations follow one another, so the index is kept within it); "
            "moved to another setup without a folder it goes to the top level. Moved to another "
            "setup, what it picked on the models stays where it is on the part and its heights "
            "are measured in that setup; a tool orientation of its own is turned to keep its "
            "direction on the part. When its tool axis would change on the part, or it refers to "
            "a model that setup does not hold, it is turned off and the result's notes say why. "
            "Several moves in a batch are one undo step.",
            {arg("operation", ArgType::String, true, "The operation's id or unique name."),
             arg("index", ArgType::Integer, false, "Its new place (or before, or folder)."),
             arg("before", ArgType::String, false,
                 "An operation or folder of the setup it goes to (id or unique name in it): it "
                 "goes in front of that one, in its folder."),
             arg("folder", ArgType::String, false,
                 "The folder of the setup it goes into (id or unique name in it; \"\" for the "
                 "top level): at its end, or at index."),
             arg("setup", ArgType::String, false, "Another setup to move it to.")},
            e::operationMove);
    addEdit(r, "operation.paste", "Paste operations",
            "Pastes copies of operations (the project file's operation objects, as the GUI's Copy "
            "puts them on the clipboard), and of folders, into a setup, with new ids, operations "
            "named as Duplicate names a copy: in front of another operation or folder (before), "
            "at index, else at the end of folder or of the setup. Those in a pasted folder stay "
            "in it. Into another setup than the one they were copied from, the rules of "
            "operation.move apply (notes say which are turned off and why).",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("operations", ArgType::ObjectList, true,
                 "The operations, as the project file has them (their folder refers to one of "
                 "folders, else they go where the paste goes)."),
             arg("folders", ArgType::ObjectList, false,
                 "Folders, as the setup's folders in the project file: {id, name, parent, "
                 "before}."),
             arg("from_setup", ArgType::String, true, "The id of the setup they were copied from."),
             arg("post_options", ArgType::Object, false,
                 "Their post option values, {operation id: {option: value}} (Setup's "
                 "post_options \"operations\"); kept when the setup posts with the same post."),
             arg("index", ArgType::Integer, false, "Where they go (from 0)."),
             arg("before", ArgType::String, false,
                 "An operation or folder of the setup (id or unique name in it): they go in front "
                 "of it, in its folder."),
             arg("folder", ArgType::String, false,
                 "The folder of the setup they go into (id or unique name in it; \"\" for the "
                 "top level).")},
            e::operationPaste);
    addEdit(r, "operation.duplicate", "Duplicate operation", "Copies an operation after it.",
            {arg("operation", ArgType::String, true, "The operation's id or unique name."),
             arg("name", ArgType::String, false, "The copy's name (default: \"<name> (copy)\").")},
            e::operationDuplicate);
    addEdit(r, "operation.remove", "Delete operation", "Deletes an operation.",
            {arg("operation", ArgType::String, true, "The operation's id or unique name.")},
            e::operationRemove);

    // Folders of a setup's operations in the project tree (#194). They only group the
    // operations: the setup's order of operations is still the machining order.
    addEdit(r, "folder.add", "New folder",
            "Adds a folder of operations to a setup (named \"Folder\", \"Folder 2\", ... unless "
            "name is given). Given operations or folders of the setup, it groups them: they go "
            "into it in their order, and it goes where the first of them was. Otherwise it is "
            "empty, in front of before or at the end of parent (or of the setup). Folders only "
            "group operations: the order they are machined in is the order the tree shows.",
            {arg("setup", ArgType::String, true, "The setup's id or unique name."),
             arg("name", ArgType::String, false, "Its name."),
             arg("parent", ArgType::String, false,
                 "The folder it goes into (id or unique name in the setup; \"\" for the top "
                 "level). Default: where the first grouped item is, else the top level."),
             arg("before", ArgType::String, false,
                 "An empty folder: the operation or folder of its parent it goes in front of."),
             arg("operations", ArgType::StringList, false,
                 "Operations of the setup to put in it (ids or unique names)."),
             arg("folders", ArgType::StringList, false,
                 "Folders of the setup to put in it (ids or unique names)."),
             arg("pattern", ArgType::Object, false, patternHelp())},
            e::folderAdd);
    addEdit(r, "folder.set", "Change folder",
            "Renames a folder or sets its pattern: a pattern folder machines its operations at "
            "every instance of a linear or circular pattern (DL-0121). Each operation is "
            "generated once, at instance 1; the other instances are copies of its toolpath, "
            "moved, checked against the fixtures and the part, simulated and posted in the "
            "folder's order. Feeds and speeds are the operation's at every instance.",
            {arg("folder", ArgType::String, true, "The folder's id or unique name."),
             arg("name", ArgType::String, false, "Its new name."),
             arg("pattern", ArgType::Object, false,
                 patternHelp() + " Only what is given changes (a new type starts from the "
                                 "defaults); {} or null makes it a plain folder again.")},
            e::folderSet);
    addEdit(r, "folder.rename", "Rename folder", "Renames a folder of operations.",
            {arg("folder", ArgType::String, true, "The folder's id or unique name."),
             arg("name", ArgType::String, true, "Its new name.")},
            e::folderRename);
    addEdit(r, "folder.remove", "Delete folder",
            "Deletes a folder of operations: with operations \"delete\" what is in it (its "
            "operations and folders) goes too; with \"keep\" what is in it moves up to where the "
            "folder was, in its order.",
            {arg("folder", ArgType::String, true, "The folder's id or unique name."),
             arg("operations", ArgType::String, true, "What becomes of what is in it.",
                 {"keep", "delete"})},
            e::folderRemove);
    addEdit(r, "folder.move", "Move folder",
            "Moves a folder with what is in it: in front of an operation or folder (before, in its "
            "folder), into another folder (parent, at its end), or to position index of the "
            "setup's operations, in its setup or another (setup). Its operations follow "
            "operation.move's rules.",
            {arg("folder", ArgType::String, true, "The folder's id or unique name."),
             arg("index", ArgType::Integer, false, "Its new place (or before, or parent)."),
             arg("before", ArgType::String, false,
                 "An operation or folder of the setup it goes to (id or unique name in it)."),
             arg("parent", ArgType::String, false,
                 "The folder it goes into (id or unique name in the setup; \"\" for the top "
                 "level)."),
             arg("setup", ArgType::String, false, "Another setup to move it to.")},
            e::folderMove);
    addEdit(r, "folder.duplicate", "Duplicate folder",
            "Copies a folder with its operations and folders after it; the operations are named "
            "as Duplicate names a copy.",
            {arg("folder", ArgType::String, true, "The folder's id or unique name."),
             arg("name", ArgType::String, false, "The copy's name (default: \"<name> (copy)\").")},
            e::folderDuplicate);
}

void addActions(std::vector<Entry>& r) {
    auto action = [&](std::string name, std::string label, std::string help,
                      std::vector<Arg> args) {
        r.push_back({{std::move(name),
                      std::move(label),
                      std::move(help),
                      Kind::DocumentAction,
                      std::move(args),
                      {}},
                     {},
                     {}});
    };
    action("project.new", "New project",
           "A new project, with a STEP file imported when given. Nothing is written until saved.",
           {arg("name", ArgType::String, false, "The project's name."),
            arg("model", ArgType::String, false, "A STEP file to import.")});
    action("undo", "Undo", "Undoes the last change; returns what it undid.", {});
    action("redo", "Redo", "Redoes the change last undone.", {});
    const Arg ignoreLock = arg("ignore_lock", ArgType::Boolean, false,
                               "Write even though another OxCAM holds the file's lock (one that "
                               "crashed on another computer). Default false.");
    const Arg overwrite =
        arg("overwrite", ArgType::Boolean, false,
            "Replace a file that is there: another file than the project's, or the project's "
            "own when another program saved it since it was opened. Default false.");
    action("save", "Save",
           "Saves the project to its file (or to path). Refused while another OxCAM has the "
           "file open, and over a file it did not write, unless overwrite.",
           {arg("path", ArgType::String, false, "Where to save (default: its file)."), ignoreLock,
            overwrite});
    action("save_as", "Save as",
           "Saves the project to another file, which it then is. Refused while another OxCAM "
           "has the file open, and over a file that is there, unless overwrite.",
           {arg("path", ArgType::String, true, "Where to save."), ignoreLock, overwrite});
}

void addLibraryCommands(std::vector<Entry>& r) {
    namespace e = edits;
    auto command = [&](std::string name, std::string label, std::string help, std::vector<Arg> args,
                       LibraryFn fn) {
        r.push_back({{std::move(name),
                      std::move(label),
                      std::move(help),
                      Kind::LibraryCommand,
                      std::move(args),
                      {}},
                     {},
                     {},
                     std::move(fn)});
    };
    command("toollib.new", "New tool library",
            "Makes a tool library file with no tools (refused when the file exists).",
            {arg("name", ArgType::String, false, "The library's name (default: the file's).")}, {});
    command("toollib.add", "Add tool",
            "Adds a tool to the library as the GUI's New tool does (its starting sizes and a "
            "Default preset), with the values given, and returns it; or a holder (holder).",
            {arg("type", ArgType::String, false, "The tool type.", toolTypes()),
             arg("number", ArgType::Integer, false, "Its tool number (default: the next free)."),
             arg("diameter", ArgType::Number, false, "Its diameter [mm]."),
             arg("name", ArgType::String, false, "Its name."),
             arg("fields", ArgType::Object, false,
                 "Fields of the tool as the library file has them (mm, m/min, mm/min, degrees), "
                 "merged in."),
             arg("holder", ArgType::Object, false,
                 "Instead of a tool: a holder as the library file has it (an id is made when it "
                 "has none).")},
            e::toollibAdd);
    command("toollib.set", "Edit tool",
            "Sets fields of a tool or a holder of the library (merged in, RFC 7386), or with "
            "neither the library's name or its folders. A tool's folder is its field 'folder' "
            "(names joined by '/').",
            {arg("tool", ArgType::String, false, "The tool: id, unique name or T<number>."),
             arg("holder", ArgType::String, false, "The holder: id or unique name."),
             arg("name", ArgType::String, false, "Its name (the library's with neither)."),
             arg("number", ArgType::Integer, false, "The tool's number."),
             arg("fields", ArgType::Object, false, "Fields to merge in."),
             arg("folders", ArgType::StringList, false,
                 "With neither: the library's folders (names joined by '/'). A folder with "
                 "tools in it stays.")},
            e::toollibSet);
    command("toollib.remove", "Delete tool",
            "Deletes a tool, or a holder no tool uses, from the library.",
            {arg("tool", ArgType::String, false, "The tool: id, unique name or T<number>."),
             arg("holder", ArgType::String, false, "The holder: id or unique name.")},
            e::toollibRemove);
}

std::vector<Entry> makeRegistry() {
    std::vector<Entry> r;
    r.push_back({{"project.get",
                  "Project",
                  "The project: its name and units, its models (with their revisions), tools and "
                  "setups, and its consistency problems; \"opened_notes\": what opening an older "
                  "file changed that should be checked (an operation that now cuts otherwise).",
                  Kind::Query,
                  {},
                  {}},
                 queries::projectGet});
    r.push_back({{"variable.list",
                  "Project variables",
                  "The project's variables (issue #302) that its operations' formulas use after "
                  "'#': each one's name, its value as typed and that value in the display unit.",
                  Kind::Query,
                  {},
                  {}},
                 queries::variableList});
    r.push_back({{"project.check",
                  "Check project",
                  "The project's consistency problems, and every pick (an operation's geometry, "
                  "start point or height, a setup's origin point) no face or edge of its model "
                  "matches any more, as after model.replace: where it is and the id it had.",
                  Kind::Query,
                  {},
                  {}},
                 queries::projectCheck});
    r.push_back({{"sketch.get",
                  "Sketch",
                  "A boundary sketch in its file form (DL-0105), with what solving it finds: "
                  "degrees of freedom, fully/under/over-constrained, the redundant and "
                  "conflicting constraints and the entities still free; and its closed profiles "
                  "(their count and area) and the ends of chains that do not close.",
                  Kind::Query,
                  {arg("sketch", ArgType::String, true, "The sketch's id or unique name.")},
                  {}},
                 queries::sketchGet});
    r.push_back({{"inspection.get",
                  "Inspection",
                  "The inspection plan (DL-0124) in its file form, each characteristic with its "
                  "lower and upper limits, and the recorded parts with each value's result and the "
                  "part's (pass, fail, or null while values are missing).",
                  Kind::Query,
                  {},
                  {}},
                 queries::inspectionGet});
    r.push_back({{"setup.get",
                  "Setup",
                  "A setup: machine, work offset, WCS, stock, part, fixtures, workholding and "
                  "its operations.",
                  Kind::Query,
                  {arg("setup", ArgType::String, true, "The setup's id or unique name.")},
                  {}},
                 queries::setupGet});
    r.push_back({{"operation.get",
                  "Operation",
                  "An operation with the values it uses: every parameter (set, or its default), "
                  "its heights, tool, cutting preset and overrides, the spindle speed and feeds "
                  "they give, and its selected geometry as ids.",
                  Kind::Query,
                  {arg("operation", ArgType::String, true, "The operation's id or unique name.")},
                  {}},
                 queries::operationGet});
    r.push_back(
        {{"model.faces",
          "Faces",
          "The faces of a model: id, kind, point, direction, radius and area. In the setup's WCS "
          "when a setup is given, else in the project frame. With near, nearest first.",
          Kind::Query,
          {arg("model", ArgType::String, true, "The model's id or unique name."),
           arg("setup", ArgType::String, false, "Give coordinates in this setup's WCS."),
           arg("kind", ArgType::String, false, "Only faces of this kind.", kFaceKinds),
           arg("near", ArgType::Point, false, "Sort by distance from this point [x, y, z] mm."),
           arg("limit", ArgType::Integer, false, "At most this many (default 200).")},
          {}},
         queries::modelFaces});
    r.push_back(
        {{"model.edges",
          "Edges",
          "The edges of a model: id, kind, point, direction, radius and length. In the setup's "
          "WCS when a setup is given, else in the project frame. With near, nearest first.",
          Kind::Query,
          {arg("model", ArgType::String, true, "The model's id or unique name."),
           arg("setup", ArgType::String, false, "Give coordinates in this setup's WCS."),
           arg("kind", ArgType::String, false, "Only edges of this kind.", kEdgeKinds),
           arg("on_face", ArgType::String, false, "Only the edges of this face (a face id)."),
           arg("near", ArgType::Point, false, "Sort by distance from this point [x, y, z] mm."),
           arg("limit", ArgType::Integer, false, "At most this many (default 200).")},
          {}},
         queries::modelEdges});
    r.push_back(
        {{"model.holes",
          "Holes",
          "The holes a tool can enter along the tool axis of a setup or an operation: id, entry "
          "point, direction, diameter, depth, bottom and wall faces, in that frame. With "
          "bosses, the bosses a tool can go around instead.",
          Kind::Query,
          {arg("setup", ArgType::String, false, "The setup's id or unique name."),
           arg("operation", ArgType::String, false,
               "The operation's id or unique name (its tool axis)."),
           arg("model", ArgType::String, false, "The model (default: the setup's part)."),
           arg("bosses", ArgType::Boolean, false, "Bosses instead of holes.")},
          {"setup", "operation"}},
         queries::modelHoles});
    addEdits(r);
    addActions(r);
    addLibraryCommands(r);
    return r;
}

const std::vector<Entry>& registry() {
    static const std::vector<Entry> entries = makeRegistry();
    return entries;
}

const Entry* findEntry(std::string_view name) {
    const auto& r = registry();
    const auto it =
        std::find_if(r.begin(), r.end(), [&](const Entry& e) { return e.info.name == name; });
    return it == r.end() ? nullptr : &*it;
}

std::string_view typeName(ArgType type) {
    switch (type) {
    case ArgType::String:
        return "a string";
    case ArgType::Number:
        return "a number";
    case ArgType::Integer:
        return "an integer from -2147483648 to 2147483647";
    case ArgType::Boolean:
        return "true or false";
    case ArgType::Point:
        return "a point [x, y, z]";
    case ArgType::Object:
        return "an object";
    case ArgType::StringList:
        return "an array of strings";
    case ArgType::NumberList:
        return "an array of numbers";
    case ArgType::ObjectList:
        return "an array of objects";
    }
    return "a value";
}

bool hasType(const Json& value, ArgType type) {
    switch (type) {
    case ArgType::String:
        return value.is_string();
    case ArgType::Number:
        return value.is_number() && std::isfinite(value.get<double>());
    case ArgType::Integer:
        // As JSON Schema: 200.0 is an integer too. And one that fits an int, as the edits read
        // it.
        if (value.is_number_unsigned()) {
            return value.get<std::uint64_t>() <=
                   static_cast<std::uint64_t>(std::numeric_limits<int>::max());
        }
        if (value.is_number_integer()) {
            const std::int64_t v = value.get<std::int64_t>();
            return v >= std::numeric_limits<int>::min() && v <= std::numeric_limits<int>::max();
        }
        return value.is_number_float() && std::isfinite(value.get<double>()) &&
               std::trunc(value.get<double>()) == value.get<double>() &&
               value.get<double>() >= std::numeric_limits<int>::min() &&
               value.get<double>() <= std::numeric_limits<int>::max();
    case ArgType::Boolean:
        return value.is_boolean();
    case ArgType::Point:
        return value.is_array() && value.size() == 3 &&
               std::all_of(value.begin(), value.end(), [](const Json& v) {
                   return v.is_number() && std::isfinite(v.get<double>());
               });
    case ArgType::Object:
        return value.is_object();
    case ArgType::StringList:
        return value.is_array() &&
               std::all_of(value.begin(), value.end(), [](const Json& v) { return v.is_string(); });
    case ArgType::NumberList:
        return value.is_array() && std::all_of(value.begin(), value.end(), [](const Json& v) {
                   return v.is_number() && std::isfinite(v.get<double>());
               });
    case ArgType::ObjectList:
        return value.is_array() &&
               std::all_of(value.begin(), value.end(), [](const Json& v) { return v.is_object(); });
    }
    return false;
}

Json argSchema(const Arg& a) {
    Json s{{"description", a.help}};
    switch (a.type) {
    case ArgType::String:
        s["type"] = "string";
        if (!a.choices.empty()) {
            s["enum"] = a.choices;
        }
        break;
    case ArgType::Number:
        s["type"] = "number";
        break;
    case ArgType::Integer:
        s["type"] = "integer";
        s["minimum"] = std::numeric_limits<int>::min();
        s["maximum"] = std::numeric_limits<int>::max();
        break;
    case ArgType::Boolean:
        s["type"] = "boolean";
        break;
    case ArgType::Point:
        s["type"] = "array";
        s["items"] = Json{{"type", "number"}};
        s["minItems"] = 3;
        s["maxItems"] = 3;
        break;
    case ArgType::Object:
        s["type"] = "object";
        break;
    case ArgType::StringList:
        s["type"] = "array";
        s["items"] = Json{{"type", "string"}};
        break;
    case ArgType::NumberList:
        s["type"] = "array";
        s["items"] = Json{{"type", "number"}};
        break;
    case ArgType::ObjectList:
        s["type"] = "array";
        s["items"] = Json{{"type", "object"}};
        break;
    }
    return s;
}

/// The ErrorCode as a stable name for JSON (ocam::toString gives words for people).
std::string_view codeName(ErrorCode code) {
    switch (code) {
    case ErrorCode::InvalidArgument:
        return "InvalidArgument";
    case ErrorCode::Io:
        return "Io";
    case ErrorCode::Parse:
        return "Parse";
    case ErrorCode::Unsupported:
        return "Unsupported";
    case ErrorCode::Cancelled:
        return "Cancelled";
    case ErrorCode::Internal:
        return "Internal";
    }
    return "Internal";
}

[[noreturn]] void refuse(const CommandInfo& command, std::string path, const std::string& message) {
    throw CommandError(ErrorCode::InvalidArgument, command.name, std::move(path), message);
}

} // namespace

std::string_view toString(Kind kind) noexcept {
    switch (kind) {
    case Kind::Query:
        return "query";
    case Kind::ProjectEdit:
        return "project_edit";
    case Kind::DocumentAction:
        return "document_action";
    case Kind::LibraryCommand:
        return "library_command";
    }
    return "query";
}

Json CommandInfo::schema() const {
    Json properties = Json::object();
    Json required = Json::array();
    for (const Arg& a : args) {
        properties[a.name] = argSchema(a);
        if (a.required) {
            required.push_back(a.name);
        }
    }
    Json s{{"$schema", "http://json-schema.org/draft-07/schema#"},
           {"type", "object"},
           {"properties", properties},
           {"additionalProperties", false}};
    if (!required.empty()) {
        s["required"] = required;
    }
    if (!oneOf.empty()) {
        Json alternatives = Json::array();
        for (const std::string& alternative : oneOf) {
            alternatives.push_back(Json{{"required", Json::array({alternative})}});
        }
        s["oneOf"] = alternatives;
    }
    return s;
}

const std::vector<CommandInfo>& catalog() {
    static const std::vector<CommandInfo> infos = [] {
        std::vector<CommandInfo> v;
        for (const Entry& e : registry()) {
            v.push_back(e.info);
        }
        return v;
    }();
    return infos;
}

const CommandInfo* findCommand(std::string_view name) {
    const auto& infos = catalog();
    const auto it = std::find_if(infos.begin(), infos.end(),
                                 [&](const CommandInfo& c) { return c.name == name; });
    return it == infos.end() ? nullptr : &*it;
}

namespace {

/// A strategy parameter as JSON Schema, in the units of the parameter object.
Json parameterSchema(const strategies::ParamDef& d) {
    std::string unit;
    Json s = Json::object();
    switch (d.kind) {
    case strategies::ParamKind::Boolean:
        s["type"] = "boolean";
        s["default"] = d.defaultValue != 0.0;
        break;
    case strategies::ParamKind::Choice: {
        s["type"] = "string";
        Json values = Json::array();
        for (const auto& [value, label] : d.choices) {
            values.push_back(value);
        }
        s["enum"] = values;
        s["default"] = d.defaultChoice;
        break;
    }
    case strategies::ParamKind::Integer:
        s["type"] = "integer";
        break;
    case strategies::ParamKind::Length:
        unit = "mm";
        break;
    case strategies::ParamKind::Angle:
        unit = "degrees";
        break;
    case strategies::ParamKind::Time:
        unit = "s";
        break;
    case strategies::ParamKind::SurfaceSpeed:
        unit = "m/min";
        break;
    case strategies::ParamKind::Feed:
        unit = "mm/min";
        break;
    case strategies::ParamKind::Area:
        unit = "mm2";
        break;
    }
    if (!s.contains("type")) {
        s["type"] = "number";
    }
    if (s["type"] == "number" || s["type"] == "integer") {
        s["minimum"] = d.min;
        s["maximum"] = d.max;
        if (d.kind == strategies::ParamKind::Integer) {
            s["default"] = std::lround(d.defaultValue);
        } else {
            s["default"] = d.defaultValue;
        }
    }
    std::string text = d.label;
    if (!unit.empty()) {
        text += " [" + unit + "]";
    }
    if (d.toolDefault) {
        text += ". Unset, it follows the tool (operation.get shows the value)";
    }
    if (!d.onlyWhen.key.empty()) {
        std::string values;
        for (const std::string& v : d.onlyWhen.values) {
            values += values.empty() ? v : " or " + v;
        }
        text += fmt::format(". Only when {} is {}", d.onlyWhen.key, values);
    }
    if (!d.help.empty()) {
        text += ". " + d.help;
    }
    // null unsets a parameter (the default, or the tool's value, again).
    return Json{{"description", text}, {"anyOf", Json::array({s, Json{{"type", "null"}}})}};
}

/// operation.add publishes the parameters of every strategy (ADR-0010 section 1).
Json parametersByType() {
    Json types = Json::object();
    for (const strategies::StrategyInfo& info : strategies::strategies()) {
        Json properties = Json::object();
        for (const strategies::ParamDef& d : info.params) {
            properties[d.key] = parameterSchema(d);
        }
        types[info.id] = Json{
            {"label", info.label},
            {"description", info.description},
            {"parameters",
             {{"type", "object"}, {"properties", properties}, {"additionalProperties", false}}}};
    }
    return types;
}

} // namespace

Json describe(const CommandInfo& command, bool details) {
    Json d{{"name", command.name},
           {"kind", toString(command.kind)},
           {"label", command.label},
           {"help", command.help},
           {"schema", command.schema()}};
    if (details && (command.name == "operation.add" || command.name == "operation.set")) {
        static const Json types = parametersByType();
        d["parameters_by_type"] = types;
    }
    return d;
}

Json catalogJson() {
    Json commands = Json::array();
    for (const CommandInfo& c : catalog()) {
        commands.push_back(describe(c, false));
    }
    return Json{{"commands_version", kCommandsVersion}, {"commands", commands}};
}

void checkArgs(const CommandInfo& command, const Json& args) {
    if (args.is_null()) {
        checkArgs(command, Json::object());
        return;
    }
    if (!args.is_object()) {
        refuse(command, "", fmt::format("the arguments of {} must be a JSON object", command.name));
    }
    for (const auto& [key, value] : args.items()) {
        const auto it = std::find_if(command.args.begin(), command.args.end(),
                                     [&](const Arg& a) { return a.name == key; });
        if (it == command.args.end()) {
            std::string known;
            for (const Arg& a : command.args) {
                known += known.empty() ? a.name : ", " + a.name;
            }
            refuse(command, "/" + key,
                   fmt::format("{} has no argument '{}'{}", command.name, key,
                               known.empty() ? std::string(" (it takes none)")
                                             : fmt::format(" (it takes {})", known)));
        }
        if (!hasType(value, it->type)) {
            refuse(command, "/" + key, fmt::format("{} must be {}", key, typeName(it->type)));
        }
        if (!it->choices.empty() && std::find(it->choices.begin(), it->choices.end(),
                                              value.get<std::string>()) == it->choices.end()) {
            std::string allowed;
            for (const std::string& c : it->choices) {
                allowed += allowed.empty() ? c : ", " + c;
            }
            refuse(command, "/" + key,
                   fmt::format("{} must be one of {}, not '{}'", key, allowed,
                               value.get<std::string>()));
        }
    }
    for (const Arg& a : command.args) {
        if (a.required && !args.contains(a.name)) {
            refuse(command, "/" + a.name, fmt::format("{} needs {}", command.name, a.name));
        }
    }
    if (!command.oneOf.empty()) {
        const auto given = std::count_if(command.oneOf.begin(), command.oneOf.end(),
                                         [&](const std::string& n) { return args.contains(n); });
        if (given != 1) {
            std::string names;
            for (const std::string& n : command.oneOf) {
                names += names.empty() ? n : " or " + n;
            }
            refuse(command, "", fmt::format("{} needs exactly one of {}", command.name, names));
        }
    }
}

Json query(const Document& doc, std::string_view name, const Json& args) {
    const Entry* e = findEntry(name);
    if (!e) {
        throw CommandError(ErrorCode::InvalidArgument, std::string(name), "",
                           fmt::format("no command '{}' (list them with 'commands')", name));
    }
    if (e->info.kind != Kind::Query) {
        throw CommandError(ErrorCode::InvalidArgument, e->info.name, "",
                           fmt::format("{} is not a query", e->info.name));
    }
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(e->info, given);
    return e->query(doc, given);
}

namespace {

const Entry& entryFor(std::string_view name) {
    const Entry* e = findEntry(name);
    if (!e) {
        throw CommandError(ErrorCode::InvalidArgument, std::string(name), "",
                           fmt::format("no command '{}' (list them with 'commands')", name));
    }
    return *e;
}

/// The names an edit changed (models, setups, operations, tools), old and new: problems name
/// what they are about, so a problem there before is the same one under its new name.
std::vector<std::pair<std::string, std::string>> renamed(const Project& was, const Project& now) {
    std::vector<std::pair<std::string, std::string>> names;
    const auto note = [&](const std::string& from, const std::string& to) {
        if (from != to) {
            names.emplace_back("'" + from + "'", "'" + to + "'");
        }
    };
    for (const ModelEntry& m : was.models) {
        if (const ModelEntry* n = now.findModel(m.id)) {
            note(m.name, n->name);
        }
    }
    for (const Setup& s : was.setups) {
        if (const Setup* n = now.findSetup(s.id)) {
            note(s.name, n->name);
        }
        for (const Operation& o : s.operations) {
            if (const Operation* n = now.findOperation(o.id)) {
                note(o.name, n->name);
            }
        }
    }
    for (const tooling::Tool& t : was.tools.tools) {
        for (const tooling::Tool& n : now.tools.tools) {
            if (n.id == t.id) {
                note(t.name, n.name);
            }
        }
    }
    return names;
}

/// Runs one project edit inside the transaction a caller opened. `checkProblems`: refused when
/// it adds a consistency problem (the GUI's property panel alone passes false).
Json runEdit(Document& doc, const Entry& e, const Json& args, bool checkProblems = true) {
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(e.info, given);
    if (!checkProblems) {
        return e.edit(doc, given);
    }
    // Problems by count: a second one like one already there is a problem added too.
    const Project was = doc.project();
    const std::vector<std::string> problems = was.validate();
    Json result = e.edit(doc, given);
    // A problem there before is the same under a new name of what it is about (a rename).
    const auto names = renamed(was, doc.project());
    std::map<std::string, int> before;
    for (std::string problem : problems) {
        for (const auto& [from, to] : names) {
            for (std::size_t at = problem.find(from); at != std::string::npos;
                 at = problem.find(from, at + to.size())) {
                problem.replace(at, from.size(), to);
            }
        }
        ++before[problem];
    }
    // An edit may not add a consistency problem (ADR-0010 section 1).
    std::string added;
    for (const std::string& problem : doc.project().validate()) {
        if (--before[problem] < 0) {
            added += added.empty() ? problem : "; " + problem;
        }
    }
    if (!added.empty()) {
        throw CommandError(
            ErrorCode::InvalidArgument, e.info.name, "",
            fmt::format("{} would make the project inconsistent: {}", e.info.name, added));
    }
    return result;
}

std::string pathText(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::filesystem::path pathArg(const Json& value) {
    const std::string text = value.get<std::string>();
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

Json historyJson(const Document& doc) {
    return Json{{"can_undo", doc.canUndo()},
                {"can_redo", doc.canRedo()},
                {"undo", doc.canUndo() ? Json(doc.undoLabel()) : Json()},
                {"redo", doc.canRedo() ? Json(doc.redoLabel()) : Json()},
                {"modified", doc.isModified()}};
}

} // namespace

Json run(Document& doc, std::string_view name, const Json& args, const std::string& label) {
    const Entry& e = entryFor(name);
    switch (e.info.kind) {
    case Kind::Query:
        return query(doc, name, args);
    case Kind::ProjectEdit: {
        Json result;
        doc.transaction(label, [&] { result = runEdit(doc, e, args); });
        return result;
    }
    case Kind::DocumentAction:
        throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                           fmt::format("{} is a document action, not an edit", e.info.name));
    case Kind::LibraryCommand:
        break;
    }
    throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                       fmt::format("{} edits a tool library file, not a project: run it on the "
                                   "file (oxcam-cli toollib edit, MCP toollib_edit)",
                                   e.info.name));
}

Json runPanelEdit(Document& doc, std::string_view name, const Json& args) {
    const Entry& e = entryFor(name);
    if (e.info.kind != Kind::ProjectEdit) {
        throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                           fmt::format("{} is not a project edit", e.info.name));
    }
    const PanelEditScope panel;
    Json result;
    doc.transaction({}, [&] { result = runEdit(doc, e, args, false); });
    return result;
}

Json runBatch(Document& doc, const Json& commands, const std::string& label) {
    if (!commands.is_array() || commands.empty()) {
        throw CommandError(ErrorCode::InvalidArgument, "", "",
                           "a batch is a non-empty array of {\"command\": name, \"args\": {...}}");
    }
    Json results = Json::array();
    doc.transaction(label, [&] {
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const int index = static_cast<int>(i);
            const Json& item = commands[i];
            std::string name;
            try {
                if (!item.is_object() || !item.contains("command") ||
                    !item.at("command").is_string()) {
                    throw CommandError(ErrorCode::InvalidArgument, "", "",
                                       "each command of a batch is {\"command\": name, "
                                       "\"args\": {...}}");
                }
                for (const auto& [key, value] : item.items()) {
                    if (key != "command" && key != "args") {
                        throw CommandError(ErrorCode::InvalidArgument, "", "/" + key,
                                           fmt::format("a batch command has command and args, "
                                                       "not '{}'",
                                                       key));
                    }
                }
                name = item.at("command").get<std::string>();
                const Entry& e = entryFor(name);
                if (e.info.kind != Kind::ProjectEdit) {
                    throw CommandError(
                        ErrorCode::InvalidArgument, e.info.name, "",
                        fmt::format("{} cannot be part of a batch: a batch has project edits "
                                    "only{}",
                                    e.info.name,
                                    e.info.kind == Kind::DocumentAction ? " (run it after it)"
                                                                        : ""));
                }
                results.push_back(runEdit(doc, e, item.value("args", Json::object())));
            } catch (const CommandError& c) {
                throw CommandError(c.code(), c.command().empty() ? name : c.command(), c.path(),
                                   c.what(), index);
            } catch (const Error& o) {
                throw CommandError(o.code(), name, "", o.what(), index);
            }
        }
    });
    return Json{{"results", results}};
}

Json runAction(Document& doc, std::string_view name, const Json& args) {
    const Entry& e = entryFor(name);
    if (e.info.kind != Kind::DocumentAction) {
        throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                           fmt::format("{} is not a document action", e.info.name));
    }
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(e.info, given);
    if (name == "undo" || name == "redo") {
        const bool undo = name == "undo";
        Json result = Json::object();
        if (undo ? doc.canUndo() : doc.canRedo()) {
            result[undo ? "undone" : "redone"] = undo ? doc.undoLabel() : doc.redoLabel();
            undo ? doc.undo() : doc.redo();
        } else {
            result[undo ? "undone" : "redone"] = nullptr; // nothing to undo: not an error
        }
        result.update(historyJson(doc));
        return result;
    }
    if (name == "save" || name == "save_as") {
        std::filesystem::path path;
        if (given.contains("path")) {
            path = pathArg(given.at("path"));
        } else if (doc.path()) {
            path = *doc.path();
        } else {
            throw CommandError(ErrorCode::InvalidArgument, e.info.name, "/path",
                               "the project has no file yet: give path");
        }
        // Never over what someone else wrote, unless asked to.
        const std::string at = given.contains("path") ? "/path" : "";
        if (!given.value("overwrite", false)) {
            std::error_code ec;
            const bool own =
                doc.path() && (std::filesystem::equivalent(path, *doc.path(), ec) ||
                               path.lexically_normal() == doc.path()->lexically_normal());
            if (own && doc.fileChangedOnDisk()) {
                throw CommandError(ErrorCode::InvalidArgument, e.info.name, at,
                                   fmt::format("{} changed on disk since it was opened (another "
                                               "program saved it): give overwrite: true to "
                                               "replace it, or open it again",
                                               pathText(path)));
            }
            if (!own && std::filesystem::exists(path, ec)) {
                throw CommandError(
                    ErrorCode::InvalidArgument, e.info.name, at,
                    fmt::format("{} exists: give overwrite: true to replace it", pathText(path)));
            }
        }
        // Not behind the back of an OxCAM window that has it open (ADR-0010 section 3).
        try {
            checkLockForWrite(path, given.value("ignore_lock", false));
        } catch (const CommandError&) {
            throw;
        } catch (const Error& held) {
            throw CommandError(held.code(), e.info.name, given.contains("path") ? "/path" : "",
                               held.what());
        }
        doc.save(path);
        Json result{{"saved", pathText(path)}};
        result.update(historyJson(doc));
        return result;
    }
    throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                       fmt::format("{} makes a new document: newProject", e.info.name));
}

namespace {

const Entry& libraryEntry(std::string_view name) {
    const Entry& e = entryFor(name);
    if (e.info.kind != Kind::LibraryCommand) {
        throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                           fmt::format("{} is not a tool-library command{}", e.info.name,
                                       e.info.kind == Kind::ProjectEdit
                                           ? ": it edits a project (edit, MCP edit)"
                                           : ""));
    }
    return e;
}

/// Runs a library command on `lib`, refused when it adds a problem the library did not have.
/// The values the presets' formulas give, in each tool's unit (issue #191).
void applyLibraryFormulas(tooling::ToolLibrary& lib) {
    for (tooling::Tool& tool : lib.tools) {
        (void)tooling::applyPresetFormulas(tool);
    }
}

Json runOnLibrary(tooling::ToolLibrary& lib, const Entry& e, const Json& given) {
    std::map<std::string, int> before;
    // A library file's tools may have no number or share one (DL-0110).
    for (const std::string& problem : lib.validate(tooling::ToolNumbers::Optional)) {
        ++before[problem];
    }
    tooling::ToolLibrary next = lib;
    Json result = e.library(next, given);
    applyLibraryFormulas(next);
    std::string added;
    for (const std::string& problem : next.validate(tooling::ToolNumbers::Optional)) {
        if (--before[problem] < 0) {
            added += added.empty() ? problem : "; " + problem;
        }
    }
    if (!added.empty()) {
        throw CommandError(
            ErrorCode::InvalidArgument, e.info.name, "",
            fmt::format("{} would make the library invalid: {}", e.info.name, added));
    }
    lib = std::move(next);
    return result;
}

std::string fileStem(const std::filesystem::path& path) {
    const std::u8string stem = path.stem().u8string();
    return {stem.begin(), stem.end()};
}

} // namespace

Json runLibrary(const std::filesystem::path& path, std::string_view name, const Json& args) {
    const Entry& e = libraryEntry(name);
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(e.info, given);
    if (!e.library) { // toollib.new
        if (std::filesystem::exists(path)) {
            throw CommandError(ErrorCode::InvalidArgument, e.info.name, "",
                               fmt::format("{} exists already", pathText(path)));
        }
        tooling::ToolLibrary lib;
        lib.name = given.contains("name") ? edits::checkedName(given.at("name"), name, "/name")
                                          : fileStem(path);
        tooling::saveToolLibrary(lib, path);
        return Json{{"created", pathText(path)}, {"name", lib.name}};
    }
    tooling::ToolLibrary lib = tooling::loadToolLibrary(path);
    Json result = runOnLibrary(lib, e, given);
    tooling::saveToolLibrary(lib, path);
    return result;
}

bool libraryFileChanged(const std::filesystem::path& path, const tooling::ToolLibrary& opened) {
    if (!std::filesystem::exists(path)) {
        return true;
    }
    try {
        return !(tooling::loadToolLibrary(path) == opened);
    } catch (const Error&) {
        return true;
    }
}

tooling::ToolLibrary saveLibraryChange(const std::filesystem::path& path,
                                       const tooling::ToolLibrary& edited,
                                       const tooling::ToolLibrary* unchangedSince, bool replace) {
    tooling::ToolLibrary lib;
    const bool exists = std::filesystem::exists(path);
    if (exists && !replace) {
        lib = tooling::loadToolLibrary(path);
        if (unchangedSince && !(lib == *unchangedSince)) {
            throw LibraryFileChanged(
                fmt::format("{} was changed since it was opened", pathText(path)));
        }
    } else {
        // A new file, or one replaced: toollib.new, keeping the library's id.
        lib.id = edited.id;
        lib.name = edited.name;
    }
    const auto exec = [&](std::string_view name, const Json& args) {
        const Entry& e = libraryEntry(name);
        checkArgs(e.info, args);
        Json result = e.library(lib, args); // its problems are the window's to show (as before)
        applyLibraryFormulas(lib);
        return result;
    };
    // What the commands make of the window's values: each changed or added tool and holder as
    // its file form gives it back (a speed in m/min and back is not always the same double).
    tooling::ToolLibrary expected = edited;
    expected.id = lib.id;
    for (tooling::Tool& t : expected.tools) {
        const tooling::Tool* b = lib.findTool(t.id);
        if (!b || !(*b == t)) {
            t = edits::toolThroughForm(t);
        }
    }
    for (tooling::Holder& h : expected.holders) {
        const tooling::Holder* b = lib.findHolder(h.id);
        if (!b || !(*b == h)) {
            h = edits::holderThroughForm(h);
        }
    }
    // Holders first (tools may use new ones), tools removed (freeing their numbers), changed and
    // added, then holders removed. A change is the merge patch from the old form to the new one,
    // so a field the window cleared is taken away (null).
    for (const tooling::Holder& a : edited.holders) {
        const tooling::Holder* b = lib.findHolder(a.id);
        const Json form = edits::holderJson(a);
        if (!b) {
            exec("toollib.add", Json{{"holder", form}});
        } else if (!(*b == a)) {
            const Json patch = edits::mergePatch(edits::holderJson(*b), form);
            if (!patch.empty()) {
                exec("toollib.set", Json{{"holder", a.id.toString()}, {"fields", patch}});
            }
        }
    }
    std::vector<Uuid> gone;
    for (const tooling::Tool& b : lib.tools) {
        if (!edited.findTool(b.id)) {
            gone.push_back(b.id);
        }
    }
    for (const Uuid& id : gone) {
        exec("toollib.remove", Json{{"tool", id.toString()}});
    }
    // Tools whose numbers change move out of the way first, so numbers can be swapped.
    int spare = 1;
    for (const tooling::Tool& t : lib.tools) {
        spare = std::max(spare, t.number + 1);
    }
    for (const tooling::Tool& t : edited.tools) {
        spare = std::max(spare, t.number + 1);
    }
    std::vector<Uuid> renumbered;
    for (const tooling::Tool& a : edited.tools) {
        if (const tooling::Tool* b = lib.findTool(a.id); b && b->number != a.number) {
            renumbered.push_back(a.id);
        }
    }
    for (const Uuid& id : renumbered) {
        exec("toollib.set", Json{{"tool", id.toString()}, {"number", spare++}});
    }
    for (const tooling::Tool& a : edited.tools) {
        const tooling::Tool* b = lib.findTool(a.id);
        if (!b) {
            exec("toollib.add", Json{{"type", edits::toolJson(a).at("type")},
                                     {"fields", edits::toolAddFields(a)}});
        } else if (!(*b == a)) {
            const Json patch = edits::mergePatch(edits::toolJson(*b), edits::toolJson(a));
            if (!patch.empty()) {
                exec("toollib.set", Json{{"tool", a.id.toString()}, {"fields", patch}});
            }
        }
    }
    std::vector<Uuid> goneHolders;
    for (const tooling::Holder& b : lib.holders) {
        if (!edited.findHolder(b.id)) {
            goneHolders.push_back(b.id);
        }
    }
    for (const Uuid& id : goneHolders) {
        exec("toollib.remove", Json{{"holder", id.toString()}});
    }
    if (lib.name != edited.name) {
        exec("toollib.set", Json{{"name", edited.name}});
    }
    if (lib.folders != edited.folders) {
        exec("toollib.set", Json{{"folders", edited.folders}});
    }
    // In the window's order; anything else the commands could not make is an error, not a
    // silent difference.
    tooling::ToolLibrary ordered = lib;
    for (std::size_t i = 0; i < edited.tools.size() && i < ordered.tools.size(); ++i) {
        ordered.tools[i] = *lib.findTool(edited.tools[i].id);
    }
    for (std::size_t i = 0; i < edited.holders.size() && i < ordered.holders.size(); ++i) {
        ordered.holders[i] = *lib.findHolder(edited.holders[i].id);
    }
    applyLibraryFormulas(expected);
    if (!(ordered == expected)) {
        throw Error(ErrorCode::Internal,
                    fmt::format("{}: the tool-library commands did not make the library as "
                                "edited; nothing was written (please report this)",
                                pathText(path)));
    }
    tooling::saveToolLibrary(ordered, path);
    return ordered;
}

Document newProject(const Json& args) {
    const CommandInfo& info = entryFor("project.new").info;
    const Json given = args.is_null() ? Json::object() : args;
    checkArgs(info, given);
    Project project;
    if (given.contains("name")) {
        project.name = given.at("name").get<std::string>();
    }
    Document doc(std::move(project));
    if (given.contains("model")) {
        try {
            // A name given stays, even "Untitled" (which an import replaces by the model's).
            doc.transaction("Import", [&] {
                (void)run(doc, "model.import", Json{{"path", given.at("model")}});
                if (given.contains("name")) {
                    (void)run(doc, "project.set", Json{{"name", given.at("name")}});
                }
            });
        } catch (const CommandError& c) {
            throw CommandError(c.code(), info.name, c.path() == "/path" ? "/model" : c.path(),
                               c.what());
        }
    }
    return doc;
}

Json errorJson(const std::exception& error, std::string_view command, int index) {
    Json e{{"message", error.what()}};
    if (const auto* c = dynamic_cast<const CommandError*>(&error)) {
        e["code"] = codeName(c->code());
        if (!c->command().empty()) {
            e["command"] = c->command();
        }
        if (!c->path().empty()) {
            e["path"] = c->path();
        }
        if (index < 0) {
            index = c->index();
        }
    } else if (const auto* o = dynamic_cast<const Error*>(&error)) {
        e["code"] = codeName(o->code());
    } else {
        e["code"] = "Internal";
    }
    if (!command.empty() && !e.contains("command")) {
        e["command"] = command;
    }
    if (index >= 0) {
        e["index"] = index;
    }
    return e;
}

} // namespace ocam::document::commands
