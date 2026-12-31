# Turning

A lathe setup (a setup whose machine is a lathe, see [Machines](../machines.md) and
[Setups](../setups.md)) takes its operations from **Setup > Add Operation > Turning**, or the
**Turning** button on the toolbar:

| Menu entry | What it does |
| --- | --- |
| **Face** | Faces the front of the part, from the outside to the centre. |
| **Rough** | Removes the bulk of the material along the turned profile, outside or in a bore, leaving an allowance. |
| **Finish** | Finishes the profile in one pass along it, outside or in a bore. |
| **Groove** | Plunges the grooves in the outside diameter, a bore or the front face. |
| **Thread** | Single-point threads in several passes to full depth. |
| **Part off** | Cuts the finished part off the bar. |
| **Bar pull** | Pulls the bar out of the open chuck with a puller on the turret. |
| **Sub-spindle transfer** | Hands the part to the sub-spindle, on a machine that has one. |
| **Bore soft jaws** | Bores the setup's soft jaws to fit the part. |

Under a separator the same menu has **Drilling**, **Tapping** and **Bore**: the hole operations,
which a lathe runs on the spindle axis (see [Holes on a lathe](#holes-on-a-lathe)).

The turning operations take no geometry: they work from the part's turned profile and the stock
the earlier operations left. A part that is not round, with flats, lugs or a hex, is turned to the
outline it sweeps as it turns, so nothing that sticks out is turned away. A typical job on a Ø50 mm 6061 bar, on an XZ+C lathe:

1. **Face** with a CNMG 80° insert, 0.8 mm nose.
2. **Rough** with the same insert, **Stock to leave (Ø)** 0.6 mm and **Stock to leave (Z)** 0.3 mm.
3. **Finish** with a VNMG 35° insert, 0.4 mm nose.
4. **Groove** and **Thread** where the part has them.
5. **Part off** with a 3 mm parting blade.

The tabs every operation has are described in [Operations](../operations.md). The parameters in
the tables on this page are on the operation's **Settings** tab, except the spindle settings and
the part-off's **End feed distance**, which are on the **Cutting** tab.

## Inserts and holders

Each operation takes one kind of tool, and refuses to generate with another:

| Operation | Tool |
| --- | --- |
| Face, Rough, Finish, Bore soft jaws | Turning insert |
| Groove | Grooving insert or parting insert |
| Thread | Threading insert |
| Part off | Parting insert or grooving insert |
| Bar pull | Bar puller |

A new operation starts with the project's first tool of its own kind: **Groove** with a grooving
insert, **Part off** with a parting insert.

The tool's **Hand**, **Orientation** and cutting edge angle (in the tool library, set by an ISO
holder when the tool has one) decide where the insert sits and which way it may cut. A right-hand
tool cuts towards the chuck; a left-hand tool cuts away from it, and an operation whose
**Direction** disagrees with the tool's hand refuses, naming both. A shank holder cuts outside and
a boring bar inside: set the operation's **Side** to match. A solid boring bar also refuses a
depth of cut above its stated maximum, or a reach past its overhang. See
[Tool library](../tool-library.md).

Facing and roughing across Z need a cutting edge angle of at least 90°: a 93° or 95° holder faces,
a 75° or 45° holder is refused. Turning along Z refuses a holder whose end edge lies below the
feed along Z, since that edge would cut into the turned surface.

The holder beyond the insert is checked against the part and the chuck. A toolpath on which it
would reach either is refused, with the place.

## Speeds and feeds

A turning insert's cutting preset has a **Cutting speed** (vc), a **Feed per revolution** and a
**Depth of cut**, and for some tools a **Lead feed per revolution** and a **Part-off end feed**.
Roughing and facing step in by the depth of cut. The operation's **Cutting** tab shows the same
values (the depth as **Depth of cut (ap)**), and a value you change there applies to this
operation only. **Reset to preset** takes the operation back to the preset's values. As
everywhere in OxCAM, a value the operation needs left at 0 stops the toolpath with a message
naming it.

How the spindle turns is set on the **Cutting** tab, under the cutting speed:

| Parameter | Default | What it does |
| --- | --- | --- |
| **Constant surface speed** | On | G96: the spindle holds the preset's cutting speed as the diameter changes. Off: G97 at the **Spindle speed** you set. Not on **Thread**. |
| **Spindle limit** | 3000 | Shown with constant surface speed on: the highest speed the spindle reaches as the tool nears the axis. |
| **Spindle speed** | 0 | Shown with constant surface speed off, and always on **Thread**: the speed the spindle turns at, exactly as set. 0 refuses to generate. |

With constant surface speed the spindle starts at the cutting speed on the stock's diameter: 200
m/min on a Ø50 mm bar is 1273 rpm. With it off, the **Cutting speed** field shows what the spindle
speed gives at the stock's diameter (a thread's major diameter for **Thread**), and typing a
cutting speed there sets the spindle speed to the whole rpm it comes to. Only the spindle speed is
saved, and the program turns at exactly that (G97).

A project from an earlier version opens with each such operation's **Spindle speed** set to the
speed it turned at before (the cutting speed on the stock's diameter, at most the spindle limit),
and a note naming the operation and the rpm. Check it.

A spindle limit or spindle speed above the machine's **Spindle max** (**Sub-spindle highest
speed** for a setup on the sub-spindle) refuses to generate. OxCAM does not lower it to the
machine's.

The built-in lathe posts write turning feeds per revolution, as the preset has them. See
[Post processors](../posts/README.md).

## Heights

The **Heights** tab says where the tool moves at rapid, where it starts to feed, and how far in and
along the operation cuts. Each row has a reference and, under it, an offset added to that
reference. With **Value** as the reference, the number is the position itself. Clearance, feed and
the two limits are diameters, so **Stock** with -0.25 on a Ø50 bar is Ø49.75. The Z rows are
distances along Z in the setup's WCS.

| Row | Reference | What it sets |
| --- | --- | --- |
| **Clearance** | Stock, Part, Remaining stock, Value | The diameter the tool rapids to between cuts. In front of the part it keeps half the offset along Z, the same gap as at the side. |
| **Feed** | Stock, Part, Remaining stock, Value | Where the tool stops moving at rapid and starts feeding. |
| **Outer limit** | Stock, Part, Value | The largest diameter the operation cuts. |
| **Inner limit** | Stock, Part, Value | The smallest diameter the operation cuts. |
| **Z front** | Part front, Value | Where the cut starts, towards the front of the part. |
| **Z back** | Part back, Value | Where the cut ends, towards the chuck. It must be behind **Z front**. |

**Stock** is the setup's stock with the holes of earlier operations. **Remaining stock** is what all
the earlier operations left. **Part** is the finished part. For outside work these are outside
diameters. For inside work they are bores, and the offset of **Clearance** and **Feed** goes
inwards, away from the wall.

As a new operation has them, **Clearance** and **Feed** are 2 mm off the stock it starts from (1 mm
each side), and the limits and Z rows limit nothing. **Face** has its **Clearance** 1 mm in front of
the stock. Finishing feeds from 2 mm off the part. Inside, finishing and threading also keep their
clearance from the part.

Which rows an operation has:

| Operation | Rows |
| --- | --- |
| **Rough**, **Finish**, **Groove** | All of them |
| **Face** | **Clearance**, **Z front** and **Z back**, all along Z. **Z front** and **Z back** are measured from the stock's front, the part's front or a value. |
| **Thread** | **Clearance** |
| **Part off** | **Clearance** and **Feed** |
| **Bore soft jaws** | **Clearance** and **Feed**, measured from the jaws (**Stock**) or their finished bore (**Part**) |

Grooves in a **Face** read **Clearance** and **Feed** along Z too, by default 1 mm in front of the
stock.

To take only the skin off a bar and leave the rest for the next operation, set **Inner limit** to
**Stock** with -0.25. In a bore, set **Outer limit** to **Stock** with 0.25.

A limit is cut as set, also behind the part's back end. Generation refuses when stock is still left
outside the outer limit where the tool has to go (inside the inner limit, in a bore): machine that
stock first. A clearance or feed inside stock that is still there is used as it is, with a warning:
the tool goes into that stock at rapid. A feed set further out than the clearance starts at the
clearance, with a warning. Where the tool comes in along Z, as **Rough** does, **Feed** is half its offset in front, the same gap as at the
side: a **Value** of Ø52 on a Ø50 bar is 1 mm in front of it.
A **Feed** of 0 off the part starts feeding on the part; with **Compensation** in control the operation
then refuses, because the compensation needs a feed move to come on.

## Whole or remaining stock

**Stock**, on the **Settings** tab of every turning operation but **Bore soft jaws**, chooses the stock
the operation starts from:

- **Whole stock**: the setup's stock with the holes of earlier operations, whatever has been turned
  since.
- **Remaining stock**: what the earlier operations left. Passes over what is already gone are
  dropped, and the approach comes in to what is there.

**Finish** has **Remaining stock** by default and the others **Whole stock**. **Rough** has
**Remaining stock** while its **Z front** or **Z back** is limited and you have not chosen. While you
have not set the reference of **Clearance** and **Feed**, it follows this choice, except where it is
**Part** by default: the **Feed** of **Finish**, and the **Clearance** of inside finishing and
threading.

## Face

Faces from the stock's front back to the part's front plus **Stock to leave**, one pass per depth
of cut, each from outside the stock to just past the axis.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Stock to leave** | 0 mm | Left on the face for a finishing pass. |
| **Past the axis** | 0.5 mm | How far the passes go past the centreline, so no pip is left. The nose radius is added. On tube stock the passes stop this far inside the bore. |

When the stock's front is at or behind the part's front, the operation cuts nothing and warns
that there is nothing to face.

## Rough

Level passes, each a depth of cut deeper, then a profile pass along the allowance. Roughing does
not face: material in front of the part's front face is left to a **Face** operation.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Side** | Outside (OD) | The outside diameter, or a bore (**Inside (ID)**). Inside roughing needs a bore in the stock: tube stock, or a drilling operation before it. |
| **Pattern** | Along Z (turning) | **Along Z (turning)**: passes along the spindle axis. **Across Z (facing)**: radial passes stepping along it, for parts wider than they are long. |
| **Direction** | Towards the chuck | **Away from the chuck** is back turning: it needs a left-hand or neutral tool and room to start behind what it cuts. |
| **Stock to leave (Ø)** | 0.6 mm | Left on diameters for the finishing operation. 0.6 leaves a 20 mm diameter at 20.6 mm. |
| **Stock to leave (Z)** | 0.3 mm | Left on faces and shoulders, along Z. |
| **Pull-off** | 0.5 mm | How far the tool pulls off at 45° after each pass. |
| **Past back end** | 0 mm | How far beyond the part's back end the passes may run. Not used while **Z back** is set. |
| **Profile pass** | On | A last pass along the allowance that takes off the steps the level passes left. |

On a taper or a radius both values add up, as **U** and **W** do in a G71 cycle: the whole profile
moves by the first on the diameter and by the second along Z, away from the material. With 1.0 (Ø) and
0.1 (Z), a 45° taper ends up 1.2 mm bigger in diameter; with 1.0 and 0 it is exactly 1.0 mm bigger. A
groove no wider than twice the Z value is not cut, and a warning says so. **Finish** uses its two values the same way.

A **Z front** and **Z back** with none of the part between them are refused. So is a **Z front**
with stock left next to it where the tool comes in: machine that stock first, or start further
along.

Roughing leaves the stock its tool cannot reach from the front, such as stock behind a collar
that the insert's trailing edge would meet, or a corner its leading edge stops short of.
Where that stock is thicker than **Depth of cut**, generation warns and gives the Z range and the
thickness. Rough it with another tool or another operation before finishing.

The profile pass leaves the stock the way a finish pass does ([Finish](#finish)): out of a bore
along Z, and outside up the face of the stock behind it before the rapid.

![A shaft part way through rough turning, in the simulation](../images/simulation-lathe.png){ width="420" }

## Finish

One pass along the profile, from the front back, outside or in a bore.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Side** | Outside (OD) | As for roughing. |
| **Compensation** | In computer | **In computer**: the program is the nose path, already offset. **In control (G41/G42)**: the program is the profile, and the control offsets the nose, so wear and a different nose radius are set on the machine. |
| **Direction** | Towards the chuck | As for roughing. |
| **Stock to leave (Ø)** | 0 mm | Left on diameters. Negative cuts under size: -1.0 takes a 20 mm diameter to 19 mm. |
| **Stock to leave (Z)** | 0 mm | Left on faces and shoulders, along Z. Negative cuts them back. |
| **Spring pass** | Off | Repeats the whole pass at the same points, feed and speed, for what deflection left. |
| **Past back end** | 0 mm | How far beyond the part's back end the pass may run. Not used while **Z back** is set. |

With **In control (G41/G42)**, the program leaves out fillets and grooves the nose does not fit, and
runs a round a little larger than the nose there. Where the lead-out or the pass's last move is too short
for the nose, `G40` is on the lead-out instead of on the rapid after it, so the nose goes straight out. The control needs the tool's nose radius and tip orientation on its
offset page, and the tool's **Orientation** in OxCAM must be the one the cut needs: generation
refuses otherwise and says which. With **Z front** set, the pass starts one nose radius in front of it
(away from the chuck, one nose radius behind **Z back**), so the nose clears a shoulder there. With
**Past back end** under the nose radius, the nose leaves a ramp at the part's back end, which the
simulation shows.

Over the whole profile the pass stops where the stock it starts from ends, such as at a hole drilled
before it. With **Z back** set it runs to there. In a blind bore with a flat bottom, a finish that
reaches the bottom or its corner, a chamfer or taper included, feeds along the whole bottom to the center.

With a negative **Stock to leave (Z)**, the pass still starts from the part's front and runs in at the first
diameter. With **Z front** set, it starts there.

Down a drill point, a finish and roughing's **Profile pass** end where the nose touches both sides of the
cone. That leaves a small tip at the very bottom: 0.07 mm high with a 0.4 mm nose on a 118° point.

At the end of the pass, an outside tool that finishes against stock still left behind the
part, such as the bar left for parting off, feeds up that stock's face until it is clear of it,
then rapids away. A finished bore is left along Z, inside the narrowest diameter on
the way out.

## Groove

Finds the part's grooves by itself: recesses below the profile seen from the front (or, on the
face, dips in the front between higher faces). Each groove is cut with side-by-side plunges
across its width, each down to the floor.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Side** | Outside (OD) | **Outside (OD)**, **Inside (ID)** (needs a bore in the stock), or **Face**: grooves in the front face, plunging along Z. |
| **Stock to leave (Ø)** | 0 mm | Left on the groove's floor diameter. In a face groove, left on the diameters of its walls. |
| **Stock to leave (Z)** | 0 mm | Left on each wall, along Z. In a face groove, left on its floor. |
| **Plunge step** | 80% of the insert width | Sideways step between plunges, at most the insert width. |
| **Peck depth** | 0 mm | Depth of each peck; the tool backs off 0.5 mm between pecks. 0 is one plunge. |

Each plunge feeds in from the **Feed** height: by default just clear of the whole stock, so of the bar.
On a turned part, set **Stock** to **Remaining stock** (or only the reference of **Feed**), and each
plunge starts just clear of the turned diameter instead.

In a face groove, each plunge stops at the highest point of the part under the insert. Beside a ring
in the groove's floor, the stock the square insert can't reach stays.

A groove narrower than the insert is skipped with a warning. A part with no grooves on the chosen
side gives an empty toolpath and a warning.

## Thread

Single-point threading, in passes that get shallower as they go deeper, then spring passes at full
depth. Threading always turns at a constant rpm: set **Spindle speed** on the **Cutting**
tab. The feed is the lead (pitch times starts) per revolution.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Side** | Outside (OD) | Outside thread, or inside (needs a bore in the stock). |
| **Hand** | Right hand | Right hand cuts towards the chuck. Left hand cuts away from it, with its run-up behind the thread. |
| **Pitch** | 0 mm | 0 is the insert's pitch. With no pitch on either, the operation refuses. |
| **Starts** | 1 | Each start a pitch from the next. The lead, and with it the feed, is the pitch times this. |
| **Taper (radial)** | 0 mm | The thread's radius at its end minus at its start. 0 is parallel. |
| **Major diameter** | 0 mm | 0 is the part's diameter at the thread start (outside: the major; inside: the bore's, the minor). |
| **Start behind front face** | 0 mm | Where the thread starts, from the part's front face. |
| **Thread length** | 10 mm | Length along Z. |
| **Thread depth (radial)** | 0 mm | 0 is 0.6134 × pitch outside, 0.5413 × pitch inside: 0.920 mm for an M20 × 1.5 outside. |
| **Radial passes** | 6 | Cutting passes to full depth. |
| **Spring passes** | 1 | Extra passes at full depth for what deflection left. |
| **Run-up** | 0 mm | Distance before the thread where the tool starts, so the axis is up to speed. 0 is 3 leads (3 pitches on a single-start thread). |

If the run-up crosses material, generation warns: start the thread at the front or after a relief
groove (behind the thread, for a left-hand one). If the thread is longer than the diameter it is
cut on (it runs into the shoulder behind it, or past the floor of the bore), generation warns with
the Z where it reaches the part, and the simulation shows what it cuts there as a gouge. With **Major diameter** at 0 and no part diameter
(or bore) at the thread start, the operation refuses and asks for the major diameter.

## Part off

A plunge at the part's back face with a parting or grooving insert, the insert's leading face on
the back face.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Behind back face** | 0 mm | Moves the cut this far behind the back face, for a facing allowance on the next part. |
| **End radius** | -0.5 mm | Radius where the cut ends. Below 0 goes past the centreline, so the part comes off. |
| **Peck depth** | 0 mm | Depth of each peck; 0 is one plunge. |
| **End feed distance** | 2 mm | The last radial distance runs at the **Part-off end feed**, as the part comes off. 0 runs the feed per revolution all the way. |

The **Part-off end feed** is in the cutting preset and on the operation's **Cutting** tab, with
**End feed distance** under it. With
**End feed distance** above 0 and a part-off end feed of 0, the operation refuses.

## Bar pull

For bar work: a bar puller on the turret goes over the bar, the chuck opens, the puller draws the
bar out by the pull length, the chuck closes, and the puller lets go. The spindle stands still
throughout: the **Cutting** tab shows **Spindle** as **Stopped (chuck opens)**, and the puller's
two feeds, **Feed onto the bar** and **Pull feed**, from its cutting preset. Either feed at 0
refuses.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Pull length** | 0 mm | How far the bar comes out: the next part's length with its part-off and facing allowances. 0 refuses: it is yours to set. |
| **Grip** | The puller's jaw depth | How far the puller goes over the bar from its front face. |
| **Clearance** | 2 mm | In front of the bar, where the puller's rapid stops and where it lets go. |
| **Dwell** | 0 s | Pause after the chuck opens and after it closes. |
| **Bar feeder pushes** | Off | The bar feeder pushes while the chuck is open: the post writes its codes before the chuck opens and after it closes. |

The bar at the grip must fit the puller, and the grip must be no deeper than its jaws. The post
writes the chuck codes; `fanuc-generic-lathe` refuses until you set them in its options (see
[The Fanuc-style base posts](../posts/fanuc-base.md)).

## Sub-spindle transfer

For a lathe with a sub-spindle. The operation has no tool: the sub-spindle's chuck comes up along
Z2, closes on the part, and then a part-off cuts it free or the main chuck opens. It needs a second
setup whose **Spindle** is **Sub-spindle** and whose stock is **From earlier setup**, this one.

In place of the **Cutting** tab the operation has a **Transfer** tab. **Takes the part at** shows
the Z2 position where the sub-spindle takes the part, the grip, and the setup it hands the part
to, or says what is missing. **Z2 feed** and **Spindle speed** are on the **Transfer** tab too;
the rest of the table is on the **Settings** tab.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Grip** | 0 mm | How far the sub-spindle's jaws go over the part from its front. 0 is the machine's sub-spindle grip. |
| **Clearance** | 2 mm | In front of the part, where Z2's rapid stops and its feed starts. |
| **Z2 feed** | 0 | Z2's feed over the last stretch onto the part. 0 refuses. |
| **Spindles** | Synchronised | **Synchronised**, **Synchronised, at an angle** (for a part that is not round), or **Both stopped**. |
| **Angle** | 0° | With **Synchronised, at an angle**: the sub-spindle's angle to the main spindle. |
| **Spindle speed** | 0 | The spindles' speed while the part is taken, when synchronised. 0 refuses, and so does a speed outside either spindle's range on the machine. |
| **Then** | Part off | **Part off: a part-off follows, both spindles holding the part**: a part-off operation after this one in the setup cuts the part off the bar. **Open the main chuck: the part is already free**: for a part that is not on a bar. |
| **Dwell** | 0 s | Pause after the sub-spindle's chuck closes. |

The operation refuses when no part-off follows it with **Then** on part off, when the part on
the sub-spindle's setup does not line up with where this setup leaves it, or when a Z2 position
it needs is outside the machine's Z2 travel.

## Bore soft jaws

When the setup's workholding is a soft jaw set with a bore, the setup's page has **Add the boring
operation**, which puts **Bore soft jaws** at the start of the setup. It bores the jaws to the size
and depth the workholding gives (a bore into the jaws for an outside grip, a step on their outside
for an inside one), roughing in passes of the preset's depth of cut. Its warning says what to
clamp in the jaws while they are bored. See
[Soft jaws](../stock-and-workholding.md#soft-jaws).

| Parameter | Default | What it does |
| --- | --- | --- |
| **Stock to leave (Ø)** | 0 mm | Left on the diameter of the bore (or step) for a later pass. |
| **Stock to leave (Z)** | 0 mm | Left on its floor, along Z. |
| **Pull-off** | 0.5 mm | How far the tool pulls off at 45° after each pass. |
| **Profile pass** | On | A last pass along the bore's wall and floor, to size. |

## The chuck

Outside passes stop clear of the chuck and the jaws, by the setup's fixture clearance. A setup
with no workholding of its own holds the part in the machine's chuck, and generation keeps clear
of that chuck, where the simulation shows it. When the part reaches behind that, the passes stop
short and generation warns: the part behind is not turned. A move that would still reach the chuck
refuses the toolpath, and the message names it and gives the place. Grip the bar shorter, or
limit the operation with **Past back end** or **Z back**.

A hole drilled on the spindle axis that reaches the chuck is refused the same way, unless
**Collisions** is **Disabled**: set its **Bottom** height to stop short. Live-tool milling keeps
clear of the chuck by its **Collisions** setting.

## Holes on a lathe

**Drilling**, **Tapping** and **Bore** at the bottom of the Turning menu are the same operations as
on a mill ([Holes](holes.md)). What turns is the tool's own **Live tool** setting, in the tool
library:

- **Live tool** off: the tool stands still in the turret and the spindle turns the part. It drills
  on the spindle axis only, with nothing to pick, from the front of the stock the earlier
  operations left, down to the operation's bottom height. Selected faces or a tool orientation are
  refused.
- **Live tool** on: the part stands still and the tool turns, as a drill on a mill does. It drills
  the holes you pick: in the face, by C and X, or across the part with a tool orientation on the
  operation. A cross hole off the spindle's centre needs a Y axis. A live tool on a machine
  without **Live tooling** is refused.

A turret tool goes along the spindle axis or square across it: a tool at another angle is
refused.

**Bore** with an end mill on a lathe is helical milling, so it needs a live tool; with a reamer or
boring bar it is a boring cycle, and goes either way.

Some of **Drilling**'s cycles are refused on a lathe. On the spindle axis the tap cycles need the
**Tapping** operation and a tap. Fine boring is refused with any tool, since it needs an oriented
stop of the tool's spindle. With a live tool, **Boring (stop + rapid out)** is refused too: use
**Bore / ream (feed out)**. See [Drilling on a lathe](holes.md#drilling-on-a-lathe).

## Milling with live tools

On a machine with **Live tooling** (machine library), the milling operations work on a lathe with a
live tool: 2D pockets and contours on the face, flats, slots, thread milling and 3D finishing. A
milling cutter is always a live tool; 5-axis finishing and 5-axis swarf are refused on a lathe.
Each of these operations has **Live tool axes** on its **Settings** tab, on lathes only and
with a live tool (see also [2D milling](milling-2d.md)):

| Live tool axes | On the face | Across the part |
| --- | --- | --- |
| **C and X: polar interpolation** (default) | Any machine with a C axis | Refused |
| **Y axis: C held still** | C at **C held at** (default 0°); without a Y axis, refused if the tool leaves Y 0 | C from the tool orientation; without a Y axis, refused if the tool leaves Y 0 |

On an XZ+C lathe with no Y axis, a pocket on the face goes by polar interpolation, and a keyway
along the part at Y 0 goes with **Y axis: C held still** and a tool orientation across the part.
A live tool does not use the control's cutter compensation: set **Compensation** to **In computer**.

Between holes on the face, the tool goes round with the part as C turns, the short way, as the
control does: from C350 to C10 it turns 20° across C0. On a machine whose C axis is not
**Continuous** (machine library), a toolpath that takes C past its limits is refused, with the
move and the angle it reaches.

Wrapped pockets and contours around the part with the C axis are on
[Multi-axis and rotary work](multi-axis.md).

## The turret

A lathe setup's page has **Turret: tools and blocks**: which tool and tooling block is on each
station. **Turret setup...** opens a window with the turret drawn beside its list, where you choose
each station's block and tool and their stickout. A tool's number is its station (T0303 for
station 3). The fields are described in
[Lathe setups: tailstock and turret](../setups.md#lathe-setups-tailstock-and-turret), and the
machine's side of the turret in [Lathe turret](../machines.md#lathe-turret).
