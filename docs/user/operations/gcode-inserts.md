# G-code inserts and snippets

A G-code insert puts something into the program between two operations: a stop to check a part or
turn it over, a dwell, a message to the operator, or a few blocks only your machine understands.
It lives in the setup like an operation, so it is posted every time, in its place. Add one from
**Setup > Add Operation > G-code**, or the **G-code** button on the toolbar:

| Menu entry | What it writes |
| --- | --- |
| **Optional stop (M01)** | An optional stop, with an optional message before it. |
| **Program stop (M00)** | A program stop, with an optional message before it. |
| **Dwell** | A dwell of the seconds you set. |
| **Comment or message** | A comment line. |
| **Raw G-code** | Your own G-code, as you type it. |
| **From snippet…** | A snippet from your snippet library, with its values filled in. |

A new insert goes at the end of the setup. Drag it in the project tree to where it belongs: an
optional stop after the roughing, before the finishing passes, lets the operator clear chips and
look at the part.

An insert has no tool, no geometry and no heights. Its page has its **Kind** (you can change it
there) and the fields of that kind.

## Stops

**Message** is a comment written before the M01 or M00, telling the operator what to do (FLIP PART,
say). It is one line, and optional.

A stop counts as 0 s in the cycle time. After a stop the next operation turns the spindle and the
coolant on again, even when they did not change: the operator may have stopped them with the door
open.

## Dwell

**Seconds** (default 1 s) is how long the machine pauses. 0 refuses. The post writes the dwell in
the form your control takes (half a second is `G4 P500` or `G4 X0.5` on the Fanuc-style posts,
by their settings). The dwell's time is in the cycle time.

## Comment or message

**Comment** is one line of text. The post writes it as its comments, `(TEXT)` on most controls. An
empty comment refuses.

## Raw G-code

**G-code** is written to the program exactly as you type it, one block per line, numbered if the
program numbers its blocks. A line starting with `/` is a block the operator can skip with block
delete. OxCAM adds nothing to it and changes nothing in it.

Raw code can move an axis, change the tool, the work offset or the modes, so after it the program
assumes nothing: the next operation goes to the machine's Z reference first, loads its tool again
(even the same one), states the work offset, the spindle and the coolant again, and comes down with
the tool length. The Fanuc-style posts also write their safe start block again after it.

!!! warning "Raw G-code is not simulated"
    The simulation and the collision checks pass over raw G-code and snippets. A move in your raw
    code is not checked against anything: dry-run it.

It counts as 0 s in the cycle time.

## From a snippet

**From snippet…** opens your snippet library to choose one; **Insert** adds the insert, named after
the snippet. On the insert's page:

- **Snippet** chooses another of the project's snippets, or **From the library…** to take one from
  the library.
- A field for each of the snippet's parameters. Leave one empty to use the snippet's default, shown
  greyed in the field.
- **Output** shows exactly what the insert writes to the program, or what is wrong with the values.

A snippet marked for one machine or control shows a warning to check its codes against your
machine's manual.

An insert copies its snippet into the project, so the project posts the same on another computer
or after the library changes. When the library's copy was saved later and differs, the insert's
page shows **Update From Library**, which replaces the project's copy for every insert that uses
it.

What follows a snippet in the program is as after raw G-code.

## The snippet library

**Libraries > Snippet Library** edits your snippets. A new library starts with three examples: an
optional stop with a message, and chip conveyor on (M31) and off (M33), marked as for one machine
since those are Haas codes.

Each snippet has:

| Field | What it is |
| --- | --- |
| **Name** | Shown in the lists and as the name of a new insert. |
| **Description** | Shown on the insert's page when the snippet is chosen. |
| **For one machine or control** | Its codes are not common to Fanuc-style controls: inserts that use it show a warning. |
| **G-code** | The blocks, one per line, with `{key}` where a parameter's value goes. |
| **Parameters** | One row per value an insert sets: **Key**, **Label**, **Number**, **Default**. |

**New**, **Duplicate** and **Delete** manage the list, **Save** keeps the snippet you are editing,
and **Import…** and **Export…** read and write a snippet as a `.json` file, to share one or move
it to another computer. Deleting a snippet from the library leaves the projects that use it with
their own copy.

### Placeholders

`{key}` in the G-code is replaced by the value of the parameter with that key. A key is letters,
digits and `_`, not starting with a digit. Other braces are written as they are, so a macro's
`#{var}` needs no escape unless the snippet has a parameter called `var`.

A value is written as typed, decimal point included. A parameter marked **Number** must be a plain
number (digits, a sign, one decimal point). A value inside a comment can have no parentheses and no
line break, so it cannot close the comment. A parameter with no value and no default refuses.

For example, a snippet that calls one of your macro programs with a station number:

```
(STATION {station})
G65 P9001 A{station}
```

with one parameter: key `station`, label `Station`, **Number** ticked, default `1`. An insert from
it with **Station** set to 2 writes `(STATION 2)` and `G65 P9001 A2`. The program number and its
arguments are your machine's.

## In the post

Each insert reaches the post as one instruction, named after the insert. A post that has no
handler for it refuses to post and names the insert; the built-in posts write every kind. See
[G-code inserts in the NC program](../posts/nc-program.md#g-code-inserts).
