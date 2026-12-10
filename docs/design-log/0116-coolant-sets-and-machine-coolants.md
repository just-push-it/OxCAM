# DL-0116: Coolant: basic coolants, sets, the machine's coolants and the operation's

- **Status:** implemented (#193)
- **Module:** libs/tooling (`Coolant`, `CoolantSet`), libs/machine, libs/document, libs/post,
  the built-in posts
- **Patent gate:** low (citation only); coolant on/off codes are common machine-tool practice
- **Author(s):** OxCAM contributors

## Problem

A cutting preset had one of five coolants (off, flood, mist, air, through the tool). An
operation could not change it, the machine did not say which it had, and nothing stopped a
program from asking a machine for a coolant it lacks: a post silently wrote "coolant off" for one
it had no code for. Machines also run combinations (flood with coolant through the spindle, air
blast with extraction), which one value cannot say (#193).

## Approach

**Basic coolants.** Off, Flood, Mist, Air blast, Through spindle, Air through spindle, MQL and
Vacuum (chip or dust extraction). The stored names of the first five are unchanged (`off`,
`flood`, `mist`, `air`, `through_tool`); the new ones are `air_through_spindle`, `mql` and
`vacuum`.

**A coolant setting is a set** of basic coolants (`tooling::CoolantSet`), none for off. Every
place that held one coolant holds a set: a preset's coolant, the toolpath's, the NC program's.
In files a set of none or one is a name, as before, and a set of two or more an array of names,
so files with one coolant read and write exactly as they did.

**The machine's coolants.** A machine lists the basic coolants it has and its **custom coolant
groups**: a name for a set of its basic coolants that it runs together ("Flood + TSC"). Its
coolant options are off, each basic coolant and each group's set. A combination is an option
only as a group: a machine with flood and mist may not run both at once, and a group is where the
user says it can, and what they call it. A machine file without coolants (one from before
version 19) has flood, mist, air blast and through the spindle, the coolants the posts had codes
for, and no groups: nothing is invented for the new types.

**Presets** are not tied to a machine: a preset's coolant is any basic coolant or set of them.

**The operation's coolant** is its preset's until the operation changes it, which is an override
like the other preset values (`PresetOverrides::coolant`, cleared by Reset to preset). The
editors offer the setup's machine's options and call a set by its group's name where a group has
it.

**Refusal, not substitution** (in the spirit of ADR-0004). An operation whose coolant is not one
of its setup's machine's options is refused, naming the operation, the coolant and the machine,
and where to change it. The check is on the toolpath, when it is taken from the cache or made
(`checkCoolant`): the machine is not part of the toolpath's key, so a toolpath made before the
machine changed is refused as well, and generating, simulating and posting all refuse it.

**Posts.** The NC program (version 9) gives an operation's and a coolant instruction's set as
`coolants`, the names in a fixed order, and keeps `coolant` as one string (`"off"`, a name, or
the names joined with `"+"`) for posts written before. The order is the table's: flood, mist, air
blast, through the spindle, air through the spindle, MQL, vacuum. Flood comes first and
extraction last; what flows through the spindle comes after what flows around the tool. A post
turns them on in that order and off when a later instruction leaves one out (and at the end).
The Fanuc base writes each one's `coolantCodes` code, with `off` first when one that was on is
left out, and refuses a coolant it has no code for (it used to write `off` for it). The Haas mill
post turns each off with its own code and has M73/M74 for air through the spindle (the tool air
blast); both refuse MQL and vacuum, which their controls have no common code for. Posts may
still map a coolant to another code (ADR-0004 amendment).

**Commands.** `operation.set` takes `preset_overrides.coolant` (a name, names joined with "+", or
an array; null for the preset's), refused unless it is one of the machine's options.
`operation.get` gives the operation's coolant, its name on the machine and whether the machine
has it; `setup.get` the machine's coolants, groups and options; `setup.machine_coolant` sets the
machine's basic coolants and groups.

**Editors.** The machine library dialog has a Coolant box: a checkbox for each basic coolant
the machine has, and a table of its groups (a name, then a checkbox for each basic coolant). The
cutting preset dialog chooses the preset's coolants with checkboxes, none for off. The Cutting tab
of an operation has a Coolant list of the machine's options, a group by its name; a choice that
differs from the preset's is the operation's own and shows Reset to preset. A coolant the machine
does not have stays shown, marked as not on the machine, with the refusal under it.

## Alternatives considered

- **More values of one enum** (flood-and-through-spindle as its own coolant): every machine's
  combinations differ, and a fixed list would never hold them.
- **Any set a machine's basic coolants allow**: says nothing about which combinations the
  machine can run together, and leaves them without the names the shop uses.
- **Falling back to a coolant the machine has**: a substitute the user did not choose.

## Consequences

- Tool library files are version 6 and machine files version 19; older files read unchanged.
- The Fanuc base's output changes only where one coolant follows another without off between:
  it now turns the first off (`off`) before the second goes on.
- No toolpath changes: `kToolpathRevision` stays.
