# DL-0141: Drilling's cycle is set by the user

- **Status:** implemented
- **Module:** libs/strategies (drilling), libs/document (reading earlier files)
- **Patent gate:** low (canned cycles)
- **Author(s):** OxCAM contributors

## Problem

Drilling's Cycle was "Automatic" by default. It chose the cycle from the tool, the Dwell and each
hole's depth, so one operation could peck some holes and drill others, and the Cycle field said neither.

## Approach

"Automatic" is gone, and generating never chooses or changes a cycle: every hole of an operation gets
the one in the field, whatever its depth and the tool.

Picking a tool sets the field (`setCycleForTool`) when the operation had none, or one of another type:
Tap for a tap, Bore / ream for a reamer or a boring bar, Drill for any other. With another tool of the
same type the cycle stays, one the user chose included. A new operation's first tool is picked the
same way. A cycle given together with the tool, by a command or as the user's own default for the
operation type, wins. Editing a tool in the project or a library is not picking it.

A drilling operation of an earlier file, with Automatic stored or none (the default then), gets the
cycle Automatic chose, when the project is opened (`earlierDrillCycle`):

- a tap: Tap; a reamer or a boring bar: Bore / ream;
- any other tool with a Dwell: Drill with dwell;
- otherwise Peck when any of its holes is deeper than 3 times the tool's diameter, else Drill.

An operation with holes on both sides of that depth drilled some and pecked others. It pecks them all
now, and one message in "Check these operations" lists the operations this happened to. The others cut
as they did and are not named.

The depths need the model, so reading the file only marks the operation (`kEarlierAutomaticCycle`) and
`Document::open` resolves it. An operation whose holes cannot be told was refused before too, and gets
Drill.

**File format.** The project format is version 7. Without a new version a missing cycle in a file saved
by a build with version 6 would be read as Drill, where that build meant Automatic. Raising it again
for the same release departs from ADR-0002's rule of one raise for each, on purpose.
