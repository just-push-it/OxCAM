# Simulation

**Setup > Simulate** (++f5++) cuts the current setup's stock with its toolpaths, in order, and
checks every move for collisions. The result shows in the 3D view and in the simulation panel
(**View > Simulation Panel**), paused at the end of the last operation. With one of the setup's
operations selected in the project tree, it opens paused at that operation's start; with a folder
selected, at the start of its first operation.

**Simulate** at the top of the panel does the same as ++f5++. Until you simulate, the panel says
"Not simulated yet. Simulate (F5) cuts the stock with the current setup's toolpaths."

The simulation runs in the background, and the panel shows "Simulating" with the setup's name and
a progress bar. **Cancel** stops it. Pressing ++f5++ again when nothing has changed shows the same
simulation without running it again. After a change, the simulation keeps the leading operations
whose stock is still the same and goes on from the first one that changed.

Canned cycles are simulated as the moves they stand for, so playback shows every feed, peck and
retract of a drilling cycle. An operation in a pattern folder is simulated at every instance, and
its copies are listed with their instance: "Drill (instance 3)".

A 2D contour with **Compensation** set to **In control (G41/G42)** is simulated as the control cuts
it when D holds the diameter entered for the tool in OxCAM. With another value in D the machine cuts
elsewhere than the simulation shows. Compensation starts and ends where the program has G41/G42 and
G40, so a lead-in that would gouge on the machine gouges here too. In an inside corner with steps
shorter than the tool's radius, the simulation can show a gouge where a control that looks further
ahead cuts none or stops with an alarm.

While the simulation panel is open the program is locked: the status bar says
"Simulation: the program is locked; close the simulation to edit it", and the property pages and
edit commands are greyed out. **Close** removes the simulation from the view and unlocks the
program. Hiding the panel with **View > Simulation Panel** does the same, and showing it again
brings the simulated stock back. When the project changes after a simulation, the panel says
"The project changed: simulate again to update."

![The sample block after its facing, pocket and profile, simulated](images/simulation-pocket.png){ width="480" }
![The simulation panel at the end of the last operation](images/simulation-panel.png){ width="300" }

## Playback

The list at the top of the playback controls is the operation shown. The slider under it is that
operation's moves, from its start (all the way left) to its end, and the line under the slider
says where you are: "Move 212 of 1840".

| Control | Key | What it does |
|---|---|---|
| Play / pause | ++space++ | Plays from where the slider is. At the end of the last operation it starts again from the beginning. |
| Previous move, next move | ++arrow-left++, ++arrow-right++ | Steps one move, across operations. Hold the button or the key to keep stepping. |
| Previous operation | ++arrow-up++ | The button goes to the start of the operation shown, then to the start of the one before. The key goes straight to the start of the one before. |
| Next operation | ++arrow-down++ | The button goes to the end of the operation shown, then on to the next. The key goes straight to the start of the next. |

You can also drag the slider, or choose an operation in the list to go to it. The keys work
wherever the focus is in the main window, except in a text field, a list or a menu.

**Speed** is the playback speed against machine time: at 1× a move takes as long as it would on
the machine at its programmed feed, with rapids at 10 m/min. The choices are 0.25×, 0.5×, 1×, 2×,
5×, 10×, 25×, 100× and 500×. 10× is the default, and the speed you choose is kept between
sessions.

**Stop on collision** pauses playback after each move that collides, and names the collision
under the controls ("Stopped at a collision: …"). For a collision in the machine's moves before
an operation, it pauses at that operation's first move. Play goes on to the next one.

**Show tool changes and indexing between operations** plays the machine's moves from one
operation into the next: the retract, the tool change and the index. The line under the slider
says what the machine is doing, such as "Tool change: T3 → T7", "Indexing A to 90°" or "Moving to
the first cut", and on a lathe "Moving the tailstock" or "Transferring the part". Off, playback
jumps from one operation's last move to the next one's first. Playing from an operation's start
begins at its first move either way.

## The stock

The **Stock** section of the panel has the legend of the stock's colours. **uncut stock** is your
stock colour (**Remaining stock (simulation)** on the **Colours** tab of the
[preferences](preferences.md#colours)). **cut** is what earlier operations cut, and **cut by this
operation** is what the operation shown cuts, so you can see where the current tool has been.

With **Compare** ticked (the default), the stock is coloured by how far it is from the part:

- **at size**: within 0.02 mm of the part;
- **gouge**: part material cut away, darker the deeper;
- a little stock left shades from yellow to orange, and 2 mm or more shows as uncut stock.

Material that a chamfer or a thread is meant to cut is not counted as a gouge.

The **Stock** section also gives, at the position shown: the stock's volume (**Stock**), **Removed
so far**, what the operation shown removes, **Gouges** (their volume and the deepest), **Stock
left** (its volume and the thickest, or "None beyond 0.02 mm"), and the **Resolution used**.

**Resolution** is the ray spacing of the simulated stock. **Auto** is about 1/800 of the stock's
longest horizontal side, between 0.05 mm and 2 mm, so about 0.4 mm on a 300 mm plate. A finer
spacing shows walls more smoothly and narrow features that fall between the rays, and takes
longer. Simulate again to apply it. The value is kept between sessions.

A setup whose stock comes from an earlier setup starts from the stock that setup's simulation
left.

**View > Transparent Stock** makes the simulated stock see-through, to look at the part inside it.

## What shows in the view

The **Show** section:

- **Tool**: the tool and its holder at the position shown.
- **Part**: the part, see-through over the stock.
- **Workholding**: the setup's fixtures and vise.
- **Compare**: the colours by deviation from the part, above.
- **Paths**: no toolpaths over the stock (**None**), **All** of them, or the **Trail**: the path
  the tool has just come along, as long as the length beside it (measured along the path, rapids
  included). The length starts at 50 mm. At 0 it reads **All of the operation**, and the trail is
  all of the operation's path cut so far. The choice and the length are kept between sessions.

When the setup's machine has a 3D model, the **Machine** section shows it moving with its axes:

- **Machine**: show the machine.
- **Enclosure**: the walls, sheet metal and way covers. Hidden, they are still checked for
  collisions.
- **Machine fixed**: the machine stands still and the part moves with the table, as on the
  machine. Off, the part stands still and the machine moves around it.

Under these are the axis positions at the position shown, in red beyond their travel, and the
list of the machine's parts shown in the view. A part you hide there stays hidden for the
session and is still checked for collisions. The [machine library](machines.md) sets which parts
show to begin with.

## Lathe setups

A turning operation is simulated on the stock's turned profile, and the comparison with the part
is made on that profile. Thread passes and holes drilled off the spindle's axis are cut into it.
When a live tool mills in the setup, the simulation goes on with a 3D stock from the first
milling operation, as on a mill.

The comparison leaves out the bar behind the part's back end, in the chuck or left there by a
part-off, so it does not count as stock left. The deepest gouge and the thickest stock left are
how far they reach into or out of the part's surface, after milling too. When a threading pass's
rapid leaves the groove the pass has just cut, the groove is not a rapid collision; material
outside it is. A thread that runs past its diameter, into a shoulder or the bottom of a bore,
shows as a gouge where it cuts the part.

On a lathe with a machine model, the turret is shown with every tool in it, and the axis
positions include the C angle and the turret's **Station**. A setup with no fixtures or
workholding of its own holds the part in the machine's chuck, which is shown and checked with
the machine. The machine check covers the turret and every tool in it, against the chuck, the
work, the tailstock and the enclosure.

## Collision checks

Every move is checked against the stock, the workholding and the machine.

| Kind | What it means |
|---|---|
| **holder** | The holder touched material. |
| **shank** | The part of the tool above the flutes touched material: the flutes are too short for the depth. |
| **rapid** | A rapid move cut material. |
| **no hole** | A tap went into solid material: there is no hole for it to run in. |
| **probe** | A probe's stylus touched material where its move does not expect a touch. |
| workholding | The tool, its shank or its holder touches a fixture or the vise. |
| machine | Two parts of the machine, or a part of the machine and the tool, part, stock or a fixture, come within 1 mm of each other. |

The holder and shank checks use the tool's flute length, stickout and holder as the tool library
has them. A holder drawn shorter than the real one, or a stickout longer than what you set on the
presetter, hides a holder collision: see [Holders](tool-library.md#holders).

The machine checks need a machine model with collision parts. A machine with no model is only
checked against the stock and the workholding.

!!! warning "A clean simulation is not a proven program"
    The simulation checks the toolpaths, before the post. Dry-run every program on the machine.

## The collision list

The status line under **Simulate** sums up the simulation, for example "6 operations, 2
collisions, 1 workholding collision", or "6 operations, no collisions". Machine collisions and
operations not simulated are counted there too. Collisions show in a **Collisions** section, with
their number in its title, one line each, named by operation and by the moves they happen in:

- `Adaptive 1: holder collision, moves 412–418`
- `Drill 6.8: tool holder hits Vise jaw, moves 3–5`
- `Face: machine Spindle / Table, moves 1–40`

A collision in the machine's moves between two operations says what the machine was doing, "in
the tool change before its first move" for example.

Double-click a line, or select it and press ++enter++, to show the simulation at that collision:
the operation and the move where it starts, paused.

An operation the simulation could not run is listed as "not simulated", with the reason, and the
section is then called **Problems**.

## In-process stock

**View > In-Process Stock** (++ctrl+shift+p++), with **View > Show Stock** (++ctrl+shift+k++) on,
shows the stock after the operation selected in the project tree in place of the initial stock.
OxCAM simulates the operations up to it in the background, as needed; the project tree shows how
far the stock has got next to the setup's name, and the view shows "Updating in-process stock…"
while it works. Closing the simulation panel goes back to the in-process stock of the selected
operation.

Simulations are kept in a cache on your computer, never in the project
([Where OxCAM keeps its files](project-files.md#where-oxcam-keeps-its-files)). Reopening a
project shows its in-process stock without simulating it again, as long as nothing the simulation
depends on has changed. Renaming an operation does not count as a change. A new version of OxCAM
whose simulation gives other results does not use the simulations kept by the older one.

The simulation panel does not show a run time. The project tree shows each setup's estimated run
time after its name.

## From the command line

`oxcam-cli project simulate part.ocam --setup "Op 1"` simulates a setup without a window and
prints each operation's removed volume, its collisions and the comparison with the part. Each
collision of the tool with material says near which X, Y and Z it happens and how deep it went
into the material.
`--tolerance` sets the at-size band (default 0.02 mm), `--max-excess` reports a problem when more
stock than that is left on the part, and `--json report.json` writes the report as JSON. It exits
with 1 when it finds a collision, a gouge or an operation it could not simulate. See
[project simulate](cli.md#project-simulate).

`oxcam-cli render part.ocam -o stock.png --sim-operation "Pocket 1" --sim-move 300` draws the
simulated stock after 300 moves of that operation to a PNG. Without `--sim-move` it is the stock
after the whole operation, and `--no-tool` leaves out the tool. See [render](cli.md#render).
