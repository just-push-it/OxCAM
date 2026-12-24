# The sheet's data (version 1)

What a generator's function receives (`document::setupSheetData`,
[SetupSheet.hpp](https://github.com/just-push-it/OxCAM/blob/main/libs/document/include/ocam/document/SetupSheet.hpp)). Keys are
snake_case. Lengths are in the project's display unit, named in `units`; a value not known or not
set is `null` or left out.

Speeds and feeds are objects `{ value, text }`: `value` the number in the unit of `units`, `text`
the number as the operation's editor shows it (the decimals of its field). They are the values the
toolpath is generated with, the same ones `oxcam-cli query operation.get` reports. Write `text`
on a sheet so it reads as the screen does.

## Top level

| Key | |
|---|---|
| `version` | `1` |
| `time` | When the sheet was made, ISO 8601 UTC (`"2026-12-17T09:30:00Z"`) |
| `units` | `length` (`mm` or `in`), `feed` (`mm/min`, `in/min`), `feed_per_tooth` (`mm`, `in`), `feed_per_rev` (`mm/rev`, `in/rev`), `surface_speed` (`m/min`, `ft/min`), `spindle_speed` (`rpm`), `angle` (`deg`), `time` (`s`) |
| `project` | `name`, `file` (the file's name, `null` when not saved), `notes`, `part`, `material`, `programmer`, `display_unit` |
| `setups` | The setups in program order (below) |
| `totals` | `tools`: distinct tools of the whole program; `time`: its estimated time [s], `null` when a toolpath does not generate |

## A setup

| Key | |
|---|---|
| `id`, `name`, `index` | `index` from 1 |
| `part` | The setup's part model's name |
| `program` | `name` and `number`, as the post is given them |
| `machine` | `id`, `name`, `kinematics`, `lathe`; `null` with `machine_problem` |
| `post` | `id`, `name`, `version`; `null` with `post_problem` |
| `work_offset` | `number` and `code` (`"G54"`, as the setup's post writes it) |
| `wcs` | `origin` (project coordinates), `x_axis`, `y_axis`, `z_axis` (unit vectors), `from`: what the origin is set from on the setup page, or `null` in a project of an earlier version that has only its coordinates. `from` has `reference` (`stock_box`, `part_box`, `fixture_box` or `point`), `offset` [x, y, z] from it along the WCS axes, and `box` [x, y, z] (for each axis 0 = its low side, 1 = the middle, 2 = its high side) or, for a picked point, `point` (what was picked) |
| `stock` | `source` (`box`, `cylinder`, `tube`, `hex`, `from_setup`, `model`), `size_from`, `from_setup`; the resolved shape: `kind` `box` with `size` [x, y, z], `cylinder` or `tube` with `diameter`, `length`, `inner_diameter`, `hex` with `across_flats`, `length`, `model` with `model` and `size`; `problem` when it cannot be resolved |
| `workholding` | `null`, or `name`, `type`, `holding`, `holding_kind`, `jaws` (`on_stock` or `opening`), `opening`, `grip_depth`, `parallel_height` and `parallel_thickness` (`null` without parallels), `jaw_set` {`name`, `option`, `grip`, `step`, `stop_offset`}, `from_setup` (kept from that setup) |
| `fixtures` | Names of the fixture models |
| `tailstock`, `steady_rest` | Lathes: whether the setup has one |
| `tools` | The tools the enabled operations use, in order of first use (below) |
| `operations` | Every operation in program order, those turned off too (below) |
| `totals` | `tools`, `tool_changes`, `tool_change_time` [s each], `operations_time` [s], `time` [s] (operations and tool changes; `null` when a toolpath does not generate) |

## A tool

`id`, `number`, `name`, `comment`, `type`, `type_label`, `vendor`, `part_number`, `turning`;
milling and hole tools: `diameter`, `corner_radius`, `flutes`, `flute_length`; turning tools:
`insert` {`shape`, `nose_radius`}; `holder` (its name), `stickout`, `gauge_length`, `operations`
(the names of the operations that use it).

## An operation

| Key | |
|---|---|
| `id`, `name`, `comment`, `enabled` | |
| `strategy`, `strategy_label` | `"pocket2d"`, `"2D Pocket"` |
| `tool` | The tool's number |
| `preset` | The cutting preset's name |
| `coolant` | `id` and `name` |
| `spindle` | rpm: as generation derives it, or a turning operation's Spindle speed when it turns at a constant rpm; absent at a constant surface speed |
| `surface_speed` | The cutting speed set in the preset |
| `feed_per_tooth` | Milling: as the preset sets it |
| `feed_per_rev` | Drilling: the feed per revolution generation derives (per tooth times flutes), as the drilling editor shows it; turning: as the preset sets it |
| `feeds` | `cut`, `plunge`, `ramp`, `lead`, `pull` (as the operation has them), `lead_per_rev`, `part_off_end_per_rev` |
| `axial_depth`, `radial_depth` | The preset's step down and stepover |
| `parameters` | The parameters that apply to the operation: `key`, `label`, `kind`, `value`; a `boolean` has no `text` and no `unit`; a `choice` has `text` (the choice's label) and no `unit`; every other kind (numbers: `length`, `feed`, `angle`, ...) has `text` (as its field shows it) and `unit` (empty when it has none) |
| `heights` | `clearance`, `retract`, `feed`, `top`, `bottom`, ... as values |
| `time` | Estimated time [s], its pattern's instances included; `null` when off or when it does not generate (`time_problem` says why) |
| `times_machined` | How many times a pattern machines it |
