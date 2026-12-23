# The NC program (version 12)

The NC program is what every post receives: a setup's toolpaths, solved against the machine and
sequenced into typed instructions. It contains no G-code. In a post it is `this.program`, without
its instructions, which come one by one to the handlers. As a file it is what
`oxcam-cli project post --ir program.json` writes, and in Python it is `Document.nc_program()`.

Its source is `post::NcProgram` ([libs/post/include/ocam/post/Post.hpp](https://github.com/just-push-it/OxCAM/blob/main/libs/post/include/ocam/post/Post.hpp)),
lowered by `post::lower` and `document::lowerSetup`. The JSON fields are written once in
`libs/post/src/NcFields.hpp`, so the file and the post see the same thing.

## Units and coordinates

- Lengths are in mm, feeds in mm/min, spindle speeds in rev/min, times in s, angles in degrees,
  surface speeds in m/min and inverse-time feeds in 1/min. Convert in the post (the Fanuc base
  does for `units: "in"`).
- `x`, `y`, `z` are absolute, in the work offset. A `null` coordinate means the axis does not
  change. It does not mean zero.
- In 3-axis and 3+2 work, positions are the tool tip in the work coordinate system.
- In multi-axis work with tool centre point control (`multiAxis: "tcp"`), positions are the tool
  tip, with the rotary positions in `a`/`b`/`c`.
- In multi-axis work without it (`"machine"`), positions are machine axis positions.
- On lathes, `x` is the radius.
- Values are not rounded (a spindle speed may be `4774.648...`). The post rounds them.

## The program

| Field | Content |
|---|---|
| `format`, `version` | `"oxcam-ncprogram"`, 12 (files of versions 1 to 11 are still read) |
| `units` | `{ length: "mm", feed: "mm/min", spindle: "rev/min", time: "s", angle: "deg" }` |
| `name`, `number` | "*project* *setup*"; 1000 + the setup's index |
| `project`, `setup` | Names |
| `time` | When it was made, ISO 8601 UTC ("2026-10-25T14:03:07Z") |
| `tools` | The tools, in order of first use (below) |
| `operations` | The operations, in program order (below) |
| `machine` | The machine (below) |
| `warnings` | Messages from lowering (show them) |
| `post` | In a post only: its manifest's `id`, `name`, `version`, and `work_offsets` (its `workOffsets` declaration, defaults filled in) |
| `options` | In a post only: the program option values |
| `peek(k)` | In a post only: the k-th instruction after the one being handled (`peek()` = the next; in `programBegin` the k-th of the program); `null` past the end and in `programEnd` |

### Tools

Each tool has `number`, `name`, `comment`, `type` (`"flat_end_mill"`, `"drill"`, `"tap"`,
`"probe"`, ...), `diameter`, `corner_radius`, `flutes`, `thread_pitch` (0 for a single-point
thread mill: the operation gives the pitch) and `gauge_length` (tool and holder, tip to gauge
line). Turning tools also have `insert`: `{ shape, nose_radius, orientation }`.

### Operations

| Field | Content |
|---|---|
| `id` | The operation's id in the project |
| `name`, `comment` | As in the project |
| `strategy` | Operation type id: `"facing"`, `"pocket2d"`, `"drill"`, ... |
| `tool` | Tool number |
| `coolant`, `coolants` | Its coolant ([Coolant](#coolant)): `coolant` is `"off"`, one name (`"flood"`) or the names joined with `"+"` (`"flood+through_tool"`); `coolants` the names in an array, `[]` for off (version 9) |
| `work_offset` | 1 = G54 ... 6 = G59, 7 and up extended |
| `orientation` | `"3axis"`, `"indexed"` (with `index`: `{ a, b, c }` degrees) or `"simultaneous"` |
| `bounds` | `{ min: [x, y, z], max: [x, y, z] }` of its motion (arc extremes and hole bottoms included) |
| `spindle` | Version 7: `"main"`, or `"sub"` for work on the sub-spindle (ADR-0007); its positions are in its setup's WCS, whose Z runs towards the main spindle |
| `options` | The values of the post's per-operation options |

### Machine

The machine has `id`, `name`, `kinematics` (`"mill3"`, `"mill4_a"`, `"mill5_table_ac"`, ...),
`axes` (`[{ name, min, max }]`, mm and degrees; version 11: a rotary axis that turns without end
is `{ name, continuous: true }`, with no limits; version 12: `max_rate`, its **Max rate** in the
machine library, mm/min or degrees/min, when it has one), `rotary_axes` (`"A"`, `"AC"`, `"BC"` or `""`),
`spindle` (`{ min, max }` rev/min), `max_feed` and `rapid` (mm/min), `tool_capacity` and
`work_offsets`.

## Instructions

Each instruction has `op`. Its handler is the camelCase form of that name.

| `op` (handler) | Fields | Meaning |
|---|---|---|
| `operation_begin` (`operationBegin`) | `operation` (index) | An operation starts. The handler receives the operation itself. |
| `operation_end` (`operationEnd`) | `operation` | It ends (after its cycle cancel, compensation off, TCP off). |
| `comment` | `text` | A comment (raw text). |
| `tool_change` (`toolChange`) | `tool`, `tool_name` | Load a tool. Coolant off and spindle stop come before it. |
| `work_offset` (`workOffset`) | `work_offset` | After each tool change and change of offset. |
| `spindle` | `rpm`; lathe constant surface speed: `surface_speed`, `max_rpm`; `reverse`; `spindle: "sub"` for the sub-spindle's (version 7) | Start, change, or stop (`rpm` 0). Clockwise, or with `reverse: true` counter-clockwise, for a left-hand tap (version 4). |
| `spindle_orient` (`spindleOrient`) | `angle` | Version 5: the spindle stops and holds at `angle` (degrees), for a back-boring bar passing its hole off centre (DL-0083). The next `spindle` starts it again. Only programs with a back bore the post does not take as a cycle have it. |
| `live_tool` (`liveTool`) | `rpm`, `tapping` | Version 3, lathes: a driven tool on at `rpm`, the spindle stopped and a C axis, or all that off (`rpm` 0). While on, moves give `axes` "C" and `c`, `x` is the radius or the depth, and `y` may be set. Version 4: with `tapping`, for a tap whose own cycle starts the tool; with `plane` ("XY" or "YZ"), for milling with C held still. |
| `polar` (`polar`) | `on`; on: `x`, `y`, `z` | Version 4, lathes: polar interpolation on or off, around each run of feed moves. While on, moves' `x` and `y` are in the part's frame, with the axis at 0, for the control to turn into X and C, and rapids do not happen. Off, moves are as with any `live_tool`. |
| `wrap` (`wrap`) | `on`; on: `radius` | Version 4, lathes: cylindrical interpolation on or off, around each run of feed moves that turns C, on the deepest radius of the run. While on, moves' `x` is the radius, `z` as ever, and `c` is degrees, going on past a turn. The toolpath's feed is the one on that cylinder. |
| `live_tap` (`liveTap`) | `x`, `y`, `z`, `c`, `rpm`, `pitch`, `r_plane`, `radial`, `left_hand` | Version 4, lathes: a rigid tap with a driven tool, from where it stands to here and back, along X if `radial`, else along Z. `r_plane` is where it starts along that direction. `cycle_cancel` follows. |
| `coolant` | `coolant`, `coolants` | The coolants that are on from here: `coolants` in the order to turn them on, `[]` for off; `coolant` the same as one string ([Coolant](#coolant)). |
| `tool_length` (`toolLength`) | `tool`, `x`, `y`, `z`; `tcp: true` when TCP starts | Rapid to the start height with tool length compensation. |
| `rapid` | `x`, `y`, `z`; multi-axis `axes`, `a`, `b`, `c` | Rapid move. |
| `linear` | `x`, `y`, `z`, `feed`, `feed_class`; optional `pitch` (thread lead, mm/rev), `inverse_time`; multi-axis `axes`, `a`, `b`, `c` | Feed move. |
| `arc` | `x`, `y`, `z` (end), `cx`, `cy`, `cz` (absolute centre), `clockwise`, `feed`, `feed_class`; `plane`: `"ZX"`/`"YZ"` (absent: XY) | Circular or helical move from the previous position; within the post's `arcs` declarations. |
| `dwell` | `seconds` | Pause. |
| `stop` | `optional`, `message` | Version 10: a program stop (M00), or an optional stop (M01) with `optional`. `message`, when not empty, is what the operator is to do, for a comment before it. Only a [G-code insert](#g-code-inserts) makes one. |
| `raw` | `text` | Version 10: the user's own G-code, one block per line, to write exactly as it is. Only a [G-code insert](#g-code-inserts) makes one. |
| `cycle` | `x`, `y`, `z`, `cycle` | One hole of a canned cycle the post takes. |
| `cycle_cancel` (`cycleCancel`) | | After a run of holes. |
| `compensation_on` (`compensationOn`) | `side` (`"left"`/`"right"`), `tool`; `wear_only: true` when the path is the tool's centre and the offset is only its wear | Cutter compensation starts on the next linear move (which moves in XY). |
| `compensation_off` (`compensationOff`) | | It ends. On a mill it comes before the lead-out line, the next linear move, and goes off along it; without a lead-out line, and on a lathe, before the next rapid. |
| `index` | `axes`, `a`, `b`, `c` | Turn the rotary axes (3+2 index, or the start of a multi-axis toolpath). |
| `home_z` (`homeZ`) | | Retract Z to the machine reference before the table turns without a tool change. |
| `tcp_off` (`tcpOff`) | | End tool centre point control. |
| `probe` | below | Version 6: one probing cycle with a spindle probe ([Probing](#probing)). |
| `chuck` | `spindle` (`"main"` or `"sub"`), `open` | Version 7, lathes: a chuck opens or closes: the main spindle's for a bar pull (DL-0091), or to let a transferred part go; the sub-spindle's to take it (ADR-0007). |
| `sub_axis` (`subAxis`) | `z2`, `feed` (`null`: rapid) | Version 7: Z2 to `z2`, in the machine's own Z2 (the lathe layout's: 0 with the sub-spindle home), in a transfer (ADR-0007). |
| `spindle_sync` (`spindleSync`) | `on`, `angle` (degrees, or `null`) | Version 7: the spindles synchronised, at an angle or not, or no longer. |
| `bar_feeder` (`barFeeder`) | `on` | Version 7, lathes: the bar feeder pushes the bar, or stops. |

`feed_class`: `"cut"`, `"plunge"`, `"ramp"`, `"lead_in"`, `"lead_out"`, `"link"`.

### Canned cycles

A `cycle` instruction's `cycle` object has these fields. A run of holes with the same `cycle` is
one cycle.

| Field | Content |
|---|---|
| `type` | `"drill"`, `"dwell"`, `"peck"`, `"chip_break"`, `"tap"`, `"tap_left"`, `"tap_peck"`, `"tap_left_peck"`, `"bore"`, `"bore_dwell"`, `"bore_stop"`, `"fine_bore"`, `"back_bore"` |
| `top`, `bottom` | The hole's top and bottom |
| `retract` | The R plane; the tool returns there after each hole |
| `peck`, `chip_break_retract` | The peck depth and the chip break retract |
| `dwell` | Seconds |
| `feed` | mm/min |
| `pitch` | Taps: mm/rev |
| `peck_reduction` | Version 8 (DL-0115): each peck of a `peck` or `chip_break` is that much shallower than the one before, the first being `peck`; 0: all equal |
| `min_peck` | Version 8: where the reduction stops |
| `cumulative_depth` | Version 8: a `chip_break` goes back to the R plane once its pecks since the last time add up to this; 0: never |
| `orient`, `shift_x`, `shift_y` | Fine and back bores: the spindle's angle (degrees) and the shift (mm) |

Peck tapping (`tap_peck`, `tap_left_peck`) feeds the tap in `peck` at a time, measured from the R
plane, reversing out to it after each peck.

A `peck` or `chip_break` dwells `dwell` s at the bottom. A post receives a cycle with a peck
reduction, a cumulative depth or such a dwell only when its manifest's `cycleFeatures` declares
them; otherwise the cycle arrives as moves.

The boring cycles of version 8:

- `bore_dwell` feeds in, dwells `dwell` s and feeds out.
- `bore_stop` feeds in, stops the spindle and rapids out. As moves it is a `spindle` of 0 before
  the rapid, and the spindle again after.
- `fine_bore` feeds in, dwells, orients the spindle at `orient` and shifts by `shift_x`,
  `shift_y` off the wall, rapids out to `retract` and shifts back. As moves it is a
  `spindle_orient` and the shifted rapids, as a back bore's.

A `back_bore` (version 5, DL-0083) starts at `retract` above the hole: the spindle orients at
`orient` (degrees) and the bar shifts by (`shift_x`, `shift_y`) (mm, away from its cutting
edge), goes down through the hole to `bottom`, shifts back, starts and feeds up to `top` (the end
of the cut, above `bottom`), dwells, orients, shifts and returns to `retract`, where it shifts
back. Posts take it only when their manifest's `cycles` lists `"back_bore"`; others get the
same as `spindle_orient`, `rapid`, `spindle` and `linear` instructions.

## Order

For each operation:

1. `operation_begin`.
2. On a tool change: `coolant` off, `spindle` 0, `tool_change`.
3. `home_z` if the rotary axes turn without a tool change.
4. `work_offset` and `index`, when they change.
5. `rapid` to the start X/Y (`z` null), `spindle`, `tool_length` (or `rapid` down), `coolant`.
6. The motion, with `cycle_cancel` and `compensation_on`/`off`.
7. `tcp_off` after a multi-axis toolpath with TCP, then `operation_end`.

A live tool's operation has `spindle` 0 and `live_tool` before its first `index`. The next
operation without a live tool has `live_tool` 0 first, as does a tool change. After the last
operation come `coolant` off, `live_tool` 0 and `spindle` 0. The post writes the header, safe
start, return home and program end. Spindle, coolant, tool, work offset and rotary position
appear only when they change.

## G-code inserts

Version 10 (issue #247, DL-0122). A G-code insert is something the user puts into the program
between two operations: an optional or program stop, a dwell, a comment, raw G-code, or a snippet
from their library (raw G-code with its values filled in). An insert has no `operation_begin`, no
tool and no entry in `operations`. It is one instruction, at its place between the
`operation_end` of the operation before it and the `operation_begin` of the next, and it carries
`insert`, the insert's name:

| Insert | Instruction |
|---|---|
| Optional stop, program stop | `stop` (`optional`, `message`) |
| Dwell | `dwell` (`seconds`) |
| Comment or message | `comment` (`text`) |
| Raw G-code, snippet | `raw` (`text`) |

Around it:

- A canned cycle is cancelled before it, as the next operation would.
- After the last cutting operation, coolant off and spindle stop come before it.
- After a `stop` or a `raw`, the next operation states the spindle, the coolant and a lathe's
  live tool again, even when they did not change. An operator may have stopped them, and raw
  code may have changed them.
- After a `raw`, the program does not know the tool, the work offset, the rotary position, the
  tool length or where the tool is. The next operation goes to the machine's Z reference
  (`home_z`), loads its tool (`tool_change`, also when it is the tool from before), states the
  work offset and the index again, and comes down with `tool_length`.

After the `raw` handler, the engine calls the post's `forgetModes()` when it has one. What the
post writes there is outside the raw range that the back-plot verification skips.

A post that has no handler for an insert's instruction refuses to post, naming the insert and the
handler to add (`stop`, `raw`). Every post that cuts already handles `comment` and `dwell`.

## Reading the program back

A program is checked by reading it back into motion and comparing that with the operations'
toolpaths, move by move. The post says what its G codes mean: the manifest's `verify` dialect
gives each code the control takes a meaning (`feed_per_rev`, `tap`, `polar`, ...), and says
whether X is a diameter and whether a T word alone changes the tool
([writing-posts.md](writing-posts.md#reading-the-program-back-verify)). The NC program itself
carries none of this, so the same program posted by two posts is read back with two dialects.

## Coolant

Version 9 (DL-0116). The basic coolants, by the names a post receives:

| Name | Coolant |
|---|---|
| `flood` | Flood |
| `mist` | Mist |
| `air` | Air blast |
| `through_tool` | Coolant through the spindle |
| `air_through_spindle` | Air through the spindle |
| `mql` | Minimum quantity lubrication |
| `vacuum` | Vacuum: chip or dust extraction |

An operation's coolant is none of them (`"off"`), one, or a set of them (a machine's coolant
group, such as flood and through the spindle). `coolants` always lists the set in the order
above, which is the order to turn them on. A post turns them off again when a `coolant`
instruction leaves one out, and at the end (`coolants: []`). `coolant` has the same set as one
string, for posts written before version 9: `"off"`, `"flood"`, or `"flood+through_tool"`.

OxCAM sends only coolants the setup's machine has: generation refuses an operation whose
coolant is not one of its machine's options. A post with no code for a coolant refuses it (in
the Fanuc base, one without a `coolantCodes` entry). It may also map a coolant to another code
([ADR-0004 amendment](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0004-output-is-what-the-user-sees.md)).

## Probing

Version 6 (DL-0090, [ADR-0008](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0008-probing-in-the-post-api.md)). A probing operation's
tool is a probe (`type: "probe"`). It does not turn, so no `spindle` instruction starts it. Its
cycle is one `probe` instruction, between the usual rapids to and from it:

| Field | Content |
|---|---|
| `operation` | Index of its operation in `operations` |
| `feature` | `"surface"`, `"web"`, `"pocket"`, `"bore"`, `"boss"`, `"outside_corner"`, `"inside_corner"` |
| `check` | `true` for a feature check: compare with the nominal values within `tolerance`; `false`: set a work offset |
| `work_offset`, `axes` | The work offset to set (1 = G54, ...; 0 for a check) and what of it: `"X"`, `"Y"`, `"Z"` or `"XY"`, so that the feature is at its nominal position |
| `nominal` | `{ x, y, z }`: a surface's touch point; a web's, pocket's, bore's or boss's centre; a corner. Its `z` is where the stylus ball's centre is while it measures, on a side face |
| `direction` | `{ x, y, z }`: a surface's direction of touch; the axis a web or pocket is measured across; a corner's two directions of touch as (+-1, +-1, 0); zero for a bore or boss |
| `size` | A web's or pocket's width, a bore's or boss's diameter |
| `tolerance` | A check's tolerance |
| `approach`, `overtravel` | From the surface where each measuring move starts; how far past it it looks |
| `fast_feed`, `measure_feed` | The operation's positioning and measuring feeds (mm/min) |
| `stylus_diameter`, `trigger_offset` | The probe's ball and its effective trigger offset |
| `moves` | The cycle's moves in order: `{ kind, x, y, z, feed }`, `kind` `"position"` (a protected move: stop if the stylus touches anything) or `"measure"`. A measuring move's `x`, `y`, `z` are past the surface by the overtravel, and `expected` `{ x, y, z }` is where it stops on the model's surface |

Coordinates are the tool tip, as everywhere: the ball's centre is half its diameter above. What
the control does with the measurement (the probe maker's macros) is up to the post. The generic
posts refuse cycles that set a work offset and write checks as moves only
([oxcam:fanuc](fanuc-base.md#probing)).
