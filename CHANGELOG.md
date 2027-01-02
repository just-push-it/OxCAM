# Changelog

What changed in each release. The start hub shows the section of the version that is running, and
the GitHub release takes its notes from it, so every release needs its section before it is tagged
(README.md, Releasing). Collect changes under "Unreleased" as they land.

## Unreleased

### Toolpath Changes

- **2D pocket cuts out through the open sides of a pocket** (#660). A channel, a step or a pocket at a
  corner is cut straight out to the edge of the stock, so the walls no longer end in rounded corners and
  nothing is left across the opening. The tool comes in there too: down beside the stock at the
  plunge feed, then in at the cutting feed, with no helix. Closed pockets keep the Entry set. Over a
  face beside the floor that was not selected it goes only as far as the selected floor takes, half the
  tool's diameter as a rule
- **2D pocket cuts up to walls with a radius or chamfer at the foot** (#660). Every level used to stop
  where the radius starts, which left a strip along the whole height of the wall. Closed pockets with
  sharp-footed walls cut as before
- **2D pocket leaves no ridge in the middle with a bull nose** (#660). Where two passes end up further
  apart than the flat of the tool, it adds one between them on the floor. Flat end mills cut as before
- **New 2D pockets leave 0.3 mm on the walls and the floor** (#660), since they are for roughing. Saved
  projects keep what they had, including 0 where nothing was entered
- **A 2D contour's leads stay off the rest of the part** (#656). They were checked against the outline
  being cut only, so around an island the lead-in could cut into the pocket's wall. With **Start point** on
  Automatic the cut now starts where the leads fit at the size you set. If they fit nowhere, or you picked
  the start point, they are made smaller, as before. Leads on open contours are made smaller too
- **Picking a floor in a 2D contour cuts the walls that rise from it** (#656), bosses included, and leaves
  its open sides alone. It used to go around the whole floor on one side, through the wall of a step or
  past the bosses. Floor faces that touch count as one floor. The bottom of the part and the top of a boss
  are still cut around the outside, and a floor whose side you reversed is cut as before
- **In control (G41/G42) starts with a Lead line length of 1.1 × the tool's radius** (#656). It started at
  0, where the tool cuts into the wall as the compensation comes on. In control contours saved without a
  Lead line length get the line when you regenerate them, and the vertical leads that need it. A 0 in the
  field is used as set, with a warning that it cuts into the wall
- **Beside a square tab the tool goes down at the plunge feed** (#656). It went down at the cut feed
- **A 2D contour cuts straight walls exactly straight** (#656). They ran up to 0.005 mm off toward the next
  corner, and the vertical lead arcs beside them came out as about 20 short lines. They are now one G2 or G3
- **A 2D contour with Bottom on Selected geometry cuts each wall, edge or floor to its own bottom** (#661),
  and the offset moves them all by the same amount, as in a 2D pocket. It cut everything to the deepest one,
  into the shallower floors. Any other Bottom is still one depth for everything
- **2D contour outlines inside one another are each cut on their own side** (#661). A bore picked with the
  pocket around it was cut as a boss, and a boss picked with the part's outside was skipped
- **Pocket walls with a radius at the foot are cut from inside** (#661). A 2D contour cut a trench round the
  outside of the pocket
- **3D roughing's passes come out smooth** (#653). Along a straight side they run straight, round a boss
  they are round, and each arc or line runs into the next without a corner. The long passes used to wave
  by a tenth of a millimetre or more, growing from pass to pass, and the fine steps went round a boss in
  short straights. The leads are true arcs now too. The tool also runs right up to your Load limit, where
  it often stayed a few degrees under, so there are fewer passes: a plate with two bosses takes 700 s
  instead of 735 s with a 6 mm end mill. Saved projects change once their toolpaths are regenerated;
  their settings stay as saved
- **3D roughing keeps track of the stock it leaves standing in a narrow gap** (#653). The levels below
  were not told of it, so they could plunge into it, or go far over the Load limit beside it. Now they go
  round it, and what one level cannot cut within the limit is cut by the next one up where that can. Some
  gaps and small pockets that were given up on are cleared, and the fine steps go round both of two bosses
  that stand close together, where they often went round only one. Cuts like those take longer than they
  did. A gap hardly wider than the tool can keep a little more stock: there is no way to cut it within the
  limit
- **3D roughing no longer plunges into a closed pocket** (#653). After a plunge into solid stock every cut
  is over the Load limit, so with **Entry** at Plunge it marked the floor and left the pocket, or cut part
  of it at full width at the fine steps. Now it leaves such a pocket alone. Helix and Ramp clear it
- **3D roughing no longer forgets stock that a deeper level left uncut** (#653). On some parts, depending on
  how they lie on the table, a rounding error made it lose a patch the tool could not get into deeper down, a
  web beside a boss for example. It could then move through that patch at depth. Now it keeps off it and
  lifts where it has to

### Fixes

- **A row selected on an operation's Geometry tab stays highlighted on the model** (#665). Its edges or
  faces lit up only while the mouse button was down. They now stay lit while the row is selected, several
  rows included, until you click elsewhere or open another tab or operation

### Added

- **Fine step down in a 2D pocket** (#660), off by default: after the last step down the tool works back
  up a radius or chamfer at the foot of the wall in small steps, each one closer to the wall, so only
  small stairs stay in the radius
- **Order in a 2D pocket: By pocket or By level** (#660). By pocket finishes one pocket before the next.
  By level cuts all of them at one height before going lower. New operations are By pocket, and saved ones
  keep the order they had
- **Smallest helix radius in a 2D pocket** (#660): where the helix does not fit, it shrinks down to this
  instead of leaving the pocket uncut
- **Stay down between levels in a 2D pocket** (#660), off by default: the tool goes on to the next level
  without retracting where the way there is already cut

### Fixed

- **2D pocket warns when one of several pockets is too narrow for the tool** (#660). It said nothing when
  another pocket at the same height did fit

## 0.6.0

### Toolpath Changes

- **Stock to leave on a lathe has two values: Stock to leave (Ø) and Stock to leave (Z)** (#605), in
  Rough, Finish, Groove and Bore soft jaws. The first is on the diameter: 0.6 leaves a 20 mm shaft at
  20.6 mm. The second is along Z, for faces and shoulders. The whole profile moves by the two, as with U
  and W on a G71, so with 1.0 and 0.1 a 45° taper ends up 1.2 mm bigger in diameter. Saved projects and
  operation defaults get the same amounts, with the diameter's doubled (0.3 becomes 0.6 and 0.3), formulas
  included. Diameters and faces cut as before. Tapers, radii and corners cut a little differently, because
  the allowance used to be measured square to the surface; they change when you regenerate them. A script
  that sets `stock_to_leave` on one of these operations has to set `stock_to_leave_x` and
  `stock_to_leave_z`. **Face** keeps its one value, along Z
- **One 2D pocket cuts pockets of different depths** (#510). Pick all their floors and each pocket
  is cut to its own floor, one after another. It refused floors at different heights, so every
  depth needed an operation of its own. A stepped pocket is cleared over its whole opening down to
  the first step, and the deeper part goes on from there. Bottom at **Selected geometry** with an
  offset moves every floor by it, and any other Bottom is one height for all of them. 2D pockets on
  floors at one height cut as before
- **A 2D pocket warns when a pocket is left uncut because the entry does not fit in it** (#510): wide
  enough for the tool, but too small for the helix or ramp. The warning gives the floor's Z. It used to
  be skipped silently. The toolpath does not change
- **3D parallel finishing no longer runs down vertical walls or cuts into them** (#542). It went
  up to 0.13 mm into a vertical wall on the way down. A pass now stops where only the side of the tool
  would touch, and starts again on the other side. Walls with draft are still cut, straight down and
  up. With Rest machining the passes no longer break off on a wall and ramp back in: a pass that
  took 7 h 41 min takes 27 min. Vertical walls keep the material roughing left on them, for a contour or a
  steep and shallow operation. Conical tools cut as before. Opening a project from an earlier version
  names its parallel operations; they change when you regenerate them
- **Drilling's Cycle is the one you see: Automatic is gone** (#541). A new operation drills, at any depth,
  until you choose **Peck** or another cycle. Picking a tool of another type sets the Cycle: Tap for a
  tap, Bore / ream for a reamer or a boring bar, Drill for the rest. Projects saved with Automatic get
  the cycle it was using, now shown in the field. Where it pecked only the deeper holes of an operation,
  all of them are now pecked, and "Check these operations" lists them when you open the project. A script
  that relied on Automatic to peck has to set `cycle` to `peck`
- **A new Drilling operation stops at the hole's bottom** (#539): the drill's point ends there, in blind
  and through holes. It used to go to the full diameter, and 1 mm further in a through hole. A new Bore
  stops at the bottom too, where it went 0.5 mm past. Set **Breakthrough**, and **Depth** to Full
  diameter, to go further. Projects saved by earlier versions keep their depths, with the old values now
  shown in those fields. A script that adds one of these operations and sets neither gets the new depths
- **The end of a slot that does not go through counts as a blind hole** (#539): Breakthrough no longer
  goes into the slot's floor. This changes saved projects too, once their toolpaths are regenerated
- **Hole operations go up to the Retract height between holes** (#530): Drilling, Tapping, Bore,
  Thread milling and both kinds of back boring. Between holes at the same height the tool used to stay
  2 mm above the holes, so holes in two pocket floors were joined by rapids through the rib between
  them. Between holes at different heights it went up to the Clearance height; it now goes to Retract
  there too. Saved projects do the same once their toolpaths are regenerated; their heights and depths
  stay as saved
- **Hole operations have a Top height, and Include hole segments** (#530), on the Heights tab. The
  Feed (R plane) is measured from the Top height, which is each hole's top (Bore: the highest hole's,
  as before). With Include hole segments on, a hole's top is the top of the highest radius on the same
  axis above it, so a drill no longer rapids down into a counterbore that is not cut yet. Heights saved
  by earlier versions keep their values
- **Lathe roughing with Past back end above 0 no longer cuts through the part** (#531). It makes the
  passes it makes at 0, longer by the amount you set. Outside roughing carried on down to centre
  through a part with a bore, and inside roughing took passes down the outside of the part. Projects
  with Past back end at 0 cut as before
- **2D contours with G41/G42 turn the compensation off on the way out, and have the vertical lead
  arcs** (#538): Wear, Inverse wear and In control, with a Lead line length. G40 is now on the straight
  lead-out line, in saved projects too. It used to go with the retract, and the control takes a G40 there
  in its own way: a Haas shifts the tool sideways with the next X or Y move, a Fanuc can do it during the
  retract. A MASSO post you customized yourself has to take `compensation_off` before the lead-out line
- **New 2D contours with G41/G42 come down and go up on the same vertical arcs as In computer** (#538),
  half the tool's diameter by default. Saved contours keep none: their Vertical lead-in and lead-out
  radius show 0
- **With In control, a 2D contour's G40 stays on the retract** (#538) where taking the offset off along
  the lead-out line would cut an island or another wall, with a warning. The MASSO post refuses such a
  contour: it used to put G40 on that line all the same
- **With In control, a 2D contour's Lead radius shows the radius that is used** (#538): 0.55 × the tool's
  diameter by default. It always was at least that, whatever the field said. Any radius larger than the
  tool's is now used as set, and one that is not is refused. Saved projects open with the radius they
  were cut with, except where it is a formula: that stays as written
- **With Lead radius 0, 2D contours in Wear and Inverse wear keep the Lead line length you set** (#538),
  saved projects too, once their toolpaths are regenerated. It was left out
- **Rest machining after an In control 2D contour can change a little** (#538): the simulated tool now
  moves back by its radius along the lead-out line, as on the machine, so the stock left there differs
- **A 2D contour warns when it makes a lead smaller** (#538) than you set, because it would gouge the
  part. It used to do so silently. The toolpath does not change
- **Vertical leads along X or Y are one G2 or G3** (#547), where a wall a hair off square had them written
  as about 28 short lines. The arc itself moves less than 0.001 mm. Operations on walls at an angle
  keep the short lines. Saved projects change once their toolpaths are regenerated
- **With In control, a 2D contour's way in and out no longer cut an island or the other side of a slot**
  (#545). The Lead line length is halved until the whole tool is clear, but not below 1.1 × its radius,
  and a warning gives the new length. Where even that would cut the part, the operation is refused:
  choose another start point or a smaller tool. Contours that were clear do not change
- **With In computer, a large vertical lead no longer cuts a thin island under it** (#545). It is made
  smaller until it is clear, or left out, with the usual warning
- **A vise in a second setup closes on what the first setup left** (#615). It closed on the block the
  first setup started with, so its jaws were off the part by whatever had been machined away, and
  collision checks and Avoid / trim used them there. Parallels now sit under the part too. With
  **Jaw position** at **Manual** the opening stays as typed, with the first jaw against the part. The
  3D view shows the stock of such a setup as the first setup left it, not as the first block. In
  saved projects with such a setup the vise moves, and toolpaths that keep clear of it change once
  they are regenerated. A WCS origin measured on that vise, or on a lathe's chuck holding what an
  earlier setup left, now also follows when a formula or a pattern changes the earlier setup's cuts

### Turning

- **Turning operations have a Heights tab** (#449). Set the diameter the tool rapids to
  (**Clearance**) and where it starts feeding (**Feed**), measured from the stock, the part, the stock
  earlier operations left, or as a value. **Outer limit** and **Inner limit** set the largest and
  smallest diameter an operation cuts, for example rough only down to the stock's OD less 0.25.
  **Clearance** moved here from the Settings tab and now reads on the diameter, and **Z range** became
  the **Z front** and **Z back** rows. Your projects open with the values they had. A **Z back** past
  the part's end opens at the end, where the passes stopped
- **Choose whole or remaining stock** (#449) with **Stock** on a turning operation's Settings tab.
  **Grooving starts from the whole stock again**, so on a part that is already turned it feeds in from
  the bar's diameter. Set **Stock** to **Remaining stock** to start each plunge just off the turned
  diameter, as 0.5 did
- **Turning Finish has a Spring pass** (#607). It runs the whole finish a second time at the same points,
  feed and speed, for what deflection left. It is off by default, and finishes without it cut as before
- **A warning where the tool rapids through stock that is left** (#449). Roughing, finishing, inside
  grooves and threads say so when a bar still sticks out in front of the part where they come in, or a
  bore is narrower than the **Clearance**. The moves are the same as before
- **Fixed: roughing a blind bore could rapid through the cone at its bottom** (#642). After the last pass
  (**Profile pass**) the bar went out to the **Clearance** at full depth. Where it ends closer to the
  centre than that, it now backs straight out along Z first
- **Fixed: a boring bar rapided through the bar left behind the part** (#629). After the last pass of a
  bore's finish, or of roughing with **Profile pass**, it now feeds toward the centre at the lead feed,
  clear of the drilled hole's edge, and rapids out from there
- **Fixed: a finish rapided across the bottom of a blind bore** (#633) with 0.05 mm or less left there. It
  now feeds along a flat bottom to the centre, also when nothing is left on it, and down a chamfer or taper
  at the bottom that is already to size
- **Fixed: roughing with passes across Z could rapid through the part** (#449). After its last pass the
  tool went straight to the start of the profile pass, through any shoulder between them. It now goes
  back in front of the part first
- **Fixed: roughing's last pass on a lathe often stopped right after it started** (#622), depending on the
  diameter. The profile pass then took a full depth of cut along the whole length, or, with **Profile pass**
  off, the layer stayed on the part. It now runs its full length, outside, in bores and across Z
- **Fixed: a turning finish dived into the bar behind the part with Past back end above 0** (#621). It
  followed the part's back face down as steeply as the insert allows. It now goes straight on at the back
  end's diameter, and so does roughing's profile pass, outside, in bores and with a **Z back** behind the
  part. Behind a chamfer or a round it first goes on down until the nose is clear of the rear edge
- **Fixed: a turning finish or rough down to a drill point cut too deep at the centre** (#611). On a 118°
  point with **Stock to leave** 0, a finish went 0.1 to 0.4 mm into the cone. The cut now ends where the
  nose touches both sides of it, with the nose on centre, and leaves a small tip at the very bottom. A
  bore with a flat bottom wide enough for the nose cuts as before
- **Fixed: a hole drilled across into a bore made the bore's passes step in and out** (#626). The finish of a
  20 mm bore with an 8 mm cross hole was 229 lines instead of 23, and up to 0.004 mm small in diameter at
  the hole. A roughing pass could stop at the hole and leave the bore behind it for the next pass. A
  straight bore is now cut as it is without the hole. A tapered bore keeps the small steps
- **Fixed: face grooving cut the point off a ring in the groove's floor** (#623). Each plunge now stops
  at the highest point under the insert, so the ring keeps its full height. More stock stays beside it,
  where the square insert doesn't reach
- **Fixed: a turning finish set to In computer did not go under size by more than the nose radius** (#600).
  With a 0.4 mm nose and a **Stock to leave** of -1 mm it stopped at -0.4 mm, without a warning. It now
  cuts the value you set. The simulation of an In control finish shows it too
- **Fixed: a turning finish with a negative Stock to leave (Z) cut the front edge to the wrong size** (#619).
  The edge came out up to a nose radius too small per side, or In control sometimes too big. The pass
  now runs in at the first diameter from the part's own front, and the **Feed** is measured from there.
  A **Z front** set at the part's front is no longer refused for the stock there
- **Fixed: a turning finish set to In control could cut into the part where the nose does not fit**
  (#585, #606), such as a fillet or a groove tighter than the nose. The program now runs a round a little
  larger than the nose there. With a 0.8 mm nose that leaves up to about 0.12 mm more than **In
  computer** does, which the simulation does not show. In control also uses a negative **Stock to leave**
  now, where it cut to size
- **Fixed: a turning finish set to In control could cut into a shoulder close to Z front** (#577), nearer
  than the nose radius. With **Z front** set, the pass now starts in front of it, by one nose radius where
  the part leaves room, and cuts the strip it used to leave there. Away from the chuck, the same goes for
  **Z back**
- **Fixed: a turning finish set to In control could cut into the part at its end** (#586). It happened
  when the lead-out to the **Feed** diameter is shorter than the nose radius, or the last move is, as
  with an **Outer limit** just above a diameter. `G40` is now on the lead-out there, which still ends
  at the **Feed** you set. Operations after such a finish can change by a few hundredths of a millimeter
- **Fixed: a turning finish set to In control cut into a taper or chamfer behind a tiny straight bit** (#625).
  With 0.005 to 0.02 mm of straight diameter at the front edge, the nose was pushed into the taper behind
  it: 0.02 mm per side at 20° with a 0.4 mm nose, more with steeper ones and bigger noses. The pass now
  starts with the nose against the edge and the taper at once. Tapers and chamfers that start at the
  edge cut as before
- **Fixed: a finish In control could cut into a part with a pointed end** (#636), or run on past **Past
  back end**. It depended on the exact sizes and could happen toward or away from the chuck
- **Fixed: the simulation did not show the ramp a turning finish set to In control leaves at the back end**
  (#576), with **Past back end** under the nose radius and no **Z back**. The finish itself does not change
  for this. Later operations now find the ramp in the remaining stock, so some of them cut differently

### Stock

- **Stock sized from a part drawn at an angle fits the part** (#554). With **Stock axes** picked along
  the part, a part 90 × 26 mm lying at 32 degrees to its origin was measured as 100 × 93 mm, and its
  stock came out that much too big. The part itself is now measured along the stock's axes. Fixed-size stock
  placed on the part, a WCS origin on the part's or the stock's box, the `#part_size_x`, `#part_min_x`
  and `#part_max_x` variables (and Y and Z), and **Offset from** on a model's page are right as well
- **A project keeps its stock until you change it** (#554). The size and place of each setup's stock are saved
  in the project. They are worked out again, with a WCS origin on the stock's or the part's box, when you
  change a stock setting, the stock axes or the part's placement. Projects from earlier versions open with the
  stock they had, and get the right size when you change one of those
- **A setup you add keeps the stock axes of the setup its stock comes from** (#567), picks included. It
  went back to **Part axes**, so a block turned in the first setup sat at an angle in the second
  setup's vise. The WCS follows, with its origin on the same stock's top front left corner. Setups you
  already have stay as they are

### Installing

- **OxCAM for macOS is an app in a disk image** (#590): open the `.dmg`, drag OxCAM to Applications and
  start it like any other app. It is signed and Apple has checked it, so macOS no longer blocks it.
  Double-clicking a `.ocam` or `.ocamtools` file opens it in OxCAM. The `.tar.gz` stays, with its
  programs signed too. Opening a project or importing a STEP file no longer crashes OxCAM on a Mac
- **OxCAM for Windows has an installer** (#384). It puts OxCAM in Program Files and the Start menu,
  and a double-click on a project (`.ocam`) or a tool library (`.ocamtools`) opens it in OxCAM.
  Run a newer version's installer to update. Updating and uninstalling leave your projects, settings
  and libraries as they are. The installer is not signed yet, so Windows warns about an unknown
  publisher. The ZIP stays available
- **Every release has a `SHA256SUMS` file** (#384) with the hash of each download, to check a file
  against
- **On Windows your settings and libraries are now in `C:\Users\<your name>\OxCAM`** (#588), where you
  can find and back them up. The first start copies them from the registry and `%APPDATA%\OxCAM`. The
  old ones stay as they are, and an older OxCAM keeps using them. If you had a folder called
  `OxCAM` there already, OxCAM leaves it alone and uses `C:\Users\<your name>\OxCAM files\OxCAM`

### Simulation

- **A 2D contour with compensation In control (G41/G42) simulates as the machine cuts it** (#528).
  It always showed a gouge as deep as the tool's radius, even with a correct program. The
  simulation now offsets the path by the radius of the tool as you entered it, from G41/G42 to G40,
  so a lead-in that would gouge on the machine still shows as a gouge. The toolpath and the G-code
  are the same. Rest machining after such a contour, and a later setup's stock, start from the
  correct stock, so their toolpaths can change
- **Fixed: on a lathe part, the deepest gouge could show far too small** (#652). Where a cut took the corner
  off a shoulder, **Gouges** said 0.020 mm for a cut 0.28 mm deep. **Stock left** had the same fault: a groove
  still full of stock showed as 0.020 mm thick. Both are now measured everywhere in the cut or the stock left,
  not only at its corners. The volumes and the marks were right, and toolpaths are the same

### 2D contour

- **Compensation has two more choices: Wear and Inverse wear** (#529). Both post the same tool centre
  path as In computer with G41/G42 on it, so D on the control holds only the tool's wear and you can
  bring a wall to size at the machine. Inverse wear swaps G41 and G42, for shops that enter wear with the
  opposite sign. Like In control, they need a Lead line length. In computer is still the default and
  existing projects keep their setting. Posting warns when one tool number is used with two choices that
  need different offsets at the control

### Operations

- **A pencil button beside an operation's Tool list edits the tool** (#552). It opens the Tool Library
  window on **This project** with that tool and the operation's cutting preset selected. Your changes
  go into the project's copy of the tool, and the library it came from stays as it is

### 3D view

- **Fixed: the 3D view could stay stretched after a resize** (#584). Maximizing or resizing the window
  while the view was turning to a standard view left the part squashed or widened until the next resize.
  The view is also drawn once more just after a resize, in case Windows kept showing the old picture
- **An eye on each model in the project tree hides it in the 3D view** (#570). Click it again to show
  the model. A hidden model can't be picked in the view, so you can reach what is behind it.
  Toolpaths, simulation and collision checks still use it. A model used as the setup's stock stays
  drawn as the stock, which **View > Show Stock** hides. For a key that does the same to the
  selected model, set **Show or Hide Model** in the preferences

### Workholding

- **Parallels in a vise** (#557). In the Workholding Library, give a vise its **Bed**, a **Parallel
  increment**, the thicknesses you have and their length. Its setups then choose the parallels'
  height and thickness, or **None** for stock on the bed, and the grip depth follows. The two
  parallels are drawn under the stock, one against each jaw, and collision checks include them, so
  a drill that would go through the stock into one is caught. The increment is 0 by default, which
  leaves a vise as it was. A setup already using the vise keeps its grip depth until you choose
  parallels in it. Scripts set `parallel_height` and `parallel_thickness` with `setup.workholding`,
  and the setup sheet shows both next to the grip depth. Projects and workholdings saved by this
  version do not open in earlier ones
- **Soft jaws for a vise, cut to your part** (#558). In the Workholding Library, tick **Soft jaws** on a
  vise whose jaws are the uncut blanks: models of their own, or solids in the vise's bodies. A setup that
  uses it has **Generate soft jaws**, which cuts the part's shape into both jaws at that setup's grip
  depth. You get the finished jaws, the blanks, and a setup before this one to machine them in, with no
  operations. The part's setup shows the finished jaws, and collision checks include them. OxCAM checks
  the depth of every floor after generating and refuses a jaw that is wrong. If the part or a setting
  changes, the jaws stay as they were cut and OxCAM warns that they are out of date until you generate
  them again. Walls are upright, and stock left on the part where the jaws grip is not checked. Projects
  and workholdings saved by this version do not open in earlier ones
- **Settings for soft jaws** (#558, #578). **Gap** is the space between the jaws while they are cut.
  **Clearance** and **Corner relief** are 0 until you set them, and a vise in the library can hold the
  values its new soft jaws start with. Pick **Stops** on the part, normally one end, to set it along the
  vise: the fixed jaw's wall is exactly the part's size there, and the clearance stays everywhere else.
  **Moving jaw** at **Flat** has one straight wall across
- **The soft jaws' reliefs are listed in the workholding window** (#578). Each corner can have its own
  size, be cut into one of its walls only so that a stop beside it stays whole, or be removed. The list
  also shows where the jaws are cleared behind an overhang, and **Keep solid** leaves the jaw whole
  there. Clicking a row lights the spot up on the part, clicking the spot selects its row, and a double
  click turns the view to it
- **You can add your own reliefs to the soft jaws** (#578). **Corner** and a click on an upright edge of
  the part relieves the jaws there: a point of the jaw is cut off straight, an inside corner gets a round
  relief. **Wall** and a click on a face cuts that wall deeper, all of it or **From** one distance **To**
  another
- **For scripts**: soft jaws are generated with `setup.generate_soft_jaws`. `setup.workholding` takes
  `soft_jaws`, `stops`, `moving_jaw`, `keep_solid`, `reliefs` and `walls` (#558, #578)
- **The setup's workholding window opens at the size and place you left it** (#593), and **Workholding**,
  **Stock** and **Part** next to **Fit** show or hide them in its view (#593, #616). With **Part**
  hidden, the finished soft jaws are drawn lighter than the vise, with dark outlines and darker pocket
  floors
- **Fixed: an error while importing machine or workholding parts, or while exporting setup sheets, could
  not be closed right away** (#593). The progress window could stay open on top of the message, and had
  to be cancelled before OK worked
- **The Workholding Library and its wizard show lengths in your default units** (#571), the ones in
  Preferences: their fields, tables and texts were always in mm. A value can be typed with either unit,
  now in the tables too. The sizes themselves and the library's files don't change
- **Mounting face** is the new name of **Stands on** in the Workholding Library, and the wizard's step is
  **Click the mounting face** (#571)
- Labels, tooltips and messages say where things are and how far they stick out in plainer words
- **A vise's moving jaw closes straight** (#569). It travels square to the fixed jaw's face, and the
  stock sits flat against both jaws. Where the two picked faces were not opposite each other, the jaw
  slid sideways as it closed and the stock was held at an angle to it. Saved projects
  with such a vise are straightened when opened, and the operations of its setups need regenerating,
  because the vise now sits in a different place around the stock. Its range of openings stays. A
  direction you typed in the Workholding Library stays. Vises with opposite jaw faces are as they were
- **The Workholding Library lists jaw sets under the chuck they fit** (#556), not among the vises and
  chucks. A set that fits two chucks is under both, and sets that fit none are at the end

### Importing

- **STEP files that aren't damaged are no longer refused as damaged** (#555), as part, workholding or
  machine. Since 0.5.2 a colour, layer or other display entry OxCAM cannot read stopped the import,
  and so did the degree unit in some files from Creo. These files now import, with the colours
  that can be read. A file with damaged geometry or assembly structure is still refused

### Setup sheets

- **The setup sheet is easier to read at the machine and has less on it** (#455). Each setup starts
  on its own page with the program number, machine, stock, workholding and work zero, two pictures,
  the tools and the operations. The cover, speeds, feeds, depths, times and post are gone from it. The
  work zero reads as on the setup page ("G54, Stock: X left, Y front, Z top"), tools are listed by
  number, and the pictures have a white background. For the old layout, or to print other
  values, use a generator of your own: it still receives all the data
- **Every page of a setup sheet's PDF has the project, part and setup name at its top** (#455), also
  when a setup runs onto more pages. In your own generators, put what should repeat in a `<header>`
- **A page break in a setup sheet's PDF no longer splits a table row** (#455), in your own
  generators' sheets too
- **For generators**: `wcs.from` says what the work zero is set from, and `picture()` takes
  `style: "print"` for a white background (#455)

### Inspections

- **Default tolerances for inspection measurements** (#436). Set them for diameters, radii,
  distances and angles in the new **Edit > Preferences > Inspection Tolerances** tab, as ± or
  +/−. A new measurement starts with the default for its type, and so does one you change to
  another type right after adding it. The defaults are ±0 until you set them, and measurements you
  already have stay as they are

### Help menu

- **Help > Report a Bug** (#384) opens a new GitHub issue in your browser with OxCAM's version, your
  system and the current setup's machine and post filled in. You see each line first and can leave
  it out, or copy the report instead. Nothing is posted until you submit the issue on GitHub, and
  your project and file names are never in it
- **Help > Documentation** (#384) opens the documentation for the version you have

### Posts

- **The Haas-style mill post no longer crawls between the passes of 4- and 5-axis toolpaths**
  (#534). A return over the part was written as over a hundred short moves of one second each: a
  wrapped groove in six passes took 12 minutes, 10 of them in the air. Each straight return is now
  one move at a feed you set, and the same groove takes 98 seconds. The tool follows the same path.
  The post's option **Positioning feed of simultaneous toolpaths (mm/min)**, 12700 (500 in/min) by
  default, takes the place of the time for each move. A time you had saved is not used. Returns are
  no faster than the machine: the field goes up to its max feed, and the posting window says when
  an axis's max rate slows them
- **A warning when a program probes but never switches the probe on** (#613). None of the posts that
  come with OxCAM write a code for it, because it depends on the machine and the probe. The **Posted
  program** window now says so. The G-code does not change. To add your code, write it in `probeOn` in
  your own copy of the post

### Documentation

- **The [documentation](https://just-push-it.github.io/OxCAM/) has a copy for each release** (#384),
  from 0.5.0 on, and a switch between the versions at the top of every page. `latest` is the newest
  release and `dev` what is being worked on. Links to the old addresses lead to `latest`

### UX Improvements

- **Tool types are listed alphabetically** (#426) in the Tool Library: the type filter, the **New
  Tool** menu and the tool's **Type** field
- **Fixed: a sketch or a placement on the machine you had not finished was lost without asking** (#601)
  when you started or opened another project, closed the window or installed an update. OxCAM now asks
  about unsaved changes: **Save** finishes it and saves it with the project, and **Cancel** leaves it open

## 0.5.3

### Fixes

- **Parts are solid again on Linux** (#517). In the Linux downloads of 0.5.0 to 0.5.2 a part, its
  stock and its workholding were see-through lines until the project was simulated, in the 3D view
  and in `oxcam-cli render`. The macOS download gets the same fix

## 0.5.2

### Toolpath Changes

- **3D flat area finishing refuses a tool without a flat bottom** (#464). With a ball end mill
  it gave an empty toolpath and a warning, so the operation looked generated and posted nothing.
  It now refuses, as pencil finishing does with a wrong tool, and the message asks for a flat or
  bull-nose end mill
- **Bore no longer rapids into a step of a stepped hole it has not cut yet** (#473). Bore has
  a **Top** height (Heights tab), by default the highest of its selected holes, and a new Bore's
  **Feed (R plane)** is 2 mm above it: with a counterbore and the hole under it selected, it
  rapids to 2 mm above the counterbore and feeds down from there. When that is above the
  **Retract** height, it feeds from the Retract height instead, with a warning, as before: still
  above the stock, so no rapid into an uncut step. A Top height you set is used as set. Bores
  in existing projects keep their heights as saved and cut as before: set their **Feed (R
  plane)** to **Top height** to get the new behaviour
- **3D flat (Flat areas) takes seconds where it took minutes on a ragged floor** (#491). On the
  performance suite's pocket test it took over two minutes; it now takes about 20 s. The
  loops were each moved in from the flat's ragged outline. Now the first loop in from the wall
  is smoothed once and the others are moved in from it. 2D pocket and the rotary flats plan
  their loops the same way. On the pocket test the passes stay within 0.05 mm of 0.5.0's, in
  fewer, longer moves; where a loop starts, and the link into it, can move along it (1.3 mm
  there)
- **2D contour takes the wall you pick** (#478). Pick vertical wall faces and the contour follows
  their foot, as if you had picked the edges there: pocket walls from inside, outside walls from
  outside. A wall used to be refused. A face that is neither flat nor a wall, such as a fillet, is
  refused with what to pick instead
- **A 2D pocket clears over a hole in its floor** (#475). A hole going down from the pocket floor
  was kept out of as if it were a boss, which left a post round it the full depth of the pocket.
  2D pocket and plunge roughing now cut over it, and still keep out of a boss that stands inside
  such a hole and comes up past the floor
- **A chamfer Width of 0 cuts a chamfer that is already in the model** (#477). Pick the chamfer's
  bottom edge and set Width to 0: the tool's flank follows that edge. It used to be refused
- **A wrapped 4th-axis operation refuses a WCS off the bar's axis** (#479), and says to move it on
  to the axis with **Origin from**. With the WCS on a corner of the stock box, a groove went
  round that corner's X axis instead of the bar's and cut past the far side of the bar

### Fixes

- **A tapped hole is no longer a gouge in the simulation** (#476). A tap, or a drill in a tapping
  cycle, cuts its thread wider than the modelled hole, and the simulation now allows for it, as it
  does for a thread mill
- **Verify takes 4th-axis moves that only turn the part** (#480). On short A moves it failed with
  a wrong feed, such as "feed 1.9 mm/min, program has 6.0". It now compares the time each move
  takes
- **No G18 or G19 inside G112 on a Haas lathe** (#481). A live contour's vertical lead-ins were
  written as arcs in those planes, which the control refuses. They are now short lines
- **A lathe drill takes the hole on the spindle's axis as its pick** (#482). It was refused as if
  the drill were a live tool
- **The post settings dialog fits on the screen** (#492). With many options, as the Fanuc lathe
  post has, the Post button was below the bottom of a 1000 pixel tall screen. The options now
  scroll
- **An inside thread warns when the side of its insert runs into the shoulder as it leaves the
  thread** (#493), with how far and at which Z
- **A machine with a sub-spindle can be saved** (#461). A copy of the built-in sub-spindle lathe,
  or any machine with a Z2, C2, T or W axis, kept Save to library greyed with "Axis names are X,
  Y, Z, A, B or C." The Machine Library now takes every axis name its Axes table offers. A C2
  or T axis's limits are in degrees in the Axes table, as A, B and C's are: in inches they were
  converted as lengths
- **3D roughing with Pass along walls off no longer takes minutes to generate** (#489). On a
  pocket with two posts it took about 2 minutes, twelve times as long as with the pass on, though
  it cuts less. It now takes about 15 s, and the toolpath is the same. The time went into the
  thin film each level leaves on the walls without the pass: the levels under it keep clear of
  it, and its outline was crowded with points a few thousandths of a millimetre apart
- **The Linux download runs on Ubuntu 22.04 and Debian 12, and there is an AppImage** (#468,
  #469). It stopped at start with "GLIBC_2.38 not found" on anything older than Ubuntu 24.04 or
  Debian 13, and needed a long list of X11 packages installed first. It is now built on Ubuntu
  22.04 and runs with glibc 2.35 or newer; the archive brings the X11 libraries a system may
  lack in its `lib/` folder. The new `.AppImage` is OxCAM in one file
- **Live tools on a lathe are refused when the setup's WCS is off the bar's axis** (#494), with
  the message turning gives. The post writes X about the WCS, so a face hole on Ø48 was drilled on
  Ø42 with the WCS 3 mm off. A setup that carries on an earlier setup's stock with its origin
  off the spindle axis is now told that, not that its Z axis is wrong
- **A thread whose insert reaches the part with its flank, not its tip, now warns** (#497): "the
  threading insert's flank runs into the part at Z...". An inside thread stopping 1 mm short of
  the bore floor still cut into it with the insert's width, with no warning
- **Lathe finishing no longer warns "rough it first"** (#498). Roughing still says what its tool
  cannot reach
- **The deepest gouge on a lathe no longer doubles once a live tool has milled the part** (#496).
  The simulated stock lost a thin ring where an inside thread's insert ran past a bore floor,
  so an ID thread's 0.8 mm runout read as 1.65 mm deep
- **A reopened project posts a live tool's move round the part as one C move again** (#495).
  Read back from the saved toolpaths, the link came out as about 60 `G0 C` blocks
- **A reopened project posts the same G-code as before it was saved** (#507). The saved toolpaths
  were rounded, so on a 4th-axis part the inverse-time F of short A moves came out slightly
  different, and now and then a coordinate by 0.001 mm. They are now saved exactly, which makes
  project files somewhat larger. Projects from earlier versions generate their toolpaths again
- **An operation shows each warning once** (#483), not once for every pass that gives it
- **Lathe roughing's "the tool cannot reach the stock" names only the Z range where the stock left
  is thicker than a pass** (#483), not all the stock joined to it
- **`setup.set` and `operation.geometry` refuse what they used to drop** (#483), for the command
  line and AI agents: a WCS origin that Origin from would put straight back, and geometry for an
  operation that uses none. Both answered "ok"
- **A 0 in an operation's own speeds and feeds is named as the operation's** (#484), not blamed
  on the cutting preset
- **A built-in machine or post missing from the install is named with the folder it should be
  in** (#485), instead of being reported as a machine or post that does not exist
- **A damaged post defaults file is reported** (#486). When `<post id>.defaults.json` cannot
  be read, posting says so, naming the file: the post uses its own defaults until you save
  yours again. A value in it that the post refuses (an option it no longer has, or a value out of
  its range) is said too, naming the option, and the post's own value is used for it
- **`--verify` takes a program from a post that writes arcs as straight lines** (#487), where
  the lines end on the arc, keep within the post's tolerance of it and go all the way round it;
  lines off it still fail
- **`oxcam-cli backplot` reads past macro lines** (#488): `#` variables, bracketed expressions
  and IF, WHILE, GOTO, DO and END. The moves around them are drawn, and a warning says how many
  lines were skipped
- **Many damaged STEP files are refused instead of crashing OxCAM** (#506). An edge ending on a plain
  `VERTEX` (with no point) or another kind of entity, a vertex without an x, y, z point, an
  entity that refers back to itself, or a reference OpenCASCADE could not read (a syntax error, an
  unknown entity) made the import crash, of a part or of a machine's parts; it now stops with a
  message naming the entity. Some damaged files can still crash or hang the import (#514)
- **`oxcam-cli backplot` refuses a word that is only a sign** (#502). `X+` with no number gave
  "invalid number ''" (or stopped the program in builds with checks on) and `X-` "invalid number
  '-'"; both now say the word has no value

### UX Improvements

- **A sample lathe tool library** (#483): `sample-lathe-metric.ocamtools`, next to the milling
  one, with 11 tools, among them turning inserts, a parting tool and live tools. Add it with
  **Import** in the Tool Library
- **`operation.geometry` makes open contours** (#483): with `open: true` the edges it sets or adds
  are one open contour, as the Geometry tab's Open mode picks them
- **Cutting Presets warn of a 0 Link feed** (#462). A preset from a 0.4.0 tool library has 0
  there, and now gets the red line the other feeds get. The Link feed has a tooltip, and a
  preset's tooltip on the tool's page lists its link feed
- **Tooltips and messages name what is on screen** (#465). 3D roughing's Direction explains Both,
  and Drilling's Cycle says that with a Dwell a drill does not peck. The Preferences tooltips
  name the Colours tab and the project's page. The thread mill refusal names Tool form, the lathe
  refusals name Tapping, the chamfer refusal lists every pointed tool, and the probing messages
  use the field labels. The Workholding Library, Copy, Paste, fixture, Clearance, holder search
  and Live tool tooltips say all they do, and the AI agents' query tool lists every query
- **Small wording fixes** (#466). Update from library is spelled one way everywhere. A recorded
  part opens in Edit Part

## 0.5.1

A release of the 0.5.0 programs with their downloads fixed.

### Fixes

- **The Windows download starts on a PC without the Visual C++ Redistributable** (#472). The
  0.5.0 zip left out Microsoft's C++ runtime DLLs, so on a PC that had never installed the
  redistributable OxCAM stopped at once with "MSVCP140.dll was not found". The DLLs are now in
  `bin` next to the programs
- **Counted texts read as plain English again** (#471). The 0.5.0 programs were built without
  their translations, so the interface showed the raw texts: the post window said "532 line(s)."
  and the same went for tools, warnings, edges and the other counts. It says "532 lines." again
- **The Linux download is 63 MB instead of 386 MB** (#470). The programs carried their debug
  information, which made them 1.1 GB unpacked. It is left out now; a crash's backtrace still
  names the functions
- **The Linux install steps list every package OxCAM needs** (#468, #469). With only the two
  packages the docs named, `oxcam-gui` stopped with "cannot open shared object file" for
  `libxcb-cursor.so.0` and others. The README, Getting started and Troubleshooting give the whole
  `apt install` line, and say the Linux download needs glibc 2.38 or newer (Ubuntu 24.04, Debian
  13 or newer)
- **The user docs match the 0.5.0 app** (#467)

## 0.5.0

### Toolpath Changes

- **3D flat finishes one area before it moves to the next, and no longer makes passes that cut
  nothing** (#435). On a floor around posts, rest machining plunged dozens of times near the
  end of the operation and cut nothing: the area the tool centre may cover had holes a few
  microns across, left by the clipping along the curved edges, and each one got a pass of its
  own. Those are dropped now. The order changed too: the flat areas are taken one at a time, the
  nearest first, and the loops round a post follow one another out instead of each one
  alternating with a loop along the outer wall. On the performance suite's pocket test the
  rapid travel fell from 7.2 m to 1.6 m, and the tool goes down 17 times instead of 67
- **3D rest roughing no longer runs the walls again after a bull nose** (#427). A rough with a
  corner-radius tool leaves a small fillet of stock on the floor at the foot of every wall and
  post. A rest roughing operation with a tool whose corner is as large took that fillet as rest
  in places and ran a pass round the posts and along the walls, which cut nothing, since its own
  corner leaves the same fillet. Rest material near each level is now judged by the tool's width
  at each height above its tip, so such a tool cuts only what it can take: the narrow gaps and
  corners the larger tool could not reach. A flat end mill after a bull nose still takes the
  fillet, which is real stock thicker than the operation's Thinnest rest
- **A part that is not round turns to its whole silhouette** (#386). The turned profile of a
  part with flats, lugs or a hex was the union of 9 sections through the spindle axis, so
  anything standing out between them was turned away. It is now what the part sweeps as it turns
- **A live tool goes from hole to hole round the part** (#388). On a lathe that turns the part by
  C, the toolpath between face holes was drawn as a straight line across the part, and the
  simulation reported it as a collision. It now goes round as C turns the part, the short way
  as the control does: from C350 to C10 it turns 20 degrees across C 0 (#432). The G-code is the
  same
- **A thread longer than its room warns** (#390). A turned thread that runs past the diameter
  it is cut on, into a shoulder or the bottom of a bore, warns with the Z where it does, and the
  simulation counts what it cuts there as a gouge
- **Turning leaves the stock along a clear path** (#385). Finish turning ended each profile with
  a rapid straight out, which could go through material. Inside a bore it went out through the
  wall of a smaller hole behind it. Outside, past the part's back end, it went through the bar
  left for parting off. A finished bore is now left along Z first. Outside, the tool feeds up the
  face of the stock behind it until it is clear, then rapids. Roughing's profile pass ends the
  same way. A finish pass over the whole profile, down a hole drilled past the bore, stops where
  the bore's stock ends; with a Z range it runs to the range's Z back. The simulation now gives a
  lathe rapid collision a depth: how deep the insert ran into material
- **Roughing says what it cannot reach, and finishing says when it would rough** (#393).
  Roughing warns, with the Z range and the thickness, where its tool cannot reach stock thicker
  than its depth of cut, for example behind a collar. Finishing and grooving now work on the
  stock the earlier operations left. Finishing warns where its pass would cut stock more than
  1 mm thick
- **Grooving starts each plunge at the stock** (#394). A plunge used to start at the bar's
  diameter and feed through the air down to the turned part. It now starts just clear of the
  stock the earlier operations left
- **Avoid / trim refuses an operation it leaves nothing to cut** (#402, #403). A drill or tap
  operation whose every hole was deeper than the tool reaches (its shank or holder would touch
  the part) came out as rapids only, reported ok. Holes out of reach are still left out without a
  word while others are drilled, but an operation left with nothing to cut, of any kind, is now
  refused, saying why ("Avoid / trim left nothing to cut: the shank would touch the part"). A
  contour beside a wall deeper than the tool reaches is no longer entered again on its lead-out
  after the cut was left out: that piled thousands of ramp moves at one spot. Its levels the tool
  reaches are cut as before
- **A pocket on a floor that faces away from the tool is refused** (#404). A 2D pocket or plunge
  rough whose floor looks away from the tool (a 4th-axis Tool orientation of the wrong sign, a
  face looking down) was cut from the other side, through the part. Generation now refuses it
  and names the Tool orientation that faces the floor
- **Wrapped pockets with a stop generate in seconds again** (#411). With a Front or Back limit
  that stops (as at the stock's end) and stock over the part, a wrapped pocket outlined the stop
  and its straight walls with 64 points for every map cell, and its clearing took hours: a
  groove all round a shaft never finished generating. The outlines keep a point or two a cell
  now, within a thousandth of a millimetre of where they were
- **3D roughing tries a start again after nearby cuts** (#381). In adaptive clearing, a place
  to start a cut that found nothing to take was skipped for the rest of the level, even after
  later cuts had cleared the material around it. Such a start is now tried again once a later
  cut has taken material within two tool radii of it, in Climb, Conventional and Both. The
  level can then take that material from there instead of with extra entries and links later.
  The pass along the walls also comes in facing the way it goes on. Before, it could come in
  sideways and turn sharply where it met the wall
- **Lathe: toolpaths keep clear of the machine's own chuck** (#327). A lathe setup with no
  fixtures or workholding of its own holds the part in the machine's chuck. The simulation showed
  that chuck, but generation ignored it, so turning passes could run into it. Generation now keeps
  clear of it as it does of a setup's own chuck, with the chuck where the simulation has it.
  Outside passes stop in front of it by the setup's fixture clearance. A turning move or a hole on
  the spindle's axis that still reaches it is refused, and the message names it. Live-tool milling
  keeps clear of it under its Collision detection setting
- **Avoid / trim keeps clear of a fixture's corners when planning** (#340). When 3D roughing,
  2D pockets, flat area finishing and chamfers were planned around the fixtures, a pass could run
  up to half a grid cell's diagonal (0.35 mm at the usual 0.5 mm grid) into a fixture's corner,
  and the trim then cut that part out. The keep-out now covers corners down to 30 degrees, so
  those passes go round them, and the passes keep up to 0.03 mm more from the fixtures
- **3D finishing leads stay inside the machining boundary** (#373). The leads of parallel,
  waterline, 3D contour, pencil and steep and shallow finishing ignored the boundary and could
  reach past it by the lead's radius, whatever the containment. A lead now shrinks to fit inside
  the boundary, and one that cannot fit is left out with the warning "leads removed where they
  would leave the machining boundary". Parallel passes run from edge to edge of their boundary,
  so inside one they now have no leads. A parallel pass also links to the next one along the
  surface only where the link stays inside the boundary
- **Machining boundary: Use contact point** (#373). A new checkbox under the machining boundary
  holds the boundary where the tool touches the part, not at the tool. On a slope a ball or bull
  nose touches uphill of its centre, so parallel, waterline, 3D contour, pencil and steep and
  shallow finishing now stop where the cut itself reaches the boundary. 3D roughing and flat area
  finishing keep the tool's flat bottom inside. While it is on, Containment does not apply
- **Machining boundaries stack** (#373). Several selected contours, or a sketch with several
  profiles, now nest: each outermost loop is an area to machine, a loop inside it is a hole, and a
  loop inside that hole is an island machined again. Separate contours are separate areas, and
  both are machined. Before, a face's outline inside another loop, or loops on different models,
  were merged into one area. Loops that touch or cross are refused, and the message says where
- **3D roughing: Direction Both** (#337). Beside Climb and Conventional, 3D roughing's
  Direction has Both: the adaptive clearing runs a cut the other way where that saves a lift, so
  the tool lifts less. The pass along the walls still climbs. The 2D and wrapped pockets keep
  only Climb and Conventional, because their passes are closed loops and changing side would
  save no lift there
- **3D roughing: a Link feed** (#331). Moves at depth from one cut to the next that cut nothing
  run at the cutting preset's new **Link feed**, shown with the other feeds in the preset and in
  the operation's speeds and feeds. Those that cut keep the feed rate. At 0, 3D roughing refuses
  to generate a toolpath that links at depth and names the Link feed, at its first such link
  (#412). Tool libraries and projects saved before it existed have 0 there until you set it, and
  opening such a project lists each 3D roughing operation with a 0 Link feed under "Check these
  operations". New tools start with their ramp feed as the link feed, and the sample library's
  presets have one. Tool library files are version 7 (ADR-0002). OxCAM 0.4.0 refuses one as made
  by a newer version, and version 6 files open as before.
- **3D roughing generates much faster on parts with posts and holes** (#371). Each level's
  outline of the part carried a point every step of the sampling grid, and every area built from
  it took more, so a pocket with two posts and a hole took minutes. The outlines are now thinned
  to the chord tolerance first: that pocket now generates in seconds. The
  paths move by at most twice the chord tolerance, and never closer to the part
- **3D roughing: a Smallest path radius** (#332). At depth the adaptive clearing's tool centre
  turns no tighter than this, in the clearing, the pass along the walls, the leads and the links.
  A link that cannot keep to it lifts, and sharp inside corners keep their material. It can
  be at most half the tool radius, and generating refuses a larger value. At 0, the default, the
  paths are as before
- **3D roughing: four new settings for the adaptive clearing** (#333, #334, #335, #336). At
  their defaults it cuts as before. **Smallest helix radius** replaces the fixed 30% of the tool
  radius that a helix or ramp into a closed area could shrink to. Turning off **Pass along
  walls** drops the last pass along the walls, for faster bulk roughing before a rest pass.
  **Smallest piece** replaces the fixed 0.3 mm² smallest piece worth entering. **Largest
  engagement** sets the angle the cuts keep to, with the **Load limit** under it (#440). The feeds
  do not change with them
- **Avoid / trim goes smoothly round a round fixture** (#317). 3D roughing, 2D pockets, flat
  area finishing and chamfers planned around the fixtures stepped in and out along a bolt head
  or any curved edge, in steps of the 0.1 to 0.5 mm grid the keep-out was sampled on. The
  keep-out's edge is now located on the fixture itself, so the passes follow a smooth offset of
  it, and they keep about 0.7 mm less extra distance from it (still the fixture clearance and
  more)
- **Turning: a constant rpm is the Spindle speed you set** (#266 follow-up). With **Constant
  surface speed** off, a turning operation's Cutting tab has a **Spindle speed (rpm)** in place
  of the Spindle limit, and the spindle turns at exactly that (G97), the feeds per revolution at
  it. The Cutting speed is shown next to it, as what that rpm gives (#291). Threading is always
  at a constant rpm, so its page has the Spindle speed and neither Constant surface speed nor the
  limit. With Constant surface speed on, the page shows Cutting speed, Constant surface speed
  and Spindle limit. A Spindle speed of 0 is refused when generating, naming it, and one above
  the machine's Spindle max is refused like the limit. Projects of earlier versions open with
  each such operation's Spindle speed set to the speed they turned at (the cutting speed on the
  stock's diameter, at most the limit), said in the "Check these operations" note
- Wrapped contours cut a barrel cam's whole track (#274). A groove's faces or one of its rims is
  followed all the way round at every step down, where it was plunged at two spots: each
  selection is unrolled at the radius it is drawn at and the passes keep their angles down to
  the floor, and a wall is the tool's own radius at its top away (a ball groove is the ball's
  width at its rim, so it is cut on its middle). In Closed contour mode one click on an edge on
  the cylinder takes its whole outline around the rotary axis, short closing edges included,
  listed as one contour and drawn with its side and direction; `loop_of` does the same for
  agents. The "offsets are along the arc" warning, shown on every wrapped contour, is gone, and
  every warning and refusal now says which setting to change
- **Entry gap** (#263): the operations that ramp, helix or plunge into the material level
  by level have it on their Heights tab: 2D pocket, 2D contour, chamfer, 2D trace, bore
  (helical), 3D roughing, 3D flat area finishing, wrapped pocket and wrapped contour. It is how
  far above the material each entry starts (the top, the level above, or the in-process stock's
  top with rest machining), where it always was 1 mm. 1 mm is the default, so existing projects
  cut as before. 0 starts the entry at the material. Unlike the Feed height (one height above
  the top where the tool starts to feed), it applies at every level; where it is the higher of
  the two, the entry starts at it. A value above the retract height is lowered to it with a
  warning, as the feed height is; a bore lowers it to the R plane

### Fixes

- With Shank / neck on, a tool whose flutes are exactly as long as a hole is deep reaches the
  bottom of the hole (#433). The shank was counted from 0.05 mm below the flutes' top, so a
  20 mm tap in a 20 mm hole was refused with "Avoid / trim left nothing to cut".
- Lathe posts write no `Y0.` on a lathe without a Y axis (#387). The Fanuc, Haas, Centroid and
  MASSO lathe posts wrote a Y word for a rounding error in Y. A real Y move on a machine without
  a Y axis now stops the post with an error naming the machine.
- A threading pass's retract out of its groove is no longer listed as a rapid collision (#389).
- A lathe's bar behind the part is no longer counted as stock left on it, and a thread on a
  milled lathe part no longer shows as a gouge along the whole bar (#391).
- After a live tool mills a lathe part, the simulation's deepest gouge and thickest stock left
  are how far they reach into or out of the part (#431). They were the lengths along the bar of
  what differs from the part, so a flat left unmilled read as 60 mm of stock instead of 3 mm.
- A new setup on a lathe puts its WCS origin on the spindle axis, at the part's front (#392).
  A WCS off the axis is refused with what to change.
- Turning inserts have formula variables (#395): `#tool_corner_radius` is the nose radius,
  `#tool_pitch` a threading insert's pitch, and `#tool_width` a grooving or parting insert's
  width.
- **3D roughing no longer cuts into a post** (#370). On some parts a level's allowed tool
  positions included the keep-out around a post, so the roughing helixed into the post and cut
  most of it away, at any Largest engagement. The polygon library had nested that level's
  outlines wrongly. OxCAM now checks the nesting against each outline's direction and rebuilds it
  when they disagree
- Help texts that no longer matched the app (#329). Avoid / trim collisions add no warning.
  Groove cuts in side-by-side plunges, with no pass along the walls and floor. A thread's
  Run-up of 0 is 3 leads. Facing goes down to its Bottom height, the top of the part by default,
  and takes no faces. Pinned toolbar buttons sit to the right of the Toolpath Display section,
  as Preferences > Toolbar now says. The Fusion tool import's unit note quotes the values it
  accepts. British spellings: the **Colours** tab, **Restore Built-in Colours** and **Centre
  drill**.
- A pocket's rounded corners are no longer holes (#406). Hole recognition took the corner fillets
  of a pocket for through holes of twice their radius: "Select all holes of the same size" picked
  them with real holes of that size, and a drill on one went into the pocket's floor. A hole's
  walls must now go at least half way round, so corners (and a part's rounded outside edges, as
  bosses) are left out of the hole list; half holes, such as one at a part's edge, are still
  holes. A corner picked in a drilling, tapping, boring or thread milling operation is still
  machined, at its axis, as a blind hole whose bottom is the pocket's floor, to the operation's
  Depth like any blind hole (Full diameter takes the drill's point below the floor)
- A rotary axis can be continuous, and a limited one is checked (#328). The machine library's
  axes have a **Continuous** column for A, B and C. The built-in 4-axis A and 5-axis C tables
  are continuous, and machines saved with a rotary axis of ±9999° or wider open with it ticked
  (machine file version 20, NC program version 11). A 4- or 5-axis toolpath that winds a limited
  rotary axis past its limits is refused with the move, the angle it reaches and the limit; it
  used to jump a whole turn back in the middle of a cut. A toolpath that fits when it starts a
  whole turn earlier or later starts there. A lathe's live tool in polar interpolation is checked
  the same way, with C followed along each feed and arc.
- **A dovetail locates the stock from its fixed flank** (#338). A dovetail fixture can now set
  which flank stays put (**Fixed flank**: Flank A, Flank B, or Self-centring as before) and a
  centre: a picked bore, pin or mount circle, or on a 4th axis its mount axis. With a fixed flank
  the stock sits half the tenon's width from that flank. With a centre as well, the tenon width
  defaults to the one that centres the stock, so a one-piece fixture modelled with its clamp
  flank open no longer puts the stock off the A axis. Fixtures set up before keep their placement
  until you set a fixed flank
- **Off-centre stock and pattern copies are reported** (#338). A setup whose stock's middle is off
  its dovetail's centre, or off the rotary axis that turns it on a 4th axis, gives the offset in
  mm. A Rotary circular pattern copy that does not land the part on itself is a warning on the
  operation ("instance 2 lands the part 0.566 mm from the first")
- A project with an operation's cutting speed, plunge, ramp, lead or pull feed set to 0 failed
  to open; it opens now (#368). `operation.set` also accepts 0 for these values. Generation still
  refuses the 0 and names the value, and the refusal for a cutting speed of 0 now says where to
  set it
- Projects are saved as version 4 (#344). OxCAM 0.4.0 and older refuse one as made by a newer
  version, where they reported a schema error about the fields added since. Version 3 projects,
  saved by 0.4.0 or by later builds, open as before
- Formulas by scope (#311): an NC insert is refused, when generating and posting, while its
  setup has a formula that cannot be evaluated, as the setup's other operations are. A setup
  with a placement formula keeps a value that does not settle at its value from before the edit,
  with the WCS origin measured from it. A model added whose name another model had, and that
  formulas still read, gets a numbered name, so those formulas keep failing rather than read
  it. A milling setup's formulas no longer measure the part's diameter
- Posting a setup whose toolpaths are ready no longer generates them all again, nor those of
  later setups or the simulation. The setup's post and its option values, program and operation
  options both, are read only when posting and are no longer part of what decides whether a
  toolpath is up to date. Choosing a post that takes no peck tapping still regenerates the
  operations that peck-tap. Projects saved before generate once when opened (#316).
- Lathe simulation: a thread turned before a live tool mills no longer shows as gouged from that
  operation on, and no longer counts in the final comparison's gouge volume. A real gouge the
  milling makes still shows (#292).
- A lathe chuck's hard jaw set can hold the stock deeper than the step's stop: the field, now
  **Offset from stop face** (soft jaws: **Offset from bore floor**), takes negative values, the
  stock that far in past the stop, into the jaws, the chuck and its bore. How deep it can go is
  the chuck's and the jaws' shape: a bar that fits through the chuck's bore goes through it, a
  bigger one stops on its body, and past that the setup is refused, naming the part in the way
  and showing it in red. Soft jaws still stop the stock on their bore's floor. Existing projects
  keep their stock where it was (#265)
- The Fanuc and Haas lathe posts write G98 for a move with the spindle stopped (a bar pull)
  after raw G-code too. The safe start after raw code selects G99, but the post still took feeds
  to be per minute, so the next such move left out its G98 and its per-minute feed ran as a feed
  per revolution
- A wrapped pocket or contour on a lathe generates anew when an earlier operation of its setup
  changes: it kept the toolpath it had cut from the stock as it was (#305)
- A tap's feed is the spindle speed times the pitch, as written (#396). The Fanuc, Haas and
  Centroid mill posts worked a tap's F out from the rpm before it was rounded, so F over S was
  off the pitch: S319 with F478. on a 1.5 mm tap. They now write F as the program's S times the
  pitch, F478.5.
- After 4th-axis moves in inverse time (G93), `fanuc-generic-mill-4axis` and posts built on its
  Fanuc mill writer go back to G94 before a canned cycle or an arc (#400). Those were written in
  G93 with a feed per minute.
- A `%` in a project or operation name is no longer written into the program's comments (#401).
  A control that reads `%` as the end of the program stopped there.
- `--verify` no longer fails correct programs (#397, #398, #399, #405): a peck cycle after a
  dwell cycle, a MASSO 5-axis trunnion program (its C is written as B or A), an inch program
  (without `--tolerance` it now allows 1.5 units of the program's last decimal), and a toolpath
  with moves close to the tolerance, which put the comparison out of step.
- Workholding Library: switching a fitting between chuck and jaw set no longer leaves an extra
  "Jaw seat" label behind, drawn bold, nor moves the chuck's seat below "Its own top jaws"
  (#416).
- A face mill, slot cutter or dovetail cutter added with a diameter (tool.add, toollib.add, or a
  type changed in the tool library) has that cutting diameter, its neck, shank and body sized
  from it: a face mill came out at five times the diameter given, a slot cutter three times and a
  dovetail cutter twice (#407)
- An operation with no tool is refused with "choose a tool for this operation" when one of its
  speeds and feeds has a formula too: the formula was blamed, as a field the operation does not
  have. The formula waits for a tool and is not listed as a problem (#408)

### UX Improvements

- **Clicking another operation keeps the view; a double-click turns the view to it** (#448).
  Going down a list of operations in the project tree, the 3D view no longer jumps to each one's
  isometric view, so the zoom and pan you set up stay. A double-click on an operation turns the
  view to its tool axis, as a click did before. The preference **Orient the view to the selected
  toolpath** is gone, since the double-click gives that choice each time. Turning the selected
  operation's orientation still turns the view, and so does moving to a setup whose machine
  stands differently
- **3D roughing: the stepover is the Load limit** (#440). Radial depth is no longer on 3D
  roughing's Cutting tab. Its place is the **Load limit** in the Clearing group, under
  **Largest engagement**: the width of a straight cut at that angle, in the project's length
  unit. On a 1/2" tool, 6.35 mm shows 90°, and 140° shows 11.2 mm. A new operation starts with
  its cutting preset's Radial depth there. The width is what the operation keeps: on another tool
  the angle changes and the width stays. A 3D roughing operation that set its own radial depth
  opens with it as its Load limit and cuts as before
- **3D roughing no longer warns about material its passes could not take** (#428). The warning
  ("187.2 mm² of material the passes could not take was left on 2 level(s)") is gone, and the
  operation shows as ready in the project tree. What was left shows in the toolpath and the
  simulation. The toolpath is the same
- **Pick waits for your click** (#437). Clicking **Pick** (a height, a rotary limit, Z ⟂ face or
  X ∥ edge, the start point, the rotary axis, an inspection's feature) now clears what is
  highlighted in the 3D view and waits for you to click a face or edge. It used to take the
  highlighted face at once. The Geometry tab's **Select** works the same way and no longer adds
  what was selected to the list
- **Machining boundary: one Containment field** (#373). **Tool containment** is now
  **Containment**, with **Tool inside**, **Tool centred** and **Tool outside**, and the
  **Machine** field is gone: the tool always stays inside the boundary. A project whose operation
  machined outside its boundary opens with a note naming the operation, which does not generate
  until you choose its Containment. Operations that machined inside cut as before. An operation
  default that machined outside its boundary loses the boundary, so new operations of that type
  start with none, and OxCAM says which types once at startup (#409)
- **Operation settings are easier to read** (#372). Operations with many settings now group them
  under headings on the Settings tab, such as Stock to leave, Levels, Clearing, Entry, Linking
  and Accuracy. Click a heading to fold its group. OxCAM remembers which groups are folded. On
  the Heights tab, each height's offset and **Pick** sit on a line under its reference, so the
  reference's name is no longer cut short. The rotary axis limits and the collision settings
  each get a heading that folds. The Cutting tab lists the depths of cut after the feeds. Lengths
  show 3 decimals in mm and 4 in inches. Long labels are shorter now. For example, **End feed
  over the last** is now **End feed distance**. Spindle speeds show "rpm" in the field instead
  of in the label. Saved values and toolpaths do not change.
- Some settings moved to the **Cutting** tab, next to the speeds and feeds they go with (#372):
  a probe's **Positioning feed** and **Measuring feed**, the part-off's **End feed distance**
  (under the **Part-off end feed**), and back boring's **Shift**, **Shift direction**, **Spindle
  orientation** and **Dwell**. A sub-spindle transfer's **Z2 feed** and **Spindle speed** moved
  to its **Transfer** tab.
- **Setup sheets** (#308). **File > Export Setup Sheet** writes a PDF or HTML sheet for the shop
  floor: the project's part, material and programmer (new fields on the project's page), each
  setup's program, machine, work offset, stock, workholding and pictures, its tools, and its
  operations with the speeds and feeds they run at and their times. A JavaScript generator makes
  the sheet; copy the built-in one in **Libraries > Setup Sheets** to make your own
  ([docs/user/setup-sheets](docs/user/setup-sheets/README.md))
- **Manual inspections** (#307): an **Inspection** item in the project tree holds the plan, a
  numbered list of characteristics on faces and edges picked on the model. Each is a diameter,
  radius, distance, angle or a note, with a nominal read from the model (and editable; a
  distance on one hole's wall is the hole's depth), a ±, +/− or limits tolerance, and a method.
  **Record Part** takes a part's serial, date, inspector and measured values, and shows each
  value pass or fail as you type it. Every recorded part stays in the project. **Export PDF**
  and **Export CSV** write the plan and the results. The characteristic you are editing is drawn
  in the 3D view as a dimension with its nominal on it, and one **Pick** takes its features one
  click after another; Esc stops after any click (#438). Agents use `characteristic.*`,
  `inspected_part.*` and `inspection.get`
- Tool library: the **Holders** tab has a search field (#320). Type part of a holder's name,
  vendor, part number, comment or ISO designation, in any case, and the list shows only the
  holders that match. Delete, Duplicate and Copy to Project act only on the selected holders the
  list shows. A new or imported holder stays shown and selected even when it does not match.
- **Your defaults for a post's options, set in Libraries > Posts** (#315). A built-in post or
  one of My posts shows its program options under its details, each with where its value comes
  from; **Save as My Defaults** keeps them as your defaults for that post, and **Use Post's
  Defaults** drops them. Every setup posted with the post now starts from them, under the
  setup's and the machine's values: from the window, from agents (MCP) and from
  `oxcam-cli project post` and Python's `Document.post`, also for setups never opened in Post
  Process. **Save as my defaults** in Post Process saves the same values. They are kept in the
  post library folder as `<post id>.defaults.json`, so they go with your posts; the ones earlier
  versions kept in the settings move there when OxCAM starts. `oxcam-cli project post
  --post-library <folder>` reads them from another folder (`""`: none); a renamed post takes
  a copy of its defaults along
- **Formulas in the setup's fields, with variables by scope** (#311). A setup's numeric
  fields take a formula too: the stock's sizes, offsets and position, the WCS offsets, the
  fixture clearance, the lathe supports, the turret's overhang and tips, and a pattern's counts,
  spacings, centre and angle. A setup's formulas see the part in the setup's frame
  (`#part_size_x`, `#part_min_z`, `#part_max_y`, and `#part_length`, `#part_diameter` on a
  lathe) and the project's variables; an operation's see its setup's fields as well
  (`#stock_length`, `#wcs_offset_z`). A project variable's value may be a formula of the part,
  each model (`#bracket_size_x`) and the other variables. `#` lists exactly the variables of the
  field's scope. Values are recomputed from the project's variables through the setups to the
  operations when anything they use changes, a model reload included; a formula that cannot be
  evaluated, or variables that use each other, is refused when generating, naming the field.
  Agents and the CLI give `formulas` to `setup.set` and `formula` to `variable.add` and
  `variable.set`
- **Formulas in the rest of the numeric fields** (#345). More fields take a formula: the
  workholding dialog's jaw opening, shift, stop offset, grip depth, soft jaw bore and member
  travel; Place on machine's offsets and rotations; a model's position and rotation; an open
  contour's Extend start and Extend end; and an operation's Tilt, Lean and Spin. A model's
  formulas can use the project variables and the models' variables. Agents and the CLI set them
  with `formulas` in `model.set`
- **Rename in the project tree** (#322). F2 or Rename edits the name of the project, a model, a
  setup, a folder, an operation or a sketch in its line, as a file manager does, instead of in
  a dialog. The editor holds the name alone (not an operation's time or a setup's total), all
  of it selected; Enter or clicking away renames it as one undo step, Esc leaves it as it was.
  A double-click on a folder opens or closes it instead of renaming it.
- **User documentation site** (#310), on GitHub Pages and written in `docs/user`. It covers
  getting started, the main window and its keyboard shortcuts, setups, machines, stock and
  workholding, keep-outs and collisions, the tool library, every operation, simulation, posting,
  formulas and variables, and troubleshooting. The post processor pages moved there from
  `docs/posts`
- **Project variables for formulas** (#302). A project keeps its own variables, a name and a
  value each, that its operations' formulas use like the built-in ones (`#wall * 2`), listed by
  `#` with their values. Press Enter on a formula with a variable the project does not have, and
  it asks for its value: Submit makes it and the field takes the formula's value, as one undo
  step; Cancel leaves the field in its error. The project's page lists them to add, rename,
  change and delete; a value changed recomputes every field that uses it, and a variable
  renamed or deleted leaves its formulas unchanged, in their error. A value is a number in the
  display unit, or a length with its unit (`0.2mm`). Agents and the CLI have `variable.list`,
  `variable.add`, `variable.set` and `variable.remove`
- **Libraries > Posts** (#262): the post processors in one window, grouped as **Built in**,
  **My posts** and **In this project**, with a search and a machine kind filter. A post file
  that does not load is listed with its error; built-in post ids are reserved, so a post of
  yours with one is listed as not loaded, to be renamed. The
  details show a post's manifest, options, file and the library machines that use it as their
  default. **Copy to My Posts** (or **Duplicate**) is how a built-in post is customized: the
  copy gets an id and name of its own, and nothing else in it changes. Posts of My posts can be
  renamed (offering to update the machines that name them), deleted to the trash, imported,
  exported and created from a Fanuc-style mill or lathe template; **Open Folder** shows the
  folder. The **post editor** has line numbers, JavaScript colours, find and replace and Ctrl+S;
  saving checks the post and shows an error with its line. Built-in and project posts open
  read-only, with **Edit a Copy**. **Open in External Editor** uses the editor set in
  Preferences, and changes made outside OxCAM show at once. For the project's posts it says
  whether they differ from My posts, with **Update from Library** (one undo step) and **Save to
  My Posts**. Post manifests may now say what a post is for (`description`) and the control it
  writes for (`control`)
- Posts say how their programs are read back to check them against the toolpaths (#261): the
  manifest's `verify` is a table of the G codes the control takes and what each means
  (`oxcam:fanuc`'s `millVerify` and `latheVerify`, changed with `verifyDialect`), so a post for a
  control with other codes verifies without a change to OxCAM. The Haas, Centroid and MASSO
  posts declare their own codes; `"fanuc-mill"` and `"fanuc-lathe"` still work. `oxcam-cli
  backplot` and Python's `oxcam.backplot` take `--post` / `post=` for the post whose codes to read
  with
- The built-in posts, machines, fittings and G-code snippets are read from the installed data
  folder (`share/oxcam`, next to `bin`) instead of being compiled in (#261): adding a `.js` file
  to its `posts` folder adds a built-in post. A missing folder or file is an error naming the
  path. A post in your library with a built-in post's id is not loaded, and the library says so:
  give your copy its own id
- Built-in posts for **Centroid CNC12** controls: `centroid-cnc12-mill` (3-axis, and a 4th axis A
  with inverse-time feeds) and `centroid-cnc12-lathe` (2-axis, diameter or radius X, C axis
  M51/M50). `.cnc` files, `;` comments, one M code a line, dwells in seconds, G54 P1-P12, the
  control's G73-G89 cycles (the others as moves; peck taps and oriented bores are refused),
  M115/M125 probing moves, and M00/M01 for the stops of G-code inserts, all from Centroid's
  operator manuals (docs/user/posts/centroid-cnc12.md) (#250)
- **Turning: Cutting speed next to the Spindle speed at a constant rpm** (#291). A threading
  operation's Cutting tab, and a turning operation's with **Constant surface speed** off, show the
  **Cutting speed** the **Spindle speed (rpm)** gives, at the thread's major diameter, or the
  stock's for the other operations. The two are
  linked as on the milling pages: typing a cutting speed sets the Spindle speed to the whole rpm
  it comes to, and typing an rpm shows its cutting speed. Only the Spindle speed is saved, and
  G97 S is exactly it
- Built-in posts for the **MASSO G3** controller (#248): `masso-g3-mill` for 3-axis mills and
  routers, a 4th axis and 5-axis trunnions (A and B, machine positions with G93), and
  `masso-g3-lathe` for MASSO's lathe mode (X and Z, G96 with its RPM limit, G95, G32 threads).
  They write only the codes MASSO documents and refuse what it has none for (tapping, live
  tooling); options for optional stops, the end position, repeating the program (M30 L), cutter
  compensation (MASSO's Advanced portfolio) and coolants on auxiliary outputs. See
  docs/user/posts/masso-g3.md
- **Geometry picking ends where you leave it** (#275). On any operation that picks geometry
  (2D contour, pocket, chamfer, wrapped contour, drilling…), leaving the **Geometry** tab ends
  picking as **Done** does: what was picked is kept, an open contour being picked is finished
  (dropped when it has no edges) and the prompt goes; coming back to the tab does not start it
  again. A click outside the 3D view (the project tree, a menu, a dialog…) does the same, and
  clears the view's selection, so no faces or edges stay highlighted there. A click in the
  property panel clears the selection but leaves picking on; clicks in the view change neither.
- **G-code inserts** (DL-0122): a new **G-code** group puts something into the program between
  two operations: an **optional stop** (M01) or **program stop** (M00) with a message for the
  operator, a **dwell**, a **comment**, **raw G-code** written exactly as typed, or a **snippet**
  from your library with its values filled in. Inserts move, copy and turn off like operations,
  show what they write in the tree, and count in the cycle time (a dwell its seconds, a stop
  0 s). After a stop the spindle and coolant are turned on again; after raw code the program also
  goes to the Z reference and states the work offset and tool length again. **Libraries >
  Snippet Library** keeps your G-code templates (new, edit, delete, duplicate, import, export); a
  project keeps a copy of each snippet it uses, and **Update From Library** takes a newer one. A
  post with no handler for an insert refuses to post rather than leave it out. NC program
  version 10 adds the `stop` and `raw` instructions. Agents: `snippet.add`, `snippet.set` and
  `snippet.remove`, and `operation.add` with type `nc_insert` (#247)
- **Turning: the spindle limit is on the Cutting tab** (#266). Every turning operation's
  **Constant surface speed** and **Spindle limit (rpm)** moved from the Settings tab to the
  Cutting tab, under the cutting speed. Saved values, toolpaths and programs are unchanged. A
  Spindle limit above the machine's **Spindle max** (or a sub-spindle setup's highest speed) is
  now refused when generating, naming both values, instead of being posted as set
- On a rotary operation's Heights tab, the **Front** and **Back** rings are labelled like the
  heights: white text on a box in the ring's colour, with the limit's position ("Front 12.500"),
  so they read over the model and the dashed lines (#272)
- The **project tree** shows how far each operation's **in-process stock** has got: a filled
  check when its stock is ready, an outlined check while it waits, and an outlined check with a
  small turning ring while it is computed. The setup's line adds "· stock 5/14" until every
  operation's stock is ready, and an operation's tooltip says "In-process stock: Ready",
  "Computing…" or "Waiting (operation 6 of 14)". After an edit only the operations it changed go
  back. Warnings and errors keep their icons (#251)
- **Orbiting the 3D view** is a turntable (#254): a left drag turns about the point under the
  cursor, marked while you drag, and the view no longer tips over. Across turns about the view's
  up, and up or down tilts, stopping at straight down or straight up. The up is the one the
  standard views use: the setup's WCS Z on a mill, the machine's vertical on a lathe and in the
  simulation, the tool axis after a double-click on an operation turned the view to it. Starting
  over empty space turns about the middle of the view. **Preferences > General > Orbit: Free**
  gives the old trackball

## 0.4.0

### Toolpath Changes

- **Pattern folders** (DL-0121): a folder can machine its operations at every instance of a
  **linear** pattern (one direction or a grid, along WCS X, Y or Z or a picked edge or face) or a
  **circular** one (about the setup's Z through a centre, a picked cylinder or circle, or the 4th
  axis, which indexes A for each instance). Instances can be skipped, the folder orders them
  **by operation** (fewer tool changes) or **by instance**, and pattern folders nest. Each
  operation is generated once and its toolpath moved to the other instances, with the same
  feeds and speeds; every copy is checked against the fixtures, the part and the machine's
  reach, simulated and posted. Rest operations reuse their first toolpath and are refused when
  the copies would overlap. Mills only for now: a lathe setup refuses them. **New Pattern
  Folder** and **Group in Pattern** in the tree's menus, the pattern on the folder's page; the
  view draws the copies fainter, the tree's times and tool changes count them. Agents:
  `folder.add` and the new `folder.set` take `pattern` (#220)
- Drilling's peck cycles have more options (DL-0115): **Peck depth reduction** and **Minimum
  peck depth** (Peck and Chip break), **Cumulative peck depth** (a chip break goes back to the R
  plane once its pecks add up to it) and **Chip break retract** (the 0.5 mm it always used, now
  shown). **Dwell** shows for the cycles that dwell: Automatic, Drill with dwell, Peck and Chip
  break, which now dwell at the bottom in the simulation too. A post writes these in its cycle
  only where it declares it can (the Haas-style post: G83/G73 with I, J, K and P, G73 with Q and
  K); elsewhere the cycle is posted as moves, so the program does what the operation shows. The
  defaults keep every existing cycle as it was. A Fanuc-style program for a peck or chip break
  with a dwell is now moves that dwell, where it was the cycle without its dwell (#185)
- Drilling's Cycle list adds **Peck tap**, **Boring (dwell + feed out)**, **Boring (stop + rapid
  out)** and **Fine boring (stop + shift before retract)**, with its **Shift**, **Shift
  direction** and **Spindle orientation** (DL-0115). The generic Fanuc-style and Haas-style
  posts write G89 and G86; fine boring is posted as moves with M19 at the operation's angle,
  since G76 orients at the control's own. A lathe refuses fine boring (#185)
- **Collision detection per operation** (DL-0114): a milling operation's Heights tab has
  **Collisions**: **Avoid / trim** (the default), **Fail** or **Disabled**. Besides the fixtures and
  workholding, as before, it keeps the tool's holder, and a shank wider than the cutter, a **Holder
  gap** (1 mm by default) from the part, and with **Shank / neck** (on by default) the neck and a
  shank no wider than the cutter off it too (0.05 mm), so that only the flutes touch the part. Under
  Avoid / trim a 3-axis toolpath is trimmed where they would come closer, holes too deep are skipped
  and rapids are lifted; a multi-axis or wrapped toolpath shows the places, and one that touches the
  part is not posted. Fail refuses the toolpath with one line naming the first place, e.g. "Holder
  collides with the part at move 68". Disabled checks nothing (the chuck check of lathe hole cycles
  included) and the toolpath is the strategy's own. The stock is not checked: the simulation does
  that. Projects saved before are under Avoid / trim, so their toolpaths change where a holder or
  shank comes near the part. `oxcam-cli generate` and MCP report each operation's
  `collision_detection` (#159)
- Under **Avoid / trim**, 3D roughing, 2D pockets and flat area finishing plan each level around the
  fixtures and workholding and around where the holder or a wider shank would reach the part, so
  their passes, entries, leads and links stay clear of them. Other strategies enter a trimmed cut
  again by the operation's entry: down to the feed height, then a ramp at the ramp angle and the
  ramp feed (a plunge only with Entry: Plunge, or above the material's top), where they fed straight
  down from the retract height at the plunge feed; where the entry does not fit, the stretch is left
  uncut. Avoid / trim no longer warns that a toolpath was trimmed, planned around an obstacle or had
  its rapids raised: that is what it is for. Fail still refuses, naming the place (#174)
- Under **Avoid / trim**, a 2D chamfer goes edge by edge around the fixtures and around where the
  holder or a wider shank would reach the part: an edge that runs into them is cut in the stretches
  around them, each ended far enough off for its leads, entered and left by the chamfer's own leads
  and linked at the retract height, with no warning. A chamfer trimmed after that (by a narrow
  shank) is entered again by a plunge from the feed height, where it ramped back and forth across
  the part. Every edge's way down is fed from below the feed height, where only the highest edge's
  was (#232)
- 2D pockets and flat area finishing enter uncut material only by the chosen **Entry**: where a ramp
  or a helix does not fit, the area (and what at that depth can be reached only through it) is left
  uncut, with no warning, where a helix used to fall back to a ramp and a ramp to a plunge ("plunge
  entry used where a helix or ramp does not fit"). The loop around an island takes the helix too,
  where it ramped. Plunge is unchanged (#169)
- 3D flat area finishing enters from above the material over a flat instead of just above the flat:
  a ramp, helix or plunge starts at the top height plus the feed clearance, or with rest machining
  at the top of the in-process stock along the way in, and ramps down the whole depth at the ramp
  angle. Hops within a flat pass over that material too, not through it. Entries from the air beside
  a flat are unchanged (#157)
- 3D flat area finishing has **Rest machining** (off by default), with **Rest detection resolution**
  and **Ignore rest thinner than**, as 3D parallel finishing has: it finishes only the flats where
  earlier operations left stock (simulated), within the tool's reach of it, and enters a rest area
  with a rim in the air by a plunge there, never from the side of the stock. A rest area too small
  for the tool is skipped; with nothing left the toolpath is empty, with the note "No rest material
  on the flats". The 3D finishing operations (parallel, waterline, contour, flat area, pencil, steep
  and shallow) start with **Machining boundary: None**, as 3D roughing does, where they started with
  Selected faces (with none selected, which meant everywhere); faces are picked once Selected faces
  is chosen. Older projects keep their selected faces as the boundary. The stock to leave pairs are
  labelled **Radial stock to leave** and **Axial stock to leave** (#141)
- Open contours of a 2D contour that lie on one line with a gap between them (the edges on either
  side of a slot) are cut as one where their **Extend end** and **Extend start** reach across the
  gap: one lead-in at the free end of the first, a cut straight across the gap at the cutting feed,
  and one lead-out at the far end of the last. The view's preview of the cut shows them joined.
  Contours at another height, on the other side, at an angle or offset are cut on their own, as
  before, and so are a chamfer's (#151)
- Rotary pocketing, rotary contours and 5-axis finishing on a rotary axis have **Front** and
  **Back** limits along the axis, on the operation's Heights tab: the part's or the stock's end,
  the workholding's face, WCS zero or a picked face or edge, plus an offset into the range, and
  Pick. Each is **Open** (the tool runs out past it, as at the part's ends before) or **Stop**
  (the tool's edge stays inside it; a lead, ramp or link that would cross it is refused). The view
  draws them as rings while the tab is open. A new rotary operation stops at the setup's fixture
  clearance from the workholding's face, or at the back of the stock without workholding;
  operations in existing projects keep the part's ends, open, and cut as before
- Projects whose operations had an orientation origin of their own open with it dropped: the
  operation's frame is the setup's WCS turned, at its origin. Heights measured from "WCS zero" on
  such an operation, and a work offset of its own, move by the old origin, so their toolpaths
  change. Check those operations' heights
- Flat area finishing on selected faces enters from the side only within the tool's reach of
  them
- A 2D contour whose top is at or below its bottom cuts one level at the bottom instead of
  nothing ("nothing to cut: the contour top is at or below its floor"): for example an operation
  turned over (Tilt 180°) with Top at **Top of part** and Bottom at an edge on the part's bottom
  as clamped now cuts along that edge (#117)
- Coolant (DL-0116): the coolants are Off, Flood, Mist, Air blast, Through spindle, **Air
  through spindle**, **MQL** and **Vacuum**, and a cutting preset's coolant may be a set of
  them. A machine lists the coolants it has and its **coolant groups**, named sets it runs
  together ("Flood + TSC"), set in the machine library; machines saved before have flood, mist,
  air blast and through spindle. The cutting preset dialog chooses coolants with checkboxes. An
  operation's Cutting tab has a **Coolant** list of its machine's coolants and groups; a choice
  there is the operation's own until Reset to preset. An operation whose coolant the machine
  does not have is refused, naming it. Posts receive the set in a fixed order (`coolants`, NC
  program version 9): the Fanuc-style post turns each on with its code, and coolant off first
  when one that was on is left out; the Haas-style mill post has M73/M74 for air through the
  spindle. Both refuse a coolant they have no code for, where they used to write coolant off for
  it (#193)

### Fixes

- **A lathe part with a turned thread and live-tool milling simulates again** (#281): a lathe
  setup that mills with a live tool keeps each operation's stock as dexels, and with a thread on
  the part that copy was made through a surface mesh of the whole stock at its resolution. On a
  large bar (the promo part's Ø60 × 220 mm) the first operation after the thread ran out of memory
  and the simulation never finished. The thread now goes onto the stock's own rays: the promo
  part simulates in under a minute. While a lathe setup simulates, the Simulation panel shows the
  operation it is at (and the machine check after them), the progress moves through each
  operation, and Cancel stops it within a moment
- **Live tools in a radial turret block sit on its axis** (#278): a drill or an end mill in a
  radial milling unit was placed half its flute length off the unit's axis (on the Wasino's
  MXW20, a Ø6 drill 31 mm off and a Ø5 end mill 6.5 mm off), in the simulation, the machine
  check and the turret preview. A round tool's tip is on its axis now, in a block or without
  one; turning tools are unchanged. Toolpaths and programs did not use it, so they are unchanged
- **Live or static is the tool's setting only** (#278): a drill, reamer, boring bar or tap is
  live or static as its **Live tool** in the tool library says, for every operation that uses
  it; drilling, tapping and boring have no Live tool of their own any more. A milling cutter is
  always live (its box shown ticked), and milling on a lathe with a tool that is not live is
  refused, saying to tick Live tool. A project whose operation chose otherwise than its tool
  says so once as it opens, naming the operation: the tool decides now, so check it. Toolpaths
  of such operations change (toolpath revision 48)
- **Turret blocks say whether they are driven (live) tool holders** (#278): the block editor has
  **Driven (live) tool holder**, and a live tool in a static holder, or a static tool in a driven
  one, is reported in the turret's problems and on the operation's toolpath, so generating,
  simulating and posting say it. The turret window offers a block's station only tools of its
  kind. Blocks saved before load as driven when their mount type names a milling unit or a live
  tool holder, and as static otherwise (fitting file version 3)
- The block editor's **Takes** row is **Tool shank**: **Square**, **Round** or **Square or
  round**. Its preview draws a round tool in a radial block that takes round shanks, its tip on
  the axis, where it drew a square turning shank (#278)
- A live tool whose only operation is wrapped on the cylinder (a rotary contour or pocket) lies
  across the spindle: a radial block no longer says it lies along it (#278)
- Stock left in an engraving on a side wall no longer colours the wall above it: the stock
  display marks only the surface near each bit of stock left, where the whole wall from the
  engraving up to the top edge showed in the cut colour instead of at size (#255)
- Renaming a setup, operation, model, tool, holder or preset, or changing a comment, vendor,
  part number, URL or a model's source path, keeps every toolpath and in-process stock: none
  is generated or simulated again. A kept simulation shows the operations' and tools' new
  names (#239)
- A speed or feed set to exactly the machine's limit posts again: a live tool at the machine's
  live tool max, the spindle at its max or min, or a feed at the max feed was refused for some
  tool diameters ("live tool speed 3000 rpm is above the machine's live tool max 3000 rpm"), as
  an rpm typed in a preset comes back a hair off after its conversion to a surface speed. A
  value within a millionth of the limit is at it; anything more is still refused, never
  clamped, and the message prints as many digits as it takes to show the difference (#267)
- Posting no longer generates again the toolpaths of operations with a tool orientation of their
  own in a setup placed on the machine by a point of its stock, part or workholding: it uses the
  toolpaths the view shows, so such a post takes well under a second instead of generating every
  one (100 s for one 4th-axis setup). The post's progress names what it does: generating an
  operation (only when its toolpath is not generated yet), solving, posting and checking (#268)
- With View > Stock **Show** and **In-Process** on, the stock box no longer shows in place of the
  in-process stock: not while it is computed (after opening a project, or after an edit), and
  not after leaving a simulation. An operation's in-process stock shows once it is fully
  computed; until then no stock shows, with "Updating in-process stock…". While a setup is
  simulated again after an edit, the operations before the edited one show their stock at once.
  Leaving a simulation paused part way through an operation goes back to the selected
  operation's in-process stock. A setup's stock model is not drawn either while In-Process is on
  (#238)
- The simulation no longer shows gouges where a chamfer was cut with a tool orientation of its own
  (turned over, or from the side), where a 3D edge break broke an edge, or where back boring cut a
  back chamfer: these are taken as chamfers in the operation's frame, as a chamfer without an
  orientation was, and turned pattern copies keep them too. A back counterbore past the model is
  still a gouge. Where a ray misses part material at two heights, only the two gouges show red, not
  the surface between them (#234)
- The simulation shows a thread mill's gouges: only the thread itself is taken as meant, a
  cylinder about each hole out to its major diameter (no further than the thread depth from the
  modelled hole) or about each boss in to its minor diameter, down the thread's length and no
  further than a blind hole's floor. A thread mill used to be excused wherever it cut (#243)
- While a pick waits in the view (an operation's geometry, a height, a start point, a setup's WCS
  or an alignment), no stock covers the part: the stock box and stock models are hidden as well
  as the in-process stock, where the box used to show in place of the in-process stock. When the
  pick ends the view shows the stock as before, and View > Show Stock is not changed. A height
  pick and an alignment keep the stock models, which they may pick on. The new
  **View > Stock Outline While Picking** (off by default) draws the initial stock's outline, with
  no fill, while a pick waits (#225). A message in the status bar with no pick waiting (an
  error) no longer hides the in-process stock (#150)
- Posting no longer crashes now and then when the post finishes just as its progress dialog
  updates
- Adding, renaming or nesting a folder, or moving an operation into or out of one without changing
  its place in the setup's order, no longer generates the setup's toolpaths again, nor those of
  the setups that take its stock. A project saved with folders generates its toolpaths once more
  when first opened (#219)
- After an edit, the in-process stock goes on from the last operation that did not change instead
  of being worked out from the start of the setup: the stock preview and Simulate (a lathe setup
  too), and rest machining's generation. A setup whose WCS origin is kept at a reference no longer
  has every toolpath generated and simulated again on any edit (the origin moved by a rounding
  step each time) (#198)
- A WCS origin kept at a reference is measured again only when what it is measured from changes:
  the part, the stock, the workholding, the setup's WCS or Origin from, or an earlier setup.
  Other edits (operations, tools, names, folders) leave it exactly where it is, without the
  1e-9 mm tolerance #198 used (#205)
- A generated dovetail blank whose change gives it other faces (a slot more or fewer, a slot
  opening to the other side) keeps what is picked on the faces, edges and corners that are found
  again; picks on what was cut in two or removed are reported, and so are picks on a face that
  is still there but cannot be told from others like it (a shoulder beside the slots: DL-0113). The report no longer
  crashes the program
- Changing a sized box stock to **From model** or **From earlier setup** no longer fails with
  "the commands did not make this change exactly": the box's size, sides and offsets are left
  behind, as the project file has them
- With the setup's WCS Z along the model's −Z, the simulation no longer shows the machine upside
  down: a new simulation opens on the machine as it stands (a mill from its isometric side, a lathe
  from its door), and turning **Machine fixed** on or off, hiding or showing the machine and closing
  the simulation keep the view where it was on the machine (#152)
- While simulating an operation indexed on a rotary axis (for example a 2D contour turned over,
  A at 180°), Alt+7, the other standard views and the view cube follow the machine as it stands,
  with the work turned on it, not the setup's WCS turned with the work: the machine no longer
  shows upside down, with **Machine fixed** on or off (#118)
- Selecting an operation with an orientation of its own keeps the setup's WCS triad where it is
  and draws the operation's tool axis beside it, an arrow labelled **Tool axis**, instead of
  showing the WCS triad turned (#118). The posted program was already right: an operation turned
  over on a 4th axis posts the work turned by A, in machine X, Y and Z, on the setup's work
  offset as measured at A0, with no origin or work offset of its own; a test now checks it
- **Select** on an operation's Geometry tab adds what is selected in the view to the list once
  and deselects it; it no longer replaces the list, and later clicks in the view no longer add it
  again. While picking, each click adds an item or takes one out and leaves nothing selected, and
  the view draws the operation's geometry in a colour of its own (Edit > Preferences > Colors,
  **An operation's geometry**), apart from the selection (#112)
- The Properties pages fit the dock at the default window size, with no horizontal scroll bar
  (#85): a long check box text (**Workholding: same as source setup**) wraps, number fields shrink
  to the value they show, and a list showing a name cut short has the whole name in its tooltip
- The project tree and the tool library window list tools by number, then name, as a machine's
  tool table does, not in the order they were added. A click on a column header of the tool
  library's list sorts it by that column (#86)
- A tapping operation's **Feed** on the Cutting tab shows the feed its cycle posts, with what it
  comes from, e.g. **477 mm/min (1.5 mm pitch × 318 rpm)**, and follows the spindle speed, the
  preset and the tool. Without a thread pitch or a spindle speed it says which is missing and
  where to set it (was the fixed text "Thread pitch × spindle speed", #87)
- Edges that do not close a loop (a contour's, a chamfer's) are refused naming the gap, from
  where the chain stops to where it began
- A setup placed on the machine by its WCS origin stays where it is when you turn the WCS or move
  its origin: it is then placed by the point where the origin was (#70)

### UX Improvements

- The simulation colours the stock by its state, the same for every operation: **uncut
  stock**, **cut**, **cut by this operation** (the one at the playback position), **at size**
  and **gouge**, in colours that stay apart under common colour blindness. The legend lists
  only these, where it listed every operation in colours that repeated (#235)
- **Holders from your libraries, and the Libraries menu** (#257). A project tool's **Holder** box
  ends with **From library…**, which lists the holders of your tool libraries that fit the tool;
  the one chosen is copied into the project (once) and the tool takes it, one undo step with the
  rest of the window's edits. A library's **Holders** tab has **Copy to Project**, as its Tools
  tab has: it copies the selected holders the project does not have yet, one undo step. The
  **Tools** menu is now **Libraries**, with one **Tool Libraries** entry, which opens on the
  project's tools (on the default library while simulating). **Project Tools** stays in the
  project tree's Tools menu, the property pages and the command palette, with its command id and
  any key bound to it
- The **in-process stock** is computed in the background after opening a project and after every
  change, every setup in program order, without selecting anything. Each operation's stock shows
  as soon as that operation is done, so the first operations show while the later ones are
  still computed. Selecting an operation never starts or restarts the computation. A setup not
  started yet goes first, and an edit restarts only the setups it changes, from their last
  unchanged operation. Toolpath generation comes first: a setup waits for its toolpaths, and the
  stock is computed at a lower priority than generation (#240)
- Picking an **open contour**, a click on an edge away from its ends adds the edges of the
  shortest run of the model's edges that joins it to an end, and the edge clicked, in one click
  (when the contour and the edge are at one height, the shortest run at that height when there is
  one); hovering an edge shows what a click would add. An open contour never closes: an edge
  that would close it is refused with a prompt (the Closed mode picks closed contours), where it
  used to finish it as a closed contour (#212)
- **Folders in the project tree**: **New Folder** and **Group in Folder** in the context menu,
  rename with F2 or a double-click, collapse and expand. Operations and folders drag in, out
  and between folders and setups; the tree's order is the machining order. A folder's menu
  posts just its operations (**Post**), regenerates, simulates, copies, pastes, duplicates and
  turns its operations on or off; deleting it asks whether to delete its operations or keep
  them. Selecting a folder shows its toolpaths, and its tooltip its run time (#194)
- A setup's operations can be grouped in **folders** (nestable), saved with the project; they
  only group the operations, whose order stays the machining order. For agents, the CLI and
  Python: `folder.add` (also to group operations), `folder.rename`, `folder.remove` (keeping or
  deleting what is in it), `folder.move`, `folder.duplicate`; `operation.move` and
  `operation.paste` take a folder; `setup.get` shows the tree; posting takes `--folder` (MCP
  `folders`). Projects without folders are written as before (#194)
- An operation that works on the stock the operations before it leave (rest machining on, or
  any operation on a lathe) shows **Waiting for the in-process stock** (an hourglass, its
  tooltip naming the operations it waits for) until they have their toolpaths. A setup's
  toolpaths are generated in its order, each rest operation on the latest stock, and an edit
  starts them again from the first operation it changes. The rest machining options are the
  same in every strategy that has them (DL-0119) (#200)
- **Formulas in numeric fields** (DL-0120): an operation's parameters, preset overrides, step-down,
  heights and limits, and the cutting preset editor's fields take a formula with variables, e.g.
  `#tool_diameter * 0.5` or `60 / #spindle_rpm`: `+ - * / ^`, parentheses, `min`, `max`, `abs`,
  `sqrt`, `round`, `floor`, `ceil`, `sin`, `cos`, `tan`, `atan` (degrees), `pi` and lengths with a
  unit (`0.01in`). Typing `#` lists the variables with their values: the tool's, the cutting values
  after the preset and overrides (`#spindle_rpm`, `#feed_rate`, ...) and the operation's other
  numeric parameters. A field with a formula shows its value with an italic **f** and the formula in
  its tooltip, and the formula while it is edited; a number typed in its place replaces the formula.
  The value worked out, rounded to the field's decimals, is the one kept and used, and formulas are
  worked out again on every change and when a project opens. A formula that cannot be worked out
  keeps the old value and turns its **f** red, and generation refuses the operation, naming the
  field. Agents: `operation.add` and `operation.set` take `formulas`, and `operation.get` shows them
  (#191)
- A height measured from a picked face or edge shows a chip under its row, e.g.
  `Face 12 · Z 25.400 mm` (the feature, and its Z in the operation's frame): hovering it highlights
  the feature in the view without selecting it, a click keeps it highlighted, and **×** clears the
  pick, back to the operation's default reference with the offset kept. A feature the model no
  longer has shows as missing. While the Heights tab is shown, the view draws Clearance, Retract,
  Feed, Top and Bottom as thin outlined planes over the operation's area, each labelled with its
  value, in the colour of the moves it governs (rapid, link, plunge, cut, lead); hovering a row
  draws its plane thicker. Hole operations draw a height measured per hole as a ring at each hole.
  The default link and plunge colours are darker (`#B37400`, `#1F8A33`) so the labels read on
  them; colours set in Preferences are kept (#195)
- A new operation starts with the tool of the setup's last operation, and its cutting preset if the
  tool still has it, when that tool is of the new operation's kind: a contour after a roughing keeps
  the end mill, a drilling gets the first drill. The last operation's preset overrides are not
  copied. Otherwise, and for a setup's first operation, it gets the first suitable tool, as before.
  A tool or preset given to `operation.add` still wins (#192)
- While a pick waits in the view, no toolpath is drawn, so the paths and their marks do not cover
  the faces and edges being picked; they come back when the pick ends. The View > Toolpaths mode is
  not changed (#196)
- The **Holes** group holds the operations that cut along the tool's axis: Drilling, Tapping
  and Back boring. Boring with an end mill on a helix is now **Bore** in the **2D** group, and
  **Thread milling** is there too. Their operations and projects are unchanged (#185)
- Hole cycles are named by what they do, not by a G-code that depends on the control and the
  post: Drill (rapid out), Drill with dwell (rapid out), Chip break (partial retract), Peck (full
  retract), Tap, Bore / ream (feed out); Tapping's Rigid tap and Peck tap. Projects keep their
  cycles (#185)
- Back boring's two methods are two operations (#185): **Back boring** in the Holes group is the
  back-boring bar's cycle (oriented spindle, the bar shifted to pass the hole), and **Back bore
  (interpolated)** in the 2D group circles the far edge with a slot cutter, lollipop or bar that
  passes the hole. Each shows only its own settings. Projects with interpolated back boring open
  with it as the new operation, its settings kept, and cut the same
- A hole operation with no holes that is given a tool (in the Tool list or with **Select from
  library…**) opens its Geometry tab and starts picking holes, as its **Select** does. A check box
  whose text wraps sits on the text's first line (#182)
- **Select** in the tool library opened from an operation's Tool list (**Select from library…**)
  gives the operation the cutting preset highlighted in the tool's **Cutting presets** list, or the
  tool's first preset when none is; the status bar names it. When the project's copy of the tool has
  no preset of that name, the first preset stays and the status bar says so (#181)
- **View > Show Stock** (Ctrl+Shift+K, and **Show** in the ribbon's Stock section; on by default and
  remembered) hides the stock box and the stock models, so picks reach the part through them. It is
  the master switch: with it off no stock is drawn, the in-process stock included, and
  **In-Process** keeps its state for when it is on again. The Stock section and the View menu read
  **Show**, **In-Process**, **Transparent**. Generation and simulation are unchanged (#163, #179)
- Mill playback no longer waits at a tool change, and a setup's estimated run time in the project
  tree adds its tool changes at the machine's Tool change time; its tooltip lists the operations'
  time and e.g. **Tool changes: 2 × 0:15 = 0:30**. The toolpath report of `oxcam-cli` and MCP gives
  each setup's `time`, `tool_changes` and `tool_change_time` (#172)
- An operation's Cutting tab no longer ends with "Preset values. Changes here apply to this
  operation only." when nothing is overridden (#177)
- Fields with a unit (lengths, feeds, cutting speeds, angles, times) take a value in any unit of
  the same kind and convert it when it is entered: `12mm` in an inch field shows `0.4724 in`,
  `100 mm/min` in an in/min field converts, `90deg` is 90°. The unit is plain text in the field;
  a number alone is in the field's unit, and anything else (`mm` in a feed field, an unknown
  unit) is refused and the field keeps its value. The converted value is rounded to the field's
  decimals, and that shown value is the one kept. Tabbing or clicking into a field selects only
  the number, and a double-click all of it. A number in the system's own digits, signs and
  decimal comma is read, e.g. `−10,00°` (#158)
- **Flip** on a setup's WCS axes and stock axes rows works on an axis that has no pick: it turns the
  axis over as it stands, shown as e.g. **Current Z (flipped)**, and it stays flipped when other
  picks, the origin or the stock change. Flip Z alone reverses Z and keeps X, so the third axis
  turns over too; unflipping puts the axes back (#161)
- A contour's settings (on the Geometry tab) open at the 3D view's top left instead of over the
  part, or where they were last moved to in the session, and no longer block the window, so the view
  can be turned while they are open. They close when another item is selected (#149)
- Simulation: playing from an operation's start begins at its first move, where it played the tool
  change before it first. While playback runs from one operation into the next, the label says what
  happens between them (**Tool change: T1 → T2**, **Indexing A to -90°**, **Moving to the first
  cut**; on a lathe the turret, the tailstock or the part transfer), and the new **Show tool changes
  and indexing between operations** (on by default) can skip that motion. A collision on the way
  still stops playback (#146)
- The Properties panel's rows and fields are spaced evenly. On the Geometry tab the contour mode's
  **Closed** and **Open** are one control, with **Finish (n edges)** under it only while an open
  contour is being built; the start point shows its value once, then **Pick**, and a small **✕**
  (**Reset to automatic**) while one is set. On a setup's page **Configure...** is under the post
  list. A parameter has one label in every operation, e.g. **Pass angle**, **Radial passes**,
  **Sample spacing**, **Scallop height**, **Lead line length**, **Tip below the edge**, **Width**;
  keys and projects are unchanged (#142)
- **Organizing in the project tree**: Ctrl-click and Shift-click select several toolpaths, in one
  setup or across setups, and **Delete**, **Enabled**, **Regenerate Toolpaths** (only those),
  **Duplicate**, **Copy** and **Post Selected** act on all of them in one undo step; the Properties
  panel lists them. Toolpaths drag above or below a toolpath or onto a setup, in their order, and
  setups drag above or below each other; the drop line shows only where they can go. Ctrl+C and
  Ctrl+V (Edit > **Copy** and **Paste**) paste toolpaths after the selected one or at the end of the
  selected setup, named "(copy)"; pasting into another project is refused for now. A toolpath moved
  or pasted into another setup keeps its tool orientation's direction on the part. It is turned off,
  with a message, where its tool axis would change (the setup's WCS is turned on the part) or the
  setup does not hold its model; its post options go with it when both setups use the same post and
  machine. **Post Selected** (Setup menu, a toolpath's menu) posts only the selected toolpaths of
  one setup, in program order, as that setup's program; selected ones turned off are not posted. For
  agents: `oxcam-cli project post --operation`, MCP `post` with `operations`, the new
  `operation.paste`, and `before` on `operation.move` (#140)
- Tool libraries keep their tools in **folders** (DL-0110): the Tool Library window lists them under
  their library with a tool count each, a click on a folder shows its tools, and the **Folder**
  button or a right click makes, renames and deletes folders and moves the selected tools; a new
  tool goes into the folder shown. A tool in a library may have no number (**None**) or share one; a
  tool copied into a project gets the next free number when it has none or its number is taken.
  Agents: `toollib.add` and `toollib.set` take a tool's folder, and `toollib.add` no longer refuses
  a number another tool has (`T<number>` names a tool only while one tool has that number).
  Libraries without folders are written as before
- The Tool Library window's **Import** takes tool libraries exported from Autodesk Fusion as JSON,
  several files at a time; each file's tools go into a folder named after the file (DL-0110). Every
  value is taken as the file states it, and a value the file does not give stays 0: no speed, feed
  or length is made up. A tool of a type OxCAM does not have is left out with a note. A drill's feed
  per revolution or plunge feed comes in as the feed per tooth that gives the file's feed rate.
  Tools, presets and holders keep the file's ids, so importing a file again adds nothing twice. An
  **import report** follows, in place of a message box: the tools and holders imported, a file that
  could not be read in red, and the notes, one row each, in groups with what needs action first
  (**Need a value before they can be used**, **Left out of the library**, **Imported differently
  from the file**). A double-click on a note, or **Show Tool**, shows its tool in the library; the
  report stays open beside it, and **Copy** puts it on the clipboard (#132)
- The Tool Library window is laid out by what you do: **Save** and **Save As** on the library's name
  row, with **Unsaved changes** beside them; **New Tool**, **Duplicate**, **Delete**, **Folder** and
  **Copy to Project** (was "Copy selected to project") in a row above the list, and the same row on
  the Holders tab; the search and the type on one row, the diameter range and **Clear Filters**
  under it. One **Import** button under the libraries replaces Add File... and Import...: an
  `.ocamtools` file is added to the list (it stays where it is), and a Fusion JSON export's tools go
  into the library shown. The tool and holder editors are in sections that fold and are remembered,
  and the window's buttons have no "...". The Tools and Holders tabs have padding inside their frame
  (#123)
- New tool types (DL-0111): the **Face mill** (diameter at the bottom, edge height, lead angle, 0°
  for a square shoulder, corner radius and body height; the editor shows the widest diameter that
  follows) and the **Dovetail cutter** (diameter at the bottom, cutting height, the dovetail angle
  between bottom and edge, corner radius and an optional neck). A flat end mill has a **Corner
  chamfer**, a 45° chamfer at its corner (0 for none), which its outline and the simulation show;
  toolpaths are laid out as for a sharp corner. Operations lay out a face mill with a lead angle as
  a sharp-cornered cutter of its diameter (its theoretical corner: above the bottom it is wider, and
  cuts into a wall beside it), one with a square shoulder as a bull-nose end mill, and a dovetail
  cutter by its bottom diameter, like a slot cutter; 3D strategies do not take a dovetail cutter.
  The simulation and the collision checks use the true outline. Face mills, dovetail mills and
  probes in a Fusion export import as these types
- Selecting an operation turns the view to the machine's isometric view in the operation's own axes,
  so its tool axis is up: an operation turned over, or on the side of a 4th axis, is seen from the
  tool's side, and one without an orientation as with Alt+7. The view turns only when another
  operation is selected or the orientation changes. It can be turned off in Edit > Preferences >
  General, **Orient the view to the selected toolpath** (#129)
- The Simulation panel is laid out by what you do: Simulate (Cancel while it runs) and Close, with a
  progress bar and a status line in words (collisions counted in red); playback, with the previous
  and next operation around the operation list, the slider with **Move n of m**, step back, play,
  step forward and the speed; then sections that fold and are remembered: **Collisions** (only when
  there are any, counted in the title), **Show**, **Machine** (when the setup has one) and **Stock**
  (its figures in a table). The simulation is unchanged
- The Properties panel's **Model** page is in sections: what the model is (size, volume, faces,
  holes, the setups it is stock or a fixture of) in a box under its name; **Position** with the
  origin and rotation; **Turn and align** with one control per row, so the Apply button of an
  offset from another model's side no longer falls off the panel. A generated dovetail blank has
  a **Shape** section (block, tenon, locating slots), and its slot positions are shown rounded
  like the lengths beside them, with their unit and format under the field. On a setup's page,
  each **Pick** of the stock axes, the WCS axes and the WCS origin point says what is picked
  under its button, and the machine's name is no longer repeated under its list
- A dovetail fixture's stock holding says more of what the stock must be prepared to: the
  workholding editor's holdings table shows the dovetail's angles read from the flanks, and
  takes the **Slot width** and **Slot positions** of the slots in the tenon that
  the fixture's round locating pins sit in. A position is where the pin is from the middle of
  the dovetail, along it and across it (`20:12`): the slot is round about the pin and runs out
  through the nearer side of the stock, so an end mill cuts it in from that side and it does not
  cross the stock. A slot is as deep as the tenon (DL-0113)
- A dovetail fixture's tenon depth is no longer typed by default: it is the depth of the floor
  between the flanks, read from where the flanks end, less a **Floor clearance** (0.5 mm), so
  the stock sits on the seat by its shoulders and stays off the floor. A typed depth is still
  used; where the floor is found, stock is not prepared with one that reaches into the
  clearance. Where it is not (the flanks not picked on the model), a typed depth is not checked
  against the floor: check it yourself. The floor is taken
  where the flank faces end: on a fixture whose flank faces run on below the real floor, check
  the depth shown and type one. The new-workholding wizard no longer
  asks for a dovetail's moving part: it takes the two flanks and the seat as modelled (DL-0113)
- The workholding editor shows the settings of the fixture's **kind** (standard vise,
  self-centring vise, dovetail fixture, plate, chuck, collet chuck) instead of one table for
  all of them: what holds the stock, each face with its own **Pick** on the model; the
  opening or the tenon; a dovetail's **locating pins** as a list with **Pick pins**; how it
  stands on the machine; and, for a dovetail, what the stock is cut to. The kind is kept in
  the workholding file; a fixture saved before has none, and the editor asks for it. The
  tables are still there under **All parts, members, datums and holdings** (DL-0035)
- The new-workholding wizard asks for a dovetail fixture's **locating pins**: click each pin's
  round side (click again to take one out). The tenon's slots are then set from them: where
  each pin is, as wide as the pin, as deep as the tenon, and open through the side of
  the stock the pin is nearer. The last page shows the slot's width, which can be
  typed instead, and what the stock is cut to. A pin that stands above the seat, or whose top
  does not reach the tenon's bottom, is refused (DL-0113)
- The new-workholding wizard has **Clear** on an answered question, to take back a wrong click
  and pick again (DL-0035)
- A setup whose box stock is held by a dovetail fixture has **Prepared for the dovetail** on its
  page: the stock comes with the tenon and the locating slots the holding asks for already
  machined. The stock's size stays the block's, the tenon included; the 3D view shows the
  prepared stock and the simulation and rest machining start from it. The slots follow the
  setup's shift along the dovetail. The page shows the tenon, or why it cannot be made on this
  stock (a tenon wider than the stock, a slot off its length). Off by default: existing projects
  are unchanged (DL-0113)
- The stock prepared for a dovetail fixture can be a model of the project, generated from its
  sizes instead of read from a file: **Add as a Model** on the setup page (below the tenon)
  adds it where the stock is. It is the part of the job that cuts the tenon and the locating
  slots. The model's page has its width, length and height, the tenon's width and depth, the
  flank angles and the slots (along and across); changing one makes the model again, and faces,
  edges and points picked on it stay picked while it keeps the same faces, so the operations
  only need generating again. Another number of slots, or a slot opening to the other side,
  gives it other faces: what is picked on those that are found again is kept, and the rest is
  reported, to be picked again (also a face that is still there but cannot be told from others
  like it, such as a shoulder beside the slots). An operation with a
  dovetail cutter on such a model warns when the cutter's angle is neither flank's. For agents:
  `model.add_dovetail_blank` and `model.set_dovetail_blank` (DL-0113)
- The Properties panel is easier to read: a larger page title, sections under a thin rule that
  look the same open and folded, and one column of fields down the page. A setup's work offset is
  one row under WCS, reading "Standard | G54". The stock's size and what it leaves beyond the part
  are in a **Resulting stock** box. The WCS box point has its position in words beside it, and its
  level is a row of its own. A machine or tool name cut short in its list is shown in full below
  it. An operation's tabs fit the panel without scroll arrows. Options are named shortly ("Stock
  axes", "Part axes", "Machine default"). No value or default changed
- A milling holder modelled with its taper has a **Gauge line** of its own (#136), in the holder
  editor's Outline section: type its height, or select the flange face's row and press **Set at
  selected point** (**Top** puts it back at the top of the outline). The gauge lengths of the
  tools in it, G43 in the posted program, the simulation's assembly and the post's tool table
  follow it; the outline above it is drawn lighter and never checked for collisions. **Import
  STEP...** can keep the taper and set the gauge line, and a Fusion holder's gauge length is
  taken. Selecting rows of the outline table highlights their points and segments in the
  preview, and a click on the preview selects a row. Holders without one are unchanged; tool
  library files are version 5, older ones open unchanged
- Tools imported from exported tool libraries (#133): a high-feed end mill whose corner radius is
  larger than its flute length, and an indexable ball end mill whose flutes end below the ball,
  import as they are, and their previews and the simulation draw the whole corner or ball. Thread
  mills for a range of pitches import as **single-point** thread mills with that range: a new
  **Thread form** choice in the Tool Library (single point shows its finest and coarsest pitch).
  Thread milling with one takes the operation's pitch and refuses one outside the range. A probe
  takes its stylus length from the file; its body diameter and trigger offset are listed under a
  new report group, **Usable, with values to check**. Tool library files are version 4; older
  ones open unchanged
- Holders in the Tool Library have a unit of their own, **mm or inch** (#124), like tools: a
  **Units** choice under the holder's name. The outline table (with the unit's usual decimals),
  the summary under it, the list's Ø and Length columns, **From dimensions...** and the ISO and
  plain turning holders' fields show and take it, and **Import STEP...** has the choice too.
  Changing it converts what is shown; the holder stays the same. A new holder takes the preferred
  unit; holders in existing libraries and projects open in mm (tool library files are version 3)
- The Machine Library shows each machine in **mm or inch** (#110): a new **Units** choice, and
  every length and rate in the machine editor (travels, rates, pivots, part offsets, the spindle
  gauge point, the mesh tolerance, the turret and lathe sizes, the Motion Preview sliders) is
  shown and entered in it. Changing it converts what the fields show; the machine stays the same,
  kept in mm. Machine files save the unit (version 18); older files open as mm. The editor has
  less text: the long notes are gone, **Machine model** and **Kinematic tree** have short titles,
  "Jog the axes" is **Motion Preview** and **Machine orientation** has Up, Front and Isometric
  view on rows of their own
- 2D contours, chamfers and rotary contours cut along **open contours**: a run of edges that
  does not close, kept together as one contour in the operation's geometry. The tool runs
  left or right of it (the side away from the part unless the other is chosen), with the
  operation's leads at both ends, and on past its ends by its **Extend start** and **Extend end**
  (#117). A machining boundary still takes closed contours and faces
  only and says so when given an open one. Projects are saved as version 3; older projects
  open with each closed loop or face as one contour, as before
- While picking a 2D contour's or chamfer's geometry, **Contour mode** says what a click takes:
  **Closed** (an edge's whole outline, or a face's outline and holes; a Shift-click takes one
  edge as an open contour of its own, and so does a click on an edge that closes no outline) or
  **Open** (edges clicked one after another, each joining the last; Enter, a double-click or
  Finish ends it, so one edge and a double-click is an open contour of that edge). A machining
  boundary has no modes: a click takes an outline or a face (#117)
- Each contour of a 2D contour or chamfer is one row of its Geometry list: its name and a
  settings button (or double-click the row). The settings hold **Reverse side** (a contour runs
  on the side away from the part unless it is ticked) and, for an open contour, **Extend start**
  and **Extend end** in the project's unit. While the operation is selected the 3D view draws
  each contour's cut: the tool's path
  beside it on its side, the cutter where it starts and an arrow the way it goes; choosing the
  other side moves it at once. Where a contour starts follows from its side and the Cutting tab's
  climb or conventional; there is no Reverse (an older project's shows as **Other end** until
  cleared) (#117)
- 3D roughing and the 3D finishing operations take a **Machining boundary** on their Geometry
  tab: the selected faces, selected contours (closed chains of edges, or faces by their outline),
  a sketch, the part's silhouette, the part's bounding box or the stock's (#162), machined inside
  or outside, with the tool inside, centred on or outside the boundary and an offset. Finishing
  keeps its selected faces as before
- **Sketches**: Setup > New Sketch draws a boundary sketch on the flat face picked in the view
  (it follows the face) or on the setup's XY plane. Lines, rectangles, circles and arcs snap to
  points and to the model's flat faces; relations (horizontal, vertical, parallel, tangent, ...)
  and dimensions drive it, solved as you go, with what can still move in blue and conflicts in
  red. Sketches are in the project tree; agents have the `sketch.*` commands
- A multi-axis or wrapped (4th-axis) toolpath that comes too close to the workholding or fixtures
  is generated and shown instead of refused. The operation shows a warning where it is only closer
  than the setup's fixture clearance, and an error where it touches or cuts into them; its page
  lists the places, each a link that shows the simulation there, and the 3D view marks them on the
  toolpath. A toolpath that touches the workholding is not posted; one that is only closer than
  the clearance is posted with a warning. `oxcam-cli generate` and the MCP tools report the places
  too
- The messages about the tool near the workholding use the project's unit and say where as the
  machine does (the A angle and X along the 4th axis, Z and diameter on a lathe), how many places,
  whether it is closer than the clearance or touches, and only the fixes that apply
- A machine can say which side its isometric view looks from: **Isometric from** (Front right or
  Front left) in the Machine Library, under how it stands. **Alt+7**, **Alt+8** (the opposite
  corner), the view on switching to a setup on that machine, double-clicking a setup and the
  workholding preview follow it. Machine files are now version 17; older ones look from the front
  right, as before
- An operation's **Orientation** tab turns the setup's WCS and never moves it. **Z ⟂ face** turns
  the tool axis to the face and leaves the origin at the setup's WCS origin (it used to move it to
  the face's centre). The **Tool axis** list and the **Origin X/Y/Z** fields are gone; in their
  place are **Tilt** (about the WCS X), **Lean** (about the tilted Y) and **Spin** (about the tool
  axis) in degrees, which show what a pick gave and can be typed, and **Reset orientation**, which
  goes back to the setup's WCS
- A mill setup is a chain, **part in stock, stock in workholding, workholding on the machine**,
  and each step stays as you set it when you change another. The stock has its own axes on the
  part (**Stock axes**, under Stock: the part's own, or from picked faces and edges); the stock,
  the workholding and the mounting points on the machine are laid out along them. The **WCS**
  follows the stock unless you pick its axes, and turning or flipping it moves nothing else: a
  flipped X no longer flips the part in its stock or moves the chuck, and the origin stays at the
  same point. Setups of earlier projects keep everything where it is. The setup page lists Stock,
  Workholding, then WCS
- Every height's list offers **Picked face / edge…**, last: choosing it measures the height from
  the selected face or edge, or waits for one to be picked in the view, as the **Pick** button
  does. Esc puts the list back as it was (#89)
- The warnings of a toolpath cut short to keep clear of the workholding or fixtures are short:
  **Toolpath trimmed to avoid workholding** (or **fixtures**), **Rapids raised over
  workholding** and **N holes skipped: workholding in the way** (was e.g. "kept 1 mm clear of the
  workholding: 1 stretch of cutting (109.5 mm) left out"), in the properties, `oxcam-cli
  generate` and MCP (#119). Under **Avoid / trim** (#159) these warnings are no longer shown
  (#174)
- An operation's **Work offset** choice on the Orientation tab reads **Setup (G55)** (was "The
  setup's (G55)"), in line with **Setup WCS** (#117)

## 0.3.0

### UX Improvements

- An operation's **Tool axis** default reads **Setup WCS** (was "The setup's WCS")
- Double-clicking a setup in the project tree makes it current and shows its isometric view, as
  **Alt+7** does. A double-click no longer expands or collapses a setup; its arrow still does
- A setup whose stock comes from an earlier setup can keep that setup's workholding (**Workholding:
  same as source setup**): the vise or chuck, its jaws where they closed and the fixtures, one
  clamped unit with the stock and the part, following changes made there. Its placement and
  machine stay its own, so the same clamped vise can move onto a 4th axis, an angle plate or
  another angle
- Place on machine works in the main window: the panel takes the properties' place until Done or
  Cancel. Click a face, a circle, an edge or a corner of the machine and the work is mounted there,
  seated on it (its workholding's bottom on the face); the axis carrying it follows from what you
  clicked. The mounting point is a list: the WCS origin, the workholding's mounting datum, a point
  picked on the work, or a point of the box of the workholding, the stock or the part, chosen as
  the WCS origin is or by clicking one of the points drawn on the box; the machine is hidden while
  you pick. On machine parts imported from STL a click seats the work on the flat face or round
  wall under it. The rotation turns the work on the face it sits on. The offset and the rotation
  have an axis to a line, and a handle in the view drags the work along or about its axes (turns
  in 10 degree steps, 1 degree with Shift)
- A new setup starts on the machine of the setup before it, with its stock from what that setup
  left
- A setup's stock can be a model of the project (a casting, a forging, a blank machined
  elsewhere): the simulation and the toolpaths start from it, and a later setup with stock from
  an earlier setup carries on from what was left of it. Project files are now version 2
- Models can be placed against each other: align picked faces, edges or corners (with an
  offset), turn by 90° or a typed angle, or put a side at an offset from another model's side.
  The rotation shows and edits as numbers
- OxCAM tells you when a newer release is out: it asks GitHub at startup, at most once a day
  (turn it off in Edit > Preferences), and Help > Check for Updates asks at any time
- The start hub's "What's new" shows this changelog's section of the running version
- Lathe drilling, tapping and boring: **Live tool** is a checkbox on the Cutting tab (was Tool
  drive on Settings), and each tool in the library has a Live tool checkbox that operations taking
  the tool start with
- Tools have a product URL, an insert part number and an insert URL, next to the vendor and
  part number. The tool search finds insert part numbers too. Tool libraries are now version 2
- AI agents and scripts can read projects (ADR-0010): `oxcam-cli --json` prints one JSON object
  for any subcommand, `oxcam-cli query` lists a project's setups, operations (every value they
  use), faces, edges and holes by stable ids, and `oxcam-cli mcp` serves the Model Context
  Protocol so an agent can open, query, generate, simulate and post projects
- AI agents and scripts can build projects too: `oxcam-cli edit` (one command or a batch, saved
  only when all of it succeeds), `oxcam-cli project new`, MCP `new`, `edit`, `undo`, `redo` and
  `save`, and editable `oxcam.Document` in Python. They add models, setups with stock, tools and
  operations, and pick faces and holes by the ids queries give. While a project is open in
  OxCAM, a `part.ocam.lock` file next to it keeps `oxcam-cli edit` from changing it
- AI agents and scripts can see projects: `oxcam-cli render`, the MCP `render` tool and
  `oxcam.Document.render` draw the 3D view as a PNG without a window: the part, stock,
  toolpaths or the simulated stock at a point in an operation, from any side
- AI agents can work in OxCAM's window: turn on Edit > Preferences > "Let AI agents connect to
  this window" (off by default) and start the agent with `oxcam-cli mcp --attach`. OxCAM asks you
  the first time one connects, the status bar shows it with a Disconnect button, and each of its
  edits is a step you can undo, named "Agent: ...". The agent can also see what you have
  selected, select faces and items to show you what it means, and take screenshots of the
  window. Only your user account can connect; nothing is open to the network
- MCP `generate`, `simulate` and `post` report progress and can be cancelled, and other requests
  are answered while they run
- Deleting a tool leaves the operations that used it without a tool, instead of naming a tool
  that is gone
- AI agents and scripts can do everything the window does: add and change machines, posts,
  workholding (and place it in a setup), lathe turret blocks and centres, and tool holders, and
  edit tool library files (`oxcam-cli toollib edit`, the MCP `toollib_edit` tool and
  `oxcam.ToolLibrary` in Python). `model.edges` lists the edges of a face (`on_face`), and an
  operation's geometry can be the outline an edge is on (`loop_of`), as a click selects it. Python
  editors get the commands and their arguments from a type stub
- The tool library window asks before it saves over a library file that changed since it opened
  it (another program or an agent edited it)
- An AI agent attached to OxCAM's window writes files (the project, G-code, pictures, tool
  libraries) only in the project's folder, or where you allow it when OxCAM asks, and never over
  a file that is there unless it says so. Scripts and agents saving a project do not overwrite a
  file another program saved since they opened it
- Workholding on a mill can face along any WCS axis, not only stand up on the table: a chuck on a
  4th axis's faceplate faces along WCS X (the A axis), grips the bar there and turns with it. The
  setup's "Chuck faces" ("Up along") sets it, and placing the work on the machine by the
  workholding's mount sets it from the face clicked (#60)
- Milling simulation shows the machine between operations: the tool going up to the tool change
  position, the new tool, the table turning to a new index, and the rapid over the next start and
  down. These moves are checked for collisions with the stock, the fixtures and the machine
- Fixed size stock is positioned from its centre or a side (left/right, front/back, top/bottom;
  a cylinder's or tube's ends) by an offset from the same side of the part, instead of Base
  X/Y/Z, and the setup page shows the stock beyond the part on each side. Projects with Base
  X/Y/Z open with the stock where it was
- Hex bar stock: a setup's stock can be a hex bar, sized across flats, with its flats facing a
  WCS axis (Y by default). It is sized and positioned as a round bar is
- Drilling, tapping, boring and thread milling have a Bottom height on the Heights tab, measured
  from each hole's own top or bottom (by default as deep as each hole goes) or from any other
  reference. It replaces Hole depth, Thread depth and Thread length on Settings; older projects'
  depths become a depth below each hole's top. The drilling and tapping cycles, peck depth and
  dwell are on the Cutting tab
- Tapping can peck: the tap's cycle is Rigid or Peck, with a peck depth (by default the tap's
  diameter). The Fanuc-style mill posts write G84/G74 with Q; a post that does not peck tap
  refuses it
- Drills and spot drills can have a 180° point (flat-bottom and indexable drills)
- Chucks and collet chucks work on mills too: the workholding wizard sets them up on a table,
  fixture plate or zero-point receiver. A collet chuck grips a range of diameters ("Diameters
  gripped"; Collet min Ø and max Ø in the workholding editor) and refuses stock outside it. A
  chuck's trial stock in the workholding editor is a round bar
- The setup's Machine list shows the project's machines, then your machine library, then "Manage
  machine library...". Built-in machines are in the machine library window under Show built-ins
- The tool library, opened to choose an operation's tool, has a Select button next to Close
  instead of "Use for the operation"
- Stepping a turret station past the last goes round to station 1, and down from 1 to the last
- OxCAM has its own look, the same on Windows, Linux and macOS: flat rounded buttons and fields,
  an accent colour for focus, checks and the selected tab, and thin scroll bars. "System" theme
  follows the operating system's light or dark mode as it changes
- OxCAM has an icon: the ox, on the program, its windows and the taskbar, and in the start hub
- Simulating 4th-axis (tilted tool) toolpaths is several times faster, with the same results
- On Linux, `oxcam-cli` and the Python module need `libGL.so.1` and `libX11.so.6`
- While placing a setup on the machine, Edit > Undo and Redo step through the placement's own
  changes (clicks, fields, the mounting point; a drag is one step)
- Simulation: **Stop on collision** pauses playback at each collision found (stock, shank, holder,
  machine and workholding), shows the move and selects its collisions in the list; play goes on to
  the next one. Keys: Space plays and pauses, Left and Right step a move, Down and Up go to the
  next and previous operation's start
- 3D roughing has **Maximum stay-down distance** (20 mm by default; 0 always lifts), the longest
  move at depth from one cut to the next, and **Retract type**: Minimum (the lowest safe lift) or
  Full (always over the retract height)

### Toolpath Changes

- The Haas-style mill post peck taps: Haas's G84 takes no peck depth, so each peck is G84 (G74
  left-hand) again at the same hole, a peck deeper. The control does that only with Setting 133
  (Repeat Rigid Tap) on: turn it on and the post's "Repeat rigid tap" option, or peck tapping is
  refused
- Multi-axis and wrapped toolpaths (rotary pocket and contour) that reach the fixtures or the
  workholding are refused, naming what they hit and where, instead of generated with a warning
- Drilling, tapping, thread milling, boring and back boring now machine only the holes selected
  in the Geometry tab, and refuse to generate with none selected instead of taking every hole
  that fits the tool. A live tool on a lathe does the same instead of drilling on the spindle's
  axis (the spindle itself still drills on its axis). Pick the holes again in older projects that
  relied on it. Picking can add all holes of the same size, optionally only on the same Z level
- Hole operations go to their Bottom height at each hole, so holes at different heights each get
  their own depth. A tap with breakthrough stops at a through hole's bottom unless its Bottom is
  at or below each hole's bottom
- The Haas-style mill post's G187 smoothing and corner rounding options no longer apply to hole
  operations, which get the post's default. A drilling operation that had them set posts
  differently
- A chuck or collet, on a mill or a lathe, closes on the stock's width over its grip length
  instead of the stock's widest point, and toolpaths keep clear of it where it then stands
- Soft jaws grip lathe stock carried over from an earlier setup over the depth bored, less the
  jaw face offset, as they grip a setup's own stock
- 3D roughing leaves each level's wall where the next level's is, so links no longer rapid
  through thin films the levels above left; a cut that ends against a wall goes on along it and
  leads out from there, and the film over a pocket's edge is cut at the flat level above it
- 3D roughing stays down up to the Maximum stay-down distance (20 mm) instead of a hidden limit
  weighed on the time of a lift, so its links change
- 3D roughing reads its engagement more cautiously at the edges of earlier cuts and holds the
  tool 1° under the stepover's angle (was 2°), so it no longer cuts over the engagement limit in
  narrow channels

### Fixes

- With the same tool, a program now goes up to the next operation's start height before the
  rapid over its start when that start is higher than where the last operation ended, instead of
  crossing at the lower height

## 0.2.0

Changes since [0.1.0](https://github.com/just-push-it/OxCAM/releases/tag/v0.1.0). Toolpaths in
projects saved by 0.1.0 are generated again and may cut differently: check them and dry-run
every program.

### UX Improvements

- Added a toolpath trail option in simulation
- Project tree now shows total setup run time and per-operation run time estimates
- Toolpath problems now display prominently at the top of the properties panel
- Workholding setup options have been reworked to be clearer in their meaning
- Operation properties are now organised in tabs
- Operation tool picker lists the project's tools, with the tool library one click away
- Tool libraries and the library editor are combined into one window
- Added a light / dark / system theme preference
- Added toolbar buttons for toolpath display (all, selected, hidden)
- F5 with an operation selected opens the simulation at that operation

### Toolpath Changes

- 2D contour and chamfer now have vertical lead-in/out arcs
- 3D finishing strategies now have lead-in/out arcs on their passes
- New 3D Roughing algorithm which eliminates over engagement, reduces generation time, usually
  reduces cycle time, and generates more consistent results
- Facing, 2D pocket, 2D contour and 2D trace now cut in a single pass unless "Multiple step
  downs" is turned on (operations in older projects keep stepping down)

### Fixes

- Regenerate Toolpaths now regenerates instead of reusing cached toolpaths and simulations
- Simulation's Part box now shows and hides the part
- Starting or opening a project while simulating no longer leaves the app stuck in simulation
  mode
