# Formulas and variables

A numeric field can hold a **formula** in place of a number, such as `#tool_diameter * 0.4` or
`60 / #spindle_rpm`. OxCAM works the formula out, rounds the result to the field's decimals and
keeps that as the field's value. A field that holds a whole number, such as a count, rounds the
result to a whole number. The toolpaths and the G-code use that value, exactly as the field shows
it.

## Where you can use a formula

- **An operation's fields:** its strategy's numeric parameters, on whichever tab they are; the
  cutting values it sets for itself, such as its speeds, feeds and step down (with a tool and a
  cutting preset); the offsets of its heights; and the offsets of its front and back limits, on
  the operations that have them. **Tilt**, **Lean** and **Spin** on the Orientation tab take a
  formula too, as do **Extend start** and **Extend end** in an open contour's settings.
  [Other fields that take a formula](#other-fields-that-take-a-formula) lists the ones that are
  not strategy parameters.
- **A setup's fields:** the stock's sizes, offsets and position, the WCS origin's offsets, the
  fixture clearance, the lathe's tailstock and steady rest, the turret's stickouts and tips, and
  a pattern folder's counts, spacings, angle and centre. In the workholding dialog, the jaw
  opening, shift, stop offset, grip depth (not in a
  vise with parallels), the soft jaws' bore and a member's travel take one.
  In Place on machine, the offsets and rotations do. [Setup variables](#setup-variables) lists
  the fields a setup can have by their names.
- **A model's position and rotation**, on the model's page. [Model fields](#model-fields) lists
  them.
- **A project variable's value**, on the project's page: see
  [Project variables](#project-variables).
- **A cutting preset's fields** in the [tool library](tool-library.md#cutting-presets):
  **Cutting speed**, **Spindle speed**, **Feed per tooth**, **Feed rate**, **Plunge feed**,
  **Ramp feed**, **Lead feed**, **Link feed**, **Pull feed**, **Lead feed per revolution**,
  **Part-off end feed**, **Ramp angle**, **Axial (step down)** and **Radial (stepover)**. A
  preset's formulas can use only the [tool variables](#tool-variables), in the tool's unit.

Choices and tick boxes do not take formulas.

### What a formula can use

What a formula can use depends on where its field is:

| Field | Variables |
|---|---|
| A project variable's value | The other project variables, the [project's part and its models](#the-part-and-the-models-in-the-project) |
| A model's position or rotation | The project variables, the [project's part and its models](#the-part-and-the-models-in-the-project) |
| A setup's field | The setup's fields by name, the [part in the setup](#the-part-in-a-setup), the models, the project variables |
| An operation's field | The tool's, the cutting values, its strategy's parameters, and all a setup's field can use, of its setup |
| A cutting preset's field | The tool's |

A name in the field's own scope hides the same name further out. In a setup, `#part_size_x` is
the part's size along the setup's WCS axes. In a project variable's value, the same name is the
part's own size.

## Entering a formula

Type the formula in the field and press ++enter++, or leave the field. Anything that does not
read as a number (with or without a unit) is taken as a formula. A leading `=` is allowed and
ignored.

The field then shows the value worked out, with a small italic **f** in front of it. Hold the
pointer over the field to see the formula in its tooltip ("Formula: #tool_diameter * 0.4"). Click
in the field, or on the **f**, to edit the formula: the field shows it, selected.

To remove a formula, type a number in its place. The number becomes the field's value.

Some fields are one value shown two ways, and a value has one formula. **Cutting speed** and
**Spindle speed** are one value, and **Feed per tooth**, **Feed per revolution** and **Feed
rate** are another: a formula in one of them removes the formula of the others.

In an open contour's settings, the workholding dialog and Place on machine, a formula you enter
takes effect when you press **OK** or **Done**, like a typed number. **Cancel** discards it.

### When a formula cannot be worked out

When a formula cannot be worked out, the field keeps the value it had and its **f** and text
turn red. Its tooltip adds "It cannot be evaluated:" with the reason and the place, for example
`division by zero (at character 7)`. OxCAM refuses to generate the operation's toolpath until
the formula is corrected or replaced by a number, and says which field it is
([Troubleshooting](troubleshooting.md)). A setup's formula that cannot be worked out stops every
operation of the setup, its G-code inserts included, and of the setups whose stock comes from
it. The cutting presets dialog lists a preset's formulas that cannot be worked out in red under
its fields.

A formula cannot be worked out when it has a syntax error, uses an unknown variable or one
without a value, divides by zero, takes the square root of a negative number or the tangent of
90 degrees, gives a result outside the field's range, or depends on itself (through another
field's formula, too). A
setup's formula of the part's position can also have no value to settle on: the stock sized from
the part's sides moves the WCS origin, which moves the part's sides. Such a field keeps the value
it had, and its tooltip says that its value does not settle.

Formulas are worked out again on every change to the project, a model reloaded or renamed
included, and when a project opens, so a field follows the values it uses: first the project
variables, then the setups, then the operations.

## Syntax

| What | How to write it | Example |
|---|---|---|
| Numbers | Digits, a `.` as the decimal point, an optional exponent | `0.5`, `.25`, `1e-3` |
| Lengths with a unit | A number with the unit right after it: `mm`, `cm`, `m`, `in`, `"` or `ft` | `0.01in`, `0.5"`, `2mm` |
| Variables | `#` and the variable's name | `#tool_diameter` |
| Arithmetic | `+`, `-`, `*`, `/` | `#tool_diameter / 2 - 0.1` |
| Powers | `^` | `#tool_diameter ^ 2` |
| Grouping | Parentheses | `(#a + #b) / 2` |
| The constant π | `pi` | `pi * #tool_diameter` |

- A length with a unit is converted to the field's length unit: in a millimetre project,
  `0.01in` is `0.254`. Only lengths take a unit in a formula, and only in a field that holds a
  length. Elsewhere the formula cannot be worked out, and the reason names the unit. The foot
  mark `'` is not read in a formula: write `ft`.
- `^` binds tighter than a minus sign in front of a value, so `-2^2` is `-4`, and it groups from
  the right: `2^3^2` is `2^9`.
- `*` and `/` come before `+` and `-`.
- Spaces between values and operators are ignored, but a unit goes right after its number.
  Names of variables, functions and units are not case-sensitive.
- The decimal point is always `.`, whatever your language settings.

### Functions

| Function | Result |
|---|---|
| `min(a, b, ...)` | The smallest of its values (1 to 64 of them) |
| `max(a, b, ...)` | The largest of its values (1 to 64 of them) |
| `abs(x)` | `x` without its sign |
| `sqrt(x)` | The square root of `x` |
| `round(x)` | `x` rounded to a whole number |
| `round(x, n)` | `x` rounded to `n` decimals; `n` is a whole number from 0 to 12 |
| `floor(x)` | The largest whole number not above `x` |
| `ceil(x)` | The smallest whole number not below `x` |
| `sin(x)`, `cos(x)`, `tan(x)` | Of an angle `x` in degrees |
| `atan(x)` | The angle, in degrees, whose tangent is `x` |

`round` rounds halves away from zero, as the fields do.

## Variable values and units

A variable's value is what its field shows, in the project's units: in a millimetre project,
lengths are in mm, feeds in mm/min and cutting speeds in m/min; in an inch project, lengths are in
inches, feeds in in/min and cutting speeds in ft/min. Spindle speeds are in rpm, angles in
degrees and times in seconds. A formula's result is in the unit its field shows.

A variable can have no value: `#tool_pitch` of an end mill, or a cutting value of an operation
without a cutting preset. A formula that uses it cannot be worked out, and says why, for example
`#tool_pitch has no value: the tool is not a tap, thread mill or threading insert`.

A turning tool's variables are its insert's. `#tool_corner_radius` is the nose radius,
`#tool_pitch` a threading insert's pitch and `#tool_width` a grooving or parting insert's width.
The milling ones (`#tool_diameter`, `#tool_flutes`, `#tool_flute_length`, `#tool_tip_angle`)
have no value on a turning tool.

## Choosing a variable from a list

In a field that takes a formula, type `#`. A list opens under the cursor with the variables the
field can use, each with its value and unit, for example `#tool_diameter  = 10 mm`, or why it has
none: `#tool_pitch  (no value: the tool is not a tap, thread mill or threading insert)`. Keep
typing to narrow the list to the names that start with what you typed. Hold the pointer over an
entry to see what the variable is. Click an entry, or select it and press ++enter++, to put it in
the formula.

The list has exactly the variables of the field's scope (see
[What a formula can use](#what-a-formula-can-use)).

## Project variables

A project can have variables of its own, such as a wall thickness or a clearance you use in many
operations. Its setups' and operations' formulas use them like the built-in ones: `#wall * 2`.
The tool library's cutting presets do not use them.

### Making a variable from a formula

Type a formula with a variable the project does not have in an operation's or a setup's field,
and press ++enter++. OxCAM asks for the variable's value: the dialog shows the name, `#wall`, and
a box for its value. **Submit** is available once the value reads as one. When the formula has
more than one such variable, it asks for each in turn.

- **Submit** makes the variables and sets the formula, as one step you can undo. The field takes
  the formula's value.
- **Cancel** sets the formula as you typed it. It cannot be worked out, so the field shows its
  error until you make the variable or change the formula.

OxCAM asks only when you press ++enter++: leaving the field sets the formula without asking. It
does not ask when one of the names cannot be a project variable, such as a built-in variable's:
the field shows its error.

### The project's list of variables

Select the project, at the top of the project tree, to see its page. Its **Variables** list has a
**Name** and a **Value** for each variable.

- **Add** starts a new row: type its name and its value. The variable is made once it has both.
- Edit a name or a value in its cell. A changed value works out every formula that uses it again.
- **Delete** removes the selected variable.

Renaming or deleting a variable leaves the formulas that use it as they are: they cannot be worked
out until you change them or make the variable again.

### Names and values

- A name is a letter or `_`, then letters, digits and `_`. Names are kept in lower case. A `#`
  typed before a name in the list is left out.
- A name cannot be a built-in variable's, and the project cannot have two variables of the same
  name.
- A value is a number in the project's display unit, such as `0.2`, or a length with its unit,
  such as `0.2mm` or `0.01in`, which is converted to the display unit. The value is kept as you
  typed it, so a plain number stays the same number if you change the project's display unit,
  and a length with its unit stays the same length.
- A value can be a formula, such as `#part_size_z / 2` or `#wall * 2`, of the other project
  variables and of the [project's part and its models](#the-part-and-the-models-in-the-project).
  It shows the value worked out, like any field with a formula. Type a number to replace the
  formula.

## Built-in variables

The tables below list every variable the program has.

--8<-- "formula-variables.md"
