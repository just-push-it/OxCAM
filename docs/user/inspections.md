# Inspections

An inspection plan lists what to check on a finished part: a numbered list of sizes and notes,
each on faces or edges of the model, with its nominal, its tolerance and how to measure it. You
record each part you measure against the plan, and OxCAM says whether each value passes. The
plan and every recorded part are saved in the project, and you can export them as a PDF or a
CSV file
([DL-0124](https://github.com/just-push-it/OxCAM/blob/main/docs/design-log/0124-manual-inspections.md)).

Every project has an **Inspection** item in the project tree. Select it to open its page in the
Properties panel, with two tabs: **Plan** and **Parts**.

## The plan

The **Plan** tab lists the characteristics by number, with their type, nominal, tolerance and
method. **Add** adds one, numbered one past the highest, and selects it. **Delete** removes the
selected one, along with the values the recorded parts have for it.

A new characteristic starts with the tolerance set for its type in
[Preferences](preferences.md#inspection-tolerances). Choosing another type for it brings that
type's tolerance, until you edit its tolerance or select another characteristic; from then on its
tolerance changes only when you change it.

The fields under the list belong to the selected characteristic:

| Field | What it does |
| --- | --- |
| **No.** | Its number on the drawing. Giving it a number another characteristic has swaps the two. |
| **Type** | **Diameter**, **Radius**, **Distance**, **Angle** or **Note**. See [Types](#types). |
| **Feature**, **Feature 2** | The faces or edges it is measured on. **Feature 2** shows for a distance and an angle. The ✕ next to a feature takes it off. |
| **Nominal** | The size it should be. Picking the features fills it in from the model, where the model gives one; you can type over it. |
| **Tolerance** | **±**, **+/−** (an upper and a lower deviation) or **Limits** (the upper and lower sizes themselves). |
| **±**, or **Upper** and **Lower** | The tolerance's values, in the project's length unit, or in degrees for an angle. |
| **Method** | How to measure it: a gauge, a fixture, what to look at. |

A note has no nominal or tolerance: on a part it passes or fails.

While a characteristic is selected, its features are highlighted in the 3D view, and it is drawn
there as a dimension with its nominal on it: a line between two features, Ø or R across a round
feature, an arc for an angle.

### Picking the features

Click **Pick** next to **Feature** and click a face or edge in the 3D view. When the type takes
a second feature, the same Pick then waits for it, so a distance or an angle takes two clicks
after one press. Press ++esc++ after the first click to keep just that one. Pick always waits
for a new click: a face already highlighted in the view is not taken.

A hole is picked by its wall. Features can be on any model of the project.

### Types

| Type | Features | Nominal from the model |
| --- | --- | --- |
| **Diameter** | A cylindrical face, a circular edge or a sphere | Its diameter |
| **Radius** | The same | Its radius |
| **Distance** | Two features, or one hole's wall | Between two parallel faces, a face and a point or a parallel axis, two parallel axes, an axis and a point, or two points. On one hole's wall (a cylinder or a drill point's cone), the hole's depth along its axis |
| **Angle** | Two faces, edges or axes | Between two faces, the angle as it is on the part; between two axes, or a face and an axis, the acute angle |
| **Note** | One, or none | None. Use it for a visual check or a thread gauge |

Where the model gives no nominal (two faces at an angle for a distance, a free-form surface),
type it in.

To check a hole's depth, add a **Distance**, click **Pick** and click the hole's wall, then
press ++esc++.

### Tolerances

With **±**, a value passes from the nominal minus the tolerance to the nominal plus it. With
**+/−**, **Upper** and **Lower** are added to the nominal, each with its sign: +0.05 and −0.02,
or +0.05 and +0.02 for a fit. With **Limits**, **Upper** and **Lower** are the sizes themselves
and stay put when the nominal changes.

Changing the form keeps the same limits. A form that cannot give the same limits is greyed out
in the list, such as **±** for a zone that is not centred on the nominal.

## Recording parts

The **Parts** tab lists the parts recorded, with their part number, date, inspector and result.
**Record Part…**, greyed out while the plan is empty, opens a dialog for the next part:

- **Part**: the part or serial number.
- **Date**: today for a new part.
- **Inspector**: the last part's, to start with.
- A row for each characteristic, with its nominal, lower and upper limits and unit. Type each
  measured value under **Measured**, or choose **Pass** or **Fail** for a note. The row's result
  shows as you type.

**OK** records the part as one undo step. A blank value stays blank; a value that is not a
number keeps the dialog open at that field.

A part's result is **Fail** when any value fails and **Pass** when every characteristic of the
plan passes. A part with values still missing and none failing has no result yet.

Double-click a part, or select it and click **Edit…**, to change its values. **Delete** removes
it. A part is checked against the plan as it is now, so a tolerance you change afterwards
changes the results of the parts already recorded.

## Exporting

On the **Parts** tab:

- **Export PDF…** writes the plan (each characteristic's number, type, feature, nominal,
  tolerance, limits, unit and method), then each part with its date, inspector, result and
  values.
- **Export CSV…** writes one row per characteristic per part, with the columns `part`, `date`,
  `inspector`, `number`, `type`, `method`, `nominal`, `lower`, `upper`, `unit`, `measured` and
  `result`. It needs at least one recorded part.

Lengths are in the project's display unit, angles in degrees.

## Agents

[AI agents](ai-agents.md) edit the plan with `characteristic.add`, `characteristic.set` and
`characteristic.remove`, record parts with `inspected_part.add`, `inspected_part.set` and
`inspected_part.remove`, and read it all with `inspection.get`.
