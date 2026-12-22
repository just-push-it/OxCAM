# DL-0124: Manual inspections

- **Status:** proposed (#307)
- **Module:** libs/document (`Inspection`, the `characteristic` and `inspected_part` commands,
  the project file), apps/opencam-gui (the Inspection item and page, the part dialog, the PDF
  writer)
- **Patent gate:** low; an inspection plan and a measurement record are what any quality
  department keeps on paper or in a spreadsheet
- **Author(s):** OxCAM contributors

## Problem

A part that comes off the machine is measured before it is accepted: some of its sizes, with a
gauge chosen for each, against the drawing's tolerances. Users keep that list on paper or in a
spreadsheet, apart from the model they programmed. The model already knows the sizes.

Inputs: an inspection plan made of **characteristics**, each on features picked on the model,
with how it is measured, a nominal size and a tolerance; and for each **part** made, its
identifier, the date, the inspector and a measured value for each characteristic.

Outputs: pass or fail for each value as it is entered, a pass/fail for each part, and the plan
with the results exported as a PDF and as a CSV file.

Invariants:

- **The nominal is a value the user sees and can change.** It is taken from the model when the
  features are picked (or the type changes), and typed over freely after that; nothing changes it
  behind the user's back afterwards.
- **A value is in or out, nothing in between.** Pass is `lower ≤ value ≤ upper`, the limits
  included, compared in millimetres (degrees for an angle) with a margin of 1e-9 for the
  rounding of a value typed in inches.
- **Undo and save as any edit** (ADR-0002, ADR-0010): every change is a command of the project,
  one undo step, saved in the project file.

In-machine probing (`probe_*` operations, ADR-0008) is out of scope.

## Approach

### Data model

`Project::inspection` (one plan per project, `Inspection`) holds two lists:

```
Inspection
  characteristics: Characteristic[]
    id         uuid
    number     int ≥ 1, the balloon number; a new one takes the highest + 1
    type       diameter | radius | distance | angle | note
    features   ShapeRef[0..2]   (DL-0005)
    nominal    mm (degrees for an angle)
    tolerance  { form: symmetric | deviations | limits, plus, upper, lower }
    method     free text ("micrometer", "pin gauge", what to look at for a note)
  parts: InspectedPart[]
    id         uuid
    serial     text (part or serial number)
    date       yyyy-mm-dd
    inspector  text
    values     [{ characteristic: uuid, value: number } | { characteristic: uuid, accepted: bool }]
```

The characteristics are kept in the order they were added and shown by number. Numbers are not
required to be different from each other (a renumbering swaps two in one step in the GUI, which
two commands could not do one after the other if the project refused duplicates); the export
lists them by number, then by their order.

Every part is kept until the user deletes it, so a batch's results stay in the project and can
be exported later. A part's values are checked against the plan as it is now: a tolerance
changed after a part was recorded changes that part's results. Removing a characteristic removes
its values from the parts.

### Feature references

A characteristic's features are `ShapeRef`s, exactly as operations keep their geometry (DL-0005):
a face, an edge or a vertex of any model of the project (the part, a fixture, a stock model),
with its index hint and signature, found again after a re-import. A hole is picked by its wall
(a cylindrical face). The GUI picks them in the 3D view with the panel's pick buttons, one
feature per button, as a height or an axis is picked.

### Measurement types and nominals

The list below is a first choice, for the maintainer to review. The feature count is what the
editor offers; a type with fewer features than it reads a nominal from simply has no model
nominal (the user types it).

| Type | Features | Nominal from the model |
| --- | --- | --- |
| Diameter | 1: a cylindrical face, a circular edge, a sphere | 2 × radius |
| Radius | 1: as Diameter | the radius |
| Distance | 1 (a hole's wall) or 2 | 1: the cylinder or cone's length along its axis (the hole's depth); 2: see below |
| Angle | 2 | see below |
| Note | 0 or 1 | none; the result is accepted or not |

Each feature is reduced, in the project frame (its model's placement applied), to a **plane**
(a planar face: its centroid and outward normal), an **axis** (a cylinder or cone's axis, a
circle's centre and normal, a line edge) or a **point** (a sphere's centre, a vertex), from
`cad::subShapeGeometry`. Then:

- **Distance** between two planes: along the first one's normal, when they are parallel (within
  1e-6 in their normals' cross product); between a plane and a point, or a circle's centre: from
  the plane to the point along its normal; between a plane and an axis or line parallel to it:
  from the plane to the line along its normal; between two parallel axes: the distance between
  the lines; between an axis and a point: from the point to the line; between two points: their
  distance. Anything else (two planes or axes at an angle, an axis that crosses the plane, axes
  that cross) has no nominal: a line that crosses a plane is at no one distance from it, and the
  axis's point is only where the face happens to start.
- **Angle** between two planes: the angle between the faces as on the part, 180° minus the angle
  between their outward normals; between two axes or lines, or a plane and an axis: the acute
  angle between their directions (for a plane, between the axis and the plane). Degrees.

A free-form surface or curve has no model nominal.

### Tolerances

`symmetric`: `nominal ± plus`. `deviations`: `nominal + upper` and `nominal + lower`, both signed
(`+0.05` and `-0.02`, or `+0.05` and `+0.02` for a fit). `limits`: `lower` and `upper` are the
limits themselves, kept when the nominal changes. The limits of every form are computed by one
function (`toleranceLimits`), which the pass/fail, the GUI, the PDF and the CSV use. Changing the
form in the GUI keeps the zone: the new form's values are made from the old limits
(`toleranceInForm`), and a form that cannot give back the same limits, to the last bit, is not
offered: a ± of a zone that is not centred on the nominal, or deviations that round a limit (a
nominal far from its limits). Changing the form never changes which values pass.

### Default tolerances (#436)

A characteristic added in the GUI starts with the user's default tolerance for its type
(Preferences > Inspection Tolerances: ± or deviations for each measured type, kept in mm or
degrees, ±0 as shipped). Limits are sizes, so they are not offered as a default for any nominal.
Nothing is copied from the characteristics already in the plan (the maintainer's decision).

Choosing another type for it brings that type's default in the same undo step, while it is new:
until its tolerance (a value or the form) is edited, or another characteristic is shown or added.
The panel keeps that, not the project: a reopened project has no new ones. After that nothing but
the user changes its tolerance (ADR-0013), and existing characteristics never follow a preference.

The defaults are the GUI's. `characteristic.add` stores what it is given and reads no preference,
so that a script does the same on every computer.

### Units

Lengths are kept in millimetres and angles in degrees (the file's unit for an angle the user
types, as an operation's `_deg` fields; nothing is computed from them). The GUI, the PDF and the
CSV show lengths in the project's display unit and angles in degrees.

### Commands and undo

Two kinds of items of the project, each by the item commands of ADR-0010 phase 5 (as snippets
and posts): `characteristic.add`, `characteristic.set`, `characteristic.remove` and
`inspected_part.add`, `inspected_part.set`, `inspected_part.remove`, with their `fields` in the
file's form below, merged in (RFC 7386). A characteristic is named by its id or its number,
a part by its id or its serial. `characteristic.add` and `.set` also take `features`, geometry ids
(`part@3f9a1c:f12`, ADR-0010 section 2), in place of the features' file form. A characteristic
whose features or type a command changes, without giving its nominal, takes its nominal from the
model (when the type gives one); the GUI makes the same nominal before it commits, so its change
runs as these commands exactly (`applyChange`). The checks: a type, form and date of the lists
above, at most two features, a number from 1 to 1,000,000, values only for characteristics of
the plan, a numeric value for a measured type and `accepted` for a note, and no field the file
form does not have (a misspelt one is refused, naming it). A type changed to one that takes the
other kind of value (a note, a measured type) drops the parts' values it does not take, in the
same step. A file whose parts do not fit the plan this way, or with an id twice, does not load.

`characteristic.remove` removes the characteristic's values from the parts. `model.remove`
removes the features on that model from the characteristics (their nominals stay).

### Project file

`"inspection"` at the top of `project.json` (project format 4, `project.v4.schema.json`: the
version 0.5.0 raised for the fields added since 0.4.0, ADR-0002's amendment), written only when
the plan has a characteristic or a part:

```json
"inspection": {
  "characteristics": [
    {"id": "…", "number": 1, "type": "diameter", "features": [{shapeRef}],
     "nominal": 10.0, "tolerance": {"form": "symmetric", "plus": 0.02}, "method": "pin gauge"}
  ],
  "parts": [
    {"id": "…", "serial": "SN-001", "date": "2026-12-17", "inspector": "AL",
     "values": [{"characteristic": "…", "value": 10.012}]}
  ]
}
```

A tolerance writes only its form's values (`plus` for symmetric, `upper` and `lower` otherwise).

### GUI

- An **Inspection** item in the project tree, after the setups, always there (it is where a plan
  is started). Its page has two tabs:
  - **Plan**: the characteristics in a table (number, type, nominal, tolerance, method), with
    buttons to add and delete one. The selected row's fields are under the table: number, type,
    feature pick buttons, nominal, tolerance form and values, method. The selected row's features
    are highlighted in the 3D view.
  - **Parts**: the recorded parts in a table (part, date, inspector, result), buttons to record
    a part, edit and delete one; **Export PDF…** and **Export CSV…**.
- **Record Part** opens a dialog: part, date (today), inspector (the last one used in the
  project), and a table of the characteristics with their limits, the measured value and its
  result, shown as the value is typed. A note's value is chosen (pass or fail). OK records the
  part as one undo step.

No other text: no captions, hints or tooltips beyond the fields above (CLAUDE.md).

### PDF

`PdfReport` (apps/opencam-gui), small and shared with the setup sheets (#308): an HTML string in
Qt's rich-text subset is laid out by `QTextDocument` and printed with `QPdfWriter`, A4 or Letter
by the locale, with the page number at the foot of each page. No new dependency.

The inspection report: the project's name and the date; the plan (number, type, features,
nominal, lower and upper limits, method); then one table per part (part, date, inspector, then
number, nominal, limits, measured value, pass or fail) and the part's result. A numbered picture
of the model is left for later (it needs an off-screen render of the view with balloons).

### CSV

`inspectionCsv` (libs/document): RFC 4180 (comma separated, fields with a comma, a quote or a
line break quoted, quotes doubled), UTF-8 with CRLF line ends, one header row, then one row per
characteristic per part, parts in their order, characteristics by number:

```
part,date,inspector,number,type,method,nominal,lower,upper,unit,measured,result
```

Numbers in the display unit (`mm` or `in`, `deg` for an angle) with a `.` decimal point,
whatever the locale, with every digit the value has: the shortest decimal that reads back as the
same number, with at least 3 decimals in mm, 4 in inches and 2 in degrees. So two values that
differ read differently, and a value just past a limit reads past it.
`result` is `pass`, `fail` or empty when no value was recorded. The part, inspector and method
start with a `'` when they would start with `=`, `+`, `-`, `@`, a tab or a return, which a
spreadsheet would run as a formula; spreadsheets read the `'` as "this is text" (the OWASP advice
on CSV injection). This is the one departure from plain RFC 4180 text: a program that reads the
CSV as data sees the `'`.

## Sources

- ISO 286-1 (limits and fits), for the deviation form of a tolerance (upper and lower deviation).
- RFC 4180, *Common Format and MIME Type for Comma-Separated Values (CSV) Files*, 2005.

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/document/InspectionTest.cpp` (`[inspection]`): the limits of each tolerance form;
  pass and fail at and past the limits; the nominals from a model's faces and edges (a hole's
  diameter, two parallel faces' distance, a distance on one hole's wall (its depth), a face
  angle); the file round trip; the commands (add with geometry ids, set by number, the nominal
  from the model, remove cascading to the parts' values, refusals); undo; `applyChange` making
  the GUI's change; the CSV text.
- `tests/gui` (`oxcam-gui-test --inspection-test`): the Inspection item, adding a characteristic,
  picking its feature, recording a part and the PDF written; `--inspection-defaults-test`: the
  preferences in inches and mm, and the tolerance a new characteristic starts with, with undo.

## Known limitations

- One plan per project.
- No numbered picture in the PDF yet.
- A part is judged against the plan as it is now, not as it was when it was recorded.
