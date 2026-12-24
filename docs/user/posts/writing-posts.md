# Writing a post

A post is one JavaScript file: an ES module with three exports. This page describes them and the
rules posts run under. The usual way to write a post is to start from the generic Fanuc-style
base and change what your control does differently.

```js
// SPDX-License-Identifier: GPL-3.0-or-later
// Sources: <controller programming manual, edition, the sections used>
import { out } from "oxcam:post";
import { FanucMill, millVerify } from "oxcam:fanuc";

export const manifest = {
  id: "shop-vmc",
  name: "Shop VMC (Fanuc-style)",
  version: "1.0.0",
  engine: 1,
  machines: ["mill3"],
  extension: "nc",
  arcs: { maxSweep: 180, planes: ["xy", "zx", "yz"], helical: true },
  cycles: ["drill", "dwell", "peck", "chip_break", "tap", "tap_left", "bore"],
  verify: millVerify, // read back as a Fanuc-style mill (below)
};

export const options = [
  { id: "optionalStop", label: "Optional stop before each tool", type: "bool", default: true },
];

export default class extends FanucMill {
  constructor(context) {
    super(context);
    this.safeStart = "G17 G21 G40 G49 G80 G90 G94";
  }
  toolChange(i) {
    if (this.options.optionalStop) out.block("M01");
    super.toolChange(i);
  }
}
```

## The manifest

The manifest says what the post is and what its control can take. An unknown key is an error, so
a misspelled declaration is reported when the post loads.

| Key | Default | Meaning |
|---|---|---|
| `id` | required | Lower-case letters, digits, `.`, `_`, `-`, starting with a letter or digit. How setups and machines refer to the post. |
| `name` | required | Shown in the GUI and messages. |
| `version` | required | The post's version, e.g. `"1.2.0"`. A post can write it into the program. |
| `description` | none | What the post is for, in a sentence or two: shown in Libraries > Posts. |
| `control` | none | The control it writes for (`"Fanuc-style"`): shown in Libraries > Posts. |
| `engine` | required | The engine API version it needs (1). Newer than OxCAM's: the post is refused. |
| `machines` | required | The machine kinematics it writes for: `mill3`, `mill4_a`, `mill5_table_ac`, `mill5_table_bc`, `mill5_head_table_bc`, `mill5_head_bc`, `lathe2`. Posting for another machine is refused. |
| `extension` | `"nc"` | File extension of the program (1-8 letters or digits). |
| `arcs.maxSweep` | `180` | [deg] Longer arcs are split into equal parts. |
| `arcs.planes` | all | `"xy"`, `"zx"`, `"yz"`: arcs in other planes become lines. |
| `arcs.helical` | `true` | `false`: helical arcs become lines. |
| `tolerance` | `0.002` | [mm] How far lines made from arcs may stray from them. |
| `cycles` | all seven | Canned cycle types the control takes: `drill`, `dwell`, `peck`, `chip_break`, `tap`, `tap_left`, `bore`, and when declared `tap_peck`, `tap_left_peck` (peck tapping), `bore_dwell` (feed in, dwell, feed out), `bore_stop` (feed in, spindle stop, rapid out), `fine_bore` (oriented stop and shift before the rapid out) and `back_bore`. Others become moves (`[]`: none). A tapping cycle the post does not take is refused, since moves cannot reverse the spindle. |
| `cycleFeatures` | none | What the post writes in its cycles beyond the plain cycle: `peck_reduction` (pecks getting shallower down to a minimum: `peck_reduction`, `min_peck`), `cumulative_peck` (a chip break's full retract after `cumulative_depth`), `cumulative_reducing_peck` (both at once), `peck_dwell` (a `dwell` at the bottom of a peck or chip break) and `chip_break_retract` (a chip break retract other than 0.5 mm, which a post's chip break cycle is otherwise taken to make with the control's own setting). A cycle that uses a feature the post does not declare is expanded into moves. |
| `multiAxis` | `"tcp"` | `"tcp"`: tool tip positions with tool centre point control; `"machine"`: machine positions with inverse-time feeds on rotary moves. |
| `verify` | `null` | How the output is read back to check it against its toolpaths: a dialect ([below](#reading-the-program-back-verify)), or `null` for no check. `"fanuc-mill"` and `"fanuc-lathe"` are `oxcam:fanuc`'s `millVerify` and `latheLiveVerify` with G94 feed per minute. |
| `subSpindle` | `false` | `true`: it writes a sub-spindle's work and the transfer to it (`sub_axis`, `spindle_sync`, and `chuck` and operations on the sub-spindle; ADR-0007). Without it such a program is refused. |
| `encoding` | `"ascii"` | The output may hold only printable ASCII and tabs. |
| `workOffsets` | G54-G59, G54.1 P1-P48 | The work offsets the control has and how they are written: a list of `{ from, to, code, start, name }`. Setup work offsets `from` to `to` are written as `code` with `{}` replaced by `start + (n - from)`: `[{ from: 1, to: 6, code: "G{}", start: 54 }, { from: 7, to: 105, code: "G154 P{}", start: 1 }]` is G54-G59, then G154 P1-P99. `start` is 1 when left out. `name` is how the user picks the range (unnamed: "Standard" for the first, "Extended" for the next). The setup page offers the ranges by name and the number in the code ("G154 P" 2), as far as the post declares and the machine has (**Work offsets** in the machine library); posting refuses others. The Fanuc base writes them (`workOffsetCode(n)`). |

## Reading the program back (`verify`)

OxCAM checks a program by reading it back into motion and comparing that with the toolpaths it
was posted from (`oxcam-cli project post --verify`, the fixture tests). The reader knows no
control. The post's `verify` dialect tells it what each G code means, and without one the program
is not checked.

```js
import { FanucLathe, latheVerify, verifyDialect } from "oxcam:fanuc";
export const manifest = {
  // ...
  verify: verifyDialect(latheVerify, {
    codes: {
      "94": "feed_per_minute",                                    // a code of its own
      "95": { with: "Z", then: "tap", else: "feed_per_rev" },     // by a word of the block
      "12.1": null,                                               // one it does not have
    },
  }),
};
```

`oxcam:fanuc` exports these:

- `millVerify` and `latheVerify`, the two base dialects.
- `latheLiveVerify`, the lathe's dialect with the codes that live tooling options are often set
  to (G95 with a Z a live tap, G184/G186, G195/G196, G107, G112/G113). The generic lathe declares
  it.
- `verifyDialect(base, changes)`, which gives `base` with `changes`: `diameter`, `toolWord` and
  `axes` as `changes` has them, and `changes.codes` over the base's codes. `"G1"`, `"1"` and `"01"` name
  the same code.

Start from the base your post subclasses and change only what your control does differently.

| Key | Meaning |
|---|---|
| `diameter` | `true`: X words are diameters (`latheVerify`). |
| `toolWord` | `true`: a T word alone changes the tool, T0101 being tool 1, offset 1 (`latheVerify`). With or without it, T with M06 does. |
| `axes` | The rotary words the post writes under another letter, by the machine's kinematics: `{ mill5_table_ac: { B: "C" } }` reads a B word as the C axis on an A/C trunnion. Letters are A, B and C. |
| `codes` | Each G code the control takes (`"1"`, `"12.1"`) and its meaning: a name, a list of names applied in order, `{ with: "Z", then: ..., else: ... }` for a code that means one thing on a block with that word and another without (`else` left out or `null`: nothing), or `null` to take the code out of the base. A G code that is not in the table is read as nothing, with a warning. |

The meanings:

| Name | The code |
|---|---|
| `rapid`, `linear`, `arc_cw`, `arc_ccw` | Moves at the rapid rate, in a straight line at the feed, in an arc. |
| `thread` | A thread cut: F is the lead. |
| `dwell` | A dwell: P with a decimal point in seconds, without one in milliseconds, or X in seconds. |
| `plane_xy`, `plane_zx`, `plane_yz` | The plane of arcs (I/J, I/K, J/K their centre words). |
| `inch`, `mm` | The unit of lengths and feeds. |
| `absolute`, `incremental` | Positions. |
| `machine_position` | The block goes to a machine position (a home return, a G53 block): not drawn. |
| `comp_off`, `comp_left`, `comp_right` | Cutter compensation. |
| `inverse_time`, `inverse_time_off` | F is the inverse of a move's time; off, the feed mode before it again. |
| `feed_per_minute`, `feed_per_rev` | F per minute or per revolution of the spindle (and inverse time off). |
| `surface_speed`, `spindle_limit` | S on the block is a surface speed, or the spindle's limit, not its rpm. |
| `cycle_cancel` | Canned cycle off. |
| `return_initial`, `return_r` | Canned cycles return to the initial Z or to R. |
| `drill`, `drill_dwell`, `peck`, `chip_break`, `tap`, `tap_left`, `bore`, `bore_stop`, `bore_dwell`, `fine_bore` | Canned cycles, with their usual words (Z, R, Q, P; I, J, K for pecks getting shallower; I, J a fine bore's shift; Q on a tap: peck tapping). |
| `tap_radial` | A tap across the part: in along X to the block's X and back. |
| `polar`, `polar_c_is_y`, `polar_x_radius`, `polar_off` | Polar interpolation on (in XY), its Y written as C or its X as a radius, and off. |
| `cylindrical` | Cylindrical interpolation on or off by the block, positions around it in degrees of C. |
| `cylindrical_y` | Cylindrical interpolation with Y a length around a cylinder of radius R (or diameter Q); neither: off. |
| `ignore` | A mode that moves nothing (tool length or work offset, a smoothing level): read without a warning. |

Raw code of [G-code inserts](nc-program.md#g-code-inserts) is not read, because the user wrote
it.

## Built-in posts and yours

The built-in posts are the `*.js` files of the `posts` folder of OxCAM's data folder. That is an
installed OxCAM's `share/oxcam` (next to its `bin`), or a build tree's `share/oxcam`, which the
build copies from the source [data/](https://github.com/just-push-it/OxCAM/tree/main/data).
Nothing about them is compiled in. In an installed OxCAM, adding a file to `share/oxcam/posts`
adds a built-in post and deleting one takes it away. In a build tree, add or remove the file in
the source `data/posts` and build again: the build makes its `share/oxcam` the same as `data/`,
so a file changed or added only there is lost.

A post's id is its manifest's `id` (the built-in files are named `<id>.js`), and the posts are
listed by id. A post that does not load, or a missing data folder, is an error that names the
file or the places looked in.

Your own posts live in your post library folder and are listed with the built-in ones. Built-in
ids are reserved: a post of yours whose `id` is a built-in post's is not loaded, and the post
library says so ("my-post.js: its id 'fanuc-generic-mill' is a built-in post's: give the post
another id in its manifest"). To change a built-in post, copy it and give the copy its own `id`
and `name`. A post stored in a project (a setup's copy) belongs to the project and is separate
from both.

## Options

Options are values the user sets per setup (the setup page) or per operation (the operation
page).

| Key | Meaning |
|---|---|
| `id` | Identifier (`[A-Za-z_][A-Za-z0-9_]*`); the key in `this.options` or `op.options`. |
| `label` | Shown in the editor. |
| `type` | `"bool"`, `"number"`, `"choice"` or `"text"`. |
| `default` | Required, and must fit the type. |
| `scope` | `"program"` (default): `this.options`. `"operation"`: `op.options` in operation handlers. |
| `holes` | Operation options: `true` (default) for every operation. `false`: the hole operations (drilling, tapping, boring, thread and back boring) do not offer it, and `op.options` has its default for them (a smoothing level, which canned cycles do not use). |
| `choices` | Choice options: the values offered. |
| `min`, `max` | Number options: the range. |
| `limit` | Number options of the program: `"max_feed"` for a feed in mm/min that the machine's max feed limits. The option's field sets a value above it back to it, and says so. A program posted without the field (command line) gives the post the value as it is. |

Values are checked before the post runs. A wrong type, a value outside the range or an unknown
option is an error that names it.

## The default export

The default export is a class. OxCAM constructs it once per run with a context:

| Context | What it is |
|---|---|
| `context.program` | The program: name, number, project, setup, time, post, tools, operations, machine, options, `peek()` ([nc-program.md](nc-program.md)). |
| `context.options` | The program option values (also `context.program.options`). |
| `context.out` | The output object (also exported by `oxcam:post`). |

The base classes keep them as `this.program`, `this.options`, `this.out`.

Then OxCAM calls one method per NC program instruction, with the instruction as a plain object.
The method's name is the instruction's `op` in camelCase (`tool_change` calls `toolChange`).

| Method | Called |
|---|---|
| `programBegin(program)` | once, first |
| `operationBegin(op)`, `operationEnd(op)` | around each operation; `op` is `program.operations[i]` |
| `comment`, `toolChange`, `workOffset`, `spindle`, `coolant`, `toolLength`, `rapid`, `linear`, `arc`, `dwell`, `cycle`, `cycleCancel`, `compensationOn`, `compensationOff`, `index`, `homeZ`, `tcpOff` | per instruction ([nc-program.md](nc-program.md#instructions)) |
| `spindleOrient`, `probe` | per instruction, in programs with a back or fine bore played out as moves, or a probing cycle |
| `liveTool`, `liveTap`, `polar`, `wrap`, `chuck`, `barFeeder`, `subAxis`, `spindleSync` | per instruction, in lathe programs with live tooling, bar work or a sub-spindle |
| `stop`, `raw` | per [G-code insert](nc-program.md#g-code-inserts) the user put between operations: a program or optional stop, and the user's own G-code to write exactly as it is |
| `programEnd(program)` | once, last |

When a program has an instruction the post has no method for, posting stops with an error that
names the method. A post written for an older OxCAM therefore fails on a new instruction, and
nothing is dropped from the program.

A program with a G-code insert whose instruction the post has no method for is refused before
anything is posted, with the insert's name and the method to add ("the post has no handler 'raw'
for the raw G-code of the G-code insert 'Pallet change': add a 'raw' method to the post, or turn
the insert off"). The Fanuc base has both `stop` and `raw`. After `raw`, the engine calls
`forgetModes()` when the post has one, so the post states its modes again after code it did not
write.

Methods must finish before they return (no `async`).

## Rules posts run under

Posts run sandboxed:

- They can import only OxCAM's modules, `oxcam:post` and `oxcam:fanuc`.
- They have no files, network, processes or environment, and no clock (`Date`, `performance`).
  `program.time` is when the program was made. `Math.random` throws. The same program therefore
  always posts to the same text.
- A run has a memory limit (1 GiB) and a stack limit. **Cancel** stops a post, even an endless
  loop.
- Everything written goes through `out` and is checked to be printable ASCII.

Each run evaluates the module afresh, so nothing carries over between runs.

## Errors

- A JavaScript error stops posting with the post's file, line, column and message:
  `my-vmc.js:42:7: TypeError: cannot read property 'x' of undefined`.
- `error("message")` from `oxcam:post` stops posting with `my-vmc.js: message`. Use it to refuse
  what the machine cannot do ("tool 31: the magazine has 24 pockets").
- `warning("message")` lets posting go on and shows the message with the program.

## A walk-through

1. Start from a copy. In **Libraries > Posts**, use **Copy to My Posts...** on a built-in post, or
   **New Post...** for the Fanuc-style mill or lathe base
   ([managing posts](README.md#managing-posts)). You can also copy
   [examples/posts/example-vmc.js](https://github.com/just-push-it/OxCAM/blob/main/examples/posts/example-vmc.js)
   and give it its own `id` and `name`.
2. Set the manifest from your control's manual: the machines, the canned cycles it has, the arc
   planes, whether it has tool centre point control.
3. Change settings of the base in the constructor ([fanuc-base.md](fanuc-base.md)): the header,
   safe start, tool change, end, coolant codes, decimals.
4. Override handlers where the control differs, and call `super` for the rest.
5. Post a project with it and read the program:
   `oxcam-cli project post part.ocam --post my-vmc.js --verify -o part.nc`.
6. Put it in My posts (your post library folder) to choose it in the GUI. Libraries > Posts
   edits it there and checks it on each save.
7. Dry-run it on the machine before cutting.

To debug, add `warning(...)` calls to see values; they appear with the program. `--ir
program.json` shows the NC program the post receives.
