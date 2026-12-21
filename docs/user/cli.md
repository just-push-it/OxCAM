# The command line

`oxcam-cli` does without a window what the application does with one: it checks a project,
generates its toolpaths, simulates and posts a setup, draws a picture of it, and edits it. It is
in the same `bin` folder as `oxcam-gui`. Use it in scripts and build jobs, or to let an AI agent
work on a project (see [AI agents](ai-agents.md)).

```sh
oxcam-cli [options] [subcommand] [subcommand options]
```

Without a subcommand, `oxcam-cli` does what `oxcam-cli info` does. `oxcam-cli --help` lists the
subcommands, and `--help` after a subcommand lists its options.

## Options of every subcommand

| Option | What it does |
| --- | --- |
| `-h`, `--help` | Prints the help and exits. |
| `-V`, `--version` | Prints `oxcam-cli` and its version, and exits. |
| `-v`, `--verbose` | Enable debug logging. |
| `--json` | Print one JSON object on stdout instead of text (logs stay on stderr). |

These go before or after the subcommand. Two subcommands, `project toolpaths` and
`project simulate`, have a `--json` option of their own that takes a path: for those, put the
program's `--json` before the subcommand.

Arguments are UTF-8 on every system. Lengths are in mm.

## Exit codes

| Code | Meaning |
| --- | --- |
| 0 | Done. |
| 1 | Done, but problems were found: an operation that did not generate, a collision or gouge in the simulation, a post that reported errors, a `--verify` that failed, a project or tool library with problems. |
| 2 | Refused: wrong arguments, a file that does not exist or does not read, an edit the project does not accept. |
| 3 | An internal error. |

Warnings and errors are logged on stderr. What the subcommand reports goes to stdout.

## JSON output

With `--json`, stdout holds exactly one JSON object and no other text:

```json
{"ok": true, "exit_code": 0, "commands_version": 1, "result": {}}
```

`result` is the subcommand's report, and `commands_version` is the version of the command
catalog (see [commands](#commands)). When the subcommand is refused or fails, the object is:

```json
{"ok": false, "exit_code": 2, "error": {"code": "Io", "message": "..."}}
```

`ok` is false whenever the exit code is not 0. A wrong command line gives the error code `Usage`.

## info

```sh
oxcam-cli info
```

Print version and build information: the version, the license, the internal units and the
compiler.

## project

Project files. Each subcommand takes the project (`*.ocam`) as its first argument.

### project info

```sh
oxcam-cli project info <file>
```

Summarize and validate a project. It lists the models with their sizes, the number of tools, and
each setup with its work offset, stock size, workholding and operations. Problems found in the
project are listed at the end, and the exit code is then 1.

### project toolpaths

```sh
oxcam-cli project toolpaths <file> [--json <dir>]
```

Generate every operation's toolpath. For each enabled operation it prints the tool number, the
number of moves, the length and the estimated time, then each setup's total time with its tool
changes. The last line says how many operations generated; the exit code is 1 when some did
not.

| Option | What it does |
| --- | --- |
| `--json <dir>` | Write each toolpath as JSON into this directory, one file per operation, named by the operation's id. |

### project post

```sh
oxcam-cli project post <file> [options]
```

Post process a setup to G-code. Without `-o`, the G-code is printed on stdout. See
[Post processors](posts/README.md) for the posts, and [Posting a program](posting.md) for
posting from the window.

| Option | What it does |
| --- | --- |
| `--setup <name>` | Setup name (default: the first setup). |
| `--post <id or file>` | Built-in post id or post file (`*.js`; default: the machine's built-in post). |
| `--option <name=value>` | A post option, name=value (repeat for more). |
| `--post-library <folder>` | Post library folder with your defaults for the post's options (`<post id>.defaults.json`; default: OxCAM's posts folder; `""`: none). |
| `--machine <file>` | Machine definition (`*.json`; default: the setup's machine). |
| `--operation <name or id>` | Post only this operation of the setup (repeat for more): a complete program of them, in program order. Operations that are turned off are not posted. |
| `--folder <name or id>` | Post only the operations of this folder of the setup (repeat for more), as `--operation` does. |
| `-o`, `--output <file>` | Output file (default: standard output). |
| `--ir <file>` | Also write the NC program (post API JSON) for external post processors. See [The NC program](posts/nc-program.md). With `--ir` alone, without `-o` and `--verify`, only this file is written and nothing is posted. |
| `--verify` | Back-plot the G-code and compare it with the toolpaths. See [Checking the output](posts/README.md#checking-the-output). |
| `--tolerance <mm>` | Largest deviation `--verify` accepts, in mm (default 0.0015: 3 decimals; for a program in inches 0.00381, that is 0.00015 in: 4 decimals). |

The exit code is 1 when the post reports errors, when `--verify` finds a difference, or when
`--verify` is asked of a post that declares no back-plot dialect.

### project simulate

```sh
oxcam-cli project simulate <file> [options]
```

Simulate a setup's material removal and compare the result with the part. For each operation it
prints the volume removed and the collisions, then the comparison: stock left on the part and
gouges, by volume and by largest depth. The last line is `result: ok` or
`result: PROBLEMS FOUND`. See [Simulation](simulation.md).

| Option | What it does |
| --- | --- |
| `--setup <name>` | Setup name (default: the first setup). |
| `--resolution <mm>` | Ray spacing in mm (default: from the stock size). |
| `--tolerance <mm>` | Comparison tolerance in mm (default: 0.02). |
| `--max-excess <mm>` | Fail when more stock than this is left on the part. |
| `--json <file>` | Write a JSON report. |

### project new

```sh
oxcam-cli project new <file> [--name <name>] [--model <step file>] [--ignore-lock]
```

Make a new project file.

| Option | What it does |
| --- | --- |
| `--name <name>` | Its name. |
| `--model <file>` | A STEP file to import into it. |
| `--ignore-lock` | Write even though another OxCAM holds the file's lock (one that crashed on another computer). |

## toollib

Tool library files (`*.ocamtools`).

### toollib check

```sh
oxcam-cli toollib check <file>
```

Validate a tool library and list its tools. The exit code is 1 when the library has problems.

### toollib edit

```sh
oxcam-cli toollib edit <file> <command> [<args>]
```

Run a tool-library command on a library file, and save it. The commands are `toollib.new`
(which makes the file), `toollib.add`, `toollib.set` and `toollib.remove`. `<args>` is the
command's arguments as a JSON object. The file is saved only when the command succeeds.

## commands

```sh
oxcam-cli commands
```

List the commands and their arguments: every query and edit that `query`, `edit` and
`toollib edit` take, with its kind, its arguments (optional ones in square brackets) and a line
of help. With `--json` the list has each command's full argument schema.

## query

```sh
oxcam-cli query <file> <query> [<args>]
```

Run a query on a project and print its answer as JSON. The project is not changed. The queries
are `project.get`, `project.check`, `variable.list`, `sketch.get`, `inspection.get`, `setup.get`,
`operation.get`, `model.faces`, `model.edges` and `model.holes`. `<args>` is the query's
arguments as a JSON object.

## edit

```sh
oxcam-cli edit <file> <command> [<args>] [-o <out>] [--ignore-lock]
oxcam-cli edit <file> --batch <edits.json | -> [-o <out>] [--ignore-lock]
```

Run an edit or a batch of edits on a project, and save it. The edits are the same changes the
window makes: adding a setup or an operation, choosing a tool, importing or replacing a model,
and so on. `oxcam-cli commands` lists them. The result is printed as JSON, then `saved` and the
file's name. The project is saved only when the edit succeeds.

| Option | What it does |
| --- | --- |
| `--batch <file>` | A JSON array of `{"command", "args"}`, from a file or `-` (stdin): one change, all or none. Later edits of the batch can name what earlier ones made. |
| `-o`, `--output <file>` | Save to this file instead. |
| `--ignore-lock` | Write even though another OxCAM holds the file's lock (one that crashed on another computer). |

Give either a command or `--batch`. With `--batch`, each edit's arguments are in the batch.

`edit` refuses to write a project that is open in an OxCAM window, with "part.ocam is open in
OxCAM. Edit it there with `oxcam-cli mcp --attach`, or close it first." A lock file left by an
OxCAM that no longer runs is ignored, with a warning. `edit` also refuses when the file changed
on disk while the edit ran; run it again.

Speeds and feeds are never filled in by an edit. What an edit leaves unset shows in its result,
and generating a toolpath with a zero speed or feed is refused, as in the window.

## render

```sh
oxcam-cli render <file> -o <out.png> [options]
```

Draw a PNG of a project as the 3D view shows it, without a window.

| Option | What it does |
| --- | --- |
| `-o`, `--output <file>` | The PNG to write. Required. |
| `--setup <id or name>` | Setup id or name (default: the first). |
| `--view <view>` | `iso` (default), `top`, `bottom`, `front`, `back`, `left` or `right`, as the setup's machine is oriented. |
| `--width <pixels>` | Width in pixels (default 1200). |
| `--height <pixels>` | Height in pixels (default 800). |
| `--toolpaths <which>` | `all` (default), `none`, or one operation's id or name. |
| `--no-part` | Leave out the part. |
| `--no-stock` | Leave out the stock. |
| `--no-fixtures` | Leave out fixtures and workholding. |
| `--sim-operation <id or name>` | Show the simulated stock after this operation. |
| `--sim-move <n>` | With `--sim-operation`: after this many of its moves (default: all). |
| `--no-tool` | With `--sim-operation`: leave out the tool. |

`render` needs a display and OpenGL. Without them it is refused with the error code `NoDisplay`
or `NoOpenGL`. On a Linux server with no display, run it under `xvfb-run`.

## backplot

```sh
oxcam-cli backplot <file> [--post <id or file>]
```

Parse a G-code file and report its motion: the tool changes, the number of moves, the feed and
rapid lengths, the estimated time and the extent in X, Y and Z.

| Option | What it does |
| --- | --- |
| `--post <id or file>` | The post that wrote it, whose dialect reads it: a built-in post's id or a post file (`*.js`); default `fanuc-generic-mill`. |

A post that declares no back-plot dialect cannot read G-code, and `backplot` is refused.
Lines of the control's macro language (`#100=1`, `X#101`, `IF`, `WHILE`, `GOTO`, `DO`, `END`)
are read past: the moves around them are drawn, and a warning gives how many lines were skipped.

## mcp

```sh
oxcam-cli mcp [--attach [--window <project path | process id>]]
```

Serve the Model Context Protocol on stdin/stdout, for AI agents. See [AI agents](ai-agents.md).

| Option | What it does |
| --- | --- |
| `--attach` | Act on the project open in OxCAM's window (it must let AI agents connect: Preferences). |
| `--window <project path or process id>` | With `--attach`, when several windows are open: the window's project path or process id. |

## Examples

Check a project and its toolpaths before posting:

```sh
oxcam-cli project info part.ocam
oxcam-cli project toolpaths part.ocam
```

Post a setup to a file and check the program against the toolpaths:

```sh
oxcam-cli project post part.ocam --setup "Setup 1" -o part.nc --verify
```

Post with another post and one of its options (the option names are the post's own):

```sh
oxcam-cli project post part.ocam --post my-post.js --option name=value -o part.nc
```

Simulate a setup, and fail when more than 0.5 mm of stock is left on the part:

```sh
oxcam-cli project simulate part.ocam --setup "Setup 1" --max-excess 0.5
```

Make a project from a STEP file, then look at its holes:

```sh
oxcam-cli project new part.ocam --model part.step
oxcam-cli query part.ocam model.holes
```

Draw the top view of a setup with one operation's toolpath:

```sh
oxcam-cli render part.ocam -o pocket.png --view top --toolpaths "Pocket 1"
```

Get a report a script can read:

```sh
oxcam-cli --json project simulate part.ocam
```
