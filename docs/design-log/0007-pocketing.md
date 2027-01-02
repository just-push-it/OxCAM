# DL-0007: Contour-parallel pocketing with residual clean-up

- **Status:** implemented (phase 3)
- **Module:** libs/strategies (`pocket`)
- **Patent gate:** offset pocketing low (citation only). The residual clean-up is recorded in
  [IP-0001](../ip/reviews/0001-pocket-residual-cleanup.md) (pending).
- **Author(s):** OxCAM contributors

## Problem

Clear a pocket region, with islands, from a top height to a floor, without gouging walls or
islands, leaving no reachable material.

## Approach

### Loops

- **Allowed centre area:** A = pocket ⊖ disk(R + stock to leave), computed with Clipper2 round
  offsets.
- **Loop levels:** level k is A ⊖ disk(k·w) for stepover w. Level 1 is A ⊖ disk(w) thinned
  (below), T; level k ≥ 2 is T ⊖ disk((k−1)·w), each shrunk from T in one go.
- **Why from T, not A:** until #491 every level was shrunk from A. On the ragged outline the drop
  cutter traces for a 3D flat that took Clipper minutes (about 90 s for the flat areas of the
  pocket test): each of the outline's small notches puts a round corner on every level. Shrunk by
  one stepover the notches narrower than two stepovers are gone, and thinning T removes the
  vertices of the corners left; shrinking T far is quick. The pocket test's flat areas take
  about 20 s, against about two minutes in 0.5.0.
- **Thinning:** T's loops are thinned by Douglas-Peucker to ε = tol/2 (tol: the chord
  tolerance; `geom2d::thinLoop`, DL-0128): every vertex dropped is within ε of the loop left.
- **Tolerance:** T is within ε of A ⊖ disk(w) both ways, so level k is within ε of A ⊖ disk(k·w)
  (erosion keeps the bound: A ⊖ disk(w + ε) ⊆ T, so A ⊖ disk(k·w + ε) ⊆ T ⊖ disk((k−1)·w);
  the other way only notches narrower than 2ε close), plus Clipper's arc tolerance. The error
  does not grow with k, and loops are a stepover apart within 2·tol. Shrinking each level from
  the one before, thinned, was tried first: the thinned chords' sag carried on and grew,
  0.1 mm off after 96 levels around round islands, while the spacing stayed right.
- **Coverage:** the walls are level 0, A itself, unthinned. With the spacing above the coverage
  argument below holds with w + 2·tol in place of w, and the residual clean-up takes what is left.
- **Containment tree:** each level-k region's parent is the level k−1 region that contains its
  interior point.
- **Order:** post-order, so a node's inside (its children) is cut before its own loops. Each loop
  then cuts at most one stepover of fresh material, and the last loop finishes the walls.
- **Arcs:** loops are arc-fitted (DL-0010) so round joins become G2/G3.
- **Direction:** region orientation (outer CCW, holes CW) keeps the material on the right, which
  is climb milling with M03. Conventional milling reverses every loop.

### Linking and entry

- **Linking.** A move from a child loop to its parent's loop runs at depth to the nearest point of
  the next loop. The segment from a point inside a region to its nearest boundary point lies
  inside the region, so it cannot gouge.
- **Fresh material, innermost loops:** only the entry the user chose (#169).
  1. **Helix:** a circular helix, if a circle of the helix radius fits: the centre is a point of
     leafRegion ⊖ disk(r_h). The innermost region is often thinner than that (it is the last
     offset, less than a stepover wide); then the centre is the point of
     rootRegion ⊖ disk(r_h + 2·tol) nearest to the leaf, where rootRegion is the connected
     tool-centre area the leaf belongs to, provided the straight move from the helix to the
     leaf's loop stays inside rootRegion. Both keep the helix inside the safe centre area. The
     pitch per turn is 2π·r_h·tan(ramp angle). The first loop cut of an area is the one entered,
     the loop around an island included.
  2. **Ramp along path:** ramp along the loop, if it is at least half a tool diameter long.
  3. **Plunge:** plunge at the loop's start.

  Where the chosen helix or ramp does not fit, the loop is not cut, and neither is what can only
  be reached through it: no plunge, no other entry and no warning (areas a tool cannot reach are
  normal), except from a 2D pocket where a whole pocket stays uncut (DL-0132). A helix that does
  not fit does not become a ramp. The clean-up below does not enter the tool-centre area left.
  Before #169 a helix that did not fit fell back to a ramp, and a ramp that did not fit to a
  plunge with a warning.
- **Other entries** (a loop whose inside is already cut at this depth, reached by no link):
  the ramp entry ramps along the loop; otherwise the tool goes down into the slot of a loop next
  to it already cut at this depth, in air, and feeds across. Neither enters uncut material from
  above, so neither is an entry in the sense of the rule.

### Residual clean-up

Let reachable material M = A ⊕ disk(R), the area a round tool can clear. Compute the residual as
M minus the swept area of this level's moves, discarding slivers below the discretization noise.

**Coverage argument.** Let S = A ∩ (residual ⊕ disk(R)).

- For any residual point q, a reaching centre c with |c − q| ≤ R lies in S.
- For any region S, the offset loops of S at spacing w ≤ R sweep every point of S ⊕ disk(R).
  Proof: walking from such a point towards its nearest boundary point of S, the distance to the
  boundary falls continuously, so the walk crosses a loop level within distance R.
- Therefore a mini-pocket of S with stepover min(w, 0.9 R) removes the residual.

This runs at most twice per level. Large stepovers (w > R) leave residual near corners and along
the medial axis, and the clean-up removes it.

## Sources

- M. Held, *On the Computational Geometry of Pocket Machining*, Lecture Notes in Computer
  Science 500, Springer, 1991. Covers contour-parallel offsetting and the problem of uncut
  regions.
- Polygon offsets and booleans: the Clipper2 library (BSL-1.0).

## Correctness and tests

`tests/unit/strategies/PocketPropertyTest.cpp` checks random star-shaped regions with optional
islands, random tool sizes, stepovers from 0.2 to 0.9 × D, random stock to leave and all three
entry types:

- **No gouge:** every feed point at depth lies in A (within 0.01 mm).
- **Full coverage:** the uncut reachable area, after removing slivers below 0.02 mm, is under
  0.01 mm².
- **Ramps:** never steeper than the ramp angle.

The test runs 300 regions per CI run; 10,000 regions were run for phase 3 acceptance. Also:

- `RegionClipTest.cpp`, "pocket loops shrunk from the first loop thinned stay where shrinking at
  once puts them": over the 39 levels of a 0.25 mm stepover around two round islands, each level
  is within the tolerance (0.01 mm) of A ⊖ disk(k·w), both ways;
- `StrategiesTest.cpp`: islands, entries, direction, cancellation;
- golden file `tests/golden/pocket_rect_island.json`.

## Known limitations

- Pockets open to one side or more (steps, channels) are cut as DL-0152 has it.
- There is no engagement control; that area is high-risk under the IP policy and deliberately
  out of scope.
- Clean-up entries in nearly cleared areas may plunge on very short loops (onto the floor this
  level has cut, not into uncut material).
