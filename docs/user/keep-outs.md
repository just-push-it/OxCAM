# Keep-outs and collisions

OxCAM keeps the tool, its shank and its holder clear of what holds the part. You do not draw
keep-out areas. They come from the setup:

- the fixtures ticked in the setup's **Fixtures** section;
- the setup's workholding: every part of the vise, chuck or fixture with **Collides** on;
- on a lathe, the **Tailstock** and the **Steady rest**;
- on a lathe setup with no workholding and no fixtures, the machine's own chuck (see
  [Turning and holes on a lathe](#turning-and-holes-on-a-lathe)).

All of them are kept the setup's fixture **Clearance** away (1 mm by default, in the setup's
**Fixtures** section). Setting them up is on [Stock and workholding](stock-and-workholding.md).

The part is a keep-out too, for what is above the cutting part: the shank where it is wider than
the flutes, the holder and, by default, the neck. The flutes are meant to touch the part and are
not checked.

To keep an operation away from an area of the part itself, limit what it machines with its
geometry and boundary: see [Operations](operations.md).

## Collisions on a milling operation

Every milling operation has **Collisions** on its **Heights** tab:

| Parameter | Default | What it does |
|---|---|---|
| **Collisions** | **Avoid / trim** | What is done where the tool, shank or holder would come within the fixture clearance of the fixtures or workholding, or the shank or holder within the **Holder gap** of the part. **Disabled**, **Avoid / trim** or **Fail**. |
| **Holder gap** | 1 mm | How close the shank (where wider than the cutting part) and the holder may come to the part. From 0 to 50 mm. |
| **Shank / neck** | on | Also keep the neck, and a shank no wider than the cutting part, off the part: nothing but the flutes may touch it. Off: only a wider shank and the holder are checked, at the holder gap. |

**Holder gap** and **Shank / neck** show with **Avoid / trim** and **Fail**. Turning operations,
**Bar pull**, **Sub-spindle transfer** and **G-code insert** have no **Collisions** setting.

### Avoid / trim

On a 3-axis toolpath, **Avoid / trim** keeps the tool out of the way.

**3D roughing**, **2D pocket**, **3D flat area finishing** and **Chamfer** plan around the
fixtures level by level. A pocket in a part held in a vise clears up to the jaw and leaves the
material the tool cannot reach without coming within the clearance of the jaw. The passes,
entries, leads and links stay out of those places. A chamfer cuts each edge in the stretches
clear of the fixtures, each in and out by its own leads. The passes go round a fixture's corners
and follow a smooth offset of a round one, such as a bolt head.

Every other 3-axis operation is cut back after it is planned:

- A feed move that would come too close is left out. The tool rapids up to the retract height
  (higher if the obstacle needs it), across, and down to the feed height over the place where the
  cut can go on.
- It goes back in by the operation's entry. With a **Plunge** entry it plunges from the feed
  height at the plunge feed. With a ramp it ramps down along the rest of the pass at the ramp
  feed. An operation without an entry setting ramps at the cutting preset's ramp angle; a
  chamfer plunges. A cut at or above the top of the material is entered straight down.
- Where the entry does not fit, the tool stays up and that stretch is not cut, up to the next
  rapid or the next place it comes free.
- Rapids that would pass through a fixture go up, across and down over it.
- Drilling cycles whose hole the tool cannot reach are left out.

No warning says a toolpath was trimmed. Look at the toolpath in the view, and run the
[simulation](simulation.md) to see what material is left standing next to a clamp or a jaw.

### Toolpaths that cannot go around

Multi-axis and wrapped toolpaths cannot go around an obstacle. The copies an operation gets from
a pattern folder cannot either: a copy is the same moves in another place. Under
**Avoid / trim** these keep their moves, and the box at the top of the operation's page lists
the places under one of two headings:

| Heading | What it means | Posting |
|---|---|---|
| **Closer to ... than its clearance** | The tool comes within the clearance without touching. | The toolpath is posted, and the post output lists the places as warnings, each starting with the operation's name. |
| **Runs into ...: not posted** | The tool, shank or holder touches the fixture, the workholding or the part. | Posting refuses that operation: "'...' is not posted: it runs into the workholding." followed by the same message. |

The heading names **the workholding**, **the part** or both. Under it a message says which part
of the tool it is, what it reaches and where, for example:

> The holder comes within 0.400 mm of 'Vise jaw' (the setup's fixture clearance is 1.000 mm) in
> 3 places, the closest at A 90°, X 42.000 mm. To fix it: use a longer stick-out or a slimmer
> holder; keep the operation's selection or its range along the rotary axis clear of it; or
> lower the setup's fixture clearance.

A contact reads "touches or cuts into" in place of "comes within". On the part the message is
one short line, such as "The holder is too close to the part" or "The tool's shank hits the
part", with the instances when it is at copies of a pattern.

The place is given as X, Y and Z in the setup's WCS, or on the rotary axis: A and X on a 4th
axis, C and Z for live tooling on a lathe. A place at a pattern's copy is named by its instance.
The fixes offered depend on what reaches:

| Fix | When it is offered |
|---|---|
| "use a longer stick-out or a slimmer holder" | The holder reaches. |
| "use a tool with longer flutes or a slimmer shank" | The shank reaches. |
| "keep the operation's selection clear of it" (with a rotary axis: "or its range along the rotary axis") | Always. |
| "lower the setup's fixture clearance" | Nothing touches. |

Under the message the first 20 places are listed, one line each, such as "Holder 0.400 mm from
'Vise jaw' at ..." or "Tool into 'Clamp' at ...". Each is a link: click a place to see it in the
simulation. Past 20, the list ends with a count of the rest.

### Fail

**Fail** checks the toolpath at every move and refuses it at the first place within the
clearance. The operation's page shows **No toolpath** with one line naming the part of the tool,
what it reaches and the move, as the simulation counts them: "Holder collides with the part at
move 68", "Tool is too close to the workholding at move 212". A contact is reported before a
place that is only too close. Use **Fail** on an operation you want stopped where **Avoid /
trim** would trim it, such as a finishing pass on a face next to a step clamp where a trimmed
pass would leave a witness line.

With **Fail**, a pattern's copy that reaches something refuses the operation with the message of
the table above, naming the instance.

### Disabled

**Disabled** checks nothing. The toolpath goes through the fixtures if that is where it runs.

!!! warning "Disabled does not check the fixtures"
    With **Collisions** at **Disabled**, a toolpath can run the tool or the holder into the vise,
    a clamp or the chuck. Check it in the simulation before you post it.

### What the toolpath check leaves to the simulation

The stock left by earlier operations is not checked against the holder when toolpaths are
generated. The simulation checks it, along with the machine's own parts: see
[Collision checks](simulation.md#collision-checks).

## Turning and holes on a lathe

Turning operations have no **Collisions** setting: they always keep clear of the setup's chuck,
jaws, fixtures, tailstock and steady rest, at the setup's fixture clearance.

Outside passes stop in front of what is behind the part's front, by the insert's reach behind
its point. A move that still reaches them refuses the toolpath. The message names the insert,
what it reaches and where, as Z and diameter, and gives the fixes that apply:

> T3's insert comes within the setup's fixture clearance (1.000 mm) of 'Jaw 1' at Z -42.000,
> Ø 80.000 mm. To fix it: keep the operation clear of it (its back limit or geometry), grip the
> bar shorter, or lower the setup's fixture clearance.

When the insert touches, the message reads "touches or cuts into" and does not offer the
clearance.

The holder of a turning tool is kept clear of the chuck and the part. An operation where it
reaches them is refused: "the holder of T3 (...) reaches '...' at Z... X... (diameter): use a
smaller holder or bar, or keep the operation clear of it".

**Bore soft jaws** cuts the jaws themselves and is not checked against them.

A lathe setup with no workholding and no fixtures holds the work in the machine's own chuck, on
the main spindle.
Toolpaths keep clear of that chuck the same way they keep clear of a setup's own chuck. The chuck
is where the machine simulation shows it: the size the machine gives, with the back of the stock
inside it by the machine's grip. To have a chuck's jaws kept clear of instead, choose a chuck
workholding for the setup.

Drilling, tapping and boring on the spindle axis of a lathe are checked against the chuck as it
turns, unless the operation's **Collisions** is **Disabled**. A hole whose tool would reach the
chuck is refused with the same kind of message, naming the tool, and these fixes: "set the
operation's Bottom height to stop short of it" or "grip the bar shorter".

## When the workholding cannot hold the stock

If the setup's jaws cannot reach the stock (a block wider than the vise opens, a bar outside the
chuck's range), the setup page says so and the setup's toolpaths are not generated until it
fits. Change the stock, the holding or the workholding: see
[When the workholding cannot hold the stock](stock-and-workholding.md#when-the-workholding-cannot-hold-the-stock).
