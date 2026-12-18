# Formulas and variables

A numeric field can hold a **formula** in place of a number, such as `#tool_diameter * 0.4` or
`60 / #spindle_rpm`. OxCAM works the formula out, rounds the result to the field's decimals and
keeps that as the field's value. That value is the one the toolpaths and the G-code use, exactly
as the field shows it.

## Where you can use a formula

- **An operation's fields:** its strategy's numeric parameters, on whichever tab they are; the
  cutting values it sets for itself, such as its speeds, feeds and step down (with a tool and a
  cutting preset); the offsets of its heights; and the offsets of its front and back limits, on
  the operations that have them. [Other fields that take a formula](#other-fields-that-take-a-formula) lists the ones
  that are not strategy parameters.
- **A cutting preset's fields** in the tool library: Cutting speed, Spindle speed, Feed per
  tooth, Feed rate, Plunge feed, Ramp feed, Lead feed, Pull feed, Lead feed per revolution,
  Part-off end feed, Ramp angle, Axial depth and Radial depth. A preset's formulas can use only
  the [tool variables](#tool-variables), in the tool's unit.

## Entering a formula

Type the formula in the field and press ++enter++, or leave the field. Anything that does not
read as a number (with or without a unit) is taken as a formula. A leading `=` is allowed and
ignored.

The field then shows the value worked out, with a small italic **f** in front of it. Hold the
pointer over the field to see the formula in its tooltip. Click in the field to edit the
formula: the field shows it, selected.

To remove a formula, type a number in its place. The number becomes the field's value.

Some fields are one value shown two ways, and a value has one formula. **Cutting speed** and
**Spindle speed** are one value, and **Feed per tooth**, **Feed per revolution** and **Feed
rate** are another: a formula in one of them removes the formula of the others.

### When a formula cannot be worked out

When a formula cannot be worked out, the field keeps the value it had and its **f** and text
turn red. Its tooltip says why and where, for example
`division by zero (at character 7)`. OxCAM refuses to generate the operation's toolpath until
the formula is corrected or replaced by a number, and says which field it is.

A formula cannot be worked out when it has a syntax error, uses an unknown variable or one
without a value, divides by zero, takes the square root of a negative number, gives a result
outside the field's range, or depends on itself (through another field's formula, too).

Formulas are worked out again on every change to the project and when a project opens, so a
field follows the values it uses.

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
  `0.01in` is `0.254`. Only lengths take a unit in a formula. The foot mark `'` is not read in
  a formula: write `ft`.
- `^` binds tighter than a minus sign in front of a value, so `-2^2` is `-4`, and it groups from
  the right: `2^3^2` is `2^9`.
- `*` and `/` come before `+` and `-`.
- Spaces between values and operators are ignored, but a unit goes right after its number.
  Names of variables, functions and units are not case-sensitive.
- The decimal point is always `.`, whatever your language settings.

### Functions

| Function | Result |
|---|---|
| `min(a, b, ...)` | The smallest of its values |
| `max(a, b, ...)` | The largest of its values |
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
`#tool_pitch has no value: the tool is not a tap or thread mill`.

## Choosing a variable from a list

In a field that takes a formula, type `#`. A list opens under the cursor with the variables the
field can use, each with its value and unit, for example `#tool_diameter  = 10 mm`, or why it has
none. Keep typing to narrow the list to the names that start with what you typed. Hold the
pointer over an entry to see what the variable is. Click an entry, or select it and press
++enter++, to put it in the formula.

An operation's list has the tool variables, the cutting values, the operation's own strategy
parameters and the project's variables. A cutting preset's list has the tool variables.

## Project variables

A project can have variables of its own, such as a wall thickness or a clearance you use in many
operations. Its operations' formulas use them like the built-in ones: `#wall * 2`. The tool
library's cutting presets do not use them.

### Making a variable from a formula

Type a formula with a variable the project does not have in an operation's field, and press
++enter++. OxCAM asks for the variable's value: the dialog shows the name, `#wall`, and a box for
its value. **Submit** is available once the value reads as one. When the formula has more than one
such variable, it asks for each in turn.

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

## Built-in variables

These tables are written from OxCAM's code, so they list every variable the program has.

--8<-- "formula-variables.md"
