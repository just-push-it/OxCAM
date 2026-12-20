# DL-0103: Machining boundaries for the 3D strategies

- **Status:** implemented (the input, and the selected faces, selected contours, sketch, part
  silhouette and part bounding box kinds; issue #88)
- **Module:** libs/strategies (`boundaryParams`, `selectsGeometry`, `geometryUseOf`,
  `ZLevelRoughParams::boundary`, `FlatFinishParams::boundary`), libs/document
  (`machiningBoundary`, `planView`, `selectedContours`), libs/cad (`edgeLoops`),
  apps/opencam-gui (`PropertyPanel`)
- **Patent gate:** low (citation only). Clipping toolpaths to a region and offsetting it by the
  tool radius are textbook.
- **Author(s):** OxCAM contributors

## Problem

The 3D finishing strategies could be contained to selected faces (the tool goes where it reaches
them), to the rest stock, or nowhere. 3D roughing had no containment at all: there was no way to
rough one region of a part, or to keep away from one. A machining boundary is a closed region,
seen along the tool axis, that the tool is kept in (or out of). It changes where the tool goes,
never a feed or speed (ADR-0004).

## Approach

**Parameters, on the Geometry tab.** 3D roughing (`zlevel_rough`) and the 3D finishing
strategies (parallel, waterline, contour, flat area, pencil, steep and shallow) take four
parameters, with their defaults in their `ParamDef`s (`ParamPlace::Geometry`):

- **Machining boundary** (`boundary`): None, Selected faces, Selected contours, Sketch, Part
  silhouette, Part bounding box, Stock bounding box (#162).
  Every one defaults to None (#141). Finishing first defaulted to Selected faces, which with no
  face selected is everywhere (what finishing did before boundaries), but a new operation then
  showed the boundary's rows for a boundary that did not exist. Files keep only the values set,
  so since then 3D finishing writes its boundary even while unset (`"none"`), and a finishing
  operation read without one is older: with faces selected its boundary is Selected faces, so it
  generates unchanged; without, it stays unset (None, everywhere, as before)
  (`adoptFaceBoundaries` in `ProjectIo.cpp`). Faces are picked on the Geometry tab only once
  the boundary is Selected faces (or Selected contours): with None the tab shows no face list,
  and the boundary never changes by itself.
- **Containment** (`boundary_tool`): tool inside, tool centred, or tool outside. "Tool outside"
  grows the boundary by the radius plus max(0.05 mm, 5% of it), so the edge of the tool reaches
  all of the boundary. That is exactly the containment the selected faces had, and it is the
  default, so containment to faces is computed as before. The field has a label and no tooltip
  (#373).
- **Boundary offset** (`boundary_offset`): moves the boundary out (positive) or in before the
  containment.
- **Use contact point** (`boundary_contact`, #373): the boundary holds the point where the tool
  touches the part, not the tool; the containment then does not apply. See DL-0129.

The last three show only while a boundary is set, the containment only while Use contact
point is off.

**No outside side (#373).** A third field, **Machine** (`boundary_side`), once chose between
machining inside the boundary and outside it (everywhere else, the strategy's extent without a
boundary minus the region). Outside was dropped: the tool is always kept inside. Project format 4
was not released yet, so the key is not in its schema's vocabulary any more, and reading a file
drops it (`adoptBoundarySides` in `ProjectIo.cpp`). Inside keeps `boundary_tool` as it was, so
the operation cuts as before. Outside would now cut somewhere else, and changing a toolpath
without a word is worse than stopping, so `boundary_tool` becomes empty (`kNoContainment`) and
the file opens with a note naming the operation. Generation refuses that operation ("choose the
machining boundary's Containment"), and its Containment field shows no choice until one is
picked. This is how other older files that now cut otherwise are opened (`adoptLiveTool`):
open, say which operation and why, and let the user decide. Saved operation defaults
(Preferences > Operation Defaults) lose the side at startup (`migrateOperationDefaults`, #409).
A default that machined outside a boundary also loses the boundary: a new operation of that type
starts with none and does not cut inside the area the user meant to keep out of. The window
names those types once. The geometry list shows only while the boundary is Selected faces or
Selected contours (`selectsGeometry`); the picks stay in the operation while another kind is
chosen, so switching back keeps them. All these strategies now
select their geometry as `GeometryUse::Containment`, roughing included; while the boundary is
Selected contours they select `GeometryUse::Contours` instead (`geometryUseOf`): faces and edges,
where one click on an edge takes its whole outline (as for 2D contours), with no side to flip.

**The region** (`machiningBoundary`, in the operation's frame, so an operation with a tool
orientation of its own gets the boundary along its own tool axis):

- Selected faces: the plan view of their triangles (as before).
- Selected contours: closed chains of edges, chained per model (`cad::edgeLoops`), and faces by
  their outer outline (the outer loops of their plan view, so any face will do, flat or not), on
  the part or on a fixture. An open chain is refused, the message naming the gap (from where the
  chain stops to where it began, in the WCS); with nothing selected the operation is refused
  too, since choosing contours and picking none is a mistake, where no selected faces always
  meant everywhere.
- Sketch: the closed profiles of the operation's boundary sketch (DL-0105), mapped from its
  plane.

**Stacking (#373).** The loops of selected contours, and the profiles of a sketch, nest
even-odd (`nestedBoundary`, `geom2d::buildRegions`): each outermost loop is a region, a loop
inside it a hole, a loop inside the hole an island, and so on. Separate loops are separate
regions, all machined. Before, edge chains of one model and sketch profiles already nested, but
face outlines and loops of different models were united, so a face's outline inside another
loop was lost in it instead of making a hole. Loops that touch or cross (within the chord
tolerance) are refused, naming a point where they do: "the selected contours touch or cross at
X.. Y..", or the sketch's profiles. Union used to merge crossing face outlines, which even-odd
nesting cannot read, and picking a face together with the edges round it gives two loops on top
of each other, refused the same way. The containment and the offset apply to the whole region:
with the tool inside, it stays inside the outer loop and outside each hole, and a positive
offset grows the region and shrinks its holes.
- Part silhouette: the plan view of the part mesh's upward-facing triangles (all a closed solid
  needs), united, hairline gaps closed, and only the outer loops kept. The silhouette is the
  part's outline, so a hole through the part is inside it.
- Part bounding box: the rectangle of the part's bounds in the frame.
- Stock bounding box (#162): the rectangle of the stock's bounds in the frame (`stockMeshInWcs`
  in the operation's frame, as the part is): round or hex stock gives its box, not its outline,
  and stock prepared for a dovetail holding its box. With the tool outside, the tool's edge
  covers the stock's full width. A setup whose stock cannot be had is refused: "the setup has no
  stock: set one, or choose another machining boundary". A new choice: the defaults do not
  change, so `kToolpathRevision` stays.

Then it is offset by the boundary offset and the containment. The result is the region of allowed tool-centre positions, the same contract every
finishing strategy's `boundary` already had. With rest machining it is intersected with the
rest region.

**Roughing.** Outside the boundary, tool centres are forbidden exactly as over the part: the
complement of the boundary is united with each level's forbidden region (after the XY allowance).
Everything the clearing derives from that region follows: the material the level takes ends at
the tool's reach from the boundary (the rest stays standing, like the part), and the clearing's
entries, leads, links at depth and travel all keep out of forbidden positions. Ramps and helixes
that do not fit are reported as the clearing already reports them, never cut outside.

**Flat area finishing.** The flats are cut to what the flat bottom reaches from inside the
boundary, and the complement is forbidden, so the passes and the entries from the side stay in
it. On selected faces this keeps the side entries within the tool's reach of the faces, which
they were not before: that changes existing toolpaths, so `kToolpathRevision` is 39.

**Empty.** A boundary that leaves nothing (inside containment on a region narrower than the
tool, say) gives an empty toolpath with a warning. Selected faces whose plan view is empty (walls
seen from above) keep each finishing strategy's old behaviour: waterline then goes everywhere
between the faces' heights.

## Sources

None beyond textbook region clipping and offsetting (geom2d).

## Deviations from sources

None.

## Correctness and tests

- `[strategies][clearing][boundary]`: 3D roughing of a boss contained to a box on one side; every
  sampled point under the stock top lies in the box, and the cut reaches out to it.
- `[document][generate][boundary]`: roughing in the part's box shrunk by 20 mm with the tool
  inside (every point under the stock top at least the radius inside it, the pocket roughed); in
  the silhouette with the tool's centre on it; a finishing boundary that leaves nothing warns;
  flat area finishing in the box shrunk by 20 mm finishes the top face and the pocket floor, the
  tool's centre in the box.
- `[document][generate][boundary]`, the stock's box (#162), a block in stock 10 mm larger: with
  the tool's centre on it roughing reaches past the part's box out to the stock's; with the tool
  outside the tool's edge reaches the stock's edge; a round
  bar gives its box (roughing reaches past the bar's outline offset in, within its box offset
  in); an operation turned to cut from the front gets the box along its tool axis (the stock's
  X and Z extent); a setup without stock is refused with the message.
- `[strategies][params]`: the catalogue's defaults, places and `selectsGeometry`.
- `[document][generate][boundary]`, selected contours: the pocket's rim edges, or its floor
  face by its outer outline, keep roughing with the tool inside to the pocket, which it roughs to
  the floor; half the rim is refused naming the gap; no contours is refused.
- `[document][boundary][containment]` (#373), every strategy with a boundary: each containment
  at offsets 5, 0 and -5 on the part's box, and each other source; stacked boundaries (two
  nested loops, three levels, two separate loops, two loops one with a hole, edges round a face)
  with each containment, and two nested loops at offsets 5 and -5. No point of any move under
  the stock top goes past what the containment allows, measured from the even-odd region; where
  the strategy cuts all over (roughing, parallel, flat area), each region is cut. Crossing
  sketch profiles, and a face picked with its own edges, are refused. An older project with
  `boundary_side` opens with one note for the operation that machined outside, keeps the inside
  one's containment, refuses to generate the outside one until a containment is chosen.
- GUI (`gui.boundary_*`, on the Debian VM): the Geometry tab shows the boundary, its other
  parameters only while one is set, and the geometry list only for Selected faces or contours.

## Known limitations

- The boundary is not drawn in the 3D view yet.
- The silhouette tessellates the whole part; large meshes take a moment to unite.
- Links above the stock (rapids at the retract height) may cross outside the boundary; nothing is
  cut there.
