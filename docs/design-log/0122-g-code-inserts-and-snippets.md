# DL-0122: G-code inserts and snippets

- **Status:** implemented (#247)
- **Module:** libs/document (`Snippets`, `Generate`, `Simulate`, `PostSetup`, the snippet
  commands), libs/post (`Lower`, the `stop` and `raw` instructions, `Engine`, `Backplot`),
  libs/machine (`Link`), the Fanuc base and Haas mill posts, apps/opencam-gui (G-code menu,
  insert page, Libraries > Snippet Library)
- **Patent gate:** low; text put between blocks of a program, as every CAM system lets a user do
- **Author(s):** OxCAM contributors

## Problem

A program often needs something between two operations that no operation makes: an optional
stop to check a part, a program stop to turn it over, a dwell, a message to the operator, or a
few blocks only this machine understands (a chip conveyor, a pallet change, a macro call).
Users edited the posted file by hand, and lost the edit on the next post.

Inputs: a G-code insert, an operation of type `nc_insert` placed in a setup like any other. Its
`kind` (optional stop, program stop, dwell, comment, raw G-code, snippet) and, by kind, a
`message`, `seconds`, `text`, or a `snippet` id and its `values`. Snippets: G-code templates with
`{key}` placeholders and parameters (key, label, text or number, default).

Outputs: the insert's instruction at its place in the NC program, and what follows it stated so
that the next operation does not depend on what the insert did.

Invariants:

- **ADR-0004.** An insert changes no feed, no speed, no coolant choice. Raw text and snippets
  are written exactly as typed (placeholders filled with the values the user typed or the
  snippet's defaults, nothing else); nothing is added to or removed from them.
- **Never dropped.** A post with no handler for an insert's instruction refuses to post, naming
  the insert. An insert with a problem (an empty comment, a zero dwell, empty raw text, a missing
  snippet, a value that is not a number) refuses, like an operation that cannot be generated.

## Approach

**Model.** An insert is an `Operation` (`type` `nc_insert`) so it moves, copies, turns off,
folders and orders like the operations around it, with no new kind of item in a setup. Its kind
and dwell time are `ParamDef`s (the dwell's default lives only there); the texts are kept in the
same parameter object and checked by `operation.add`/`operation.set`. It has no tool, no
geometry and no heights. Its toolpath is empty, or one dwell move: the cycle time counts a
dwell's seconds and nothing for a stop (the panel says so), and the simulation's timeline shows
the insert in its place.

**NC program, version 10.** Two instructions: `stop` (`optional`, `message`) and `raw` (`text`).
A dwell and a comment reuse `dwell` and `comment`. Each carries `insert`, the insert's name,
which no other instruction has: the engine uses it to refuse an insert the post cannot write,
and a post may use it.

**Where it goes.** Lowering emits the instruction between the `operation_end` before it and the
`operation_begin` after it. A canned cycle is cancelled first. After the last cutting
operation, coolant off and spindle stop come before it, as they would before the program end.

**State after a stop.** M00, and M01 with the switch on, stop the spindle and the coolant on most
controls, and the operator may have done anything with the door open. Lowering marks spindle,
coolant and a lathe's live tool as unknown: the next operation states each of them again even
when its values are the same. The work offset, tool and position are left as they were: a stop
does not move the machine.

**State after raw code.** Raw code may move an axis, change the tool or the work offset, turn a
rotary table, cancel the tool length, change modes, turn a coolant on. After it, besides what a
stop forgets, lowering forgets the tool, the work offset, the rotary position and the tool
length, and the next link starts from `LinkFrom::unknown`: it goes to the machine's Z reference
(`home_z`) before anything moves, always loads the operation's tool, also when it is the one
from before (decided by the maintainer, 2026-12-14: raw code, a snippet's included, may change the
tool or its offset, and a tool length applied to another tool would crash), states the offset and the index,
rapids over the start, and comes down with `tool_length` (G43). The Fanuc base's `raw` writes
the lines; the engine then calls the post's `forgetModes()`: the safe start block again (plane,
units, compensation and cycles off, absolute, feed per minute), its modal memory cleared so
every word is written again, and the coolant unknown, so the next coolant instruction turns the
coolant off first. The Fanuc lathe's `forgetModes()` first writes its polar and cylindrical
interpolation off blocks (the post's options): raw code may leave G112 on, where X is a radius on
a Haas and a home move is an alarm. After a stop the coolants that were on may still be on (M01 with the switch
off): the next coolant instruction turns off those it does not want.

**Snippets.** A snippet is a template, not a link: an insert copies the snippet it uses into the
project (`Project::snippets`, the `snippet.add/set/remove` commands), so the project posts the
same on another computer or after the library changes, as `Project::posts` do for posts. The
library is a folder of files (`<id>.json`, `{"format": "oxcam-snippet", "version": 1, name,
description, text, parameters, machine_specific, modified}`), `snippets` in OxCAM's application
data like the post library, edited in Libraries > Snippet Library (new, edit, delete, duplicate,
import, export). A new library gets three examples; two are marked as for one machine, because
their M-codes are Haas's. There is no dwell example: a `G4 P{ms}` snippet writes a decimal point
when the value has one, and a Haas reads `P1000.0` as seconds; the Dwell insert gets its block
from the post, which knows the machine's form. When the library's copy was saved after the project's and differs from
it, the insert's page offers **Update From Library**, which replaces the project's copy for every
insert that uses it. A snippet an insert uses cannot be removed from the project.

Placeholders are `{key}` where `key` is a parameter's key; other braces (a macro's `#{var}`, a
comment's braces) are written as they are, so a snippet does not need escapes. The key decides:
`{var}` is a placeholder wherever it is when the snippet has a parameter `var`, a macro's
`#{var}` included, so a snippet that uses braces in its macros names its parameters differently.
A number parameter is checked to be a number; the value is still written as typed, decimal
point included. A placeholder inside a comment (after an unclosed `(` or a `;` on its line)
takes no parenthesis and no line break, so its value cannot close the comment and put words
outside it.

**Verification.** The posted program's raw text is the user's and may be anything the control
takes (macro variables, M-codes with any words). The engine records which output bytes the `raw`
handler wrote, and the back-plot leaves them out (`BackplotOptions::skip`); the rest is
verified as before, `forgetModes()`'s safe start included (it is called after the range, so the
back-plot sees the modes it sets, G94 after inverse time). A dwell insert is verified as a dwell
of its seconds: a toolpath of dwells only does not move the tool, so `compareBackplot` finds it
as the program's next dwell wherever the tool is, also after raw code (which the back-plot skips)
and before the first toolpath.

## Sources

- Fanuc-style program stop, optional stop and dwell: M00, M01 and G04, as the controls' manuals
  describe them; the Haas mill operator's manual for the M-codes of the examples (M31, M33).

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/post/InsertPostTest.cpp` (`[post][inserts]`): lowering places each kind between
  the operations with its name, cancels a cycle before it, puts the trailing stops after the
  coolant and spindle stop, changes no feed; after a stop the spindle and coolant are stated
  again, after raw code also the offset, home Z and the tool length; every built-in mill and
  lathe post writes every kind; raw lines are numbered and "/" lines are skippable; a post
  without `stop` refuses with the insert's name; the NC program JSON round-trips.
- `tests/unit/document/InsertTest.cpp` (`[inserts]`): snippets fill and check their values;
  the library folder saves, loads (a broken file reported, not fatal) and removes; a project
  with inserts posts them in order and back-plots as its toolpaths; problems refuse; a dwell's
  time is in its toolpath and the simulation passes over inserts; inserts and snippets survive
  a save and load.
- `tests/gui/InsertCheck.cpp` (`gui.nc_inserts`): G-code > Optional stop and an insert from a
  library snippet, shown in the tree and on the page, posted, and updated from the library.

No golden file changes: projects without inserts lower and post as before.

## Known limitations

- The simulation does not play raw code: it neither moves the machine for it nor plays the
  `home_z` the program makes after it. Collision checks pass over inserts.
- Program start and end snippets per machine are not done: an insert sits between operations of
  one setup.
- A post may still do something with an instruction it does not understand the way the user
  meant: posts are the user's customization (ADR-0004 amendment).
