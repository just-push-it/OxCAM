# DL-0096: Stock from a model, and placing models relative to each other

- **Status:** implemented
- **Module:** libs/document (`StockKind::Model`, `resolveStock`, `stockMeshInWcs`,
  `latheGeometry`, `ModelPlacement`), apps/opencam-gui (setup page stock, model page placement)
- **Patent gate:** low (citation only). Rigid motions and bounding boxes.
- **Author(s):** OxCAM contributors

## Problem

Stock could only be a box, a cylinder, a tube, or what an earlier setup left (DL-0038, DL-0044).
Castings, forgings, weldments and blanks machined elsewhere are none of those: the toolpaths cut
air, or worse, assume no material where there is some. Lining such a model up with the part also
needs more than typed origin coordinates.

## Approach

**Stock from a model.** A setup's stock can be a model of the project (`Stock::model`). The model
is imported like any other (STEP; its B-rep stays the geometry source) and stays where its
placement (`ModelEntry::placement`) puts it, so the setup page has no size or position fields for
it. Any number of setups may use the same model. It may not be the setup's part or one of its
fixtures (`Project::validate`, `resolveStock` refuses it).

- `resolveStock` gives a `StockShape` of kind Model: the model and its project-frame box. Box
  consumers (the WCS origin's stock box, the setup page's stock size) use the model's box along
  the axes they need, measured on the model itself (`Document::modelBounds`, DL-0143).
- `stockMeshInWcs`, which the simulation's initial stock, rest machining's in-process stock
  (`stockBeforeOperation`), the workholding's closing onto the stock and the placement dialog all
  start from, meshes the model's B-rep (chord deflection 0.01 mm) where it is placed. The dexels
  are cast through that mesh as through a box's.
- Toolpaths that use the stock's outline and top (facing, stock-top heights) take the plan view
  of the mesh's points and their highest and lowest Z in the WCS (`stockInWcs`). A 4th-axis
  setup's stock radius is the mesh's largest radius about WCS X.
- Lathe setups turn the model about the spindle axis: its exact axial profile when it is the same
  all round (`cad::turnsAboutZ`), otherwise its silhouette about the axis (`cad::axialEnvelope`,
  DL-0128), with a warning.
- **In-process stock carries on.** A later setup with *From earlier setup* resolves to its source's
  stock, here the model, and then carries what the earlier setups cut, exactly as after a box
  (`carryEarlierSetups`, `resampleStock`). Nothing new is needed beyond the mesh.
- The toolpath and simulation keys already hold every model and its placement, so moving the stock
  model regenerates what depends on it.
- In the view the stock model is drawn see-through in the stock colour, not as a part, and is
  hidden while simulating (the simulated stock replaces it). The setup's part list leaves out
  models used as stock, and operation geometry cannot be picked on it.

**Placing models relative to each other (every model).** The result of each tool is an ordinary
placement (origin and orientation), shown and edited as numbers: origin X, Y, Z and the
orientation as turns about the project X, then Y, then Z axis (R = Rz Ry Rx; `placementAngles`,
`withPlacementAngles`).

- **Align** (`alignedPlacement`, `alignModel`): a face, edge or vertex picked on the model, then one
  on another model, read from the exact B-rep (`cad::datumGeometry`) as a plane (flat face: centre
  and outward normal), a line (straight edge, or a round face's axis), a circle (circular edge:
  centre and axis) or a point. First the model turns about its picked point by the smallest turn
  that makes a face oppose a face (or face the same way, *flip*), or an edge or axis parallel to
  an edge or axis (the nearer way, or the other with *flip*); other pairs do not turn. Then it
  moves the least that makes them coincide: onto a plane along its normal only, onto a line
  across it only, onto a circle's centre or a point fully. This is the behaviour of assembly
  mates: the directions left free stay where they were, so further alignments or typed numbers
  can set them. The offset moves it on along the target face's normal (away from it), a circle's
  axis, a picked point's face normal, or else the moving face's inward normal.
- **Turn** (`rotatedPlacement`): about the project X, Y or Z axis through the model's box centre,
  by 90° or a typed angle.
- **Offset from another model's side** (`offsetFromSide`): along one project axis, the model's min,
  middle or max side at the other model's same side plus an offset (outwards for min and max), the
  same idea as a box stock's side offsets but between two models' boxes.

## Sources

- J. J. Craig, *Introduction to Robotics: Mechanics and Control*, 3rd ed., Pearson, 2005. ISBN
  978-0201543612. Chapter 2: fixed-angle (X-Y-Z) representation and its inverse, including the
  degenerate case at ±90°.
- The smallest rotation between two unit vectors (axis a × b, angle atan2(|a × b|, a · b)) is
  standard vector algebra.

## Deviations from sources

None. At ±90° about Y only the sum or difference of the X and Z turns is known; the X turn is
taken as 0.

## Correctness and tests

- `tests/unit/document/ProjectTest.cpp`: model stock resolves to the model's box, a *From earlier
  setup* stock resolves to it, several setups share one; validation refuses a missing model, the
  part or a fixture as the stock; the stock and the model's placement round-trip through the
  project file (schema-checked).
- `tests/unit/document/SimulateTest.cpp`: a setup's simulation and rest-machining stock start from
  the model (its volume, not a box's); facing removes what lies above the part; the next setup
  with *From earlier setup* starts from what the first left of the model stock, in its simulation
  and in its toolpaths' stock; moving the model changes the simulation key.
- `tests/unit/document/LatheStockTest.cpp`: a lathe setup's model stock is the model's profile.
- `tests/unit/document/ModelPlacementTest.cpp`: face, edge, circle and point alignment with offsets
  and flip; turns, angles (gimbal lock included) and side offsets; alignment of two imported
  models on their exact faces, and the placement read back from the file.
- `tests/gui` (`gui.model_stock`, `--model-stock-test`): the setup page makes an imported model
  the stock, its lists leave the part and the stock model out where they must, the view shows it
  as stock; on the model page a typed rotation turns it and Offset from puts its top 2 mm above
  the part's, the placement still shown as numbers. Picking faces in the view for Align is not
  driven there; its math is in the unit tests.

## Known limitations

- The stock mesh is made each time the stock is needed (no cache); large castings cost some time
  per simulation.
- A lathe stock model that is not round turns to its silhouette about the axis (DL-0128; it was
  approximated from below by its sections through the axis until #386), with a warning.
- Project files are version 2 (`schemas/project.v2.schema.json`; version 1 files open
  unchanged): a build that read a model stock as something else would change the stock silently,
  so older builds refuse version 2 files instead. No existing project's toolpaths change.
