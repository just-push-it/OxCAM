# DL-0124: Setup sheet generators

- **Status:** implemented (#308)
- **Module:** libs/post (shared sandbox, `SheetGenerator`, `oxcam:sheet`), libs/document
  (`setupSheetData`, the project's part, material and programmer), data/setup-sheets, apps
  (GUI: `PdfWriter`, File ▸ Export Setup Sheet, Libraries ▸ Setup Sheets)
- **Patent gate:** not applicable (no machining algorithm)
- **Author(s):** OxCAM contributors

Implements [ADR-0012](../adr/0012-setup-sheet-generators.md). Builds on the post engine of
[DL-0039](0039-javascript-post-engine.md) and the data folder of [DL-0123](0123-post-dialects-and-the-data-folder.md).

## Problem

Make a setup sheet of a project with a JavaScript generator:

- **Input:** the document, a generator (source and file name), the time of the export.
- **Output:** HTML text and the pictures it asks for, written as a PDF or an HTML file; warnings;
  or an error naming the generator's file and line.
- **Invariants:**
  - Every speed and feed on the sheet is the value generation uses, as the editors show it
    (ADR-0004).
  - The generator cannot change the project, reach files, the network or the clock; the same
    project and time give the same HTML.
  - Exporting can be cancelled.

## Approach

### Pipeline

```
setupSheetData(doc) ──▶ SheetGenerator::run(data) ──▶ html + picture requests
                                                          │
                              view::render(each request) ◀┘
                                                          │
                     PdfWriter (QTextDocument, QPdfWriter) ◀┘  or  HTML with data: URLs
```

The GUI runs the first three steps on a worker thread, on a snapshot of the document (as the MCP
server renders), and writes the file on the window's thread.

### One sandbox for posts and generators

`libs/post/src/Sandbox.hpp` holds the class that was private to `Engine.cpp`: the runtime with the
counted heap, the bare context, the stack limit, the interrupt handler (cancel token and load
deadline), module evaluation, JSON in and out, error descriptions with the file, line and column.
`detail::Sandbox` is abstract: `PostSandbox` (Engine.cpp) and `SheetSandbox`
(SheetGenerator.cpp) derive from it and say which modules a program can import and how each is
made (`importable`, `loadModule`); `SandboxWords` gives the messages their nouns ("post",
"setup sheet generator"). What differs:

| | Posts | Generators |
|---|---|---|
| Modules | `oxcam:post`, `oxcam:fanuc` | `oxcam:sheet` |
| Native state | the output library's `Output` | the sheet's picture list and warnings |
| Messages | "posts can import only oxcam: modules" | "setup sheet generators can import only oxcam:sheet" |

`PostScript` keeps its behaviour and messages; the tests of DL-0039 are unchanged.

### `SheetGenerator`

`load(source, name, cancel, limits)` evaluates the module and reads `manifest` (checked against
`schemas/sheet-manifest.v1.schema.json`: `id` as a post id, `name`, `version`, `description`,
`engine`, `page` with `size`, `orientation`, `margin`; unknown keys are errors) and checks that
the default export is a function. An `engine` above `kSheetEngineVersion` is refused with both
versions.

`run(data, cancel, check)` evaluates the module again in a fresh runtime, turns `data` into a
JavaScript object and freezes it to the bottom (a depth-first walk calling `Object.freeze`), calls
the default export with it, and requires a string back. It returns `SheetResult{html, pictures,
warnings}`.

`picture(request)` (in `oxcam:sheet`) takes a plain object, copies it to JSON, and looks it up in
the run's list: an equal request gets its earlier index. A new one is passed to `check` (the
caller's validation: `view::renderOptionsFromJson` in the GUI), whose `Error` becomes a TypeError
at the generator's line, then appended. It returns `"oxcam-picture:<index>"`.

The HTML file gets `<meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src data:; style-src 'unsafe-inline'">`
right after its doctype (else first), which a browser makes the first element of the head
whatever head the sheet writes. Every `<meta` of the generator's HTML becomes `&lt;meta`, text,
without parsing it: no refresh or policy of its own acts. A `<meta charset="utf-8">` of OxCAM's
goes before the policy, since the file is UTF-8 without a byte order mark. A browser runs none of a generator's
scripts, makes no requests and is not sent elsewhere (`withContentPolicy`,
approved by the maintainer on #314).

`escape(text)` replaces `&`, `<`, `>`, `"` and `'` by entities; anything but a string is an error,
so `undefined` does not reach the sheet as text by accident.

Loading a folder is `loadPostFolder`'s code, shared: the folder walk, the sort by file name, the
one-id-per-folder rule and the problem sentences are one internal template over the script type
(`loadSheetFolder`, `dropBuiltinSheetIds`, `builtinSheetGenerator`, `builtinSheetGeneratorIds`,
the last two reading `<data>/setup-sheets`).

### `setupSheetData`

Built in `libs/document/src/SetupSheet.cpp`, mostly from the functions the agent queries use:

- the operation's tool, preset, derived spindle speed and feeds, and parameters are
  `operation.get`'s (`queries::operationGet`): the derived values are `strategies::feedsFor` on the
  preset with the operation's overrides, what generation uses; the parameters come through
  `ParamReader` with the `ParamDef` defaults, the tool's or the preset's where those give them, and
  only those that apply (`StrategyInfo::applies`);
- heights are `heightsIn`'s values;
- the work offset's code is `workOffsetName` with the setup's post, as the setup page shows it;
- the program name and number are posting's (`programName`, `programNumber`, now functions of
  `PostSetup.hpp` that `lowerSetup` uses too);
- the post is `postFor`'s; one that cannot be found leaves `post` null with the reason;
- stock sizes are the resolved stock shape's (`Document::stockShape`), as `setup.get` gives them;
- times: `cachedToolpath` and `toolpath::computeStats` with `machineLimitsFor`, times
  `timesMachined`, and `toolChangeEstimate` over the operations that have a toolpath.

Conversion to the display unit: lengths divide by 25.4 in inch projects; speeds and feeds use
`tooling::toShown` (rev/s to rpm, mm/s to mm/min or in/min, mm/s to m/min or ft/min). The `text`
of each uses the decimals of the editor that shows the value:

| Value | mm | inch | Editor |
|---|---|---|---|
| Spindle speed | 0 | 0 | the operation's spindle speed box |
| Feed rates (cut, plunge, ramp, lead, pull) | 0 | 2 | the operation's feed boxes |
| Cutting speed | 1 | 1 | the operation's cutting speed box |
| Feed per tooth, per revolution | 4 | 5 | the preset fields |

The text rounds half away from zero (`fmt` fixed notation of the value), and never writes `-0`.

### The default generator

`data/setup-sheets/default.js` (reworked for #455). It prints only what someone at the machine needs
to load the tools, hold the part, set the work zero and run the right program. The data keeps
everything else for other generators.

There is no cover: each setup starts a page with the project, part and date, then the program number,
machine, stock and material, workholding, work zero, and the notes (first setup only); two pictures;
the tools by number (size, stickout, holder); the enabled operations in order, each with its tool. A
line or column with no value is left out, not filled with a dash. Lengths are written with up to four
decimals and no trailing zeros. Problems (no machine, stock that does not resolve, an operation that does not
generate) go to whoever exports the sheet, as warnings. Laid out with tables only, so the PDF matches
the HTML.

The work zero is said as the setup page says it ("G54, Stock: X left, Y front, Z top"), from
`wcs.from` in the data (`Setup::originFrom`), not as project coordinates, which mean nothing at the
machine. On a lathe X and Y are left out while the zero is on the spindle axis.

The pictures use the `render` argument `style: "print"`: white background, dark edges, and a WCS triad
sized to the picture instead of 20 mm.

Qt repeats a table's `<thead>` on each page, but splits a row's lines over a page break and can leave
the header rows alone at the foot of a page. `keepRowsWhole` (PdfWriter) lays the document out, then
goes down each top-level table:

- A table starts on a new page when the top of its header and the bottom of one of the first three
  rows under it are on different pages, the header and that row take less than half a page (0.9 of
  a page for the first row, which Qt never leaves without the header), and the new page brings them
  together. With three tall rows it may not: the table then stays, and the row moves down as below.
  So does one that Qt leaves with only its top edge on the page before: Qt draws its header twice.
- A body row that a break would split gets top padding until it starts on the next page, if the row
  and the header take up to 0.9 of a page. A taller row stays split. Header rows get no padding.
- Cells that span rows are left out of both.

A `<header>` element is printed at the top of every page up to the next one, so a page that comes
loose still says its part and setup. Qt has no running headers: `HtmlPages` (PdfWriter) cuts the
`<header>` elements out, lays each out as a document of its own with the sheet's styles, and leaves
their height (the tallest one's) free at the top of every page. A 1 px paragraph stands where each was,
starts a page there and says from which page the header is drawn. The built-in sheet's `<header>` is
the project, setup, part and date.

In print style the view is fitted to the models, the stock and the triad with its labels. V3d's own
`FitAll` leaves the triad out, because `AIS_Trihedron` is infinite. Round stock is drawn with its two
ends and the two sides of its outline as seen from the eye, not with the seam of its surface.

## Sources

- ECMA-262, *ECMAScript Language Specification* (modules, `Object.freeze`).
- QuickJS-ng documentation and `quickjs.h`.
- Qt 6 documentation: "Supported HTML Subset", `QTextDocument`, `QPdfWriter`, `QPageLayout`.
- DL-0039, DL-0123, ADR-0004, ADR-0010 (the render arguments).

## Deviations from sources

None.

## Correctness and tests

- **Engine** (`tests/unit/post/SheetGeneratorTest.cpp`, `[sheet]`):
  - a generator loads, its manifest is read, a wrong manifest or a missing default export is
    refused, a newer engine is refused;
  - a run returns the HTML; a result that is not text is an error;
  - the data is read-only: assigning to it throws;
  - an exception names the file and line, `error()` names the file;
  - imports other than `oxcam:sheet` are refused, `oxcam:post` included;
  - `picture()` numbers requests, gives an equal request its earlier URL, and the check's refusal
    stops the run at the generator's line;
  - `escape()` replaces the five characters;
  - a folder of generators loads, a broken file is a problem, built-in ids are reserved.
- **Data** (`tests/unit/document/SetupSheetTest.cpp`, `[setup-sheet]`):
  - an operation's spindle speed and cut feed equal its toolpath's (what the post receives), and
    their texts the rounding above;
  - an inch project gives inch values;
  - tools in order of first use, each with its operations; an operation turned off has no time
    and uses no tool; times add up to the setup's;
  - the project's part, material and programmer round-trip through the file.
- **Default generator**: runs on a generated project without errors or warnings, asks for its two
  pictures and leaves out operations turned off (the same test file).
- **GUI** (`oxcam-gui-test --setup-sheet-test`, `gui.setup_sheet`): the export's writer makes a PDF
  and an HTML file of the sample project with the default generator; the PDF is one, with its
  pictures, and the HTML has the project's name and part and every picture embedded.

## Known limitations

- PDF layout is Qt's HTML subset (ADR-0012 section 5).
- No generator options, no per-setup sheets: one sheet of the whole project per export.
- Pictures are drawn as the render command draws them: no annotations, no dimensions.
- The CLI, MCP and Python cannot export setup sheets yet.
- Libraries ▸ Setup Sheets has no in-app editor, rename, import or export (the posts manager's),
  and does not watch its folder: generators are edited in the external editor and the list is
  read when the dialog opens and after its own changes.
