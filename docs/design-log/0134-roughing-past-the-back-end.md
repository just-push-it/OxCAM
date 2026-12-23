# DL-0134: Lathe roughing past the part's back end (#531)

- **Status:** implemented
- **Module:** libs/strategies (`Turning.cpp`, `beyondEnvelope`)
- **Patent gate:** low (citation only). It corrects the region the classic axial and radial
  roughing passes of [DL-0020](0020-turning-strategies.md) work in.
- **Author(s):** OxCAM contributors

## Problem

Rough's **Past back end** (`back_limit`) lets the passes run behind the part, to leave room for the
part-off. The passes should be those of a value of 0, only longer.

Roughing's material is the stock less what the tool's side cannot reach: outside, all below the
part's outer envelope; inside, all above its inner envelope. Behind the back end there is no part,
so the envelope fell to the axis (outside) or rose to beyond the bar (inside). The whole bar there
became material. The depth levels are laid out over the material's extent, so they went on to the
axis, or out to the bar's radius. At a radius inside the bore, or outside the part, nothing in the
part stops a level's pass, and it ran the length of the part. Across Z the same material put passes
behind a blind bore's floor, reached by a rapid through it.

## Approach

Behind the back end the envelope keeps the value it has at the back end (`partBack`, the part's own
back, without the allowance). The material there is then only what continues the part's outside
diameter or its bore:

- the extent across the radius, and so the levels, are those of a value of 0;
- each pass along Z that reached the back end goes on to the new end, and those that stop at a
  shoulder still stop there;
- passes across Z go on behind the part down to the same radius;
- a blind bore's envelope at the back end is the axis, so nothing is left to cut behind its floor.

With a value of 0 the region is the same as before, point for point.

## Sources

The classic lathe roughing cycle, as cited in DL-0020.

## Deviations from sources

None.

## Correctness and tests

`tests/unit/sim/TurningStockTest.cpp`, "roughing past the back end makes the same passes longer (#531)":
plain, chamfered and stepped bushes and a cup, outside and inside, along and across Z, with and
without the profile pass and an allowance. Each is cut in the simulation: no gouge, no rapid
through the stock, the warnings of a value of 0. Along Z the level passes are compared move for move
with those at 0.

## Known limitations

- Across Z the passes are spaced evenly over the longer length, so their Z positions are not those
  of a value of 0.
