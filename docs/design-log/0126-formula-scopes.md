# DL-0126: Formula scopes: project variables, setups and operations

- **Status:** implemented (#311, #345)
- **Module:** libs/document (`Formulas`), apps/opencam-gui (the fields that take a formula)
- **Patent gate:** low (citation only); evaluation of formulas over nested scopes
- **Author(s):** OxCAM contributors

## Problem

DL-0120 lets an operation's numeric fields and a tool's cutting presets hold a formula. Every
other numeric field takes only a number: a setup's stock cannot be sized from the part
(`#part_size_x + 2`), a WCS offset cannot follow a project variable, and a project variable
cannot be worked out from others. Every numeric field should take a formula; what a formula
can use then depends on where its field is, its *scope*. The output rule stays (ADR-0004): what
generation and posting use is a stored value the field shows, never a formula evaluated on the
way.

## Approach

**Scopes.** A field sees the variables of its own scope and of every scope that holds it. A name
in an inner scope hides the same name of an outer one.

| Field in | Its own variables | Sees also |
|---|---|---|
| Project variables | the other project variables, the models | |
| Setup | the setup's fields by key, its part in its WCS | the project's |
| Operation | its tool, cutting values and fields (DL-0120) | its setup's, the project's |
| Tool, cutting preset (library) | the tool's (DL-0120) | nothing else |

A tool's presets live in libraries outside any project, so they keep their own scope.

**Part variables.** Lengths in the project's display unit, from the model's box along the axes
asked for (`Document::modelBounds`, which stock sized from the part uses too; in a project from before
0.6, the box its stock was sized on, DL-0143):

- `#part_size_x`, `#part_size_y`, `#part_size_z`: the box's sizes.
- `#part_min_x` … `#part_min_z`, `#part_max_x` … `#part_max_z`: its sides.
- On a lathe, `#part_length` (the size along the spindle, WCS Z) and `#part_diameter` (twice the
  part's largest distance from the spindle axis, the WCS Z axis through the WCS origin, measured
  on the vertices of its mesh as `Document::modelRadius` does; measured only in a lathe's setup).

In a setup (and its operations) the part is the setup's part, measured along its WCS axes from
its WCS origin. At project scope it is the model the setups take as their part when they all
take the same one, else the project's only model when it has one; otherwise `#part_…` has no
value and says so. Every model also has variables of its own, in its own frame (its file's
coordinates, before its placement): `#<name>_size_x` and the others above, where `<name>` is the
model's name made into a variable name: lower case, without a `.step` or `.stp` extension, each
run of other characters than letters and digits made one `_`, and `model_` in front of one that
would start with a digit. Renaming the model renames them (the formulas that use the old name
then cannot be evaluated, as for a project variable). In the project's order, a model whose name
another model has, or is `part`, or whose variables a project variable or a built-in has, gets the
first of `_2`, `_3`… that is free: a model added never takes a name formulas already read. So
does a model added whose name a model had before the change (renamed or removed since) while
formulas still read its variables: they keep failing rather than read the model added. A
numbered name is kept in the model (`variable_name` in the file) while its name gives it, so a
model renamed or removed never hands its name on to another: the formulas that read it fail. A
model whose placement is not valid has no values; only the formulas that read them fail.

**Setup variables.** A setup's numeric fields, by key, in the display unit: the stock's
`#stock_width`, `#stock_length`, `#stock_height` (a fixed box, along the stock's X, Y, Z),
`#stock_diameter` and `#stock_length` (a fixed bar; a hex bar's size across flats),
`#stock_inner_diameter` (a tube), `#stock_offset_side`, `#stock_offset_top`,
`#stock_offset_bottom`, `#stock_round_to` (stock offset from the part) and
`#stock_position_x` … `_z` (the positions the setup page shows); `#wcs_offset_x` … `_z` (the
WCS origin from a reference) or `#wcs_origin_x` … `_z` (an origin as set, from earlier files);
`#fixture_clearance`; on a lathe `#tailstock_tip_z`, `#tailstock_centre_diameter`,
`#tailstock_quill_diameter`, `#tailstock_quill_length`, `#steady_rest_z`, `#steady_rest_width`,
`#steady_rest_grip_diameter`, `#steady_rest_outer_diameter`; the workholding's
`#workholding_opening`, `#workholding_shift`, `#workholding_stop_offset`,
`#workholding_grip_depth`, and with soft jaws bored `#workholding_bore_diameter` (bored to a
typed diameter) or `#workholding_bore_clearance` (to the held one), `#workholding_bore_depth`,
`#workholding_bore_clamp_diameter`; the placement's `#placement_offset_x` … `_z` and
`#placement_rotation_x` … `_z` (a setup placed explicitly). A field exists, and its variable with it, only while the setup shows it (a fixed
box has no `#stock_offset_side`). Fields that belong to an item of the setup take a formula
but are no variables, as their keys name the item: a workholding member's travel
`workholding.travel.<member>` (a member of the template not linked to another), a turret tool's
`turret.<tool>.overhang`, `.tip_x`, `.tip_z`, and a pattern folder's `pattern.<folder>.count_1`,
`.spacing_1`, `.count_2`, `.spacing_2` (linear) or `.count`, `.angle`, `.centre_x`, `.centre_y`
(circular). The names of the setup and part variables are built-in: no project variable takes
one. A linked setup's workholding is its source's (copied from it after the source's formulas,
setups in order), so it has no workholding fields of its own; a tool twice in a turret has no
fields by its id. A pattern whose formulas' values make no pattern (a zero spacing for two
instances) keeps the values it had, and its formulas are its problems. A folder id found twice
in a setup (a file edited by hand) has no fields by it.

**Operation fields beyond the parameters (#345).** An operation with a tool orientation of its
own has `orientation.tilt`, `.lean` and `.spin`, its turns in degrees as the Orientation tab
shows them (rounded to its three decimals; the axes are set from the turns, `fromAngles`). An
operation whose geometry has open contours has `contour.<n>.extend_start` and `.extend_end` per
contour number, set on every edge of the contour. The orientation reset, or the contour gone,
takes its formulas with it. An operation moved or pasted into a setup whose WCS is turned from its own
keeps its tool's direction on the part, so its turns change and their formulas are removed.

**Model placements (#345).** A model's position and turns, `origin_x` … `_z` and
`rotation_x` … `_z` (the model page's fields: the display unit, degrees), take formulas of the
project scope, kept in `ModelEntry::formulas`. The model variables are measured in each model's
own frame, so a placement's formula cannot read its own result: there is no geometric loop. A
broken one blocks generating the setups that hold the model, as their part, their stock or a
fixture.

**Storage.** As for operations (DL-0120): a formula's result, rounded to its field's decimals,
is stored as the field's value where it always lives (the setup's stock, WCS, supports,
turret, folders), and the formula beside it, in `Setup::formulas` by field key. A project
variable keeps its formula in `ProjectVariable::formula` and its result in `value`, as a plain
number in the display unit (six decimals at most); a value typed replaces the formula. Both are
written to `project.json` only when there are some, so files without them read and write as
before. Generation, posting, the commands and the queries read the stored values only.

**Evaluation order.** `applyFormulas` evaluates the tools' presets (their own scope), then the
project variables, then the models' placements, then each setup's formulas, then each
operation's. Each scope sees only the
scopes around it, which are evaluated before it, so a dependency never runs from an outer scope
into an inner one and no cycle can cross scopes through the variables. Within a scope a formula
is evaluated on demand: a variable whose value comes from a field (or a project variable) with
a formula evaluates that one first, and one reached again while it is being evaluated is a cycle,
reported on the field that closes it.

**The geometry loop.** One dependency is not a variable: a setup's WCS origin is measured from
its stock's box (or the part's, the fixtures'), and the part's sides in the setup are measured
from that origin. A stock formula of the part's sides changes the stock, which moves the origin,
which changes the sides. One routine settles them (`Document::settleFormulas`), for an edit, for
a project opened (the saved values as the baseline) and for the check of a change made as a whole
(`applyChange`, from the project before it). It evaluates the formulas and, while a setup's value
changed, measures the origins and evaluates again, four passes at most; not settled, one more
evaluation on a copy tells which values would still move and which formulas fail with the values
as they now are. A setup value whose formula fails, or would still move, is no value of it: it
goes back to its baseline value and is held there (its formula left out) while the passes run
again, so everything that follows from it (the setup's other values, linked workholdings, WCS
origins, operations) is evaluated from the value kept. An operation value whose formula then fails
keeps its baseline value too. Such a field's problem is reported where it is ("its value does not
settle: it depends on the WCS origin, which depends on it"): an evaluation of the stored project
that gives another value than the stored one is such a problem. A placement kept in place after
an edit (`keepPlacementsInPlace`) is followed by the same routine again when a setup has a
placement formula, so a value kept is never evaluated anew without its origin measured.

**Recomputed.** As DL-0120: after every change, in the same undo step, and when a project is
opened. A model's file replaced or reloaded, a model renamed or moved, a project variable changed
are changes like any other: the values that follow them follow.

**No fallback.** A formula that cannot be evaluated (a syntax error, an unknown variable, a
variable without a value such as `#part_size_x` of a setup without a part, a cycle, a value out
of the field's range, one that does not settle) leaves its field's value as it was and is a
problem of the field. Generation refuses every operation of a setup with such a problem, naming
the field and the setup, and so does a problem of a setup its stock comes from (an NC insert's
too, when generating and posting); an operation's
own problems are refused as before. A project variable
whose formula cannot be evaluated has no value: the formulas that use it cannot be evaluated
either, and say why. A formula for a field the setup no longer has (the tailstock taken away, a
pattern folder removed, a box made a bar) is removed with it.

**Commands.** `setup.set` takes `formulas` among the fields, as the file has them (a field key
to its formula, null to remove one); a value given for a field with a formula replaces the
formula unless the formula is given too (given: the patch sets it, to its value or another;
told by applying it to the setup with the field marked off its value, twice with two marks, as
a value given can equal one of them).
`folder.set` does the same for a pattern's values, and a folder duplicated or moved (or its
setup duplicated) takes its pattern's formulas along. A formula given is refused if it cannot be
evaluated (against the WCS the edit resolves), or if its value does not settle; the whole edit
is then refused.
`model.set` takes `formulas` the same way for a model's placement fields; a new `origin` or
`axes` replaces the formulas of the fields it changes.
`variable.add` and `variable.set` take `formula` (`""` removes it, as their help says: command
arguments are typed and have no null). `setup.get` lists the
setup's formulas with their problems, `variable.list` the variables' formulas and values.

**Editing (the GUI).** The setup page's numeric fields (fixture clearance, the stock, the WCS
offsets, the lathe supports), the turret's stickouts and tips, the work along the spindle, and
a pattern folder's counts, spacings, centre and angle take formulas as an operation's do
(`UnitSpinBox::enableFormulas`): `#` lists the variables of the field's scope with their values,
and Enter on a formula with a variable the project does not have asks for it (#302). The
project variables' values are such fields too, listing the project scope's variables; a value
that is not a number is a formula. So are a model's position and turns (project scope), an
operation's turns, the workholding dialog's fields and Place on machine's offsets and turns. The
editors that are applied as a whole (an open contour's settings, Place on machine) keep the
formulas entered, and the variables asked for, until OK or Done; the workholding dialog applies
them to its copy of the project, which OK takes back with the variables it made.

**Toolpath key.** The values a toolpath is cut from are in its key already. What a formula adds
is whether it can be evaluated, so the key has the formulas of the setups it holds (they are
part of the setup) and the project variables their formulas, the operations' and the models'
placements' use, with the
variables those variables' formulas use in turn. A name the formulas use that is no project
variable's adds what it reads: a model's id, file and placement for a model's variable, or
nothing; a model renamed so that the name reads another or none changes the key.

## Sources

- H. Abelson, G. J. Sussman, *Structure and Interpretation of Computer Programs*, 2nd ed., MIT
  Press, 1996, sec. 3.2 (environments as frames, each with its enclosing environment; a name is
  looked up from the innermost frame outward). ISBN 978-0-262-51087-5.
- T. H. Cormen, C. E. Leiserson, R. L. Rivest, C. Stein, *Introduction to Algorithms*, 3rd ed.,
  MIT Press, 2009, sec. 22.3-22.4 (depth-first search: a node reached again while it is on the
  stack closes a cycle). ISBN 978-0-262-03384-8.

## Deviations from sources

The scopes are fixed by where a field is, not made at run time. The depth-first evaluation is
DL-0120's, run per scope.

## Correctness and tests

`tests/unit/document/FormulaScopesTest.cpp`: each scope's variable list (the part and a model's
variables at project scope; the setup's fields in a setup; the tool's only in an operation); a
project variable from the part's size, a setup's stock offset from it and an operation from the
setup's field, all following a new value in one undo step and back; the file round trip; a value
typed replacing a setup's formula; refusals at the command (an unknown name, an unknown field, a
cycle between variables); and a formula broken after the fact, which keeps the stored value,
names the field and blocks generation.
`tests/unit/document/FormulaPlacesTest.cpp`: the soft jaws' bore, a member's travel and the
placement's turns; an open contour's extends and an operation's turns; a model's placement
through `model.set`, undo, a typed value, refusals, the GUI's change and the file.
`oxcam-gui-test --formula-places-test` enters one in each place #345 added.
`oxcam-gui-test --project-variables-test` also checks the `#` list of a setup's field and of a
project variable's value, and enters a formula in each.

## Known limitations

- The part's box is its model's bounding box along the WCS axes: exact for a part lying along
  them, larger otherwise (as stock sized from the part is).
- The stock variables are its fields, not the resolved stock: stock offset from the part has no
  `#stock_length`.
- Not yet: the library dialogs (machines, workholding, fittings) take numbers only.
- A turn typed at Lean (or a model's Y turn) of ±90 degrees is gimbal lock: the other two turns
  are then one, and a formula of either can read back as the other's value.
