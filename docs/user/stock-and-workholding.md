# Stock and workholding

A setup's page has the stock first, then the workholding, then the WCS: the part sits in the
stock, the stock sits in what holds it, and the WCS turns without moving either. The
[Setups](setups.md) page covers the WCS, the machine and the placement on the machine. Lengths
on these pages show in the project's unit.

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

A new project's first setup starts as a box offset from the part. Each setup you add after it
starts as **From earlier setup**, taking what the setup before it left, on the same machine.

### Size

Box, cylinder, tube and hex stock take a **Size**:

- **Fixed:** you type the dimensions. A box has **Width (X)**, **Length (Y)** and **Height (Z)**;
  a bar has **Diameter** (a hex bar **Across flats**) and **Length**.
- **Offset from part:** the part's extent plus the offsets below.
- **No additional stock:** the part's extent, nothing added.

The last two need a model on the setup. Without one, only **Fixed** is offered.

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
**Y** or **Z**. A hex bar also has **Flats**: the axis across the bar that a pair of its flats
faces. On a mill that is usually the direction the vise closes in, so the jaws sit on two flats.

**Inner diameter** is the tube's bore. It must be above 0 and below the outer diameter;
otherwise the page says the stock cannot be resolved.

### Position

Fixed stock has a position along each axis (a bar only along its own axis; across it, the bar is
centred on the part). Each **Position** row has a choice and an offset:

- **Centre:** the stock's middle on the part's middle, moved by the offset along +axis.
- **From left (−X)**, **From front (−Y)**, **From bottom (−Z)**, and the **right**, **back** and
  **top** sides: the offset is from the part's side out to the stock's same side. 0 is flush; a
  negative value has the part sticking out.

For a 100 × 60 × 25 mm block with 3 mm to face off the top, set **Position Z** to
**From top (+Z)** at 3 mm. Changing the choice keeps the stock where it is and works the offset
out again.

### Resulting stock

Under the fields, **Resulting stock** gives the **Size** the settings come to, and
**Beyond part X**, **Y** and **Z**: how much stock there is past the part's box at each side. A
negative figure means the part sticks out of the stock on that side.

### Stock axes

On a mill, **Part in the stock** sets how the part lies in the stock with **Stock axes**:

- **Part axes:** the stock's X, Y and Z are the part's as modelled.
- **X and Z from picks** or **Y and Z from picks:** click a flat or round face, or a straight or
  circular edge, of the part or a fixture model for each axis. A face gives its normal (a round
  face its axis), an edge its direction. **Flip** turns that axis round.

The stock is sized and placed along these axes, the workholding holds the stock along them, and
the WCS points along them unless it has picks of its own. Changing them turns the stock and its
workholding on the part together. A lathe has no **Stock axes**: its stock lies along the WCS,
on the spindle axis.

### Stock from an earlier setup

**From earlier setup** takes the stock an earlier setup started with and carries everything that
setup cut. Choose the setup in **Source setup**; only setups above this one are listed. Flip a
part for its second side this way: setup 2 takes setup 1's stock, with setup 1's pockets and
holes already in it.

The simulation and rest machining start from what the earlier setups cut. On a lathe, turning
operations start from the outline the earlier setup left.

**Workholding: same as source setup** keeps the source setup's workholding, jaws and fixtures
exactly where they closed there: the stock, the part and the workholding stay one clamped unit.
Use it when the unit moves as one, for example a vise taken off the table and stood on a 4th
axis's faceplate. The setup's placement and machine stay its own. With it on, the
**Workholding** and **Fixtures** sections show which setup they come from, and **Set up...** opens
that setup's workholding. Turn it off to give this setup its own copy to edit.

### Stock from a model

**From model** uses a model of the project as the stock, where its placement puts it. Choose it
in **Stock model**: any model but the setup's part and its fixtures. The stock model is not
machined; place it against the part on its model page. Import it first with **File > Import
STEP** (++ctrl+i++).

On a lathe, the stock is what the model sweeps turning about the spindle axis. A model that is
not round about the axis gets a warning, and its outline is taken from sections through the
axis.

### Prepared for a dovetail

A box held in a dovetail fixture shows **Prepared for the dovetail**. Ticked, the stock arrives
with the tenon and the locating slots the fixture asks for already machined on the side the
fixture is on. The size you set is the block's before that, tenon included. **Resulting stock**
then shows the **Tenon**: its width, depth, flank angles and number of locating slots, or why the
stock cannot be prepared (a tenon wider than the stock, a slot off its length).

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

**File > Import Fixture** (or **Import Fixture** in a setup's right-click menu) imports a STEP
file as a fixture of the current setup. Place it on its model page like any model.

The **Fixtures** section of the setup page lists every model of the project but the part and the
stock model, with a box each: tick the ones that hold the part in this setup. **Clearance**
(1 mm by default) is how close the tool, its shank and its holder may come to the fixtures and
the workholding. What toolpaths do there is on [Keep-outs and collisions](keep-outs.md).

## Workholding

A workholding is a vise, a chuck, a collet or a fixture plate set up once, with its moving jaws,
and kept in your workholding library. A setup closes its jaws on the stock and places it around
the stock, so the vise moves when the stock changes size.

### Choosing the workholding for a setup

The setup page's **Workholding** row names it. **Set up...** opens the setup's workholding
window:

- **Workholding:** the vises, chucks and fixtures of this project and of your library. Choosing
  one from the library copies it into the project.
- **Jaw Selection** (chucks): the top jaws modelled with the chuck, or a jaw set that fits its
  jaw interface.
- **Holding the stock:** how it holds the stock (below).
- **Copied into this project:** the project keeps its own copy of every workholding its setups
  use, so it opens the same on another computer. **Update from library** replaces the project's
  copy with the library's, keeping what every setup chose. **Save to library** puts the project's
  copy in the library. **Manage library...** opens the workholding library.

When the library's copy changes after the project took it, the setup page says so, and **Set
up...** can update it.

### Holding the stock

| Field | What it does |
|---|---|
| **Holding** | Where in the workholding the stock sits, for a workholding with several (two vise stations, step jaws). |
| **Up along** (**Chuck faces** for a chuck) | The direction out of the workholding towards the stock, along one of the stock's axes. **Stock +Z** holds the stock by its bottom; **Stock +X** or **-X** holds a bar lying along X by one end, as on a 4th axis's faceplate. Not shown on a lathe. |
| **Jaw position** | **Auto**: the jaws close on the stock. **Manual**: they stand at the **Opening** you type. |
| **Grip depth** (**Grip length** for a chuck) | How far the stock reaches down into the jaws below their tops (into a chuck's jaws behind their front). The holding's own until you change it. |
| **Jaws close along** | The stock's direction across the jaws. **Stock X** for a 100 × 60 mm block clamped on its 60 mm width is **Stock Y**. |
| **Shift along jaws** | Moves the stock along the jaws, away from their centre. |
| **First jaw along** (chuck) | The direction of the jaw with the gripping face. The bar is centred either way. |
| **Stock X along** (seat) | The stock's direction that lies along the seat's X axis. |

A dovetail fixture shows **Tenon** in place of **Jaw position**: **The holding's tenon width**, or
**A tenon width of** with a typed **Tenon width**.

A dovetail whose stock's middle is off the fixture's centre (or, on a 4th axis, off the rotary
axis that turns it) by more than 0.01 mm says so on the setup page, with the offset in mm. See
[Which flank locates](#which-flank-locates).

Members that do not close on the stock (a clamp that moves on its own) get a **travel** row each:
where the member stands, from where it is modelled.

Stock wider than the jaws open, or a bar outside a chuck's range, is drawn with the jaws as far as
they go, in an error colour. The setup page says what does not fit: the width or diameter asked
for and the range the jaws (or the collet, or the flanks) can take. The setup's toolpaths are not
generated until it fits.

### The workholding library

**Libraries > Workholding Library** lists the workholdings in your library folder (the path is
under the list). **Workholding** in a setup's right-click menu opens it too.

- **New from STEP...** makes a new workholding from its maker's STEP file. Every body in the
  file becomes a part, then the wizard asks what it is (below). Cancel the wizard and you can keep
  the parts and set them up by hand.
- **Duplicate**, **Delete**: deleting from the library leaves projects' own copies alone.
- **Import...** and **Export...** read and write a workholding as one `.ocamhold` file, to share
  it.

The editor shows the workholding in a preview. The **Opening** slider moves the jaws, and **Close
on a trial stock** shows a stock of the size you type held in them. **Save to library** saves your
changes.

**Model axis up** is the axis of the STEP model that points up, out of the fixture towards the
spindle. It is the model's axis, not the machine's: a vise drawn Y-up in its CAD system is
**Model +Y**. **Pick** takes it from a face whose outward normal points up (the jaw tops).
**Stands on** is where the workholding sits on the machine: its base's bottom, a zero-point pin.

### Setting up a vise from STEP with the wizard

**Set up with the wizard...** asks what the workholding is, then asks you to click its parts and
faces in the view. For a standard vise:

1. **What kind of workholding is it?** **Standard vise: a fixed jaw and a moving jaw.**
2. **Click the moving jaw:** click every part that moves when the vise opens, the jaw and
   anything that slides with it. They turn orange. **Next**.
3. **Click the fixed jaw's clamping face:** the stock's side rests against it.
4. **Click the moving jaw's clamping face.**
5. **Click the top of the jaws:** a face at the height of the jaw tops. The stock's bottom sits
   the grip depth below it, and up is this face's normal.
6. **Click what it stands on:** the face it sits on the table with. **Skip** uses the bottom
   centre of all the parts.
7. **Name it and try it:** set **Opening range** (how far the jaws open, 0 to 150 mm by default)
   and **Grip depth** (5 mm by default), then move the slider or tick **Close on a trial stock**
   to check it. **Finish** puts it in the editor; **Save to library** keeps it.

The other kinds ask for their own faces:

- **Self-centring vise:** each jaw's parts and clamping face. Both jaws move together and keep
  the stock centred.
- **Dovetail fixture:** both flanks, the seat the stock's shoulder sits on, each locating pin,
  and optionally the fixture's centre (a bore, a pin or the mount circle). The tenon is made to
  the flanks as modelled. **Tenon depth** at 0 goes down to the fixture's floor less **Floor
  clearance** (0.5 mm by default); **Slot width** at 0 is the thickest pin's diameter. **Fixed
  flank** says which flank locates (see below).
- **Plate or custom fixture:** the face the stock sits on and, optionally, an edge the stock's X
  runs along, then which point of the stock goes on the face.
- **Chuck:** every jaw, a round face on the chuck's axis, one jaw's gripping face and the front
  of the jaws. Its range is **Diameters gripped**.
- **Collet or collet chuck:** the collet's bore and its front.

### Which flank locates

A dovetail's **Fixed flank** (in the wizard and in the fixture's **Tenon** box) is one of:

- **Self-centring**: both flanks move, so the stock's middle is midway between them. Fixtures
  set up before this choice existed are self-centring.
- **Flank A** or **Flank B**: that flank stays and the tenon rests on it; the other flank closes
  onto the tenon. The stock's middle is half the tenon's width from the fixed flank, wherever the
  other flank is modelled. The other flank must open as wide as the tenon.

A one-piece fixture model often has its clamp flank modelled a little open. Self-centring then
puts the stock off-centre; set the flank that does not move as the fixed flank.

A dovetail can have a **Centre**: a round face it is centred on (a bore, a pin or the mount
circle), picked in the wizard or in the fixture's **What holds the stock** box. A fixture on a 4th
axis's faceplate is centred on its mount axis unless you pick one. With a fixed flank and a centre,
the tenon is as wide as puts its middle on the centre (twice the fixed flank's distance from it at
the shoulder), unless you type a width.

The wizard's result and the setup page say when the stock's middle is off the centre, with the
offset in mm.

Anything else (clamps, several stations, jaws that move on their own) is set up by hand under
**All parts, members, datums and holdings**: the parts and what carries each, the moving members
with their direction and travel, named datums picked on the parts, and the stock holdings.

!!! warning "Parts that do not collide are not checked"
    Each part has a **Collides** box. A part with it off is left out of the toolpaths' clearance
    and the collision checks. Leave it on for anything the tool could reach: jaws, the vise body,
    the clamp bolts.

## Lathe chucks and jaws

A lathe setup with no workholding and no fixtures uses the machine's own chuck. To hold the work
in a chuck of your own (with jaws you choose), set up the chuck as a **Chuck** workholding and
choose it in the setup.

A chuck can take jaw sets on its master jaws. In the workholding editor's **Jaws** box, **This
is** says whether the workholding is **A chuck that takes jaw sets** or **A jaw set**, and
**Interface** names how jaws go on. A setup offers the jaw sets whose interface the chuck takes.
A jaw set is one jaw, copied onto each master jaw. Its **Kind** is **Hard: steps to grip with** or
**Soft: a blank, bored to fit**, and its options are the ways it goes on (OD, and reversed for ID),
each with its steps.

With a jaw set on the chuck, **Holding the stock** has:

| Field | What it does |
|---|---|
| **Part gripping** | **OD**: the jaws close on the stock's outside. **ID**: they open into a bore. |
| **Step** | The step that grips. **Auto** takes the first that grips OD or ID as chosen. |
| **Offset from stop face** | How far the stock's end stands out from the step's stop face; 0 is against it. Negative takes it in past the stop, as far as the jaws and the chuck let it. |

The window then says where the jaws went, for example which step holds which diameter and where
master jaw 1 stands in its travel. If the setup page says "No jaws chosen for the chuck", choose
them in **Jaw Selection**.

### Soft jaws

With a soft jaw set, **Holding the stock** sets the bore:

| Field | What it does |
|---|---|
| **Clamps on** | The step the jaws clamp the boring ring or plug by. |
| **Offset from bore floor** | How far the stock's end stands out from the bore's floor. The floor is a stop: to hold the stock deeper, bore the jaws deeper. |
| **Bore** | **From the held diameter** ticked: bored to the stock's diameter where the jaws hold it, plus **Clearance** (minus it for an ID grip). Off: a typed **Bore diameter**. |
| **Bore depth** | How far back from the jaws' front they are bored. |
| **Clamping while bored** | The diameter of the ring or plug the jaws clamp on their step while they are bored. |

The setup page then has **Add the boring operation**, which puts a **Bore soft jaws** operation at
the start of the setup. Choose its tool and cutting data like any other: see
[Turning](operations/turning.md).

### Tailstock and steady rest

**Tailstock and supports** on a lathe setup's page:

- **Tailstock:** a centre on the spindle axis, kept clear of like a fixture. It stays in for the
  whole setup: to face and centre drill first, do that in a setup before it and continue that
  setup's stock here. **Centre fitted** is a **Plain cone** (with a **Centre diameter**, 20 mm by
  default) or a centre model from your library. **Centre's point at Z** is where the point sits in
  the part's centre hole, in the setup's WCS. **Quill diameter** (45 mm) and **Quill length**
  (80 mm) size the quill. A quill out further than the machine's goes is said under it, never
  shortened.
- **Steady rest:** jaws around the work at one height, kept clear of like a fixture: passes stop
  in front of it. **At Z** is the middle of its jaws, **Width** (25 mm) their size along Z,
  **Grips** the diameter they close on (**Stock diameter** at 0) and **Outer diameter** (150 mm)
  its body.

Tailstock centres are kept in **Libraries > Turret Blocks and Tailstock Centres**. **New from
STEP...** makes one from a model of a live centre: pick its **Seat in the quill** and its **Tip**
on the model, and say which quill it fits in **Fits a quill taking** (for example "MT 4"). The
built-in examples are read-only, and their sizes are placeholders. **Manage centres...** in the
setup's **Centre fitted** list opens the same library.
