# Keep-outs and collisions

OxCAM keeps the tool, its shank and its holder clear of what holds the part. The keep-outs come
from the setup, not from areas you draw:

- the fixtures ticked in the setup's **Fixtures** section;
- the setup's workholding: every part of the vise, chuck or fixture with **Collides** on;
- on a lathe, the **Tailstock** and the **Steady rest**.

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
| **Collisions** | **Avoid / trim** | What is done where the tool, shank or holder would come within the fixture clearance of the fixtures or workholding, or the shank or holder within the **Holder gap** of the part. **Avoid / trim**, **Fail** or **Disabled**. |
| **Holder gap** | 1 mm | How close the shank (where wider than the cutting part) and the holder may come to the part. |
| **Shank / neck** | on | Also keep the neck, and a shank no wider than the cutting part, off the part: nothing but the flutes may touch it. Off: only a wider shank and the holder are checked. |

### Avoid / trim

On a 3-axis toolpath, **Avoid / trim** keeps the tool out of the way.

**3D roughing**, **2D pocket**, **3D flat area finishing** and **Chamfer** plan around the
fixtures level by level. A pocket in a part held in a vise clears up to the jaw and leaves the
material the tool cannot reach without coming within the clearance of the jaw. The passes,
entries, leads and links stay out of those places. A chamfer cuts each edge in the stretches
clear of the fixtures, each in and out by its own leads.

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

No warning says a toolpath was trimmed: trimming is what **Avoid / trim** is for. Look at the
toolpath in the view, and run the [simulation](simulation.md) to see what material is left
standing next to a clamp or a jaw.

Multi-axis and wrapped toolpaths cannot go around an obstacle. Under **Avoid / trim** they keep
their moves, and the operation's page lists the places:

- **Closer to ... than its clearance:** the tool comes within the clearance without touching.
  The toolpath is posted, and the post output lists the places as warnings.
- **Runs into ...: not posted:** the tool, shank or holder touches the fixture, the workholding
  or the part. Posting refuses that operation.

Each place is a link that takes the simulation there. The messages give the place on the rotary
axis (A on a 4th axis, C on a lathe) and what to change: a longer stick-out or a slimmer holder,
keeping the operation's selection or its range along the rotary axis clear, or a lower fixture
clearance.

### Fail

**Fail** checks the toolpath at every move and refuses it at the first place within the
clearance, naming the part of the tool, what it reaches and the move, as the simulation counts
them (for example the holder colliding with the part at move 68). Use it on an operation you
want to stop rather than trim, such as a finishing pass on a face next to a step clamp where a
trimmed pass would leave a witness line.

### Disabled

**Disabled** checks nothing. The toolpath goes through the fixtures if that is where it runs.

!!! warning "Disabled does not check the fixtures"
    With **Collisions** at **Disabled**, a toolpath can run the tool or the holder into the vise,
    a clamp or the chuck. Check it in the simulation before you post it.

The stock left by earlier operations is not checked against the holder when toolpaths are
generated. The simulation checks it.

## Turning and holes on a lathe

Turning operations have no **Collisions** setting: they always keep clear of the setup's chuck,
jaws, fixtures, tailstock and steady rest, at the setup's fixture clearance.

- Outside passes stop in front of what is behind the part's front, by the insert's reach behind
  its point.
- A move that still reaches them refuses the toolpath, naming the insert, what it reaches, and
  where, as Z and diameter. The message gives the fixes that apply: keep the operation clear of
  them (its back limit or geometry), grip the bar shorter, or lower the setup's fixture
  clearance when nothing touches.
- The holder of a turning tool is kept clear of the chuck and the part: an operation where it
  reaches them is refused, naming the holder and where.

**Bore soft jaws** cuts the jaws themselves and is not checked against them.

A lathe setup with no workholding and no fixtures holds the work in the machine's own chuck.
Toolpaths keep clear of that chuck the same way they keep clear of a setup's own chuck. The chuck
is where the machine simulation shows it: the size the machine gives, with the back of the stock
inside it by the machine's grip. To have a chuck's jaws kept clear of instead, choose a chuck
workholding for the setup.

Drilling, tapping and boring on the spindle axis of a lathe are checked against the chuck as it
turns, unless the operation's **Collisions** is **Disabled**. A hole whose tool would reach the
chuck is refused, with fixes such as setting the operation's **Bottom** height to stop short of
it or gripping the bar shorter.

## When the workholding cannot hold the stock

If the setup's jaws cannot reach the stock (a block wider than the vise opens, a bar outside the
chuck's range), the setup page says so and the setup's toolpaths are not generated until it
fits. Change the stock, the holding or the workholding: see
[Stock and workholding](stock-and-workholding.md).
