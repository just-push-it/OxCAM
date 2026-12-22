# Writing a setup sheet generator

A generator is an ES module with a `manifest` export and a default export: a function that takes
the sheet's data and returns the sheet as HTML text. The quickest start is **Copy...** on the
built-in generator in **Libraries > Setup Sheets**, then **Open in External Editor**.

```js
import { escape, picture } from "oxcam:sheet";

export const manifest = {
  id: "my-sheet",
  name: "My setup sheet",
  version: "1.0.0",
  engine: 1,
  page: { size: "letter", orientation: "landscape", margin: 10 },
};

export default function (sheet) {
  const setups = sheet.setups.map((s) => `
    <h2>${escape(s.name)}</h2>
    <img src="${picture({ setup: s.id, view: "iso", width: 900, height: 600 })}" width="320">
    <table>${s.operations.map((op) => `
      <tr><td>${escape(op.name)}</td>
          <td>${op.spindle ? escape(op.spindle.text) : ""} ${sheet.units.spindle_speed}</td></tr>`).join("")}
    </table>`);
  return `<html><body><h1>${escape(sheet.project.name)}</h1>${setups.join("")}</body></html>`;
}
```

## The manifest

| Key | | |
|---|---|---|
| `id` | required | Lower case letters, digits, `.`, `_` and `-`, starting with a letter or digit. The file is `<id>.js` when OxCAM writes it |
| `name` | required | What the export and the library list show |
| `version` | required | Your version of the generator, as text |
| `engine` | required | The generator API it is written for: `1` |
| `description` | | Shown in the library |
| `page` | | The PDF page: `size` `"a4"` or `"letter"` (default: Letter where the system measures in US units, else A4), `orientation` `"portrait"` (default) or `"landscape"`, `margin` in mm (default 12, 0 to 50) |

OxCAM refuses any other key, so a misspelt key is an error.

## The function

OxCAM calls the default export once per export with [the sheet's data](data.md), and it must
return the HTML as text. The data is frozen: changing it throws a TypeError. Each export runs the
module afresh, so nothing carries over from one export to the next.

## oxcam:sheet

This is the only module a generator can import.

| Export | |
|---|---|
| `picture(request)` | Asks for a picture and returns its URL (`oxcam-picture:<n>`) for an `<img src>`. `request` takes the arguments of `oxcam-cli render`: `setup` (id or name), `view` (`iso`, `top`, `bottom`, `front`, `back`, `left`, `right`), `width`, `height`, `part`, `stock`, `fixtures`, `toolpaths` (`"all"`, `"none"` or an operation), `style` (`"screen"`, the 3D view's colours and the default, or `"print"`, a white background with dark lines and a larger WCS triad). A request is checked when it is made: a wrong one stops the generator at that line. The same request twice gives the same URL and one picture |
| `escape(text)` | The text with `&`, `<`, `>`, `"` and `'` written as entities, for text from the project |
| `warning(text)` | A warning shown after the export; the sheet is still written |
| `error(text)` | Stops the export with this message (`<file>: <text>`) |

## HTML and CSS for the PDF

The PDF is laid out by Qt's text engine, which supports a subset of HTML 4 and CSS 2.1: headings,
paragraphs, `<table>` (with `width`, `cellspacing`, `cellpadding`, borders through
`border-collapse`), `<img>` with `width`/`height`, `<b>`, `<i>`, `<s>`, `<br>`, colours, fonts and
`page-break-before: always` / `page-break-after: always`. It has no flexbox, grid, floats or
positioning: lay pages out with tables. A table's `<thead>` rows come again on each page it runs
over. An image's `width` is in CSS pixels (1/96 inch). The HTML file is the same HTML, so a browser
shows it as the PDF does, or better.

In the PDF, a `<header>` element is printed at the top of every page up to the next `<header>`.
Each one after the first starts a new page. Put it straight in the `<body>` or a `<div>`, not in a
table. The sheet's `<style>` applies to what is inside it: a rule for `header` itself, or for an
element around it, does not. If one takes more than half a page, they are all printed once, where
they stand. In the HTML file a `<header>` is shown where it stands.

In a table that is not inside another one, a page break does not split a row that takes, with the
`<thead>`, up to 90% of a page. Cells that span rows are not kept whole. A table whose `<thead>`
would be parted from one of the first three rows under it starts on a new page, if the new page
brings them together and they take less than half a page (up to 90% for the first row).

## Rules

- No `Date` and no `Math.random`: the same project gives the same sheet. The export time is
  `sheet.time`.
- No network, files or other modules.
- Memory is limited to 1 GiB. A generator that loops too long can be cancelled from the
  progress dialog.
- One sheet's pictures come to 64 megapixels at most, and the HTML file with its pictures inside
  to 256 MB. A sheet over either limit is not written.

## Errors

A syntax error, a failing top-level statement, a manifest that is not valid or a default export
that is not a function is reported when the generator loads, so **Libraries > Setup Sheets**
lists it with the reason. An exception in the function stops the export with
`<file>:<line>:<column>: <error>`, and `error(text)` stops it with `<file>: <text>`.
