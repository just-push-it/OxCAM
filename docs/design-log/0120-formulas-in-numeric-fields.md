# DL-0120: Formulas in numeric fields

- **Status:** implemented (#191); project variables (#302)
- **Module:** libs/foundation (`Formula`), libs/tooling (preset formulas), libs/document
  (operation formulas)
- **Patent gate:** low (citation only); arithmetic expression evaluation
- **Author(s):** OxCAM contributors

## Problem

A numeric field may hold a formula instead of a number, so that a value follows the values it
comes from: a dwell of one spindle revolution (`60 / #spindle_rpm`), a helix radius of half the
tool (`#tool_diameter * 0.5`). The output drives machine tools, so the value a toolpath uses must
be exactly the value the field shows (ADR-0004): a formula may never be a hidden derivation.

## Approach

**The value is stored, the formula is the user's rule for it.** The formula's result, rounded to
the field's decimals, is stored as the field's value where values always live
(`Operation::parameters`, its preset overrides, height and limit offsets, a `CuttingPreset`'s
fields). Generation, posting, `ParamReader`, the CLI, MCP and Python read that value and never
evaluate a formula. The formulas are kept beside the values (`Operation::formulas`,
`CuttingPreset::formulas`, by field key), written to `project.json` and tool libraries only when
there are some: files without formulas read and write as before.

**Recomputed with every change.** `Document::modify` evaluates every formula of the project after
each change, in the same undo step, and opening a project does it once; `applyChange` expects the
same, and the tool-library commands evaluate the library's preset formulas. A tool, preset,
spindle speed or parameter that changes changes the values that follow it, and the project is
modified: what is shown and what is cut never differ.

**No fallback.** A formula that cannot be evaluated (a syntax error, an unknown variable, one
without a value such as `#tool_pitch` of a drill, a division by zero, a result outside the
field's range, a reference cycle) leaves the stored value as it was and is a problem of its
field. `operation.get` lists it, and generation refuses the operation with a message naming the
field, the operation and where in the formula it fails. A formula given to `operation.set` or
`operation.add` is refused if it has such a problem; one that an input breaks later (the tool
taken away) stays, as the field's problem. A formula of a cutting value the operation sets for
itself (`preset_overrides.*`) is the exception (#408): with no tool or no cutting preset there is
no preset to override and no such field, so the formula waits, kept and not a problem, and
generation names the missing tool or preset; it gives its value again once there is one. A value
given for a field with a formula replaces the formula, as typing a number in the field does.

**Units.** Every value is in the unit its field shows: a formula of an operation is evaluated in
the project's display unit (mm or in, mm/min or in/min, m/min or ft/min, rpm, degrees, seconds),
a cutting preset's in its tool's unit, as the preset editor shows it. Variables have those units
too, and the result is read as a number typed into the field. A length constant therefore means
different things in a millimetre and an inch project: `#tool_diameter - 0.01` takes 0.01 mm off
in one and 0.01 in in the other. A constant with a length unit right after it (`0.01in`, `0.2mm`,
the units #158's fields take) is that length in either.

**Variables.** The tool's: `#tool_diameter`, `#tool_corner_radius`, `#tool_flutes`,
`#tool_flute_length`, `#tool_length` (stick-out), `#tool_tip_angle`, `#tool_pitch` (taps and
thread mills). An operation's formulas also have its cutting values after its preset and
overrides (`#spindle_rpm`, `#surface_speed`, `#feed_per_tooth`, `#feed_rate`, `#plunge_feed`,
`#ramp_feed`, `#axial_depth`, `#radial_depth`) and its numeric parameters by key (`#peck_depth`,
`#stock_to_leave`); an operation's own parameter of the same name as a cutting value is the one
used. A preset's formulas have the tool's variables only.

**Project variables (#302).** A project keeps variables of its own (`Project::variables`, a
name and a value each, in the order they were made), which its operations' formulas use like the
built-in ones and `#` lists with their values; tool-library preset formulas live outside any
project and keep the tool's variables only. A name is one a formula reads after `#`, in lower
case as formulas read names; a built-in variable's name (the tool's, a cutting value's, any
strategy's numeric parameter's key) is refused, so a project variable never hides one. The value
is kept as typed and read like a constant in a formula: a number in the display unit, or a
length with its unit (`0.2mm`, the same length in a millimetre and an inch project), anything
else refused. A value changed recomputes the formulas that use it in the same undo step, as any
other input does. Renaming or deleting a variable rewrites no formula: those that use the old
name cannot be evaluated, as an unknown variable, until it is there again. They are saved in
`project.json` (`variables`, written only when there are some, so the format keeps its version)
and edited with `variable.add`, `variable.set` and `variable.remove` (`variable.list` and
`project.get` list them), one undo step each.

**Dependencies.** An operation's formulas are evaluated on demand: a variable whose value comes
from fields with formulas (a parameter's key, or `#spindle_rpm` from the cutting speed and
spindle speed fields) evaluates those first, and one reached again while it is being evaluated is
a cycle. The presets' formulas come before the operations', which see their values.

**Syntax.** Numbers (`.5`, `1e-3`), lengths with a unit, variables, `+ - * / ^` (power,
right-associative and tighter than a unary minus), parentheses, unary signs, `min`, `max`, `abs`,
`sqrt`, `round` (to a whole number, or `round(x, n)` to n decimals), `floor`, `ceil`, `sin`, `cos`,
`tan`, `atan` in degrees, and `pi`; an optional leading `=`. The evaluator is a recursive-descent
parser into a small tree, written for this: no scripting engine, no `eval`. Every error carries
its place in the text.

**Editing (the GUI).** The operation editor's numeric fields (the strategy's parameters, the
speeds and feeds, the step down, the height and limit offsets) and the cutting preset editor's
take a formula (`UnitSpinBox::enableFormulas`). Unfocused, a field shows its stored value with an
italic *f* before it, the formula in its tooltip, red with the reason when it cannot be evaluated.
Focused, it shows the formula to edit. Text that does not read as a value is a formula, set when
it is entered (Enter, or leaving the field). Enter on an operation's formula that uses variables
the project does not have asks for each in turn, in a small window with its name, a value box,
Submit and Cancel: all submitted, the variables are made and the formula set as one undo step;
one cancelled, the formula is set as it is and its field errors. Leaving the field asks nothing,
and nothing is asked when one of them cannot be made (a built-in variable's name). The project's
page lists the variables by name and value to add, rename, change and delete. A number typed
replaces the formula, the value shown included. Typing `#` lists the variables with their
current values, those of the word typed so far. Setting one of a value's fields (the spindle
speed, say) removes the formulas of the others (the cutting speed): one value, one formula. The
operation's formulas are edits of the project, one undo step each; the preset editor's go into
the presets it edits, and their values follow at once.

**Rounding.** Half away from zero on the value's own decimal digits (as a field's text shows it:
2.675, which is 2.67499999… in binary, is 2.67).

## Sources

- A. V. Aho, M. S. Lam, R. Sethi, J. D. Ullman, *Compilers: Principles, Techniques, and Tools*,
  2nd ed., Addison-Wesley, 2006, ch. 2 and 4 (recursive-descent parsing of expressions with
  precedence). ISBN 978-0-321-48681-3.

## Deviations from sources

None of substance: one function per precedence level, with the power operator right-associative.

## Correctness and tests

`tests/unit/foundation/FormulaTest.cpp`: precedence and associativity, functions, variables,
errors and their places, numbers with units, rounding. `tests/unit/tooling/PresetFormulaTest.cpp`:
preset formulas in millimetre and inch tools, the spindle speed and feed rate fields, problems,
library files. `tests/unit/document/FormulaDocTest.cpp`: a dwell that follows the spindle speed
(and undo), a typed value replacing a formula, refusals (syntax, unknown field or variable,
cycles), generation refusing a broken formula by name, inch projects, preset formulas seen by an
operation, the project file round trip and files without formulas. `oxcam-gui-test
--check-formula-fields` (`tests/gui/FormulaFieldsCheck.cpp`): focus shows the formula and leaving
shows the value, a formula typed is set, a number typed replaces it, `#` lists the variables.
`tests/unit/document/ProjectVariablesTest.cpp`: formulas following a project variable (and
undo), rename and delete leaving the formulas unable to be evaluated, refused names and values,
units, the command layer, the file round trip, a variable and a formula in one undo step.
`oxcam-gui-test --project-variables-test` (`tests/gui/ProjectVariablesCheck.cpp`): Enter asks,
Submit makes the variable and the field takes its value in one undo step, Cancel leaves the
error, leaving the field asks nothing, two unknown variables asked in turn, and the project's
list (a value changed recomputes, rename and delete leave the error, a row added makes one).

## Known limitations

- A preset field and the field derived from it (cutting speed and spindle speed, feed per tooth
  and feed rate) set the same value: a preset or operation with formulas for both takes the later
  one in the order of `presetFormulaFields` and `operationFormulaFields`.
- A preset's formulas use the tool's variables only, not other preset fields.
- The number formats are ASCII: the decimal point in a formula is always ".".
