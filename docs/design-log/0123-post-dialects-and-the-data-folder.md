# DL-0123: Back-plot dialects from the post, and built-in data from the installed folder

- **Status:** implemented (#261)
- **Module:** libs/post (`Backplot`, `Engine`, `PostFolder`, `oxcam:fanuc`), libs/foundation
  (`DataDirectory`), libs/machine (built-in machines), libs/document (fittings, snippets,
  `PostSetup`), libs/agent, apps (GUI post library, CLI), bindings/python, data/posts
- **Patent gate:** low; a table of what a control's codes mean, and files read from a folder
- **Author(s):** OxCAM contributors

## Problem

Two things about individual controls were in C++, so each new post meant a C++ change and a
user's post could not get the same treatment:

1. `post::backplot`, which reads every posted program back to check it against its toolpaths,
   knew one family of controls' codes: G98/G99 as a lathe's feed modes, G95 with a Z, G186 and
   G184 as taps, G74/G76 as lathe cycles on a lathe, a T word alone as a tool change, X as a
   diameter. A post whose control used other codes had correct output reported wrong.
2. The built-in posts, machines, fittings and snippets were compiled in (`ocam_embed_text`), while
   the release package also installed `data/` to `share/oxcam`, a copy nothing read.

## Approach

**Dialects.** A post's manifest declares `verify`, a dialect: `diameter`, `toolWord`, and `codes`,
each G code (times ten as the key in C++: G12.1 is 121) with one or more meanings from a fixed
list (`GMeaning`: `rapid`, `feed_per_rev`, `tap`, `polar`, `ignore`, ...), or a rule
`{ with: "Z", then, else }` for a code whose meaning depends on a word of its block. The
back-plot looks each G code up in the table and acts on its meanings; a code not in it is ignored
with a warning, as an unknown code was before. `Backplot.cpp` names no control and no code.

`oxcam:fanuc`, which stays embedded as part of the engine (the API the posts build on, so the
engine and its base always match), exports `millVerify` and `latheVerify`, the codes its two base
posts write, `latheLiveVerify` (the lathe's with the live tooling codes the reader knew before:
G95 with a Z, G184/G186, G195/G196, G107, G112/G113, which code set A leaves free) and
`verifyDialect(base, changes)`. The Haas posts add Haas's codes over them. The manifest strings
`"fanuc-mill"` and `"fanuc-lathe"` of older posts are resolved to `millVerify` and
`latheLiveVerify` (with G94 feed per minute, as the reader took it on any lathe, for posts in
G-code system B) when the post loads, so a user's post written before this keeps verifying as
it did.

`BackplotOptions` carries the dialect, and `lathe` keeps only what is the machine's: a C word
turning a live tool's axis, and a lathe's cycle without R starting where the tool stands.
`document::PostOutput::backplot` gives the options for the program just posted.

**The data folder.** `ocam::dataDirectory()` (libs/foundation, linked by every program) finds the
folder from the binary that holds the code, not the working directory or the environment: the
Windows module handle of an address in it, or `dladdr`, falling back to the executable. From that
folder it looks in `../share/oxcam` (an installed program's `bin`), `../../share/oxcam` (the
Python module's `python/oxcam`) and `../Resources` (a macOS bundle), and takes the first that
exists. The build copies `data/` (without its `.license` files, as the install does) to
`<build>/share/oxcam` on every build, removing files no longer in `data/`, so programs, tests and
the Python module in a build tree find the same files the same way an installed one does. Nothing
says where the data is but the layout: no variable or option can make a release program read
other data (ADR-0009).

Built-in posts are the `*.js` files of `<data>/posts`, loaded once by `post::loadPostFolder`, the
same loader the GUI's post library uses, and listed by id. Built-in machines are the `*.json`
files of `<data>/machines` (mills, then lathes, each by id; `genericMill3()` and the others look
theirs up by id). The fittings' models are `<data>/fittings/*.step` (their seats and sizes stay
in C++), the example snippets `<data>/snippets/*.json`. Ids are unchanged. A missing folder or
item, or one that does not load, is an `Error(Io)` naming the path (or every place looked in).
The JSON schemas stay embedded: they are the program's file formats.

**Ids.** Built-in post ids are reserved: a user's library post with a built-in id is not loaded
and is reported, naming the file and the id. Nothing replaces a built-in post silently. Project
posts are apart (a setup names one with `inProject`).

## Sources

- None beyond the controls' manuals already cited by the posts that declare the codes.

## Deviations from sources

None.

## Correctness and tests

- Every existing post test passes with each post read by its own dialect (the tests take it from
  `PostOutput::backplot` or `readingOf(post)`); the fixture projects verify as before.
- A made-up dialect that swaps G94 and G95 verifies its post's program, feeds compared, and the
  same program read as a Fanuc-style mill does not.
- A dialect round-trips through JSON; unknown meanings and malformed codes are refused naming them.
- A temporary folder with the built-in posts and a throwaway one lists them all, and the
  throwaway one posts and verifies; broken files and duplicate ids are named; built-in ids in a
  user's folder are refused.
- The data folder is found from `bin/` and from `python/oxcam/`, and a missing item is named.

## Known limitations

- The dialect is the manifest's, fixed when the post loads. A post whose options change the codes
  it writes (the generic lathe's polar and live tap codes) is read back with its declared codes:
  the generic lathe declares `latheLiveVerify`, Fanuc's and the codes those options are often
  set to. A user who sets other codes, or other letters for polar Y and the cylinder, makes a post
  of their own that declares them.
- The fittings' seats, mounts and sizes are still in C++: a fitting file format with them would
  let a built-in fitting be added as a file too.
