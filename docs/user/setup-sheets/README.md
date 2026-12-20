# Setup sheets

A setup sheet is the paper the operator works from: what to load, how to hold it, where zero is,
which tools go in which pockets and what each operation does. OxCAM makes it from the project
with a **generator**, a small JavaScript module, and writes it as a PDF or a standalone HTML file
([ADR-0012](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0012-setup-sheet-generators.md),
[DL-0124](https://github.com/just-push-it/OxCAM/blob/main/docs/design-log/0124-setup-sheet-generators.md)).

To make your own sheet, see [Writing a setup sheet generator](writing-generators.md) and
[The sheet's data](data.md), which lists every field a generator receives.

## Exporting a sheet

**File > Export Setup Sheet** asks which generator to use when there is more than one, with the
one you used last already chosen, and then for the file. Choose **PDF** or **HTML** in the file
dialog's type list.

1. OxCAM collects the sheet's data from the project. It generates any toolpath that is not
   generated yet, for the times.
2. It runs the generator, which returns the sheet as HTML and asks for the pictures it wants.
3. It draws the pictures with the same renderer as `oxcam-cli render`.
4. It writes the PDF (Qt's text engine lays the HTML out on pages) or the HTML file with the
   pictures inside it. The HTML file starts its head with a Content-Security-Policy: a browser
   shows its pictures and styles, runs none of its scripts and loads nothing else.

A progress dialog shows each step and has a Cancel button. A generator's error names its file
and line.

The speeds and feeds on the sheet are the values the toolpaths are generated with, written as
the operation editors show them ([ADR-0004](https://github.com/just-push-it/OxCAM/blob/main/docs/adr/0004-output-is-what-the-user-sees.md)).

## The project's part, material and programmer

The project's page in the Properties panel has **Part**, **Material** and **Programmer** fields.
OxCAM saves them in the project and gives them to the generator, and the built-in sheet shows
them on its cover.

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

The ids of the built-in generators are reserved, and OxCAM does not load a generator of yours
that uses one. A project does not carry a copy of any generator, so a sheet is made with the
generators of the computer that opens the project.
