# ADR-0013: Sensible defaults, and the user's settings win

- **Status:** accepted
- **Date:** 2026-12-19

## Context

OxCAM is for machinists who know what they want from their machine. During the 0.5 release
testing, several fixes made the program decide for the user, each with a good reason:

- A pocket corner the user picked to drill stopped at the pocket floor even when the drilling
  operation's Depth was "Full diameter" (#406).
- Lathe finishing ended the pass where the earlier operations' stock ended, short of the back Z
  the user set with Z range "Limited" (#385, #393).

Each looked like protection. To the user it was the program changing what they asked for without
saying so. The maintainer's words, from 2026-12-19:

> This program is not meant to handhold or protect the user from their own settings. When a user
> explicitly sets a parameter, honor that setting. Do not silently override it with some other
> constraint because you think it might be unsafe or "wrong." The user is responsible for their
> choices.

And on "Full diameter": "when I say full diameter, I mean full diameter."

## Decision

**The program does what the user's settings say, the way a machinist would expect them to work.**

1. **Explicit settings win.** A value or choice the user set is used as set. Code does not cap,
   clamp, trim or replace it with a built-in limit because the result might be unsafe, wasteful
   or "wrong". The user may drill past a floor, cut air or run a long way; that is their call.
2. **Defaults are sensible.** A new operation, tool or setup starts with the common, reasonable
   choice, and the user sees it where they set it ([ADR-0004](0004-output-is-what-the-user-sees.md)).
   Once the user changes it, the program stops second-guessing them.
3. **No quiet overrides.** When two settings conflict, the more specific or explicit one wins
   (a Z range the user limited beats where the stock happens to end), or the program says so
   clearly. It never quietly does something other than what either setting says.
4. **A setting doing its job is not an override.** When the user turns on a behaviour, its
   result is what they asked for. With Avoid / trim on, levels the tool can't reach and holes the
   workholding blocks are left out without a warning: that is what the setting is for
   ([DL-0114](../design-log/0114-collision-detection-setting.md)). If it leaves nothing at all
   to cut, there is nothing to generate, and that is an error: generation refuses with a message.
5. **A built-in choice the user would reasonably want to make is a setting.** If a fix has to
   pick between two reasonable behaviours, the choice becomes a visible parameter, with the
   expected behaviour as its default, rather than a rule buried in the strategy.
6. **Refusing is allowed; inventing is not.** When the output cannot work (a feed or speed of
   0 where the move needs one), generation stops with a message that names the problem and
   where to fix it (ADR-0004). It does not substitute a value or a behaviour of its own.
7. **Bugs are still bugs.** A toolpath that cuts into the part, collides, or does something no
   setting asked for is fixed. This ADR is about not overriding the user, not about leaving
   real defects alone.

When it is unclear whether a behaviour honours a setting or overrides it, ask the maintainer
rather than decide.

## Consequences

- Reviews and fixes are checked against this rule: a fix that adds a cap, a clamp, a trim or a
  substitute for something the user set is changed so the setting wins.
- Some outputs will look wrong to a reviewer (a drill 2.5 mm into a floor, a pass that cuts air).
  When the user's settings ask for them, they are right.
- Behaviour that was a hidden rule becomes a parameter, so operations gain a few settings over
  time. Their defaults keep the common case unchanged.
