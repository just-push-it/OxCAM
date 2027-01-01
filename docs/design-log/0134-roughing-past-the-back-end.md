# DL-0134: Lathe roughing past the part's back end (#531)

- **Status:** implemented
- **Module:** libs/strategies (`Turning.cpp`, `beyondEnvelope`, `onBehind`)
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

**The passes along the profile (#621).** Finish and roughing's profile pass follow the part itself, and
behind the back end they followed its back face down as steeply as the insert allows: 5.7 mm into the bar
for a VNMG 5 mm behind a 40 mm shaft. `onBehind` lets the profile they follow go on behind the back end at
the diameter it has there, after the allowance. Behind a chamfer or a round that alone would leave stock at
the rear edge, 0.026 mm at 45° with a 0.4 mm nose: the nose would touch the straight line behind the edge
before the end of the chamfer. There the profile goes on down first, until the nose touches nothing but the
edge, and straight on from that. With a 0.4 mm nose at 45° that is 0.117 mm lower. A blind bore has none and stays as it is. A Z back behind
the part is the same case.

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

"finishing past the back end goes straight on behind the part (#621)": finish in both compensations and
rough with its profile pass, outside and in a bore, plain and chamfered back ends, both directions, with
Past back end and with a Z back. The tip stays at the back end's radius to the new end, or lower by what the
chamfer needs, the part is whole, and nothing is left on a square end or a 45° chamfer up to the edge.

## Known limitations

- Across Z the passes are spaced evenly over the longer length, so their Z positions are not those
  of a value of 0.
