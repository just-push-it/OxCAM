# DL-0112: Single-point thread mills, corners above the flutes, a probe's lengths from the file

- **Status:** implemented
- **Module:** libs/tooling (`MillGeometry::singlePoint`, `minPitch`, `maxPitch`,
  `Tool::validate`, `toolProfile`, `importFusionTools`), libs/strategies (`threadMill`),
  apps/opencam-gui (`ToolLibraryDialog`, `ImportReportDialog`),
  `schemas/toollib.v4.schema.json`
- **Patent gate:** low. A tool's description (a range of pitches, a revolved outline of lines
  and arcs) and a check of an operation's value against it. No machining method is added.
- **Author(s):** OxCAM contributors

## Problem

Tools imported from exported tool libraries (DL-0110) came in as needing a value although they
are complete (#133):

- A high-feed bull nose end mill is programmed with a corner radius larger than its flute
  length, and an indexable ball end mill's cutting edge ends below the ball's equator.
  Validation required the flute length to cover the corner radius or reach the full diameter.
- A single-point thread mill has one tooth form and cuts any pitch in a range. The file gives
  the range (`TPN`, `TPX`), not one pitch; OxCAM's thread mill had one pitch only.
- A probe's file gives `LB`, the stylus's length below the holder, which the import ignored, so
  the probe had no stylus or overall length.

## Approach

### A corner or ball above the flutes

The two rules are dropped. The profile (preview, simulation, collisions) draws the cutting part
up to the higher of the flute length and the corner radius (a ball: its radius), so the whole
corner or ball is drawn and cuts in the simulation. The flute length stays as set; it is what
the tool states as its depth of cut. A tool must still be as long as its corner or ball.

No existing tool changes: the profile is only higher than before for tools that did not validate.
`kToolpathRevision` is unchanged.

### Single-point thread mills

A thread mill is multi-form (made for its `threadPitch`, as before) or single point
(`singlePoint`), with the finest and coarsest pitch it cuts (`minPitch`, `maxPitch`; positive,
the coarsest not finer). A single-point tool's `threadPitch` is not used anywhere:

- Thread milling takes the pitch from the operation. With a single-point tool and no pitch set,
  or a pitch outside the range (to within a micrometre), generation refuses, naming the pitch and
  the range. The operation's Tool choice must be Single point: a multi-form pass is refused.
  The hole carries no pitch in OxCAM, so the operation is where it is set.
- The post's tool table gives a single-point thread mill no pitch (`madePitch`).
- The editor has a **Thread form** choice for thread mills; single point shows **Finest pitch**
  and **Coarsest pitch** in the tool's unit in place of **Thread pitch**.

Tool library files are version 4: `single_point`, `min_pitch`, `max_pitch` in a thread mill's
geometry, written only for a single-point one. Version 3 thread mills open as multi-form,
unchanged.

### Import

| In the file | In OxCAM |
|---|---|
| `thread mill` with `TPN`/`TPX` and no `TP` | single-point thread mill, its range from the two (the finer the minimum) |
| `thread mill` with `TP` | multi-form thread mill of that pitch, as before |
| `probe`: `LB` | stylus length and stickout; the overall length at least that |
| `probe`: `assemblyGaugeLength`, with a holder | compared with the gauge length the stickout and holder give; a note when they differ by more than 0.01 mm |

In the maintainer's files `TPN` and `TPX` are pitches in the file's unit (0.03125 in for 32 TPI),
and the single-point tools have `NT` 1 where a multi-form one has its tooth count.

A probe's body diameter and trigger offset are not in the file. They get a new probe's
(`makeDefaultTool`, where those values are set), and one note says to check them. It is of a new
kind, **Check**: the tool is usable, with values the file does not give or disagrees on; the
import report lists these after what is left out. The gauge length note is of that kind too.

A tool gets one note for one problem: where a note already asks for a value (a probe without
`LB`), validation's sentences that follow from it (the flute, overall and stickout lengths) are
not listed again.

## Sources

- The tool shapes are elementary geometry, as in DL-0111.
- The import's names and their meanings: the maintainer's exported tool libraries, under
  [IP-POLICY.md](../ip/IP-POLICY.md), "Importing a user's own data", as in DL-0110: three
  single-point thread mills with `TPN`, `TPX` and `NT` 1, one multi-form thread mill with `TP`,
  and a probe with `DC`, `SFDM`, `LB` and `assemblyGaugeLength`.

## Deviations from sources

None.

## Correctness and tests

- tooling: validation and profiles of a high-feed mill and an indexable ball mill; a
  single-point thread mill's range and `madePitch`; save and load, version 3 files.
- import: each case with entries shaped like the maintainer's, the notes per tool.
- strategies: thread milling with a single-point tool in range, at its ends, outside it, without
  a pitch, and multi-form; pocketing a step of the flute length with a high-feed mill.
- sim: that pocket simulated with no shank collision.
- gui.tool_folders: the import report's Check group, the editor's thread form and range.

## Known limitations

- The gauge length is compared for probes only: other tools' holders in these files have not
  been checked against their `assemblyGaugeLength`.
