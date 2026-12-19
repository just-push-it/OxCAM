# Posting a program

Posting turns a setup's toolpaths into the G-code program for its machine. Writing and managing
post processors is in [Post processors](posts/README.md).

## What a program holds

One program is one setup's. It has every operation of the setup that is turned on, in the order
of the project tree, with the [G-code inserts](operations/gcode-inserts.md) between them.

- An operation that is turned off (**Enabled** unticked, struck out in the tree) is left out.
- An operation in a [pattern folder](setups.md#pattern-folders) is posted at every instance of
  the pattern.
- On a lathe, a setup with a transfer to the sub-spindle posts the sub-spindle's setup in the
  same program. Posting the sub-spindle's setup on its own is refused with "post setup '...',
  whose program runs both".

A project with several setups gives one program per setup: post each in turn. See
[Several setups](setups.md#several-setups).

## Posting a setup

**Setup > Post Process** (++ctrl+p++) posts the current setup. **Post Process** in a setup's
right-click menu does the same. With no setup in the project it says "Add a setup with operations
first."

1. The **Post process** dialog opens. Check the post and its options
   ([below](#the-post-and-its-options)) and press **Post**.
2. OxCAM generates the toolpaths that are not generated yet, works out the machine's moves for
   each operation, and runs the post. A progress window names the step it is at, for example
   "Generating Roughing…" or "Posting with ...". **Cancel** stops it; the status bar then says
   "Post processing cancelled".
3. The **Posted program** window shows the result ([below](#the-posted-program)).

The post and option values you chose are stored with the setup as one step that
**Edit > Undo** takes back, also when you cancel the posting afterwards.

## Posting some of the operations

**Setup > Post Selected** posts only the operations selected in the project tree. It is also in
the right-click menu of an operation, and **Post** in a folder's right-click menu posts the
folder's operations the same way.

The result is a complete program, with its start and end, of just those operations in their
program order. Its suggested file name ends in `_partial`.

- The selection must be within one setup. Otherwise: "The selected toolpaths are in 2 setups. A
  program is one setup's: select toolpaths of one setup to post them."
- Selected operations that are turned off are not posted, and the result lists each as
  "*name*: turned off; not posted". When all of them are off, nothing is posted: "The selected
  toolpaths are turned off, and toolpaths turned off are not posted. Turn on the ones to post."
- To post operations of a sub-spindle's setup, select the transfer that hands it the part too.

## The post and its options

The dialog names the setup and its machine at the top.

**Post** is the post processor the program is written with. The list has:

| Entry | What it is |
|---|---|
| **Machine default: ...** | The machine's default post, set in the machine library. A setup that has never chosen a post uses it. |
| **Built in** | The posts that come with OxCAM. They are listed only when **Show built-ins** is ticked, apart from the one the setup uses. |
| **In this project** | The posts the project carries a copy of. |
| **In your library** | The posts in your post library that the project has no copy of yet. |
| **Add a post file...** | Picks a `.js` post file from disk. |

Only posts that write for the machine's kinematics are listed. Choosing a post from your library
or from a file copies it into the project when you press **Post**, so the project posts the same
on another computer. Choosing another post than the machine's default keeps it for this setup.
[Choosing a post](posts/README.md#choosing-a-post) has the full order, and
[The built-in posts](posts/README.md#the-built-in-posts) lists what each one is for.

A post that cannot be used shows the reason in red, and **Post** is greyed out until you choose
another: for example "... does not write for this machine's kinematics (mill4_a)", or the error
of a post file that does not load.

**Program options of** *post* lists the options the post declares for the whole program. Each
row shows where its value comes from:

| Shown | The value is |
|---|---|
| **this setup** | what the setup was last posted with |
| **machine** | the machine's value for its default post, set with **Configure...** next to **Default post** in the machine library |
| **your default** | your saved default for this post, set with **Save as my defaults** here or in **Libraries > Posts** |
| **post default** | the post's own default |
| **changed** | changed here, and stored with the setup when you press **Post** |

They apply in that order: the setup's value wins over the machine's, the machine's over your
default, and your default over the post's.

- **Save as my defaults** saves the values shown as your defaults for this post. Setups and
  machines with no values of their own start from them.
- **Use defaults** drops this setup's values. Each option goes back to the machine's value, else
  your default, else the post's.

A post without program options shows "This post has no program options." Options a post has for
each operation are on the operation's page, at the bottom of the Settings tab
([Post options](operations.md#post-options)).

Choosing another post drops the values the setup had for the old one.

### Setting the post without posting

On the setup's page, [**Post**](setups.md#post) has the same list, and **Configure...** opens the
same dialog under the title **Post settings of** *setup*, with **Save** in place of **Post**. Use
it to set a setup's post and options ahead of time.

For a machine you post with often, set **Default post** and its options once in
**Libraries > Machine Library** ([Machines](machines.md)). Every setup on that machine then starts
from them.

## The posted program

The **Posted program** window shows the number of lines, the warnings in orange, and the program
text, which you can read and copy but not change.

**Save As...** writes the program to a file. The suggested name is the project's name, an
underscore and the setup's name, with spaces made underscores, and the file extension the post
declares: `Bracket_Setup_1.nc`. The built-in posts write `.nc`, and the Centroid posts `.cnc`.
OxCAM writes nothing to disk until you save, and **Close** discards the program. Post again to
get it back.

The window reminds you to verify every program on the machine (dry run, single block, reduced
rapids) before cutting.

### Warnings

A warning does not stop the program. The list can hold:

- the warnings of each operation's toolpath, as on its page;
- "*name*: no toolpath; skipped" for an operation whose toolpath has no moves;
- "*name*: turned off; not posted" (**Post Selected**);
- places where a tool comes closer to the fixtures or workholding than the clearance without
  touching them ([Keep-outs and collisions](keep-outs.md));
- what the post itself reports.

### Program number, name and comments

OxCAM hands the post a program number and a program name. The number is 1000 for the project's
first setup, 1001 for the second, and so on. The name is the project's name and the setup's
name. The generic Fanuc-style posts start the program with both:

```
%
O1000 (Bracket Setup 1)
```

They write each operation's **Name** as a comment before its moves. An operation's **Comment**
is a note of your own; the post receives it, and the built-in posts do not write it. To put a
comment or a message for the operator in the program, add a
[G-code insert](operations/gcode-inserts.md#comment-or-message).

What the header looks like, and whether there is a program number at all, is the post's to
decide. [The Fanuc base](posts/fanuc-base.md) lists the settings.

### Units

The program's unit is the post's. OxCAM hands every post lengths in millimetres and feeds in
mm/min, whatever unit the window shows, and the post converts if it writes inches. The generic
Fanuc-style posts write millimetres. The Haas-style mill post and the Centroid and MASSO posts
have a **Program units** option (**mm** or **inch**) in the dialog.

## When posting is refused

OxCAM never writes part of a program. When any operation fails, or the post refuses, a message
shows **The program was not posted:** with one line per problem, most starting with the
operation's name. Fix them and post again.

Before a program is written, OxCAM checks:

- **The setup has a machine.** A setup whose machine is neither built in nor in the project is
  refused before the dialog opens, with where to choose one.
- **Every operation generates.** An operation that has no toolpath for a reason on its page
  (no tool, no cutting preset, no geometry) stops the program with that reason.
- **Speeds and feeds are set.** OxCAM never fills in a feed or speed you left at 0. A toolpath
  that needs one is refused, and the message names the value and where to set it: "the toolpath
  plunges but the plunge feed of the cutting preset '...' of T1 is 0: set it in the preset or in
  the operation's speeds and feeds". See [When a value is 0](tool-library.md#when-a-value-is-0).
- **The machine can run it.** Motion beyond an axis's travel, a spindle speed outside the
  machine's range and a feed above its maximum are refused. Nothing is clamped: lower the value
  or correct the machine in the machine library. See
  [What OxCAM checks against the machine](machines.md#what-oxcam-checks-against-the-machine).
- **Nothing runs into the workholding.** A toolpath that touches the fixtures or workholding is
  not posted ([Keep-outs and collisions](keep-outs.md)).
- **The post fits.** The post must write for the machine's kinematics, have the setup's
  [work offset](setups.md#work-offset) within what it declares and the machine has, take the
  tapping cycles the operations use, and write a sub-spindle's work when the program has one.
- **There is something to post.** "the setup has no enabled operations with toolpaths" means
  every operation is turned off or empty.

[Why does posting fail?](troubleshooting.md#why-does-posting-fail) goes through the messages one
by one.

## Checking a program

[Simulation](simulation.md) shows the toolpaths cutting the stock on the machine before you post.
**Show Toolpath Data** in an operation's right-click menu lists its moves with their positions
and feeds in the setup's work coordinates.

The command line can read a posted program back and compare it with the toolpaths:
[Checking the output](posts/README.md#checking-the-output).

## Posts and where they are kept

**Libraries > Posts** lists the posts built into OxCAM, the ones in your post library, and the
copies the open project carries. Copy a built-in post there to change it for your machine. See
[Managing posts](posts/README.md#managing-posts) and [Libraries](libraries.md).
