# Setup sheets

A setup sheet is the paper the operator works from: what to load, how to hold it, where zero is,
which tools go in which pockets and what each operation does. OxCAM makes it from the project
with a **generator**, a small JavaScript module, and writes it as a PDF or a standalone HTML file
([ADR-0012](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0012-setup-sheet-generators.md),
[DL-0124](https://github.com/just-push-it/OxCAM/blob/main/docs/design-log/0124-setup-sheet-generators.md)).

| Page | What it covers |
|---|---|
| This page | Exporting a sheet, managing generators, where they live |
| [writing-generators.md](writing-generators.md) | A generator module: manifest, the function, `oxcam:sheet`, pictures, errors |
| [data.md](data.md) | The data a generator receives, field by field |

## Exporting a sheet

**File > Export Setup Sheet** asks for the generator (when there is more than one; the one used
last is chosen) and the file. Choose **PDF** or **HTML** in the file dialog's type list.

1. OxCAM collects the sheet's data from the project (any toolpath not generated yet is generated
   first, for the times).
2. It runs the generator, which returns the sheet as HTML and asks for the pictures it wants.
3. It draws the pictures with the same renderer as `oxcam-cli render`.
4. It writes the PDF (Qt's text engine lays the HTML out on pages) or the HTML file with the
   pictures inside it. The HTML file starts its head with a Content-Security-Policy that lets a
   browser show its pictures and styles but run no scripts and load nothing else.

A progress dialog shows each step and can cancel. A generator's error names its file and line.

The speeds and feeds on the sheet are the values the toolpaths are generated with, written as
the operation editors show them ([ADR-0004](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0004-output-is-what-the-user-sees.md)).

## The project's part, material and programmer

The project's page in the Properties panel has **Part**, **Material** and **Programmer**. They are
saved in the project and given to the generator; the built-in sheet shows them on its cover.

## Managing generators

**Libraries > Setup Sheets** lists the built-in generators and yours:

- **Copy...** copies the selected generator into your folder with a new name and id (`<id>-copy`).
- **Open in External Editor** opens one of yours in the editor set for posts (Edit > Preferences).
- **Delete...** moves one of yours to the trash.
- **Open Folder** opens your folder.

A generator of yours that does not load is listed with the reason.

## Where generators live

| | Folder |
|---|---|
| Built in | `setup-sheets` in OxCAM's data folder (`share/oxcam/setup-sheets`); `default.js` is the built-in sheet |
| Yours | `setup-sheets` in OxCAM's application data folder, or the folder of the `setupSheetLibraryFolder` setting |

The ids of the built-in generators are reserved: one of yours with such an id is not loaded.
Generators are not copied into projects: a sheet is made where the project is opened.
