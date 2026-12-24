# DL-0144: Parallels in a vise

- **Status:** implemented
- **Module:** libs/document (workholding templates, setups, `setup.workholding`), apps/opencam-gui
  (Workholding Library, the setup's workholding window)
- **Patent gate:** none (shop practice: two parallels under the stock)
- **Author(s):** OxCAM contributors

## Problem

A vise's grip depth was typed. In the shop it follows from the parallels: the bed to the jaw tops,
less the parallel's height. Nothing in the model stood where the parallels are, so a hole drilled
through the stock near a jaw showed no collision (#557).

## Approach

- **The vise** (format 6) has `parallels`: an `increment` for their heights, their `thicknesses` and
  one `length`. Each Jaws holding has a `bed`, a datum picked as the jaw tops are. The increment is
  0 by default and nothing changes with it at 0. Above 0, a bed, a thickness and a length are
  needed. A holding without a bed goes on with its typed grip depth.
- **The setup** (project format 11) has `parallel_height` (0 for none) and `parallel_thickness`. No
  `parallel_height` means that nobody has chosen: the setup is from before the vise had parallels,
  and its `grip_depth` holds. A setup that newly takes the vise starts at 0.
- **`gripDepthInUse`** is the one place that says how deep the stock is gripped. The derived depth is
  also kept in `grip_depth` on every edit (`settleParallels`), so what reads that field, formulas
  included, has the right number, and nothing moves if the vise's bed goes later.
- **A holding that is no pair of jaws any more** (its vise was changed) keeps the setup's parallels and is
  refused. The setup's window shows **Parallels** there, to choose **None**.
- **The two parallels** are boxes made in `poseWorkholding`, not parts of the template. Each stands on
  the bed with a side on a jaw's face, centred on the first jaw's picked point. They are posed parts
  like the others, so drawing, avoiding and collision checks need nothing of their own. They are no
  part a zero can be picked on.
- **Settings are used or refused** (ADR-0013). A height between steps, too tall, or a thickness that
  the vise lacks is refused by the command, naming what there is. A chosen parallel the vise loses later
  is kept, still drawn, and refused when a toolpath is generated. So are two that do not fit between
  the jaws, a bed that a member moves up or down against the jaw tops (the grip depth would change
  with the opening), and an increment that gives more than 10000 heights. Within 0.001 mm of a parallel's size is that parallel (inches rounded to mm).

## Correctness and tests

- **`ParallelsTest`:** the boxes against the bed, the jaws and the stock's bottom, for both kinds of vise
  and with the stock shifted; the grip depth; each refusal; a setup from before; an increment, a
  thickness, the parallels or the bed taken away; and a hole beside a jaw that clears a thin parallel and
  is refused over a thick one.
- **`LegacyFormatTest`:** a version 5 vise opens without parallels.
- **`gui.workholding_parallels`:** both windows.

## Known limitations

- One increment for all thicknesses, and no shortest height.
- The parallels are always against the jaws. There is no setting for their place.
