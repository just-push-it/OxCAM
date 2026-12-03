# DL-0097: Live tool, on the operation and on the tool

- **Status:** implemented
- **Module:** libs/tooling (`Tool::live`), libs/strategies (`kLiveToolKey`), libs/document (`assignTool`,
  `liveDrive`, `adoptLiveTool`), apps/opencam-gui (`PropertyPanel`, `ToolLibraryDialog`, `MainWindow`)
- **Patent gate:** low (citation only). A user interface setting; no algorithm.
- **Author(s):** OxCAM contributors

## Problem

Drilling, tapping and boring on a lathe chose what turns with a **Tool drive** list on the Settings tab (DL-0063):
*Spindle: the part turns* or *Live tool: the tool turns*. It sat away from the tool it depends on, and whether a tool is
driven is a fact about the tool in the turret: a drill in a live holder is used live by every operation that takes it
(issue #44).

## Approach

**On the operation:** a **Live tool** checkbox on the **Cutting** tab, next to the tool. Checked, the tool turns and the
part stands still; cleared, the spindle turns the part. Everything else is as in DL-0063: a live tool goes to the holes
picked, as a drill on a mill does, with no automatic selection; the spindle drills on its axis.

**On the tool:** the tool library has a **Live tool** checkbox on each rotating tool (`live` in the tool's JSON, written
only when on; absent in every older file, which reads as off).

**How the two meet (ADR-0004).** The tool's value is copied into the operation when the operation takes the tool:
a new operation, or a change of tool on the operation's page or from the tool library window (`assignTool`, which also
gives the tool's first cutting preset, as before). From then on the operation's checkbox is the value, shown where it is
set, and the output uses exactly it. Editing the tool in the library later leaves the operations that already have it
as they are: a parameter that followed the tool silently (as `ParamDef::toolDefault` sizes do) would change what
existing operations cut without the user looking at them. Swapping the tool takes the new tool's value, like its preset.
Changing an operation's type keeps its tool and its value. The Live tool is left out of Edit > Preferences > Operation
Defaults: the tool sets it.

**Older files.** The parameter was `"drive"`: `"spindle"` (the default) or `"live"`. On load (`adoptLiveTool`, any
version, as the other renamed parameters are adopted) `"live"` becomes `"live_tool": true` and `"drive"` goes; a spindle
or no setting at all stays off. Every operation turns as it did, so the toolpaths are the same and `kToolpathRevision`
does not change. The project format stays at version 2.

## Sources

- DL-0063 (holes with a live tool); ADR-0004 (the output is what the user sees).

## Deviations from sources

None.

## Correctness and tests

`ProjectTest`: "an operation takes its tool's Live tool" (a new tool and a swap copy the tool's value; the operation's
own choice stands; strategies without the setting get none); "older files' Tool drive becomes Live tool" (versions 1 and
2: live stays live, spindle and unset stay off). `LibraryIoTest`: the tool's `live` round-trips and reads off when
absent. `LatheHoleTest`: the refusals name the Live tool. GUI checks `gui.lathe_live_panel` (Live tool on Cutting, no
Tool drive) and `gui.lathe_live_panel_spindle` (cleared on Cutting, refused).

## Known limitations

An operation whose type is changed to drilling, tapping or boring keeps its tool without taking the tool's Live tool;
choosing the tool again sets it.
