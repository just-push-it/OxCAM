# Changelog

## 0.2.0

Changes since [0.1.0](https://github.com/just-push-it/OxCAM/releases/tag/v0.1.0).

> Projects saved by 0.1.0 open in 0.2.0, but their toolpaths are generated again, and 3D
> roughing and many 2D operations cut differently. Check every toolpath and dry-run every
> program before you run it on a machine.

### Breaking changes

- **3D roughing clears every level at constant engagement** (DL-0093). The tool follows the
  remaining material and keeps its engagement within the angle of a straight cut one
  stepover wide. The traced passes (DL-0018) and the medial circles (DL-0031) are gone, and
  so are their parameters: *Clearing*, *Open areas* and *Linking move lift height*. Projects
  that set them still open; those values are dropped.
- **Facing, 2D pocket, 2D contour and 2D trace cut their full depth in one pass** unless the
  new *Multiple step downs* option is on (#16). When it is on, a *Step down* row starts at the
  cutting preset's axial depth (ap). These operations no longer show *Axial depth (ap)* with
  the speeds and feeds. Operations in older projects open with the option on, so they keep
  their levels.

### New features

- **Constant-engagement 3D roughing** (#15, #17):
  - Each cut is entered and left along quarter arcs of a new *Lead radius* (1.27 mm by
    default; 0 = none).
  - A last pass along the walls at the allowance takes the films and corner wedges.
  - Links at depth turn tangent to the cut.
  - It chooses between a link at depth and a lift by time, using the machine's rapid rate.
  - Closed areas start from a helix.
- **Vertical leads** (#13):
  - 2D contour and chamfer lead down on to the lead-in arc and up off the lead-out arc, so
    the tool no longer plunges at the lead's start.
  - Parallel, waterline, contour, pencil and steep-and-shallow finishing lead on to and off
    their passes. The constant-Z finishes also get a horizontal lead-in from the air side.
  - New parameters: *Vertical lead-in radius*, *Vertical lead-out radius*, *Horizontal
    lead-out radius* (3D finishes) and *Horizontal lead-in radius* (constant-Z finishes). While they are
    not set, their sizes come from the tool; 0 turns a lead off. A lead that does not fit the
    part is halved up to four times, then removed with a warning.
  - Lead moves use the lead feed. The straight descent above a vertical lead uses the
    plunge feed.
- **Simulation trail** (#5): paths over the simulated stock can be *None*, *All* or *Trail*.
  *Trail* shows only the path the tool has just come along, cut to a length you set. The
  choice is remembered.
- **Run times in the project tree** (#17): each operation shows its estimated run time after
  its name ("3D Rough (1:12)"), and each setup shows the total of its operations. A tooltip
  gives the type, tool, preset, time, moves, lengths and warnings.
- **Toolpath problems at the top of the operation page** (#17): a red box gives the reason a
  toolpath could not be generated, and an amber box lists its warnings.
- **Theme preference** (#17): *Edit > Preferences > General > Theme*: follow the system
  (the default), always light or always dark.
- **Toolpath Display on the toolbar** (#12): *All*, *Selected* and *Hidden* buttons next to
  *Stock*, the same actions as *View > Toolpaths*.
- **Workholding: "Model axis pointing up"** (#7): the template's *Up* field has a new name,
  a tooltip and a place next to the wizard button.
  - *Pick...* takes the direction from a face or edge of the model.
  - The preview draws the up arrow and the model's XYZ triad.
  - An orange warning, with a one-click fix, shows when up disagrees with the jaw tops.
- **F5 with an operation selected** opens the simulation at that operation's start (#17).

### Improvements

- **3D roughing** (#6, #11):
  - Open areas are cut on loops parallel to the part, each corner in one sweep.
  - A flat between two step-down levels gets a partial level that cuts only the stock over
    it.
  - In rest roughing, links at depth cross the backs of earlier cuts. On the test part this
    gave fewer rapids and a shorter run time.
  - Material too small to chase is reported as left standing, and rapids and links keep
    clear of it.
- **Operation page on tabs** (#10): *Cutting*, *Geometry*, *Orientation*, *Heights* and
  *Settings*, with name, comment, type and *Enabled* above them. The tab you last chose
  stays chosen.
- **Tool picker** (#17): an operation's tool list shows the project's tools only, with
  *Select from library…* at the top. In the library, *Use for the operation* copies the tool
  into the project and has the operation use it.
- **One tool library window** (#17): the project's tools and each library on the left, and
  the selected one's tools and holders on the right.
- **Run-time estimates and the command line's listing count rapids at the machine's rapid
  rate** (#15). 10 m/min is used only where the machine gives none.
- **Heights tab** (#17): lists only what is wrong with the heights, in red, instead of their
  values.
- **Translations** (#14, #17): `opencam_en.ts` has all current texts, ready to translate,
  with English plural forms.

### Fixes

- **Regenerate Toolpaths** now really starts afresh (#11). It drops the operation's stored
  toolpaths and empties the simulation cache, so a new build's toolpath is no longer replaced
  by the cached one.
- **Simulation** (#5):
  - The *Part* box had no visible effect. Now it controls the part over both opaque and
    transparent stock.
  - Starting or opening a project while simulating left the app in simulation mode with
    *Close* disabled.
  - Changing *Paths* no longer resets the operation list.
- **Workholding** (#7): an *Up* that is not along a model axis is no longer turned into +Z
  when the template is loaded.
- **Properties** (#10, #17): a tab's rows stay at the top, and a short row label stays on one
  line.
- **Translations** (#17): counts such as "1 warning(s)" now read "1 warning".

### Development

- GUI tests: pop-up list clicks hold under load (#9). New tests cover the simulation trail,
  workholding up, tabs, the project view, toolpath problems and the themes.
- A heap-use-after-free in a strategies test, found by ASan, is fixed (#17).
- `CLAUDE.md`: lint locally before pushing, reply on review comments you address, and bump
  `kToolpathRevision` when toolpaths change (#5, #8, #11).
- `kToolpathRevision` is 28, up from 17 in 0.1.0.
