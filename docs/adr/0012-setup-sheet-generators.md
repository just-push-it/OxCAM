# ADR-0012: Setup sheets are made by JavaScript generators

- **Status:** accepted
- **Date:** 2026-12-17

## Context

Issue #308 adds setup sheets: the document the operator takes to the machine, with the setups,
their stock and workholding, pictures of each setup, the tool list, the operations with their
speeds and feeds, and the estimated times. Every shop wants its own layout, so the layout cannot
be fixed in C++.

Posts already solved the same problem for G-code ([ADR-0006](0006-javascript-post-processors.md),
[DL-0039](../design-log/0039-javascript-post-engine.md)): a JavaScript module, run by QuickJS-ng
built into OxCAM, sandboxed, with built-in posts in the data folder and the user's own in a
folder of theirs, managed in Libraries ▸ Posts (#262). The maintainer asked for setup sheets to
follow that lead: OxCAM ships a default generator, and users copy and change it.

Two more constraints:

- [ADR-0004](0004-output-is-what-the-user-sees.md): every speed and feed on the sheet is the value
  the program uses, exactly as the editors show it.
- Manual inspections (#307), built at the same time, also write PDF files.

## Decision

### 1. A generator is one JavaScript module

A setup sheet generator is a single `.js` file, an ES module, with:

- a **manifest**: `id`, `name`, `version`, `engine` (the generator API version it needs; this ADR
  is version 1), and optionally `description` and `page` (below);
- a **default export**: a function that takes the sheet data (section 3) and returns the sheet as
  HTML text.

```js
import { escape, picture } from "oxcam:sheet";

export const manifest = { id: "my-sheet", name: "My setup sheet", version: "1.0.0", engine: 1 };

export default function (sheet) {
  return `<h1>${escape(sheet.project.name)}</h1>` +
         `<img src="${picture({ setup: sheet.setups[0].id, view: "iso" })}" width="480">`;
}
```

There are no options in version 1: a shop that wants another layout copies the generator.

### 2. The engine: the posts' sandbox, shared

Generators run on the posts' engine, the same QuickJS-ng runtime with the same sandbox and limits
(DL-0039): a fresh runtime per load and per run, no file, network, process or environment access,
no `Date` or `Math.random` (the export's time is in the data), the 1 GiB memory and 512 KiB stack
limits, cancellation through the `CancelToken`, and the load time limit. `libs/post` owns the
engine, linked privately; the sandbox becomes an internal class that posts and generators both
use, so there is one copy of it. `libs/post` gains `SheetGenerator` (`ocam/post/SheetGenerator.hpp`)
beside `PostScript`.

A generator can import only `oxcam:sheet`:

| Export | Does |
|---|---|
| `picture(request)` | Asks for a picture (section 4); returns the URL to put in an `<img src>` |
| `escape(text)` | The text with `&`, `<`, `>`, `"` and `'` written as HTML entities |
| `warning(message)` | A warning, shown after the export |
| `error(message)` | Stops the export with the message |

`oxcam:post` and `oxcam:fanuc` are the posts' and are not offered to generators.

### 3. The data the generator receives

One object, read-only (frozen to the bottom: an assignment throws), built by `libs/document`
(`document::setupSheetData`, `ocam/document/SetupSheet.hpp`) from what the editors and the agent
API (`operation.get`, ADR-0010) already compute. Field names are snake_case, as in the NC program.
`docs/user/setup-sheets/data.md` documents every field.

- `version` (1), `time` (when it was exported, ISO 8601 UTC; tests fix it), `units`.
- `project`: name, file, notes, part, material, programmer, display unit. The project gains three
  text fields for this, **Part**, **Material** and **Programmer**, on the project page and in the
  project file; nothing else in the project holds them.
- `setups`, in order, each with:
  - its program as posting names it: name, number, post (id, name, version), or why it has none;
  - machine (id, name, kinematics, lathe or mill);
  - work offset (number and the code the setup's post writes for it, as the setup page shows it)
    and the WCS (origin and axes, how its origin is chosen);
  - stock: kind and size, or the setup it comes from;
  - workholding: the template's name and type, the holding, the jaw setting, the jaw set and its
    option, fixtures by name, and on lathes the tailstock and steady rest;
  - tools in order of first use: number, name, comment, type, diameter, corner radius, flutes,
    holder, stickout, gauge length, and the operations that use each;
  - operations in program order (enabled and turned off, each says which): name, comment,
    strategy, tool, cutting preset, **spindle speed and feeds**, coolant, the strategy's
    parameters that apply, heights, and the estimated time;
  - totals: tools, tool changes, estimated time.
- `totals`: tools and estimated time of the program (every setup).

**Units.** Every length, feed and speed is in the project's display unit, as the editors show it
(`units` names them). Each speed and feed is an object `{value, text}`: `value` unrounded, `text`
rounded to the decimals of the editor that shows it, with no unit. A generator that writes `text`
writes what the editor shows; ADR-0004 holds. The speeds and feeds come from the same function as
generation's (`strategies::feedsFor` on the preset with the operation's overrides) through
`operation.get`'s derived values; parameters are read with `ParamReader` and their defaults come
only from their `ParamDef`.

**Times** are the toolpath statistics' estimate (`toolpath::computeStats` with the setup's
machine limits) times the times a pattern machines the operation, plus the tool changes
(`toolChangeEstimate`), as `oxcam-cli project toolpaths` reports them. An operation whose toolpath
does not generate has no time and says why; its setup's total is then not given.

### 4. Pictures

A generator asks for a picture with `picture(request)`, where `request` takes the arguments of
the `render` command (ADR-0010 section 5): `setup` (id or name), `view` (`iso`, `top`, `front`,
...), `width`, `height`, `part`, `stock`, `fixtures`, `toolpaths`, `style`, and `simulation` (the simulated
stock after an operation, or at a move of it). It answers with a URL, `oxcam-picture:<n>`, for the
generator to put in an `<img src>`; the same request twice gives the same URL. The request is
checked when it is made, so a bad one stops the generator at its line.

OxCAM draws the pictures after the generator returns, with `view::render`: the scene the 3D view
shows (part, stock, workholding and the WCS triad), offscreen. The generator never handles image
bytes. Where nothing can be drawn (no display, no OpenGL), the export stops and says why.

### 5. The output: HTML and CSS; PDF written by Qt

The generator returns HTML with CSS. OxCAM writes it:

- **PDF**, the default: laid out with Qt's `QTextDocument` and printed with `QPdfWriter`, the
  pictures given to the document as image resources;
- **HTML**: the text as the generator returned it, the pictures embedded as `data:` URLs, so the
  file stands alone.

`QTextDocument` supports a subset of HTML 4 and CSS 2.1 (Qt's "Supported HTML Subset"): tables
(with borders, padding, column widths and backgrounds), headings, paragraphs, lists, fonts,
colours, images with a width, and `page-break-before` / `page-break-after`. It has no floats,
flexbox, grid, positioning or web fonts. This is enough for a setup sheet laid out with tables,
which the default generator is; a generator that uses more CSS gets it in the HTML file and the
subset in the PDF. A browser engine (QtWebEngine, Chromium) would render all of it, but it is a
large new dependency with its own process and is not added; the PR asks the maintainer.

The manifest's `page` sets the PDF page: `size` (`"a4"`, `"letter"`; without it, Letter where the
system's locale measures in US units, else A4), `orientation` (`"portrait"`, the default, or
`"landscape"`) and `margin` (mm, default 12).

The PDF writing is a small piece of the GUI of its own (`PdfWriter`): HTML, images and a page in,
a PDF file out, so the inspection export (#307) uses the same.

### 6. Errors

As for posts: an exception reads "`my-sheet.js:12:5: TypeError: message`" (the file, the line and
column of its first frame, the type and message); `error(message)` reads "`my-sheet.js: message`".
A generator that does not load (a syntax error, a missing or wrong manifest, no default function)
is listed with its error and cannot be chosen. A result that is not text is an error.

### 7. Where generators live

- **Built in**: the `*.js` files of `<data>/setup-sheets` (`ocam::dataDirectory()`), installed with
  `data/` like the built-in posts (DL-0123). OxCAM ships one, `default.js`. Built-in ids are
  reserved: a user's generator with one is not loaded and says so.
- **The user's**: `setup-sheets` in the application data folder (beside `posts`), or the
  `setupSheetLibraryFolder` setting. Every `.js` file there that loads is offered.
- Generators are not copied into projects: a sheet is made from a project, nothing in the project
  refers to one.

### 8. In the GUI

- **File ▸ Export Setup Sheet**: the whole project is one sheet, an export like saving, so it is in
  the File menu rather than with Post Process (one setup) in the Setup menu. It asks for the
  generator (the last one used first) and the file, PDF or HTML, then makes the sheet: data,
  generator, pictures, file, with a progress dialog that can be cancelled.
- **Libraries ▸ Setup Sheets**, beside Libraries ▸ Posts, with its patterns: the built-in and
  user's generators in a list, a file that does not load with its error, the selected one's
  manifest and file, and Copy (to the user's folder, with an id and name of its own), Delete (to
  the trash), Edit (in the external editor set for posts) and Open Folder.

## Consequences

- No new dependency: QuickJS-ng is there for posts, `QTextDocument` and `QPdfWriter` are in Qt
  Gui.
- No new module edge: the engine stays in `libs/post`, the data in `libs/document` (which reads the
  derived values there), the PDF in the GUI.
- PDF layout is limited to Qt's HTML subset. A generator meant for PDF lays out with tables.
- The data model is an API: a change that removes or renames a field raises `version` and the
  engine version, as the NC program's does for posts.
- The CLI, the MCP server and the Python bindings do not export setup sheets yet; the data and
  the generator run are library calls they can use later.

## Implementation order

The detailed design is [DL-0124](../design-log/0124-setup-sheet-generators.md).

1. This ADR and DL-0124.
2. The shared sandbox, `SheetGenerator`, `oxcam:sheet`, loading a folder of generators; tests.
3. `document::setupSheetData` and the project's part, material and programmer; tests.
4. The default generator in `data/setup-sheets/default.js`.
5. The GUI: `PdfWriter`, File ▸ Export Setup Sheet, Libraries ▸ Setup Sheets; GUI checks.
6. `docs/user/setup-sheets/`.
