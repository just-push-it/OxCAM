# Probing

The probing operations run a spindle probe on a mill: they touch the part to set a work offset
from it, or to check a feature against the model. Add them from **Setup > Add Operation >
Probing**, or the **Probing** button on the toolbar:

| Menu entry | What it does |
| --- | --- |
| **Surface** | Touches one face along X, Y or Z and sets that axis of a work offset. |
| **Web or pocket width** | Touches both sides of a web or a pocket and sets its centre, across X or Y. |
| **Bore or boss centre** | Touches a bore or a boss at four points and sets its centre in X and Y. |
| **Outside or inside corner** | Touches the two faces of a corner and sets the corner in X and Y. |
| **Feature check** | Measures a surface, web, pocket, bore or boss and compares it with the model within a tolerance. Sets no work offset. |

A typical use on a vise job: a **Bore or boss centre** on a bored hole sets G55 X and Y, and a
**Surface** on the top face sets its Z, before the operations that cut on G55.

The tabs every operation has are described in [Operations](../operations.md).

!!! warning "The post must support probing"
    OxCAM writes each cycle as one probing instruction with all its moves. Turning it into the
    probe maker's macro calls, and using what the probe measured, is the post's. The generic
    Fanuc-style posts refuse a cycle that sets a work offset, and write a feature check as moves
    only, with a warning that the check is not made: see
    [Probing in the Fanuc-style posts](../posts/fanuc-base.md#probing) and
    [Probing in the NC program](../posts/nc-program.md#probing). A program that probes and then
    cuts on the old offset would scrap the part.

## The probe and the machine

The operation's tool must be a probe (a **Probe** in the tool library, with its **Stylus
diameter** and **Trigger offset**: see [Tool library](../tool-library.md)). Another tool is
refused. A probe takes no cutting preset: it does not turn, and the operation's own feeds drive
it. Coolant is off.

Probing needs a milling machine and is refused on a lathe. It runs along the setup's Z axis: an
operation with a tool orientation of its own is refused.

## Picking the faces

On the **Geometry** tab, pick the faces to measure. Picking fills in the operation's position and
size fields from the model, in the setup's WCS:

| Pick | Measures |
| --- | --- |
| One flat face | A surface. The direction of touch is against the face's normal. |
| Two parallel faces that look away from each other | A web, with its centre and width. |
| Two parallel faces that look at each other | A pocket or slot, with its centre and width. |
| Two side faces at a right angle | An outside or inside corner, and which corner. |
| One cylindrical face | A bore or a boss, with its centre and diameter. |

The faces must be flat or cylindrical, and square to the WCS. A web, pocket or corner is measured
on side faces (square to X or Y), a bore or boss must have its axis along Z, and the probe cannot
touch a face that looks down. Picking a feature the operation does not measure (a corner on a
**Bore or boss centre**) leaves the fields as they were, and generating says why. Edges are not
measured: with an edge in the selection, generating asks you to remove it.

You can also type the values without picking anything. When the picked faces give other values
than the fields (you edited them, or the model changed), the toolpath warns with both values:
pick the faces again to use the model's.

## Settings

Every probing operation has these. The two feeds are on its **Cutting** tab, under the probe;
the rest are on its **Settings** tab.

| Parameter | Default | What it does |
| --- | --- | --- |
| **Positioning feed** | 1000 mm/min | Feed of the protected moves that take the probe to each touch and back, below the retract height. The control stops them if the stylus touches anything. Check it against your probe's data. |
| **Measuring feed** | 100 mm/min | Feed of the moves that touch and measure. Use the feed the probe was calibrated at. |
| **Approach distance** | 5 mm | How far from the surface each measuring move starts. |
| **Overtravel** | 5 mm | How far past the nominal surface a measuring move goes before the control gives up. A surface further away than this is not found. |
| **Work offset to set** | 0 | The offset the measurement sets, so the feature is where the model has it: 1 = G54, 2 = G55, and so on. 0 is the setup's own work offset. Not on **Feature check**. |
| **Tolerance** | 0.05 mm | **Feature check** only: how far the measured position or size may be from the model's before the check fails. What the control does then is the post's. |

A positioning or measuring feed of 0 refuses to generate.

The measuring height on side faces (**Measuring height**, or **Z** on a check) is where the centre
of the stylus ball is while it touches. Picking puts it at the middle of the faces; it must leave
the ball clear of the floor and the top. The operation's retract height (**Heights** tab) must be
at or above where the probe starts its touches: generating refuses otherwise. The probe rapids
to the retract height above the first touch, makes every move below it at one of the two feeds,
and ends at the clearance height. The probing operations have no **Collisions** setting.

## Surface

| Parameter | Default | What it does |
| --- | --- | --- |
| **Probe towards** | -Z: down onto a face that looks up | The way the stylus moves to touch the face. The other choices are for side faces: **+X: onto a face that looks towards -X**, **-X: onto a face that looks towards +X**, **+Y: onto a face that looks towards -Y** and **-Y: onto a face that looks towards +Y**. Picking a face sets it. |
| **Touch point X**, **Touch point Y**, **Touch point Z** | 0 mm | Where the stylus touches the face. On a side face, **Touch point Z** is the height of the ball's centre. |

It sets the axis it touches along: Z for -Z, X or Y for a side face.

## Web or pocket width

| Parameter | Default | What it does |
| --- | --- | --- |
| **Feature** | Web: two outside faces | **Web: two outside faces**, touched from outside, or **Pocket: two inside faces**, a pocket or slot touched from inside. |
| **Measure** | Across X | The axis the width is across: **Across X** or **Across Y**. |
| **Centre X**, **Centre Y** | 0 mm | The centre. |
| **Measuring height** | 0 mm | Height of the ball's centre. |
| **Width** | 10 mm | The nominal width. |

It sets the centre on the axis it measures across. A pocket narrower than the stylus diameter plus
twice the approach distance is refused.

## Bore or boss centre

| Parameter | Default | What it does |
| --- | --- | --- |
| **Feature** | Bore: a hole, from inside | **Bore: a hole, from inside**, or **Boss: a round stud, from outside**. Picking a cylindrical face sets it. |
| **Centre X**, **Centre Y** | 0 mm | The centre. |
| **Measuring height** | 0 mm | Height of the ball's centre. |
| **Diameter** | 10 mm | The nominal diameter. |

The probe touches at four points, 90° apart, and sets the centre in X and Y. In a bore it stays
down between touches; around a boss it goes over the top at the retract height. A bore too small
for the stylus and the approach distance is refused.

## Outside or inside corner

| Parameter | Default | What it does |
| --- | --- | --- |
| **Feature** | Outside corner: of the part | **Outside corner: of the part**, or **Inside corner: of a pocket**. Picking two faces at a right angle sets it. |
| **Corner** | -X -Y corner | Which corner of the part (outside) or of the pocket (inside): **-X -Y corner**, **+X -Y corner**, **-X +Y corner** or **+X +Y corner**. |
| **Corner X**, **Corner Y** | 0 mm | The corner. |
| **Measuring height** | 0 mm | Height of the ball's centre. |
| **Distance from the corner** | 5 mm | Where each face is touched: this far along it from the corner. It must be more than the stylus radius, and inside a pocket also more than the approach distance. |

It sets the corner in X and Y. On a vise job, an outside corner at -X -Y of a 6061 block sets the
same origin you would find with an edge finder.

## Feature check

| Parameter | Default | What it does |
| --- | --- | --- |
| **Feature** | Surface: its position | **Surface: its position**, **Web: width and centre**, **Pocket: width and centre**, **Bore: diameter and centre** or **Boss: diameter and centre**. Picking faces sets it. |
| **Probe towards** | -Z: down onto a face that looks up | Surface only, as on **Surface**. |
| **Measure** | Across X | Web or pocket only. |
| **X**, **Y**, **Z** | 0 mm | The touch point on a surface; else the centre, with **Z** the measuring height. |
| **Width** | 10 mm | Web or pocket only. |
| **Diameter** | 10 mm | Bore or boss only. |

The cycle moves as the matching setting cycle does, and hands the post the nominal values and the
**Tolerance**. It sets no work offset. Corners are not checked.
