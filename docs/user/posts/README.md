# Post processors

A post processor turns OxCAM's toolpaths into the program one machine control reads. In OxCAM a
post is a JavaScript module that runs in an engine built into the program
([ADR-0006](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0006-javascript-post-processors.md),
[DL-0039](https://github.com/just-push-it/OxCAM/blob/main/docs/design-log/0039-javascript-post-engine.md)).

To post a program from the GUI, read [Posting a program](../posting.md). The pages here are for
choosing, managing and writing posts:

| Page | What it covers |
|---|---|
| [writing-posts.md](writing-posts.md) | A post module: manifest, options, handlers, sandbox, errors; a walk-through |
| [output-library.md](output-library.md) | `oxcam:post`: number formats, words, blocks, comments, line numbers, buffers |
| [fanuc-base.md](fanuc-base.md) | `oxcam:fanuc`: the generic Fanuc-style base posts and their settings |
| [nc-program.md](nc-program.md) | The NC program (version 12): what a post receives, field by field |
| [haas-classic-mill.md](haas-classic-mill.md) | The built-in post for Haas-style mill controls |
| [centroid-cnc12.md](centroid-cnc12.md) | The built-in posts for Centroid CNC12 mills and lathes |
| [masso-g3.md](masso-g3.md) | The built-in posts for MASSO G3 mills and lathes |

A complete example post is in [examples/posts/example-vmc.js](https://github.com/just-push-it/OxCAM/blob/main/examples/posts/example-vmc.js).

## How posting works

```
operations ──▶ toolpaths ──▶ machine::solve ──▶ post::lower ──▶ NC program ──▶ post (JS) ──▶ text
                (strategies)   (limits, axes)    (sequencing,    (hand-over)     (yours)
                                                   declarations)
```

OxCAM does everything up to the NC program, and it is the same for every control:

- the toolpaths, solved against the machine (axis travel, spindle and feed limits, rotary
  positions);
- tool changes, spindle and coolant sequencing, and the safe approach to each operation;
- canned cycles, or their expansion into moves for cycle types the post does not take;
- arcs, split or made into lines where the post cannot take them;
- where cutter compensation starts and stops;
- 3+2 indexing and multi-axis rotary motion (tool centre point control or machine positions);
- probing cycles with a spindle probe, as one instruction each with all their moves. Calling the
  probe's macro programs is left to the post ([probing](fanuc-base.md#probing)).

The NC program is a list of typed instructions such as "operation 2 begins", "tool change to T3"
and "linear move to X10 Z-2 at 600 mm/min". It contains no G-code. The post writes all of the
text: codes, word order, number formats, header and footer, comments and line numbers.

The post also declares in its manifest what its control can take: arc planes, helical arcs, the
longest arc, the canned cycles, the multi-axis mode and the machines it is for. OxCAM shapes the
program to fit before the post sees it, so the post never has to undo what OxCAM did.

## The built-in posts

| Post | Machines | Notes |
|---|---|---|
| `fanuc-generic-mill` | 3-axis and 5-axis mills | Drilling, pecking, tapping, peck tapping and boring cycles (fine and back bores as moves); 5-axis with tool centre point control (G43.4) |
| `fanuc-generic-mill-4axis` | 3-axis and 4-axis (A) mills | The same cycles; machine positions, inverse-time feeds (G93) on rotary moves |
| `fanuc-generic-lathe` | 2-axis lathes | Diameters, G96/G97 with a G50 limit, feed per revolution, G32 threads, G84 tapping on the spindle axis (other cycles as moves); live tooling, bar pulls and the transfer to a sub-spindle, with your machine's codes as options |
| `haas-lathe` | 2-axis lathes, live tooling | As the generic lathe without the sub-spindle, with Haas's live tool codes (M133, M135, M154, M155) as its starting options |
| `haas-classic-mill` | 3-axis, 4-axis (A) and 5-axis trunnion mills | Haas-style controls without tool centre point control: G93 machine positions, G154 offsets, G187, rotary brakes ([details](haas-classic-mill.md)) |
| `centroid-cnc12-mill` | 3-axis and 4-axis (A) mills | Centroid CNC12: `;` comments, `.cnc` files, dwells in seconds, G93 machine positions on A, G54 P1-P12, M115/M125 probing moves ([details](centroid-cnc12.md)) |
| `centroid-cnc12-lathe` | 2-axis lathes, C axis | Centroid CNC12: T0101, diameter or radius X, G83 pecks and G84 taps (M29 P1 left-hand), C axis M51/M50; driven tool codes are your machine's ([details](centroid-cnc12.md)) |
| `masso-g3-mill` | 3-axis, 4-axis (A) and 5-axis trunnion mills | MASSO G3: no G43 (the length applies at M06), G54.1 offsets, G81-G83, G93 machine positions with the axes as A and B, G38.7 bore centring ([details](masso-g3.md)) |
| `masso-g3-lathe` | 2-axis lathes | MASSO G3 lathe mode: diameters, G96 with D, G95, G32 straight threads, holes as moves; no live tooling, tapping or sub-spindle ([details](masso-g3.md)) |

They are written in JavaScript like any other post ([data/posts](https://github.com/just-push-it/OxCAM/tree/main/data/posts)) on the
`oxcam:fanuc` base, and installed with OxCAM in its data folder (`share/oxcam/posts`).

## Choosing a post

**Setup > Post Process** (or **Post Process** in a setup's right-click menu) first shows the post
and its options, then posts ([Posting a program](../posting.md)). OxCAM picks the post for a
setup in this order:

1. The post the setup chooses, in the Post Process dialog or under **Post** on the setup page.
   It is a built-in post or one the project carries.
2. The machine's default post: **Default post** in the machine library (`post` in the machine
   file, version 6). It is a built-in post or one from your post library.
3. The built-in post for the machine's kinematics (lathe, 4-axis, or mill).

Only posts that write for the machine's kinematics are offered. A post refuses machines it does
not declare: posting a lathe program with a mill post is an error that names the machines the
post writes for.

Posts travel with the project. Choosing a post file, or a post from your post library (directly
or as a machine's default), copies it into the project, as custom machines are copied. The
project then posts the same on any computer. When the library has a newer version of a copied
post, the setup page offers **Update from library**.

Your post library ("My posts") is a folder of `.js` files: `posts` in OxCAM's application data
folder (on Windows normally `C:\Users\<your name>\OxCAM\posts`), or the folder in the `postLibraryFolder`
setting. Every file there that loads is offered. [Managing posts](#managing-posts) shows how to
fill it without leaving OxCAM.

### Post options

A post can declare options. An option is either a value for the whole program (an optional stop
at each tool, a safe Z height) or one per operation (a smoothing level). The Post Process dialog,
and **Configure...** next to **Post** on the setup page, show the program options of the chosen
post. Each option starts from the first of these that has a value:

1. **this setup**: the value the setup was last posted with;
2. **machine**: the machine's value for its default post, set in the machine library
   (**Configure...** next to **Default post**);
3. **your default**: your own value for the post, set in **Libraries > Posts** under the post's
   details (**Save as My Defaults**; **Use Post's Defaults** drops them) or with **Save as my
   defaults** in the dialog. Your defaults are kept next to your posts, in the post library
   folder, as `<post id>.defaults.json`. A value there that the post refuses is left out, and
   posting says which, naming the file and the option;
4. **post default**: the post's own.

Each option says which of the four it shows. **Use defaults** drops the setup's values. Posting
saves the values with the setup. Choosing another post drops the old post's values.

The same order applies wherever a setup is posted. The window, agents, `oxcam-cli project post`
and Python all read the setup's values, the machine's values and your defaults. The CLI and
Python read your defaults from OxCAM's default post library folder, even when the window's
`postLibraryFolder` setting names another one. Give them another folder with
`--post-library <folder>` (Python: `post_library`); `""` means none.

Your defaults hold program options only. Per-operation options are on each operation's page.

### Work offsets

A post declares the work offsets its control has and how they are written (`workOffsets` in its
manifest, [writing posts](writing-posts.md)). Unless it says otherwise, these are G54-G59 and
G54.1 P1-P48. The Haas-style post has G54-G59 and G154 P1-P99.

On the setup page, **Work offset** chooses the range (**Standard**, **Extended**) and the row
under it the number in the post's code (**G** 54, or **G154 P** 2). The choice goes as far as the
post declares and the machine has (**Work offsets** in the machine library; 16 on a Haas-style
machine gives G54-G59 and G154 P1-P10). Posting refuses work offsets beyond either.

## Managing posts

**Libraries > Posts** shows every post in one window, in three groups:

| Group | What it holds |
|---|---|
| **Built in** | The posts that come with OxCAM. They are read-only: an update of OxCAM replaces them, so a post you change is always a copy of your own. |
| **My posts** | The `.js` files in your post library folder. A file that does not load is listed too, marked "does not load", with the engine's error in the details. |
| **In this project** | The copies the open project carries. |

Each row shows the post's name and id, its control, the machines it writes for and its version
(for your files also the date they changed). The search box finds names, ids, controls and file
names. The machine list narrows the posts to those for 3-axis, 4-axis or 5-axis mills, or lathes.

The details pane shows the selected post's description, file, machines, canned cycles, multi-axis
mode (for 4- and 5-axis posts) and options with their defaults. It also lists the machines of
your machine library that use the post as their default, including those set to the built-in post
for their kinematics. Under them, a built-in post or one of yours shows its program options,
where you set and save your defaults for it ([Post options](#post-options)).

| Button | What it does |
|---|---|
| **Copy to My Posts...** (on a built-in or project post), **Duplicate...** (on one of yours) | Asks for a name and an id (`haas-classic-mill-copy` unless you give another) and writes `<id>.js` to My posts. Only the `id` and `name` lines of the manifest change. This is how you customize a built-in post. |
| **Rename...** (My posts) | Changes the post's name and id in its manifest, and its file to `<id>.js`. When machines in your library use the old id as their default post, OxCAM offers to change them to the new one, or says which ones still name the old id. Your defaults for the post are copied to the new id; the old id keeps them for projects that use it. |
| **Delete...** (My posts) | Asks, naming the machines that use the post, then moves the file to the system's trash or recycle bin. Where there is no trash for it, OxCAM asks before deleting it for good. Projects that carry a copy keep it and post the same. |
| **New Post...** | Asks for a name, an id and whether the post is for a mill or a lathe, and writes a post that extends the Fanuc-style base (`FanucMill` or `FanucLathe` of `oxcam:fanuc`) and changes nothing yet. Change what your control does differently ([writing posts](writing-posts.md), [the Fanuc base](fanuc-base.md)). |
| **Import...** | Copies `.js` files into My posts once they load. A file whose id is taken (by a built-in post or one of yours) comes in as `<id>-copy`. |
| **Export...** | Saves a copy of the selected post elsewhere. |
| **Open Folder** | Shows My posts' folder in the file manager. |
| **Edit...** | Opens the post in OxCAM's post editor (below). |
| **Open in External Editor** | Opens the file in the program set in **Preferences > General > Post editor** (for example `code --wait`; the file is added last). With none set, it uses Notepad on Windows and the default text editor on macOS; on Linux, set one. OxCAM never uses the application that `.js` files open with: on Windows that is the script host, which would run the post. |

The post editor has line numbers, JavaScript colours, find (Ctrl+F, F3) and replace (Ctrl+H), and
**Save** (Ctrl+S). Saving checks the post: OxCAM loads it as it would to post, and an error shows
under the text with its line, which is marked. A post that does not load is still saved, since
you may be halfway through a change, and the list marks it until it loads. Built-in and project
posts open read-only, with **Edit a Copy**.

OxCAM watches My posts' folder. A file changed, added or removed outside OxCAM shows in the list
at once, and an open post editor offers to reload it.

For a post in the **In this project** group, the details say whether it is the same as the post
with its id in My posts. When it differs, **Update from library...** replaces the project's copy
with yours, as one step that Undo takes back. The programs posted with it may change, so post the
setups that use it again and check them. A project post that My posts lacks can be put there with
**Save to My Posts**.

Each post of My posts needs an id of its own, and built-in post ids are reserved. Copies, new
posts, renames and imports get ids no other post has. A file made outside OxCAM with a built-in
post's id is not loaded, and the built-in post is used. The list shows it marked "not loaded: a
built-in post's id", and **Rename...** gives it an id of its own. To change a built-in post, copy
it.

## Running a post

In the GUI, **Post Process** on a setup posts it with the setup's post and option values and
shows the program and its warnings in the **Posted program** window. **Save As...** there saves
it, suggesting the post's file extension. [Posting a program](../posting.md) describes the
dialogs.

On the command line ([The command line](../cli.md)):

```bash
oxcam-cli project post part.ocam --setup "Setup 1" -o part.nc --verify
```

| Option | Effect |
|---|---|
| `--post <id or file.js>` | Posts with another post than the setup's. |
| `--option name=value` | Sets a program option over the setup's own value. Repeatable. `true`, `false` and numbers are read as such; anything else is text. |
| `--operation <name or id>`, `--folder <name or id>` | Posts only these operations, or the operations of these folders, as **Post Selected** does. Repeatable. |
| `--ir program.json` | Also writes the NC program the post receives. |
| `--verify` | Reads the program back ([below](#checking-the-output)), within `--tolerance` mm (default 0.0015, or 0.00381 for an inch program). |

In Python:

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
came from. A post declares in its manifest (`verify`) how its output is read, that is, what each
G code its control takes means
([writing-posts.md](writing-posts.md#reading-the-program-back-verify)).

- `oxcam-cli project post ... --verify` reads the program back and compares it within
  `--tolerance` mm.
- `oxcam.backplot(text, post="haas-lathe")` in Python returns the motion and its statistics.
- `oxcam-cli backplot file.nc --post haas-lathe` prints the statistics and bounds, without the
  motion. Both read the program as that post reads its programs.

A post that declares `verify: null` cannot be checked this way. Always dry-run a new post on the
machine (single block, feed override low, raised Z) before cutting, and record controller dry
runs in [docs/validation/controller-dry-runs.md](https://github.com/just-push-it/OxCAM/blob/main/docs/validation/controller-dry-runs.md).

## Speeds, feeds and ADR-0004

The NC program carries the speeds and feeds the user set, exactly (ADR-0004). A post is the
user's customization for a machine and is exempt from that rule (amendment of 2026-10-24). It
may change anything, feeds and speeds included, for example to clamp a feed to the control's
limit. The built-in posts write the values as they are.

## Speed

Posts run in an interpreter. The generic mill post takes about 5 s per million NC instructions
(DL-0039), so a typical 3-axis program of 100 000 moves posts in about half a second.

## Clean-room rule for posts

Take G-code syntax facts only from controller programming manuals and public standards. Never
copy or adapt a vendor's post-processor files, even publicly downloadable ones
([CONTRIBUTING.md](https://github.com/just-push-it/OxCAM/blob/main/CONTRIBUTING.md), [IP policy](https://github.com/just-push-it/OxCAM/blob/main/docs/ip/IP-POLICY.md)).
Commercial CAM posts are written in JavaScript too, and they are still not a source. Name posts
descriptively ("Fanuc-style", "for Haas-style controls"), never after a vendor's product, and
list the manuals a post was written from in its header comment.
