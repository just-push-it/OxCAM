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
there) and the fields of that kind. A new insert's kind is the menu entry you chose.

The project tree shows what each insert writes beside its name: `M01` or `M00` with the message,
`Dwell 2 s`, the comment in parentheses, the first line of raw G-code, or the snippet's name. An
insert that cannot be posted (an empty comment, say) shows its problem in the tree like an
operation that failed to generate.

## Stops

**Message** is a comment written before the M01 or M00, telling the operator what to do (FLIP PART,
say). It is one line, and optional. M01 stops the machine only when the control's optional stop
switch is on.

A stop counts as 0 s in the cycle time. After a stop the next operation turns the spindle and the
coolant on again, even when they did not change: the operator may have stopped them with the door
open.

## Dwell

**Seconds** (default 1 s) is how long the machine pauses. 0 refuses to generate. The post writes the dwell in
the form your control takes (half a second is `G4 P500` or `G4 X0.5` on the Fanuc-style posts,
by their settings). The dwell's time is in the cycle time.

## Comment or message

**Comment** is one line of text. The post writes it as its comments, `(TEXT)` on most controls. An
empty comment refuses; for more than one line, use raw G-code.

## Raw G-code

**G-code** is written to the program exactly as you type it, one block per line, numbered if the
program numbers its blocks. A line starting with `/` is a block the operator can skip with block
delete. OxCAM adds nothing to it and changes nothing in it, apart from dropping blanks at the end
of a line and empty lines at the end of the text. The text is kept when you leave the field.
Empty raw G-code refuses.

Raw code can move an axis, change the tool, the work offset or the modes, so after it the program
assumes nothing: the next operation goes to the machine's Z reference first, loads its tool again
(even the same one), states the work offset, the spindle and the coolant again, and comes down with
the tool length. The Fanuc-style posts also write their safe start block again after it.

!!! warning "Raw G-code is not simulated"
    The simulation and the collision checks pass over raw G-code and snippets. A move in your raw
    code is not checked against anything: dry-run it.

It counts as 0 s in the cycle time.

## From a snippet

**From snippet…** opens the **Insert From Snippet** window, which is the
[snippet library](#the-snippet-library) with an **Insert** button. Select a snippet and click
**Insert**, or double-click it: the insert is added, named after the snippet. On the insert's
page **Kind** reads **From a snippet**, and under it:

- **Snippet** chooses another of the project's snippets, or **From the library…** to take one from
  the library. An insert whose kind you changed to **From a snippet** starts at
  **(choose a snippet)** and refuses until you choose one.
- A field for each of the snippet's parameters, under the parameter's label. Leave one empty to
  use the snippet's default, shown greyed in the field.
- **Output** shows exactly what the insert writes to the program, or what is wrong with the values.

The snippet's description is shown under **Snippet**. A snippet marked for one machine or control
also shows a warning to check its codes against your machine's manual.

An insert copies its snippet into the project, so the project posts the same on another computer
or after the library changes. When the library's copy was saved later and differs, the insert's
page shows **Update From Library**, which replaces the project's copy for every insert that uses
it.

What follows a snippet in the program is as after raw G-code.

## The snippet library

**Libraries > Snippet Library** edits your snippets. A new library starts with three examples: an
optional stop with a message, and chip conveyor on (M31) and off (M33), marked as for one machine
since those are Haas codes. The library is a folder with one `.json` file per snippet.

The list on the left has every snippet, those for one machine or control marked
**(for one machine)**. A file in the folder that cannot be read is listed under **Not loaded:**
with the reason. Each snippet has:

| Field | What it is |
| --- | --- |
| **Name** | Shown in the lists and as the name of a new insert. |
| **Description** | Shown on the insert's page when the snippet is chosen. |
| **For one machine or control** | Its codes are not common to Fanuc-style controls: inserts that use it show a warning. |
| **G-code** | The blocks, one per line, with `{key}` where a parameter's value goes. |
| **Parameters** | One row per value an insert sets: **Key**, **Label**, **Number**, **Default**. **Add Parameter** adds a row and **Remove Parameter** removes the selected one. |

**Key** is the name in the placeholder. **Label** names the field on the insert's page; left
empty, the field shows the key. **Number** has the value checked as a number, and **Default** is
used when the insert leaves the field empty.

| Button | What it does |
| --- | --- |
| **New** | Adds a snippet called **New snippet** whose G-code is `M01`, for you to change. |
| **Duplicate** | Copies the selected snippet as *name* **copy**. |
| **Delete** | Deletes the selected snippet from the library, after asking. Projects that use it keep their own copy. |
| **Import…** | Adds a snippet from a `.json` file. |
| **Export…** | Writes the selected snippet to a `.json` file, to share it or move it to another computer. |
| **Save** | Keeps the changes to the snippet you are editing. |

With unsaved changes, selecting another snippet, exporting, or closing the window asks whether
to save them. A snippet with no name, two parameters with the same key, a key that is not a valid
one, or a number parameter whose default is not a number is not saved, and a message says which.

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
