# Post processors

A post processor turns OxCAM's toolpaths into the program one machine control reads. In OxCAM a
post is a **JavaScript module** that OxCAM runs in an engine built into the program
([ADR-0006](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0006-javascript-post-processors.md),
[DL-0039](https://github.com/just-push-it/OxCAM/blob/main/docs/design-log/0039-javascript-post-engine.md)). This folder documents how posts work
and how to write one.

| Page | What it covers |
|---|---|
| This page | How posting works, choosing and managing posts, running and checking posts, rules |
| [writing-posts.md](writing-posts.md) | A post module: manifest, options, handlers, sandbox, errors; a walk-through |
| [output-library.md](output-library.md) | `oxcam:post`: number formats, words, blocks, comments, line numbers, buffers |
| [fanuc-base.md](fanuc-base.md) | `oxcam:fanuc`: the generic Fanuc-style base posts and their settings |
| [nc-program.md](nc-program.md) | The NC program (version 10): what a post receives, field by field |

A complete example post is in [examples/posts/example-vmc.js](https://github.com/just-push-it/OxCAM/blob/main/examples/posts/example-vmc.js).

## How posting works

```
operations ──▶ toolpaths ──▶ machine::solve ──▶ post::lower ──▶ NC program ──▶ post (JS) ──▶ text
                (strategies)   (limits, axes)    (sequencing,    (hand-over)     (yours)
                                                   declarations)
```

Everything up to the NC program is done by OxCAM and is the same for every control:

- the toolpaths, solved against the machine (axis travel, spindle and feed limits, rotary
  positions);
- tool changes, spindle and coolant sequencing, the safe approach to each operation;
- canned cycles, or their expansion into moves for cycle types the post does not take;
- arcs split, or made into lines, where the post cannot take them;
- where cutter compensation starts and stops;
- 3+2 indexing and multi-axis rotary motion (tool centre point control or machine positions).
- probing cycles with a spindle probe, as one instruction each with all their moves; calling the
  probe's macro programs is the post's ([probing](fanuc-base.md#probing)).

The NC program is a list of typed instructions: "operation 2 begins", "tool change to T3",
"linear move to X10 Z-2 at 600 mm/min". It contains no G-code. **The post writes all of the
text**: codes, word order, number formats, header and footer, comments, line numbers.

The post also **declares** what its control can take (its manifest): arc planes, helical arcs,
the longest arc, the canned cycles, the multi-axis mode and the machines it is for. OxCAM shapes
the program to fit before the post sees it, so the post never has to undo what OxCAM did.

## The built-in posts

| Post | Machines | Notes |
|---|---|---|
| `fanuc-generic-mill` | 3-axis and 5-axis mills | All canned cycles; 5-axis with tool centre point control (G43.4) |
| `fanuc-generic-mill-4axis` | 3-axis and 4-axis (A) mills | Machine positions, inverse-time feeds (G93) on rotary moves |
| `fanuc-generic-lathe` | 2-axis lathes | Diameters, G96/G97 with a G50 limit, feed per revolution, G32 threads, G84 tapping on the spindle axis (other cycles as moves); bar pulls and the transfer to a sub-spindle, with your machine's codes as options |
| `haas-lathe` | 2-axis lathes, live tooling | As the generic lathe, with Haas's live tool codes (M133, M135, M154, M155) as its starting options |
| `haas-classic-mill` | 3-axis, 4-axis (A) and 5-axis trunnion mills | Haas-style controls without tool centre point control: G93 machine positions, G154 offsets, G187, rotary brakes ([details](haas-classic-mill.md)) |
| `centroid-cnc12-mill` | 3-axis and 4-axis (A) mills | Centroid CNC12: `;` comments, `.cnc` files, dwells in seconds, G93 machine positions on A, G54 P1-P12, M115/M125 probing moves ([details](centroid-cnc12.md)) |
| `centroid-cnc12-lathe` | 2-axis lathes, C axis | Centroid CNC12: T0101, diameter or radius X, G83 pecks and G84 taps (M29 P1 left-hand), C axis M51/M50; driven tool codes are your machine's ([details](centroid-cnc12.md)) |
| `masso-g3-mill` | 3-axis, 4-axis (A) and 5-axis trunnion mills | MASSO G3: no G43 (the length applies at M06), G54.1 offsets, G81-G83, G93 machine positions with the axes as A and B, G38.7 bore centring ([details](masso-g3.md)) |
| `masso-g3-lathe` | 2-axis lathes | MASSO G3 lathe mode: diameters, G96 with D, G95, G32 straight threads, holes as moves; no live tooling, tapping or sub-spindle ([details](masso-g3.md)) |

They are written in JavaScript like any other post ([data/posts](https://github.com/just-push-it/OxCAM/tree/main/data/posts)) on the
`oxcam:fanuc` base, and installed with OxCAM in its data folder (`share/oxcam/posts`).

## Choosing a post

**Setup > Post Process** (or right-click a setup, *Post Process*) first shows the post and its
options, then posts. The post a setup is posted with is, in order:

1. the post the **setup** chooses (the Post Process dialog, or *Post* on the setup page): a
   built-in post or one the project carries;
2. else the **machine's default post**: *Default post* in the machine library (`post` in the
   machine file, version 6), a built-in post or one from your post library;
3. else the built-in post for the machine's kinematics (lathe, 4-axis, or mill).

Only posts that write for the machine's kinematics are offered.

**Posts travel with the project.** Choosing a post file, or a post from your post library
(directly, or as a machine's default), copies it into the project, as custom machines are
copied. The project then posts the same on any computer. When the library has a newer version
of a copied post, the setup page offers *Update from library*.

**Your post library** ("My posts") is a folder of `.js` files: `posts` in OxCAM's application
data folder (on Windows `%APPDATA%\OxCAM\OxCAM\posts`, or the folder in the
`postLibraryFolder` setting). Every file there that loads is offered.
[Managing posts](#managing-posts) shows how to fill it without leaving OxCAM.

A post refuses machines it does not declare: posting a lathe program with a mill post is an
error naming the machines the post writes for.

### Post options

A post can declare options: a value for the whole program (an optional stop at each tool, a
safe Z height) or one per operation (a smoothing level). The Post Process dialog (and the setup
page's *Configure...* next to *Post*) shows the program options of the chosen post, each
starting from, in order of precedence:

1. **this setup**: the value the setup was last posted with;
2. **machine**: the machine's value for its default post, set in the machine library
   (*Configure...* next to *Default post*);
3. **your default**: per post, set in *Libraries > Posts* under the post's details (*Save as My
   Defaults*; *Use Post's Defaults* drops them) or with *Save as my defaults* in the dialog. They
   are kept next to your posts, in the post library folder, as `<post id>.defaults.json`;
4. **post default**: the post's own.

Each option says which one it shows; *Use defaults* drops the setup's values. Posting saves the
values with the setup. The same order applies wherever a setup is posted: the window, agents,
`oxcam-cli project post` and Python read the setup's and the machine's values and your
defaults. The CLI and Python read your defaults from OxCAM's default post library folder, not
from a folder set with the window's `postLibraryFolder` setting: `--post-library <folder>`
(Python: `post_library`) names another folder (`""`: none). Choosing another post drops the old
post's values. Your defaults hold program options only; per-operation options are on each
operation's page.

### Work offsets

A post declares the work offsets its control has and how they are written (`workOffsets` in
its manifest, [writing posts](writing-posts.md)): G54-G59 and G54.1 P1-P48 unless it says
otherwise; the Haas-style post has G54-G59 and G154 P1-P99. On the setup page, *Work offset*
chooses the range (*Standard*, *Extended*) and the row under it the number in the post's code
(*G* 54, or *G154 P* 2), as far as the post declares and the machine has (machine library: *Work offsets*; 16 on a Haas-style machine
gives G54-G59 and G154 P1-P10). Posting refuses work offsets beyond either.

## Managing posts

**Libraries > Posts** shows every post in one window, in three groups:

- **Built in**: the posts that come with OxCAM. They are read-only: an update of OxCAM replaces
  them, so a post you change is always a copy of your own.
- **My posts**: the `.js` files in your post library folder. A file that does not load is
  listed too, marked *does not load*, with the engine's error in the details.
- **In this project**: the copies the open project carries (posts travel with the project).

Each row shows the post's name and id, its control, the machines it writes for and its version
(for your files also the date they changed). The search box finds names, ids, controls and file
names; the machine list shows only the posts for 3-axis, 4-axis or 5-axis mills or lathes. The
details pane shows the selected post's description, file, machines, canned cycles, multi-axis
mode (for 4- and 5-axis posts), options with their defaults, and the machines of your machine
library that use it as their default post, including those set to the built-in post for their
kinematics. Under them, a built-in post or one of yours shows its program options, where you
set and save your defaults for it (see [Post options](#post-options)).

What the buttons do:

- **Copy to My Posts** (on a built-in or project post) or **Duplicate** (on one of yours) asks
  for a name and an id (`haas-classic-mill-copy` unless you give another) and writes `<id>.js`
  to My posts. Only the `id` and `name` lines of the manifest change; the rest is the post as
  it was. This is how you customize a built-in post.
- **Rename** (My posts) changes the post's name and id in its manifest, and its file to
  `<id>.js`. When machines in your library use the old id as their default post, OxCAM offers
  to change them to the new one, or says which ones still name the old id. Your defaults for
  the post are copied to the new id; the old id keeps them for projects that use it.
- **Delete** (My posts) moves the file to the system's trash or recycle bin after asking,
  naming the machines that use it. Where there is no trash for it, OxCAM asks before deleting
  it for good. Projects that carry a copy keep it and post the same.
- **New Post** asks for a name and an id and whether it is for a mill or a lathe, and writes a
  post that extends the Fanuc-style base (`FanucMill` or `FanucLathe` of `oxcam:fanuc`) and
  changes nothing yet: change what your control does differently ([writing
  posts](writing-posts.md), [the Fanuc base](fanuc-base.md)).
- **Import** copies `.js` files into My posts once they load. A file whose id is taken (by a
  built-in post or one of yours) comes in as `<id>-copy`. **Export** saves a copy of the
  selected post elsewhere. **Open Folder** shows My posts' folder in the file manager.
- **Edit** opens the post in OxCAM's **post editor**: line numbers, JavaScript colours, find
  (Ctrl+F, F3) and replace (Ctrl+H), and **Save** (Ctrl+S). Saving checks the post: OxCAM
  loads it as it would to post, and an error shows under the text with its line, which is
  marked. A post that does not load is still saved (you may be halfway through a change); the
  list marks it until it loads. Built-in and project posts open read-only, with **Edit a Copy**.
- **Open in External Editor** opens the file in the program set in *Preferences > General >
  Post editor* (for example `code --wait`; the file is added last), or else Notepad on
  Windows and the default text editor on macOS (on Linux, set one). Never the application
  `.js` files open with: on Windows that is the script host, which would run the post. OxCAM watches My posts' folder: a file changed, added or removed
  outside OxCAM shows in the list at once, and an open post editor offers to reload it.

For a post **in this project**, the details say whether it is the same as the post with its id
in My posts. When it differs, **Update from Library** replaces the project's copy with yours, as
one step that Undo takes back; the programs posted with it may change, so post the setups that
use it again and check them. A project post that My posts lacks can be put there with **Save to
My Posts**.

**Ids.** Each post of My posts needs an id of its own, and built-in post ids are reserved.
Copies, new posts, renames and imports get ids no other post has. A file made outside OxCAM
with a built-in post's id is not loaded (the built-in post is used): the list shows it marked
*not loaded: a built-in post's id*, and **Rename** gives it an id of its own. To change a
built-in post, copy it.

## Running a post

**GUI:** *Post Process* on a setup posts it with the setup's post and option values, shows
the program and its warnings, and saves it with the post's file extension.

**Command line:**

```bash
oxcam-cli project post part.ocam --setup "Setup 1" -o part.nc --verify
```

- `--post <id or file.js>` posts with another post than the setup's.
- `--option name=value` sets a program option (repeatable; `true`, `false`, numbers, else
  text), over the setup's own values.
- `--ir program.json` also writes the NC program the post receives.
- `--verify` reads the program back (below), within `--tolerance` mm (default 0.0015).

**Python:**

```python
import oxcam
doc = oxcam.Document.open("part.ocam")
gcode = doc.post()                                      # the setup's post and options
gcode = doc.post(post="haas-classic-mill")              # a built-in post by id
gcode = doc.post(post="my-vmc.js", options={"optionalStop": True})
program = doc.nc_program()                              # what a post receives
```

## Checking the output

OxCAM can read G-code back into motion (`post::backplot`) and compare it with the toolpaths it
came from. A post declares in its manifest (`verify`) how its output is read: what each G code its
control takes means ([writing-posts.md](writing-posts.md#reading-the-program-back-verify)):

- `oxcam-cli project post ... --verify` reads the program back and compares it within
  `--tolerance` mm;
- `oxcam.backplot(text, post="haas-lathe")` in Python returns the motion and its statistics, and
  `oxcam-cli backplot file.nc --post haas-lathe` the statistics and bounds (not the motion), read
  as that post reads its programs.

A post declaring `verify: null` cannot be checked this way. **Always dry-run a new post on the
machine** (single block, feed override low, raised Z) before cutting, and record controller dry
runs in [docs/validation/controller-dry-runs.md](https://github.com/just-push-it/OxCAM/blob/main/docs/validation/controller-dry-runs.md).

## Speeds, feeds and ADR-0004

The NC program carries the speeds and feeds the user set, exactly (ADR-0004). A post is the
user's customization for a machine and is exempt from that rule (amendment of 2026-10-24): it
may change anything, feeds and speeds included, for example to clamp a feed to the control's
limit. The built-in posts write the values as they are.

## Speed

Posts run in an interpreter: about 5 s per million NC instructions with the generic mill post
(DL-0039). A typical 3-axis program of 100 000 moves posts in about half a second.

## Clean-room rule for posts

Take G-code syntax facts only from controller programming manuals and public standards. Never
copy or adapt a vendor's post-processor files, even publicly downloadable ones
([CONTRIBUTING.md](https://github.com/just-push-it/OxCAM/blob/main/CONTRIBUTING.md), [IP policy](https://github.com/just-push-it/OxCAM/blob/main/docs/ip/IP-POLICY.md)). JavaScript is the
language of commercial CAM posts too; that does not make their posts a source. Name posts
descriptively ("Fanuc-style", "for Haas-style controls"), never after a vendor's product, and
list the manuals a post was written from in its header comment.
