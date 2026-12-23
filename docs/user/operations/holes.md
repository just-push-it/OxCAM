# Holes

The **Setup > Add Operation > Holes** operations cut along the tool's axis with canned cycles:
**Drilling**, **Tapping** and **Back boring**. The hole operations that mill around the hole
(**Bore** with an end mill, **Thread milling**, **Back bore (interpolated)**) are in the 2D group
and on [2D milling](milling-2d.md); they select holes and use the hole heights the same way.

The tabs every operation shares are on [Operations](../operations.md). The cycle and its
settings are on the **Cutting** tab, with the speeds and feeds; the depth settings on the
**Heights** tab.

## Selecting the holes

A hole operation machines only the holes you select. With none selected, it is not generated.

Choose the tool first. For a new hole operation, choosing its tool opens the Geometry tab with
**Select** already on: click a hole's wall in the 3D view to add the hole, click
it again to take it out, and press **Done** or ++esc++.

Two checkboxes add more holes with one click. With **Select all holes of the same size** on,
picking one hole also adds every other hole of its diameter (within 0.05 mm) that the tool
reaches along its axis in this setup. Each one goes into the list, to keep or remove. **Only on
the same Z level** narrows that to the holes whose top is at exactly the same Z as the one you
picked. For an external thread the first checkbox reads **Select all bosses of the same size**.

A hole's wall must go at least half way round. The rounded corners of a pocket are not holes, so
**Select all holes of the same size** leaves them out; a half hole at a part's edge still counts.
A corner you pick yourself in Drilling, Tapping, Bore or Thread milling is machined at its axis as
a blind hole whose bottom is the pocket's floor.

A hole counts when the tool can go into it along its axis from above. To drill the holes in a
side face of a part on a 4th axis, turn the operation's tool axis to that face on the
[Orientation](../operations.md#orientation) tab with **Z ⟂ face**. A selected face that is not
part of such a hole gives the warning *none of the selected faces belongs to a hole drillable
along the tool axis*.

With **Collisions** at **Avoid / trim** (Heights tab), a hole deeper than the tool reaches
before its shank or holder would touch the part is left out without a warning, and the others
are machined. When no hole is left, generation refuses, for example *Avoid / trim left nothing
to cut: the shank would touch the part*.

OxCAM orders the holes to keep the travel short. From one hole to the next the tool goes up to
the Retract height, or to the hole's R plane where that is higher.

## Heights for holes

Hole operations have their own rows on the Heights tab:

| Height | What it is | Default | Measured from |
|---|---|---|---|
| **Clearance** | Safe height to and from the operation. | Retract height + 5.08 mm | As on [Operations](../operations.md#heights) |
| **Retract** | The height the tool goes up to between holes. | Top of stock + 5.08 mm | As on [Operations](../operations.md#heights) |
| **Feed (R plane)** | Where the cycles start feeding and where pecks retract to: the R plane. | Top height + 2 mm | **Top height**, **Each hole's top**, **Retract height**, **Top of stock**, **Top of part**, **WCS zero** |
| **Top** | The top of the holes. | Each hole's top + 0 (Bore: Selected geometry + 0) | **Each hole's top** (not for Bore), **Selected geometry** (the highest of the selected holes), **Top of stock**, **Top of part**, **WCS zero** |
| **Bottom** | How deep the tool goes. | Each hole's bottom + 0 | **Each hole's top**, **Each hole's bottom**, **Bottom of part**, **Bottom of stock**, **Top of part**, **WCS zero** |

**Each hole's top** and **Each hole's bottom** measure from every hole on its own, so holes at
different heights each get theirs. Choose another reference (**Top of part**, **WCS zero**, a
picked face) for one height for all. An R plane at one height for all is never below a hole's
top: such a hole starts at its own top.
A Feed (R plane) above the Retract height is lowered to the Retract height, with a warning. The
Retract height is above the stock, so a Bore still never rapids into a step it has not cut, only
with less than 2 mm to spare.

**Include hole segments**, off by default: the hole's top is the top of the highest radius on the
same axis above it. The Top and Feed heights follow it; the bottom stays where it was.

**Breakthrough** is extra depth past the bottom of through holes. It shows, and applies, only
while the Bottom is measured from **Each hole's bottom**, at it or below it: a blind hole, or a
Bottom from another reference, goes to the Bottom height only. A hole is blind when a flat floor lies
at its bottom under any part of its circle, so the end of a slot that does not go through is blind.
A Bottom above a hole's top is refused.

A tap and a thread mill stop at a hole's bottom, with a warning, when the Bottom height is
below it.

Back boring has no Bottom row: its depth comes from each hole and the operation's parameters.

## Drilling

Drills the selected holes with a canned cycle. The **Automatic** cycle picks the cycle from the
tool.

On the Cutting tab, a drilling tool shows **Feed per revolution** and **Plunge feed rate**: the
feed into the hole, feed per revolution × spindle speed. Change either.

| Cycle | What the tool does |
|---|---|
| **Automatic** (default) | A tap taps, a reamer or boring bar bores (feed out), any other tool drills. A drill pecks with full retracts in a hole deeper than 3 × its diameter, from the hole's top with any segments included. With a **Dwell** set it drills with the dwell instead, and does not peck, however deep the hole. |
| **Drill (rapid out)** | Feeds to the bottom, rapids out. |
| **Drill with dwell (rapid out)** | Feeds to the bottom, pauses for the **Dwell**, rapids out. Spot faces and flat bottoms. |
| **Chip break (partial retract)** | Pecks, backing off a little after each to break the chip. |
| **Peck (full retract)** | Pecks, going back up to the R plane after each to clear the chips. |
| **Tap** | A tapping cycle. |
| **Peck tap** | Taps a peck depth at a time from the R plane, reversing out to it after each. |
| **Bore / ream (feed out)** | Feeds in and feeds out. |
| **Boring (dwell + feed out)** | Feeds in, dwells, feeds out. |
| **Boring (stop + rapid out)** | Feeds in, stops the spindle, comes straight out. |
| **Fine boring (stop + shift before retract)** | Stops the spindle at its orientation and moves the bar off the wall before it comes out, leaving no mark. |

The cycle's settings show only with the cycles that use them:

| Parameter | Default | What it does |
|---|---|---|
| **Peck depth** | 1 × tool diameter | Depth of each peck. Automatic, peck, chip break and peck tap. |
| **Peck depth reduction** | 0 | Automatic, peck and chip break: each peck this much shallower than the one before, down to the minimum. 0: every peck the peck depth. |
| **Minimum peck depth** | 0.25 × tool diameter | The shallowest peck. Shown with a reduction. |
| **Cumulative peck depth** | 0 | Chip break: once the pecks since the last full retract add up to this, the drill goes back to the R plane to clear the chips. 0: never. |
| **Chip break retract** | 0.5 | Chip break: how far the drill backs off after each peck. |
| **Dwell** | 0 s | Pause at the bottom of the hole, up to 60 s. Automatic, drill with dwell, peck, chip break, boring with dwell and fine boring. |
| **Shift** | 0.1 | Fine boring: how far the bar moves off the wall before it comes out. |
| **Shift direction** | -X | Fine boring: away from the bar's cutting edge. |
| **Spindle orientation** | 0° | Fine boring: the angle the spindle stops at (M19), the cutting edge pointing against the shift. |

On the Heights tab:

| Parameter | Default | What it does |
|---|---|---|
| **Depth** | Tip | Which point of the drill reaches the Bottom height. **Tip**: the point. **Full diameter**: the full drill diameter, so the point goes deeper by its length. |
| **Breakthrough** | 0 | Extra depth past the bottom of through holes. |

A hole deeper than the tool's flute length gives a warning, once for the operation. A tap
without a thread pitch is refused: *tapping needs the tap's thread pitch*.

!!! warning "Fine boring: check the shift"
    The **Shift direction** and **Spindle orientation** must match how the bar sits in the
    spindle after M19 on your machine. A shift the wrong way drags the cutting edge into the
    bore wall on the way out. Orient the spindle by hand and look at the edge before the first
    hole.

For a 6.8 mm hole 25 mm deep in 6061 with a carbide drill: **Automatic** pecks it (25 > 3 ×
6.8 = 20.4). Set **Depth** to Full diameter so the hole is 6.8 mm all the way down, and a 1 mm
**Breakthrough** if it goes through. In steel with a long drill, **Chip break** with a 3 mm peck and a 15 mm
cumulative depth clears the chips every few pecks.

Spot a hole with a 90° spot drill and **Depth** at **Tip**, Bottom at **Each hole's top** with a
-1.5 mm offset: a 3 mm wide spot.

## Tapping

Taps the selected holes. The tool must be a tap, with its thread pitch set in the tool library.
The Cutting tab shows the **Feed**, the tap's pitch × the spindle speed, for example
*1000 mm/min (1.25 mm pitch × 800 rpm)*; set the spindle speed and the feed follows. A
left-hand tap (its setting in the tool library) taps with the spindle reversed.

| Parameter | Default | What it does |
|---|---|---|
| **Cycle** | Rigid tap | **Rigid tap**: feeds to the Bottom height and reverses out. **Peck tap**: a peck depth at a time from the R plane, reversing out to the R plane after each. |
| **Peck depth** | 1 × tool diameter | With **Peck tap**. |
| **Breakthrough** | 0 | On the Heights tab: extra depth past the bottom of through holes. |

The tap stops at a hole's bottom. Peck tapping needs a post that has the cycle: OxCAM refuses
the toolpath, naming the post, when the setup's post does not take it. Plain moves cannot
reverse a spindle, so a tapping cycle never goes out as moves.

For an M8 × 1.25 through hole, set the Bottom at **Each hole's bottom** and a 2 mm breakthrough
so the full thread runs out the far side past the tap's chamfer. In a blind hole, keep the Bottom
a few pitches short of the drilled depth: the Bottom at **Each hole's bottom** with a +3 mm
offset leaves room for the chips.

## Back boring

Machines the far side of through holes from the near side with a back-boring bar: a back
counterbore, spot face or chamfer facing away from the spindle. The spindle stops at its
orientation, the bar shifts off centre to pass the hole, goes down below the far side, shifts
back, starts and cuts upward. The tool must be a boring bar with a neck narrower than its head.
For a tool that circles the far edge instead, use
[Back bore (interpolated)](milling-2d.md#back-bore-interpolated).

| Parameter | Default | What it does |
|---|---|---|
| **Feature** | Counterbore or spot face | Or **Chamfer**, with a back-chamfer cutter. |
| **Counterbore depth** | 2 | With a counterbore. Height of the counterbore above the far side; the top of the head stops there. |
| **Chamfer width** | 0.5 | With a chamfer. Across the far side, from the hole's edge. |
| **Shift** | From the tool | How far the bar moves off the hole's axis to pass it. While not set, half the difference between the head's and the neck's radius. |
| **Shift direction** | -X | Away from the bar's cutting edge at the spindle orientation. |
| **Spindle orientation** | 0° | The angle the spindle stops at (M19) before the bar shifts. |
| **Clearance below** | 2 | How far below the far side the head goes before it moves out or starts turning. |
| **Dwell** | 0 s | Pause at the top of the cut, for a clean spot face. |

**Shift**, **Shift direction**, **Spindle orientation** and **Dwell** are on the **Cutting** tab,
under the coolant; the rest are on the **Settings** tab. The Heights tab has the Clearance, Retract, **Feed (R plane)** and Top; the depth comes from the hole
and the parameters above. A hole that is not a through hole, or one the bar's head is not
larger than, is skipped with a warning. OxCAM checks the bar's passage through each hole, shifted,
and refuses the toolpath with the shift that would fit when it hits the wall.

!!! warning "Orient before you shift"
    The same as fine boring: the **Shift direction** and **Spindle orientation** must match how
    the bar sits in your spindle after M19, or the head hits the hole wall on the way down.

## Canned cycles or moves

A toolpath keeps each hole as one cycle. When posting, a cycle the setup's post takes goes out
as the control's canned cycle (G81, G83, G73 and so on on a Fanuc-style control). A cycle the
post does not take, or one with a setting the post cannot write (a peck reduction, a chip break
retract other than the control's own), goes out as plain moves that do the same. Tapping cycles
are the exception: the post must take them. See [Post processors](../posts/README.md) and the
`cycles` list in [Writing a post](../posts/writing-posts.md).

Right-click the operation and choose **Show Toolpath Data** to see each cycle's top, bottom,
R plane, pecks and dwell.

## Drilling on a lathe

On a lathe, the **Turning** submenu ends with **Bore**, **Drilling** and **Tapping**. With a
tool that does not turn, they work on the spindle axis, with the part turning: nothing to select
on the Geometry tab. Drilling takes a drill, spot drill or centre drill; Tapping a tap; Bore a
reamer or a boring bar. The hole starts at the part's front; with the Bottom at **Each hole's
bottom** it goes as deep as the part's bore on the axis, or to a Bottom height from the front.
On the spindle axis, Drilling refuses the tap cycles (use Tapping). Fine boring is refused on
a lathe, live tool or not, and **Boring (stop + rapid out)** is refused with a live tool. The
holes on the spindle axis keep clear of the chuck, the machine's own included: a hole that
would bring the tool within the setup's fixture clearance of it is refused, and the message
names it. With **Collisions** at **Disabled** the chuck is not checked.

With **Live tool** set on the tool in the tool library, the same operations drill off-centre
holes in the face or the side with the spindle stopped, the holes selected as on a mill. See
[Turning](turning.md). From one hole in the face to the next, C turns the part, so the tool goes
round the axis at the holes' radius. The toolpath, the simulation and the program all follow that
path.
