# Stock and workholding

A setup's page has the **Stock** section first, then **Workholding**, then **WCS**: the part sits
in the stock, the stock sits in what holds it, and the WCS turns without moving either.
**Fixtures** and, on a lathe, **Tailstock and supports** are folded sections further down the
page. The [Setups](setups.md) page covers the WCS, the machine and the placement on the machine.

Lengths show in the project's unit. The length fields of these sections, and the opening, shift,
grip, stop offset, bore and travel fields of the setup's workholding window, take a formula in
place of a number: see [Formulas and variables](formulas.md).

## Stock

### Shape

**Shape** under **Stock settings** is one of:

| Shape | What it is |
|---|---|
| **Box** | A block along the stock's axes. |
| **Cylinder** | A round bar along one of the stock's axes. |
| **Tube** | A round bar with a bore. |
| **Hex bar** | A hexagonal bar, sized across its flats. |
| **From earlier setup** | What an earlier setup of the project left. |
| **From model** | A model of the project: a casting, a forging, a saw-cut blank you modelled. |

A new project's first setup starts as a box offset from the part. A first setup with no model
starts as a fixed box of 100 × 100 × 20 mm with its left, front and top sides on the origin. Each
setup you add after the first starts as **From earlier setup**, taking what the setup before it
left, on the same machine.

### Size

Box, cylinder, tube and hex stock take a **Size**:

| Size | What it is |
|---|---|
| **Fixed** | You type the dimensions. A box has **Width (X)**, **Length (Y)** and **Height (Z)**. A bar has **Diameter** (a hex bar **Across flats**) and **Length**. |
| **Offset from part** | The part's extent plus the offsets below. |
| **No additional stock** | The part's extent, nothing added. |

The last two need a model on the setup. Without one, only **Fixed** is offered.

Changing **Shape** or **Size** to fixed stock keeps the stock you have: the fields start at its
size, and it stays where it is. A box changed to a bar becomes a bar around the box, centred on
the part across its axis.

With **Offset from part**:

| Field | Default | What it does |
|---|---|---|
| **Side offset** | 1 mm | Box: added to the part in X and Y on every side. Cylinder and tube: added to the part's radius about the stock's axis. Hex: added from the axis towards each flat. |
| **Top offset** | 1 mm | Added at the top of the part. On a bar lying along X or Y this is **End offset +X** (or +Y). |
| **Bottom offset** | 0 | Added at the bottom. On a bar along X or Y: **End offset −X** (or −Y). |
| **Round up to** | 0 | Rounds the sizes up to a multiple of this; 0 is no rounding. |

Rounding puts the extra equally on both sides in X and Y and all of it on the top in Z, so the
bottom stays on the model. With **Round up to** at 5 mm, a part 61.3 mm wide with 1 mm side
offsets gets 65 mm stock, 0.85 mm more each side. On a bar, the diameter (a hex's size across
flats) and the length are rounded.

A cylinder sized from the part takes the part's largest radius about the axis through the middle
of the part's box. A hex bar takes the part's reach towards each of its six flats: a 20 mm round
part with 0 offsets gets 20 mm across flats.

### Bars: axis and flats

A cylinder, tube or hex bar runs along one of the stock's axes: **Axis** is **Along stock X**,
**Along stock Y** or **Along stock Z**. A hex bar also has **Flats**, the axis across the bar
that a pair of its flats faces: **Facing stock X**, **Y** or **Z**, less the bar's own axis. On a
mill that is usually the direction the vise closes in, so the jaws sit on two flats. On a lathe
these choices name the WCS axes (**Along WCS Z**), because a lathe's stock lies along the WCS.

**Inner diameter** is the tube's bore. It must be above 0 and below the outer diameter.
Otherwise the page says "Stock cannot be resolved with these settings: the tube's inner diameter
must be above 0 and smaller than its outer diameter."

### Position

Fixed stock has a position along each axis: **Position X**, **Position Y** and **Position Z**
for a box, and one **Position along** row for a bar, along its own axis. Across its axis a bar is
centred on the part. Each row has a choice and an offset:

| Choice | What the offset is |
|---|---|
| **Centre** | The stock's middle sits on the part's middle, moved by the offset along +axis. 0 is centred. |
| **From left (−X)**, **From front (−Y)**, **From bottom (−Z)** | From the part's side out to the stock's same side. 0 is flush. A negative value has the part sticking out. |
| **From right (+X)**, **From back (+Y)**, **From top (+Z)** | The same, measured at the other side. |

For a 100 × 60 × 25 mm block with 3 mm to face off the top, set **Position Z** to
**From top (+Z)** at 3 mm. Changing the choice keeps the stock where it is and works the offset
out again.

A project saved by an earlier version can show **Moved along X** (or Y, Z): a shift of the stock
from where it is placed. Set it to 0 and the row goes away.

### Resulting stock

Under the fields, **Resulting stock** gives the **Size** the settings come to, and
**Beyond part X**, **Y** and **Z**: how much stock there is past the part's box at each side
(left and right, front and back, bottom and top). A negative figure means the part sticks out of
the stock on that side.

When the stock has no shape the box is replaced by a red line. For a tube it is the message
above. For **From model** with no model chosen it is "Choose the model that is the stock (not the
part, not a fixture)." For anything else it is "Stock cannot be resolved with these settings."

### Stock axes

On a mill, **Part in the stock** sets how the part lies in the stock with **Stock axes**:

| Stock axes | What it does |
|---|---|
| **Part axes** | The stock's X, Y and Z are the part's as modelled. |
| **X and Z from picks** | **X from** and **Z from** each have a **Pick** button and a **Flip** box. |
| **Y and Z from picks** | The same with **Y from** and **Z from**. |

Press **Pick** and click a flat or round face, or a straight or circular edge, of the part or a
fixture model. A face gives its normal (a round face its axis), an edge its direction. **Flip**
turns that axis round, and the stock and its workholding turn round on the part with it.

The stock is sized and placed along these axes, the workholding holds the stock along them, and
the WCS points along them unless it has picks of its own. Changing them turns the stock and its
workholding on the part together; they stay as they are on the machine. A lathe has no **Stock
axes**: its stock lies along the WCS, on the spindle axis.

A setup you add starts with the **Stock axes** of the setup its stock comes from, picks included.
If it is for another part, it takes the directions without the picks (**As set**).

Stock sized from the part takes the part's size along these axes, whatever angle the part was
drawn at. For a long part drawn at an angle, pick **X from** on one of its long edges.

The project keeps the stock's size and place. They are worked out again when you change a stock
setting, the stock axes or the part's placement, and a WCS origin on the stock's or the part's box
moves with them. Versions before 0.6 made the stock of a part drawn at an angle too big: a project
from one of them keeps that stock until you make such a change.

### Stock from an earlier setup

**From earlier setup** takes the stock an earlier setup started with and carries everything that
setup cut. Choose the setup in **Source setup**; only setups above this one are listed. Flip a
part for its second side this way: setup 2 takes setup 1's stock, with setup 1's pockets and
holes already in it.

The simulation and rest machining start from what the earlier setups cut. On a lathe, turning
operations start from the outline the earlier setup left. A vise closes on what the earlier setups
left between its jaws, and the stock sits in it on the lowest face they left.

**Workholding: same as source setup** keeps the source setup's workholding, jaws and fixtures
exactly where they closed there: the stock, the part and the workholding stay one clamped unit.
Use it when the unit moves as one, for example a vise taken off the table and put on a 4th
axis's faceplate. The setup's placement and machine stay its own. With it on, the
**Workholding** and **Fixtures** sections say "From setup '...'", the fixture boxes cannot be
changed here, and **Set up...** opens the source setup's workholding. Turn it off to give this
setup its own copy to edit.

### Stock from a model

**From model** uses a model of the project as the stock, where its placement puts it. Choose it
in **Stock model**: any model but the setup's part and its fixtures. The stock model is not
machined; place it against the part on its model page. Import it first with **File > Import
STEP** (++ctrl+i++).

On a lathe, the stock is what the model sweeps turning about the spindle axis. A model that is
not round about the axis gets the warning "the stock model is not round about the spindle axis:
its outline is what it sweeps turning about the axis". A model that does not reach the axis is
refused: "the stock model does not cross the spindle axis plane: place it on the WCS Z axis".

### Prepared for a dovetail

A box held in a dovetail fixture shows **Prepared for the dovetail**. Ticked, the stock arrives
with the tenon and the locating slots the fixture asks for already machined on the side the
fixture is on, and the simulation starts from that stock. The size you set is the block's before
that, tenon included. **Resulting stock** then shows the **Tenon**: its width, depth, flank
angles and number of locating slots, or "The stock cannot be prepared for the dovetail: ..." with
the reason (a tenon wider than the stock, a slot off its length).

**Add as a Model** adds the prepared blank to the project as a model, where the stock is. Make a
setup on that model to cut the tenon and slots in an earlier job. Change its sizes on the
model's page.

### Bar stock on a lathe

On a lathe, use **Cylinder**, **Tube** or **Hex bar** along **WCS Z**, the spindle axis. A hex
bar turns as the circle through its corners. To pull bar through the chuck between parts, use
the **Bar pull** operation: see [Turning](operations/turning.md).

## Fixtures

A fixture is a model that holds the part: a clamp, a plate, a sub-plate with dowels, a custom
soft-jaw block you modelled. Toolpaths of the setup keep the tool, its shank and its holder clear
of it.

**File > Import Fixture** imports a STEP file as a fixture of the current setup. **Import
Fixture** is also in a setup's right-click menu and in the right-click menu of the models group
in the project tree. A project with no setup answers "Add a setup first: a fixture holds the part
in a setup." Place the fixture on its model page like any model.

The **Fixtures** section of the setup page lists every model of the project but the part and the
stock model, with a box each: tick the ones that hold the part in this setup. The section's title
counts them, for example **Fixtures (2)**. **Clearance** (1 mm by default) is how close the tool,
its shank and its holder may come to the fixtures and the workholding. Under **Avoid / trim**, 3D
roughing, 2D pockets, flat area finishing and chamfers plan their passes round the fixtures: they
follow a round fixture such as a bolt head with a smooth offset, and go round a fixture's corners. What
toolpaths do there is on [Keep-outs and collisions](keep-outs.md).

## Workholding

A workholding is a vise, a chuck, a collet or a fixture plate set up once, with its moving jaws,
and kept in your workholding library. A setup closes its jaws on the stock and places it around
the stock, so the vise moves when the stock changes size.

### Choosing the workholding for a setup

The setup page's **Workholding** row names it, or says **(none)**. A chuck that takes jaw sets
has a **Jaws** row under it with the jaw set chosen. **Set up...** opens the setup's workholding
window, **Workholding: (the setup's name)**. On its left are three boxes, on its right the stock
held in a view with a **Fit** button, a line naming what is chosen, and any problem in red.
**Stock**, **Part** and **Workholding** next to **Fit** show or hide them in the view. Picking a stop for soft jaws
shows the part again. The window opens with the size, place and view you left it with.

| Box | What it holds |
|---|---|
| **Workholding** | The vises, chucks and fixtures of this project and of your library, with their **Kind** and where each is **From**. Click one to use it. Choosing one from the library copies it into the project. **(none)** takes the workholding off the setup. |
| **Jaw Selection** | For a chuck: the top jaws modelled with the chuck, or a jaw set that fits its jaw interface, each way it goes on the master jaws. |
| **Holding the stock** | How it holds the stock (below). Without a workholding it says "Choose a workholding." |

The **From** column says **This project only** (not in the library), **This project**,
**This project (the library's differs)** or **Library**.

Under **Jaw Selection** the window says when nothing fits: "No jaw set in the project or the
library fits its interface (...): make one in the library." It also counts the jaw sets that are
for other interfaces.

**Copied into this project**, under the view, lists the project's own copy of every workholding
its setups use, so the project opens the same on another computer. **Used by** names the setups,
and **Library** says **Same**, **Differs** or **Not in it**. Copies no setup uses are dropped.

| Button | What it does |
|---|---|
| **Update from library** | Replaces the project's copy with the library's, keeping what every setup chose. |
| **Save to library** | Puts the project's copy in the library. If the library has one already, it asks "Replace the library's ... with this project's copy?" |
| **Manage library...** | Opens the workholding library. |

When the library's copy changes after the project took it, the setup page says "The library's
... differs from this project's copy: Set up... can update it."

### Holding the stock

| Field | What it does |
|---|---|
| **Holding** | Where in the workholding the stock sits, for a workholding with several holdings (two vise stations, step jaws). |
| **Up along** (**Chuck faces** for a chuck) | The direction out of the workholding towards the stock, along one of the stock's axes. **Stock +Z (the stock's top up)** holds the stock by its bottom. **Stock +X (a bar along X)** or **Stock -X (a bar along X)** holds a bar lying along X by one end, as on a 4th axis's faceplate. **Stock +Y**, **Stock -Y** and **Stock -Z** are the other directions. Not shown on a lathe. |
| **Jaw position** | **Auto**: the jaws close on the stock. **Manual**: they go to the **Opening** you type, the distance between the jaw faces (for a chuck, the diameter the jaws are open to). |
| **Grip depth** (**Grip length** for a chuck) | How far the stock reaches down into the jaws below their tops (into a chuck's jaws behind their front). It is the holding's own value until you change it. In a vise with parallels it shows what they leave, and you can't type it. |
| **Parallels** | In a vise set up with parallels: **None**, for stock on the vise's bed, or the height of the two under the stock (below). |
| **Parallel thickness** | With a height chosen: one of the vise's thicknesses. |
| **Jaws close along** | The stock's direction across the jaws: **Stock X**, **Stock Y**, **Stock -X** or **Stock -Y**. A 100 × 60 mm block clamped on its 60 mm width closes along **Stock Y**. |
| **Shift along jaws** | Moves the stock along the jaws, away from their centre. |
| **First jaw along** (chuck) | The direction of the jaw with the gripping face. The bar is centred either way. |
| **Stock X along** (seat) | The stock's direction that lies along the seat's X axis. |

A dovetail fixture shows **Tenon** in place of **Jaw position**: **The holding's tenon width**, or
**A tenon width of** with a typed **Tenon width**, the tenon's width at its shoulder.

If a dovetail holds the stock more than 0.01 mm off the fixture's centre (on a 4th axis, off
the rotary axis that turns it), the setup page gives the offset in mm. See
[Which flank locates](#which-flank-locates).

Members that do not close on the stock (a clamp that moves on its own) get a **travel** row each:
the member's position, from where it is modelled.

### When the workholding cannot hold the stock

Stock wider than the jaws open, or a bar outside a chuck's range, is drawn with the jaws as far as
they go, in red. The setup page and the workholding window say what does not fit, with the size
asked for and the range the workholding takes:

| Message | What does not fit |
|---|---|
| "The jaws can't reach 180.000 mm: they open ..." | A vise's opening. |
| "The jaws can't reach Ø80.000 mm: they grip Ø..." | A chuck's diameters; with a jaw set it names the step. |
| "The collet can't hold Ø..." | A collet's diameters. |
| "The flanks can't hold a ... tenon: they open ..." | A dovetail's tenon width. |
| "The jaws can't clamp Ø... to be bored" | The ring or plug soft jaws clamp while they are bored. |
| "The stock can't go ... in past the jaws' stop: '...' is in its way" | A negative **Offset from stop face** that runs the stock into the chuck or the jaws. |

The setup's toolpaths are not generated until it fits. Change the stock, the holding or the
workholding.

With **Jaw position** at **Manual** and an opening smaller than the stock, the setup page warns
in amber that the jaws are closer than the stock is wide. Toolpaths are still generated, and the
warning shows on each of the setup's operations.

### Parallels

A vise with a **Parallel increment** in the library has **Parallels** in the setup's workholding
window. Choose a height and OxCAM puts two parallels on the vise's bed under the stock, one
flat against each jaw. The **Grip depth** is what is left between them and the jaw tops. With
1.250 in from bed to jaw tops, 1.000 in parallels leave 0.250 in. The list goes up in steps of the
increment to the tallest that is lower than the jaw tops.

The parallels are drawn with the vise. Toolpaths keep clear of them and collision checks include
them, so a hole drilled through the stock near a jaw is caught when the drill would go into one.
Pick a thinner one in **Parallel thickness** if the vise has it. **Shift along jaws** moves the
stock, and the parallels stay with the vise.

Toolpaths are not generated, and the window and the setup page say why, when:

- the jaws are too close together for two parallels of that thickness
- the vise no longer has the height or thickness the setup uses, because its increment or
  thicknesses changed. The setup keeps its values until you choose one of those the message names
- the vise no longer has parallels at all. Type a **Grip depth** to go on without them

A setup made before its vise had parallels stays as it was when you update the vise: **Parallels**
is blank and its grip depth holds. It changes when you choose a height or **None**. A formula on
the grip depth works until then.

### Soft jaws in a vise

OxCAM cuts the shape of your part into a vise's soft jaws. In the library, set the vise up with the
uncut blanks as its two jaws and tick **Soft jaws**. A jaw can be a model of its own or part of one with
the vise's body and bolts, as long as it is a solid of its own. The solid you pick a jaw face on is the
blank; the rest stays in the vise.

Use the vise in the setup that holds the finished side of the part. Its workholding window then has:

| Field | What it does |
|---|---|
| **Grip depth** | From the jaw tops down to the lowest point of the part. |
| **Gap** | Between the two jaws while they are cut: the thickness of the spacer you clamp. It is centred on the part. Starts at 1/8 in, or 3 mm in a metric project. |
| **Clearance** | Added all round the part. 0: the pocket is the part's size. The jaws close by twice this from where they were cut. |
| **Corner relief** | The diameter of the cutter whose radius the pocket's inside corners must make room for. A groove in the pocket narrower than the cutter is widened to it. 0: the corners are sharp, as on the part. |
| **Stops** | Faces of the part that set it along the jaws, normally one end. Press **Pick** and click upright faces of the part in the view; click one again to take it out. The jaws are hidden until you press **Pick** again, change another field or generate them. **✕** removes the stops. Empty: the part can move along the jaws by the clearance. |
| **Moving jaw** | **Part shape** cuts it to the part, as the fixed jaw. **Flat** gives it one straight wall across. A self-centring vise doesn't have this choice. |
| **Reliefs** | Every place where the jaws are cut further than the part's outline: see [Reliefs](#reliefs). |
| **Generate soft jaws** | Cuts the jaws. |

New jaws start with the vise's own **Gap**, **Clearance** and **Corner relief** when it has them in the
library.

**Generate soft jaws**, then **OK**, adds three things to the project:

- a model of the two finished jaws
- a model of the two uncut blanks
- a setup before this one to machine the jaws in. The blanks are its stock, in the same vise, open to
  the gap. When you generate, its zero is at the same place in the vise as the part's setup's. It has
  no operations: add them as for any other part

The setup that holds the part shows the finished jaws in the vise, and toolpaths and collision checks
keep clear of them, also when you [hide them](main-window.md#hiding-a-model) with the eye of the
jaws' model. With a clearance, the moving jaw is not where it was cut, and you can pick only the WCS
origin and axes on it. One Undo takes everything back.

A 2D pocket on the two floors leaves a wedge in each corner where the pocket meets the gap (2.8 x 2.8 mm
with a 6 mm cutter at a square end), and the part does not seat until they are gone. Follow the pocket
with a 2D contour: pick each jaw's floor edges in **Open** mode, without the edge at the gap, and
give both ends an extension of half the gap. The same contour clears a sliver the pocket can leave in a
relieved corner. If the part has square corners, set **Corner relief** to the cutter's diameter before
you generate.

The pocket has upright walls and flat floors. Its outline is everything of the part below the jaw
tops, seen from above, and each flat of the part that faces down gets a floor of its own. Where the
part has a chamfer or a round at its bottom edge, the wall goes straight down past it to the floor.
The jaws do not go into holes, pockets, side grooves or notches in the underside up to 3 mm wide, and
where the part would trap a jaw it is cleared so that both jaws pull straight back.

**Stops.** At a stop the fixed jaw's wall is exactly the part's size, whatever the clearance: push the part
against it and close the vise. The fixed jaw's other walls, and the whole moving jaw, keep the clearance.
With a stop on both ends the part is a tight fit between them. In a self-centring vise the stops are on the
first jaw. A stop does not keep a round part from turning.

The jaws are cleared behind any overhang of the part so that they pull straight back. A face behind an
overhang on the fixed jaw, such as the short wall of a notch, then has no jaw to stop against. If you pick
one, OxCAM lights the face up and asks when you generate. **Keep solid** leaves the fixed jaw solid there, and
the part goes in and out from above. **Cancel** changes nothing. The answer stays with the stop until
you take the stop out. With a clearance, the closed vise leaves a gap of up to the clearance at that wall,
because the part needs the room to move in. In a self-centring vise both jaws move, so neither can stay solid.

For a second side, pick an end that the first side finished, ideally the one the drawing measures from.
Then pick the WCS origin on the stop's wall and on the fixed jaw's.

<a id="reliefs"></a>
**Reliefs.** Each row is one spot in the jaws. Click a row to light the spot up on the part, or click the
spot to select its row. Double-click a row to turn the view to it.

- **Corner:** a corner relieved for a cutter. It follows **Corner relief** until you give it a **Size** of its
  own. **Into** cuts it into one wall only, and the other wall stays whole up to the corner: use it when the
  relief would take the wall of a stop. **✕** makes the corner sharp. It stays in the list at 0, so you can type
  a size again.
- **Overhang:** a spot cleared so that the jaw pulls straight back. On the fixed jaw it has **Keep solid**, the
  same setting OxCAM asks about at a stop. The face doesn't have to be a stop.

- **Wall:** a wall of the jaw you relieved, **Depth** deeper. That is on top of **Clearance**: with 0.05 mm of
  clearance and a **Depth** of 0.1 mm, the wall is 0.15 mm from the part. **From** and **To** are distances along it, from
  the end nearest to where you clicked, and start as the whole wall. Its inside corners are rounded as the
  cutter of **Corner relief** leaves them, or with the largest radius that goes in when the relief is too short
  for it. The opening at the wall stays **From** to **To**. With **Corner relief** at 0 the corners are sharp.
  **✕** removes it.

To add a relief, press **Corner** or **Wall** above the list, then click the upright edge or the face on the part, and
type the size or the depth. The jaws are hidden until you click. A corner starts at **Corner relief**, a point of the jaw and a wall at 0. Where the part goes in and the jaw has a
point, a corner relief cuts the point off straight, and **Size** is how far it goes along each wall. **✕**
removes a corner that you added.

Where two walls of the pocket cross and the part has no edge within 1 mm, the row has the names of the two
walls and you can't change it.

If you replace the part's model, a relief follows its edge or face. One that is no longer on the part stays
in the list, and the jaws are not generated until you select it and pick it again, or remove it. If your
reliefs leave a jaw no upright side to hold the part by, the jaws are cut and OxCAM warns you. It also warns you when the
jaws have no point or no wall where you added a relief, or when a corner's relief is above the jaws. One that takes all of a stop's wall is refused.

**Flat moving jaw.** At each floor the wall goes straight across where the part is widest, and out both ends
of the jaw. A round part touches it along one line only, so it is held less firmly.

When you change the part, the grip depth, the gap, the clearance, the corner relief, the stops, a
relief or the moving jaw, the jaws and the vise stay as they were cut. The setup and its operations warn that the soft jaws are out of date
until you press **Generate soft jaws** again. That replaces both models, and operations keep the
faces and edges picked on them where they are still there; OxCAM says how many were not found.

You can rename the models and the setup. If you delete the finished jaws, generating makes them again and
uses the blanks and the setup that are there, so toolpaths in the setup that cuts the jaws stay. Deleting
the finished jaws also removes them from those operations' geometry: pick it again. Deleting the setup
deletes its toolpaths too, and generating makes a new setup without them. The blanks are that setup's
stock, so you can remove them only after the setup.
If you copied the part's setup, both copies use the same jaws. Generating in one then makes a pair of
its own, with new blanks and a new setup, and leaves the other's alone.

The jaws are not generated, and OxCAM says why, when:

- the part is wider than a jaw, or the pocket goes through a jaw's back or bottom. A hollow or a blind
  hole in the back or underside counts: the pocket may not break into it
- the pocket cuts a jaw in pieces, or a jaw has no upright side of the part to hold
- a floor of the pocket does not come out at the depth the part needs. OxCAM gives both depths
- a flat moving jaw has a notch or hole that leaves no wall where the part touches it
- the gap is not more than twice the clearance
- the pocket reaches a bolt in a jaw. OxCAM gives the deepest grip depth that keeps clear of it, when
  there is one
- a jaw and the vise's body are one solid
- a stop is not upright, does not reach below the jaw tops, is not in the fixed jaw, or faces straight
  across the jaws, where the vise already sets the part. Nor can a face be one where the corner relief, or a
  notch or hole in the blank, leaves no wall against it. OxCAM names the face and highlights it on the part
- a stop's face is no longer on the part, for example after you replaced its model. Pick it again
- a clearance is set and a jaw slides along the part, or goes up or down, as it closes, because its
  travel in the library is not square to the jaws and level with their tops

What it does not do:

- Jaws are cut to the finished part. Stock that is still on it where the jaws grip is not checked
- Sides of the part that lean are held by an upright wall at their widest
- It does not look for walls too thin to hold, or for empty bolt holes that go right through the jaws
- A round underside whose lowest line is over the gap does not rest on the floors until it has sunk a
  little: a 20 mm bar over a 3 mm gap, 0.11 mm. Use a smaller gap, or measure
- One part in each pair of jaws

A vise has soft jaws or parallels, not both.

### The workholding library

**Libraries > Workholding Library** lists the workholdings in your library folder (the path is
under the list). Each chuck has the jaw sets that fit it under it: a set that fits two chucks is
under both, and it is the same set in either place. Sets that fit none of your chucks are at the
end. **Workholding** in a setup's right-click menu opens the library too.

| Button | What it does |
|---|---|
| **New from STEP...** | Makes a new workholding from its maker's STEP file. Every body in the file becomes a part, then the wizard asks what it is (below). If you cancel the wizard, "Keep the parts to set them up by hand?" lets you go on in the editor. |
| **Duplicate** | Copies the selected workholding. |
| **Delete** | Deletes it from the library. Projects keep their own copies. |
| **Import...**, **Export...** | Read and write a workholding as one `.ocamhold` file, to share it. |

The editor shows the workholding in a preview. Above it, **Hide selected**, **Isolate selected**
and **Show all** choose which parts are drawn. The **Opening** slider moves the jaws, and **Close
on a trial stock** shows a stock of the **Width**, **Length** and **Height** you type held in them
(a **Diameter** and **Length** for a chuck or collet). Both change the preview only.

**Save to library** saves your changes; an asterisk on the button marks unsaved ones, and leaving
a changed workholding asks "Save the changes to this workholding?" When you open the library from
the menu or a setup's right-click menu with a setup current, **Use for (the setup's name)** saves
the workholding and chooses it for that setup.

The editor's fields:

| Field | What it is |
|---|---|
| **Name**, **Description** | What the lists show. |
| **Kind** | **Standard vise**, **Self-centring vise**, **Dovetail fixture**, **Plate or custom seat**, **Chuck**, **Collet chuck** or **Something else, set up by hand**. It decides which settings the editor shows and changes nothing a setup computes. |
| **Set up with the wizard...** | Sets up the jaws, their motion and where the stock sits from a few questions (below). |
| **What holds the stock** | The faces of the kind, each with a list of datums and a **Pick** button to click it on the model. A vise has its two jaw faces, **Jaw tops** and the **Bed** parallels sit on; a dovetail **Flank A**, **Flank B**, **Seat** and **Centre**; a plate **Seat face**, **Stock's X along** and **Stock point**; a chuck **Axis**, **Gripping face** and **Jaw front**; a collet **Bore axis**, **Bore face** and **Front**. |
| **Opening range** (**Diameters gripped** for a chuck or collet) | The smallest and largest opening the jaws take. |
| **Grip depth** | How far the stock reaches below the jaw tops. A setup can change it. Hidden for a vise with parallels: each setup's choice gives it. |
| **Parallel increment** | A vise: the step between your parallels' heights, such as `0.125in`. 0, the default, is a vise without parallels. Otherwise the vise needs its **Bed**, a thickness and a length before you can save it, and nothing that opens the vise may move the bed or the jaw tops up or down. |
| **Parallel thicknesses** | The thicknesses you have, separated by commas: `0.125in, 0.25in`. A number without a unit is in the default unit. |
| **Parallel length** | How long the parallels are, along the jaws. |
| **Soft jaws** | A vise: its two jaws are blanks to cut to a part ([Soft jaws in a vise](#soft-jaws-in-a-vise)). |
| **Gap**, **Clearance**, **Corner relief** | With **Soft jaws**: what new soft jaws in this vise start with. Changing them does not change a setup that already uses the vise. |
| **Model axis up** | The axis of the STEP model that points up, out of the fixture towards the spindle. It is the model's axis: a vise drawn Y-up in its CAD system is **Model +Y**. **Pick** takes it from a face whose outward normal points up (the jaw tops), or from a straight edge or round face along up. **Flip** reverses it. |
| **Mounting face** | The datum the workholding sits on the machine by: its base's bottom, a zero-point pin. A setup can snap it onto the machine. |

When you pick an up direction that is off the model's axes, the editor asks whether to keep the
exact direction or take the nearest axis. If up does not agree with the jaw tops, a warning says
a setup would hold the stock on its side, and **Use the jaw tops' direction** corrects it.

A dovetail fixture has a **Tenon** box in place of the opening: **Width** (0 shows **As
modelled**, between the flanks as they are modelled), **Fixed flank**, **Depth** (0 shows **To the floor**, down to
the fixture's floor less the floor clearance) and **Floor clearance**. **Locating pins** lists one
row per round pin, with its place **Along** and **Across** the dovetail and the side its slot
opens to. **Pick pins** takes them from the model, **Add by position** adds a row to type, and
**Slot width** is how wide each slot is cut. Under them the editor says what it read from the
model and what the stock is cut to.

### Setting up a vise from STEP with the wizard

**Set up with the wizard...** asks what the workholding is, then asks you to click its parts and
faces in the view. The questions are listed at the left; click an answered one to change it.
**< Back** and **Next >** move between them, **Skip** passes an optional one, and **Clear** takes
back what you clicked for the current question. The **Parts** list has **Remove**, for parts this
fixture does not have (another jaw set, a riser), and **Merge**, to make several selected parts
one.

For a standard vise:

1. **What kind of workholding is it?** Choose **Standard vise: a fixed jaw and a moving jaw**.
2. **Click the moving jaw:** click every part that moves when the vise opens, the jaw and
   anything that slides with it. They turn orange; click one again to take it out. Press
   **Next >**.
3. **Click the fixed jaw's clamping face:** the stock's side rests against it.
4. **Click the moving jaw's clamping face.** The jaw travels square to the fixed jaw's face, also when
   the two faces are not opposite each other.
5. **Click the top of the jaws:** a face at the height of the jaw tops. The stock's bottom sits
   the grip depth below it, and up is this face's normal.
6. **Click the mounting face:** the face it sits on the table with. **Skip** uses the bottom
   centre of all the parts.
7. **Name it and try it:** set **Opening range** (how far the jaws open, 0 to 150 mm by default)
   and **Grip depth** (5 mm by default), then move the **Opening** slider or tick **Close on a
   trial stock** to check it. **Finish** puts it in the editor; **Save to library** keeps it.

The other kinds ask for their own faces:

| Kind | What the wizard asks |
|---|---|
| **Self-centring vise** | Each jaw's parts and clamping face, and the top of the jaws. Both jaws move together and keep the stock centred. |
| **Dovetail fixture** | Both flanks, the seat the stock's shoulder sits on, each locating pin and, if it has one, the fixture's centre (a bore, a pin or the mount circle). The tenon is made to the flanks as modelled. **Tenon depth** at 0 goes down to the fixture's floor less **Floor clearance** (0.5 mm by default); **Slot width** at 0 is the thickest pin's diameter. **Fixed flank** says which flank locates the stock (see [Which flank locates](#which-flank-locates)). **Stock is cut to** shows the tenon and slots that result. |
| **Plate or custom fixture** | The face the stock sits on and, optionally, an edge the stock's X runs along. Then **The stock's point on the face**: its bottom centre or one of its bottom corners. |
| **Chuck** | Every jaw, a round face on the chuck's axis, one jaw's gripping face and the front of the jaws, then the back of the chuck, the face it mounts by (**Skip** uses the centre of its back). Its range is **Diameters gripped**, and it has a **Grip length**. |
| **Collet or collet chuck** | The collet's bore and its front, then its back as for a chuck. |


### Which flank locates

A dovetail's **Fixed flank** is set in the wizard and in the fixture's **Tenon** box:

- **Self-centring**: both flanks move, and the stock's middle is midway between them. Fixtures
  set up before this setting existed are self-centring.
- **Flank A** or **Flank B**: that flank stays put and the tenon rests on it, while the other
  flank closes onto the tenon. The stock's middle is half the tenon's width from the fixed flank,
  wherever the other flank is modelled. The other flank must open at least as wide as the tenon.

One-piece fixtures are often modelled with the clamp flank a little open, and self-centring then
puts the stock off-centre. Set the flank that does not move as the fixed flank.

A dovetail can also have a **Centre**, the round face it is centred on: a bore, a pin or the
mount circle. Pick it in the wizard or in the fixture's **What holds the stock** box. A fixture
on a 4th axis's faceplate uses its mount axis when no centre is picked. With a fixed flank and a
centre, the tenon width defaults to twice the fixed flank's distance from the centre at the
shoulder, which puts the stock's middle on the centre. A typed width overrides it.

When the stock's middle is off the centre, the wizard's result and the setup page give the
offset.

### Setting up a workholding by hand

Anything else (clamps, several stations, jaws that move on their own) is set up by hand under
**All parts, members, datums and holdings** in the editor.

| Box | What it holds |
|---|---|
| **Parts** | Each body of the STEP file, where the file puts it. **Carried by** says what moves it: the base (fixed) or a moving member. **Colour**, **Collides** and **Shown** are per part; with several rows selected, a change to **Carried by**, **Collides** or **Shown** applies to all of them. **Import STEP parts...** adds bodies from another file, **Merge selected** makes parts that move together one part, and **Remove selected** takes parts out. |
| **Moving members** | A member (a jaw, a clamp) moves its parts and datums along its direction, between its **Min travel** and **Max travel**, measured from where the parts are modelled. A member with **Linked to** follows another by its **Ratio**. **Direction from selected datum** takes the direction from a datum. |
| **Datums** | Named points with a direction. **Pick datum...** takes one from a face, edge or vertex of a part and **Pick point on face...** from the point you click; picked datums move with the part's member. **Typed**, **Offset from selected** and **Midpoint of two selected** make the others, and **Flip direction** reverses one. Jaw faces, the centre line, a dovetail's flanks and the seat are datums. |
| **Stock holdings** | One row per way the fixture holds stock, added with **Add jaws**, **Add dovetail**, **Add seat** or **Add chuck**. The settings higher up are the first row's. Rest the pointer on a column heading to read what the column is. A setup chooses the holding by its name. |

Each member that moves on its own also gets a travel slider under the preview. It moves the
member in the preview only.

!!! warning "Parts that do not collide are not checked"
    Each part has a **Collides** box. A part with it off is left out of the toolpaths' clearance
    and the collision checks. Leave it on for anything the tool could reach: jaws, the vise body,
    the clamp bolts.

## Lathe chucks and jaws

A lathe setup with no workholding and no fixtures holds the work in the machine's own chuck. Its
toolpaths keep clear of that chuck where the simulation shows it: outside passes stop the setup's
fixture **Clearance** in front of it, and a turning move or a hole on the spindle axis that would still
reach it is refused with a message naming it. See [Keep-outs and collisions](keep-outs.md).

To hold the work in a chuck of your own (with jaws you choose), set up the chuck as a **Chuck**
workholding and choose it in the setup.

A chuck can take jaw sets on its master jaws. In the workholding editor's **Jaws** box, **This
is** says whether the workholding is **A chuck that takes jaw sets**, **A jaw set** or
**Neither**, and **Interface** names how jaws go on. A setup offers the jaw sets whose interface
the chuck takes, and the library lists them under it; the names are compared without regard to
case or spacing. Changing the name and saving moves the set.

A chuck that takes jaw sets has two more fields. **Jaw seat** is a datum on master jaw 1 where a
jaw's seat goes, its direction out of the chuck. **Its own top jaws** ticks the chuck's parts
that are its own top jaws; they are left out when a setup puts a jaw set on.

A jaw set is one jaw, copied onto each master jaw:

| Field | What it is |
|---|---|
| **Kind** | **Hard: steps to grip with** or **Soft: a blank, bored to fit**. |
| **Front** | The jaw's face towards the work. Soft jaws are bored back from it. |
| **Option** | The ways the jaw goes on a master jaw, such as OD and reversed for ID. The fields below it are the chosen option's. **Add option** starts another as a copy of this one. |
| **Option name** | What the setup's **Jaw Selection** shows for it. |
| **Jaw seat** | The datum of this option that sits on the chuck's jaw seat. |
| **In towards the axis** | The direction towards the chuck's axis with the jaw on this way, in the jaw's own coordinates. |
| **Steps** | One row per step: its name, the datum on the face it **Grips on** and the one the **Work stops on**. A gripping face whose normal faces the axis grips an outside diameter; one facing away grips an inside one. **Add step** and **Remove step** change the rows. |

With a jaw set on the chuck, **Holding the stock** in the setup's workholding window has:

| Field | What it does |
|---|---|
| **Part gripping** | **OD**: the jaws close on the stock's outside. **ID**: they open into a bore. |
| **Step** | The step that grips. **Auto** takes the first that grips OD or ID as chosen. |
| **Offset from stop face** | How far the stock's end is from the step's stop face; 0 is against it. Negative takes it in past the stop, as far as the jaws and the chuck let it: a bar that fits the chuck's bore goes through it, a bigger one stops on the chuck's body. |

The window then says where the jaws went: which step holds which diameter, and where master
jaw 1 is in its travel. If the setup page says "No jaws chosen for the chuck: Set
up... chooses them.", choose them in **Jaw Selection**.

### Soft jaws

With a soft jaw set, **Holding the stock** sets the bore:

| Field | What it does |
|---|---|
| **Clamps on** | The step the jaws clamp the boring ring or plug by. |
| **Offset from bore floor** | How far the stock's end is from the bore's floor. The floor is a stop: to hold the stock deeper, bore the jaws deeper. |
| **Bore** | **From the held diameter** ticked: bored to the stock's diameter where the jaws hold it, plus **Clearance** (minus it for an ID grip). Off: a typed **Bore diameter**. |
| **Bore depth** | How far back from the jaws' front they are bored. |
| **Clamping while bored** | The diameter of the ring or plug the jaws clamp on their step while they are bored. |

The window then adds what the jaws are bored to, how deep, and the position of master jaw 1 while
they are bored.

The setup page has **Add the boring operation**, which puts a **Bore soft jaws** operation at
the start of the setup. Choose its tool and cutting data like any other: see
[Turning](operations/turning.md).

### Tailstock and steady rest

**Tailstock and supports** on a lathe setup's page has two boxes to tick.

**Tailstock** is a centre on the spindle axis, kept clear of like a fixture. It stays in for the
whole setup: to face and centre drill first, do that in a setup before it and continue that
setup's stock here.

| Field | Default | What it is |
|---|---|---|
| **Centre fitted** | **Plain cone** | A plain cone, or a centre model from the project or your library. Only centres that fit the machine's quill are offered. |
| **Centre's point at Z** | 0 | Where the point sits in the part's centre hole, in the setup's WCS. |
| **Centre diameter** | 20 mm | The plain cone's diameter. Not shown with a centre model. |
| **Quill diameter** | 45 mm | The quill's size. |
| **Quill length** | 80 mm | How far the quill is out of the tailstock. |

A quill out further than the machine's goes is said under the fields, in red, with the length to
set. OxCAM never shortens it for you.

**Steady rest** is a set of jaws around the work at one height, kept clear of like a fixture:
passes stop in front of it. What lies behind it is for another setup or operation.

| Field | Default | What it is |
|---|---|---|
| **At Z** | 0 | The middle of its jaws, in the setup's WCS. |
| **Width** | 25 mm | The jaws' size along Z. |
| **Grips** | **Stock diameter** | The diameter the jaws close on. At 0 it is the stock's diameter there. |
| **Outer diameter** | 150 mm | Its body. |

A steady rest with **Grips** at **Stock diameter** and no stock at its Z is refused: "the steady
rest at Z... has no stock there to close on: set what it grips".

Tailstock centres are kept in **Libraries > Turret Blocks and Tailstock Centres**. **New from
STEP...** makes one from a model of a live centre: set **Kind** to **Centre in the tailstock's
quill**, pick its **Seat in the quill** and its **Tip** on the model with **Pick on the model**,
and say which quill it fits in **Fits a quill taking** (for example "MT 4"). A centre that does
not say fits any machine that does not say either. The built-in examples are read-only, and
their sizes are placeholders; **Duplicate** one to change it. **Manage centres...** in the
setup's **Centre fitted** list opens the same library. The turret blocks kept in that library are
on [Machines](machines.md).
