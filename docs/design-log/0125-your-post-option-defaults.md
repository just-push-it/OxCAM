# DL-0125: Your defaults for a post's options, on every post path

- **Status:** implemented (#315)
- **Module:** libs/post (`PostFolder`), libs/document (`PostSetup`), libs/agent (`Reports`,
  `McpServer`), apps (GUI post library and Posts manager, CLI), bindings/python
- **Patent gate:** low; values read from a file and merged in a fixed order
- **Author(s):** OxCAM contributors

## Problem

A post's program options (DL-0039) take their values from, in order: the setup's, the machine's
(for its default post), the user's own defaults for the post, and the post's own defaults. The
option forms of Post Process and of the machine library showed that order, but:

1. The user's defaults could only be set from a project's Post Process dialog.
2. They were kept in the GUI's settings (`postDefaults/<post id>`, QSettings), which libraries
   cannot read. `document::postOptionsFor` merged the setup's and the machine's values only, so
   a setup never saved through Post Process, and every post from an agent (MCP), the CLI or
   Python, was posted without them: the program was not the one the dialogs showed.

## Approach

**Where they are.** A file next to the user's posts: `<post library>/<post id>.defaults.json`,
an object `{option id: value}` (`post::postDefaultsFile`, `readPostDefaults`,
`writePostDefaults`). A file goes with the post library when it is copied or backed up, and
every program can read it without Qt. Writing empty values removes the file: the post's own
defaults again. A missing or unreadable file, or one that is not an object, is no defaults.
The folder's `*.js` loader does not see these files. When OxCAM's window starts, the values of
`postDefaults/<id>` in the settings are written to their files, unless the post has a file
already (it is newer), and the settings entries removed
(`PostLibrary::moveDefaultsOutOfSettings`). An entry stays in the settings when its file could
not be written, or when something at the file's path does not read as defaults (a folder, a
file that is not an object).

**The order on every path.** `postOptionsFor(project, setup, machine, post, yourDefaults)` starts
the program values from `yourDefaults`, keeping only the values the post takes (an option it
still has, for the program, with a value it accepts: what the option forms show), then the
machine's, then the setup's. The post fills the rest with its defaults. The callers pass the
values of the folder they know:

- the window's Post (`postSetup(..., postLibrary)`) and an attached agent
  (`AttachedWindow::postLibraryFolder`): the window's post library folder,
  `PostLibrary::folder()`;
- the standalone MCP server, `oxcam-cli project post` and Python `Document.post`: the default
  post library folder, `post::userPostFolder()`, which is where Qt puts OxCAM's application data
  (`%APPDATA%\OxCAM\OxCAM\posts`, `~/Library/Application Support/OxCAM/OxCAM/posts`,
  `$XDG_DATA_HOME` or `~/.local/share` + `/OxCAM/OxCAM/posts`). The CLI's `--post-library` and
  Python's `post_library` name another folder, or none (`""`). `agent::PostArgs::postLibrary`
  empty means none, so the library code reads nothing the caller did not name.

A post given as a file (`--post <file.js>`, MCP `post`) gets the folder's defaults only when it
is the post the folder lists for its id, as `loadPostFolder` and `dropBuiltinIds` list them (a
file of the folder under any name, the first by name of the files with that id, never a
built-in post's id): a file elsewhere that claims a post's id does not get the values saved for
that post.

Values given for one post (`--option`, MCP `options`, Python `options`) stay over all of these.

**Setting them.** Libraries > Posts shows, under the details of a built-in post or one of My
posts that loads, its program options in the same `PostOptionsForm` as Post Process, with the
user's defaults as the one layer. **Save as My Defaults** writes every program option's value;
**Use Post's Defaults** removes the file. A value changed and not saved stays while the folder
is read again (the manager watches it, and saving writes to it). A project's post has no form:
defaults are by post id, for the posts of the library. Renaming a post of My posts copies its
defaults to the new id, unless that id has some, before the machines are repointed and the old
file removed; a copy that fails leaves the rename undone. The old id keeps its defaults: projects
that have the post under the old id still use them. Post Process's **Save as my defaults**
writes the same file.

**Operation options.** Not covered: the defaults are program options only, as before. An
operation's options are set on the operation, and the post's defaults are the starting point
there. Values of operation options in a defaults file are left out.

## Sources

None: this is configuration plumbing.

## Deviations from sources

None.

## Correctness and tests

- `tests/unit/post/DialectTest.cpp`: the file's name, round trip, empty and unreadable files,
  empty values removing it, and the post folder loader not taking it.
- `tests/unit/document/FixturePostTest.cpp`: setup over machine over yours; values the post does
  not take (an unknown option, an operation option, a refused value) left out; the setup's own
  post with a library folder posts with them.
- `tests/unit/agent/ReportsTest.cpp`: the CLI/MCP post reads the folder of `PostArgs`, and the
  call's own values are over it; a post file gets them only as the library's post for its id
  (any file name; not a second file with that id, a file elsewhere or a built-in post's id).
- `oxcam-gui-test --post-defaults-test` (PostDefaultsCheck): moving out of the settings (a
  folder at a file's path keeps the settings' value), the manager's form, saving, dropping, a
  change kept over a reload, and a rename (the old id keeps its defaults).

## Known limitations

- The CLI, Python and the standalone MCP server do not see the window's `postLibraryFolder`
  setting; they read the default folder unless given another.
- Deleting a post of My posts leaves its defaults file; a post with that id later takes them.
  So does renaming: the old id keeps its file.
- Moving the settings' values to files is one way: a build from before it reads only the
  settings, and a value saved there after going back is not moved again where a file exists.
- Two windows starting at once against one post library can both move the settings' values;
  the second could write over a save the first made in between. Both start from the same
  settings, so this needs a save in the moment between the two starts.
