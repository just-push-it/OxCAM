# IP-0004: Engagement-limited roughing

- **Status:** proceeding on the maintainer's decision; counsel sign-off **not** obtained
- **Risk category:** high ("constant-engagement, adaptive, dynamic or trochoidal clearing with
  engagement control", IP-POLICY.md)
- **Reviewers:** project maintainer (Alan Litz)
- **Date:** 2026-10-20 (decision recorded)
- **Related design log:** docs/design-log/0018-zlevel-roughing-and-3d-rest.md
- **Related records:** IP-0003 (the offset passes this method builds on)

## Decision

IP-POLICY.md requires counsel sign-off before work starts in this category. The maintainer
decided to proceed without it, in these words:

> I'll take responsibility for the IP-policy decision on engagement-controlled roughing. Record
> that in docs/ip and go ahead with a trochoidal / engagement-controlled roughing strategy.

The maintainer also stated that they found no active patent that would prevent it. No search
record was provided, and none was made for this record.

**Before any public release**, this record needs either counsel sign-off or a documented
prior-art and claim review that closes it. Until then the feature stays as described below.

## Method summary

Z-level roughing clears each level pass by pass. Each pass is the boundary of the remaining
material grown by (tool radius − stepover), so the tool would cut one stepover deep, plus the
area's edge where the material is thinner than that. The pass is traced step by step against a
grid of the remaining material: a step is taken only when the cutter's engagement angle (the
arc of its circumference ahead of the motion that lies in material) is within the angle of a
straight cut one stepover wide at both ends of the step; otherwise the heading turns toward the
cleared side until it is. The same rule produces the lead-in from a clear point behind the pass
and the pulling away from inside corners, which are then taken in thinner layers over later
passes. Nothing adjusts feeds; there are no trochoidal loops. The maintainer's decision quoted
above covered "a trochoidal / engagement-controlled roughing strategy"; what was built is the
engagement-controlled part, which is the high-risk category of IP-POLICY.md.

The method uses published general techniques only: the engagement angle as the contact arc of
the cutter with the remaining material, and constant-engagement offsetting (passes kept at the
engagement of the stepover, pulled away at corners). It does not reproduce any vendor's
algorithm, and it uses neutral naming only ("engagement-limited roughing").

## Addendum 2026-11-29: constant-engagement following (DL-0093, experimental)

An experimental, opt-in clearing method for the same strategy (`clearing_method` =
`constant_engagement`; the default is unchanged). The tool follows the remaining material, each
step in the heading furthest into it whose engagement, measured on a grid of the in-process
material, stays within the angle of a straight cut one stepover wide. Traces start on the fronts
of the remaining material and end at dead ends or after cutting nothing for a while; closed areas
start from a helix. Nothing adjusts feeds.

It is built from the published sources listed in DL-0093: the feed-direction field of the fast
constant engagement offsetting method (Jacsó, Matyasi, Szalay 2019; Jacsó, Szalay 2020), the
engagement angle as the control variable (Ibaraki et al. 2004; Uddin et al. 2006), and
engagement measured on a raster of the stock (Dumitrache, Borangiu 2012). It falls in the same
high-risk category as the method above and is covered by the maintainer's decision only. No
patent search was made for it (that is the review group's, per the patent review gate).
**Before merge** the branch needs the `needs-patent-review` label and the review group's
decision; before any public release, the same gate as stated above (counsel sign-off, or a
documented prior-art and claim review that closes this record). The addendum adds no stricter gate.

**2026-11-30:** on the maintainer's decision the method is no longer opt-in: it is the only
clearing of the 3D roughing operation, the traced passes (DL-0018) and medial circles (DL-0031)
removed. The same gate applies; this widens the exposure the record covers, from an opt-in
choice to every 3D roughing toolpath.

## Addendum 2027-01-01: the passes as tangent arcs (DL-0093, Issue 653)

On the maintainer's decision the tracing of the same method was written anew, because its passes
came out wavy. The tool still follows the remaining material, each step going as far into it as the
engagement of a straight cut one stepover wide allows. What changed is how: a step is an arc tangent
to the last one, taken only where the tool could turn out of the material again from its end, and the
in-process material is kept as the distance to its edge at the nodes of a grid instead of as cells
that are material or not. The traces are written as pairs of tangent arcs (biarcs; Bolton 1975).
Nothing adjusts feeds.

The sources are those of DL-0093, the biarcs added. It falls in the same high-risk category and is
covered by the maintainer's decision only. No patent search was made for it. **Before merge** the
branch needs the `needs-patent-review` label and the review group's decision; before any public
release, the same gate as stated above applies. The exposure is the one already recorded: every 3D
roughing toolpath.

## Prior art

| Reference | Year | What it discloses |
|---|---|---|
| J.A. Stori, P.K. Wright, "Constant engagement tool path generation for convex geometries", *Journal of Manufacturing Systems* 19(3) | 2000 | Offsetting passes so the cutter's engagement stays constant, and the corner problem |
| G. Elber, E. Cohen, S. Drake, "MATHSM: medial axis transform toward high speed machining of pockets", *Computer-Aided Design* 37 | 2005 | Pocket tool paths that avoid full-width engagement |
| M. Held, *On the Computational Geometry of Pocket Machining*, LNCS 500 | 1991 | Contour-parallel offset pocketing |
| S. Ibaraki et al., "Constant engagement tool path generation for two-dimensional end milling", Proc. 2004 JUSFA | 2004 | Moving each point of an offset pass along its normal until the engagement angle is the target |
| A. Dumitrache, T. Borangiu, *Eng. Appl. Artif. Intell.* 25(6) | 2012 | Tool paths built step by step on a raster of the stock, the engagement held at a bound |
| A. Jacsó, G. Matyasi, T. Szalay, *Int. J. Adv. Manuf. Technol.* 103 | 2019 | The feed direction for a target engagement from the cutter's contact point; its streamlines as constant-engagement paths |

## Search summary

Not performed for this record (see Decision).

## Outcome and conditions

Proceeding on the maintainer's decision, recorded above. Not cleared by counsel.

## Counsel sign-off (high-risk only)

Not obtained.
