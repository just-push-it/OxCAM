# ADR-0010: Agent access: one command layer for the GUI, CLI, Python and MCP

- **Status:** accepted
- **Date:** 2026-12-02

## Context

Issue #53 asks that an AI agent can do everything a user does in the GUI, without clicking.

Today:

- `oxcam-cli` reads projects and works on them (`project info|toolpaths|post|simulate`,
  `toollib check`, `backplot`) but cannot create or edit one. It prints text for people. Exit
  codes: 0 done, 1 problems found, 2 an `ocam::Error`, 3 anything else.
- The Python bindings (`bindings/python`) open a project read-only and return toolpaths,
  simulation reports, G-code and the NC program as dicts.
- Every edit is a lambda in the GUI passed to `Document::modify(label, fn)` (about 55 call
  sites in `MainWindow`, `PropertyPanel` and `WorkholdingSetupDialog`). `modify` copies the
  `Project`, applies the lambda and records one snapshot undo step (ADR-0002); a lambda that
  throws changes nothing. What an edit means (which fields change together, what is checked)
  lives in Qt code, where nothing else can call it.
- Operation parameters are already described by data: `StrategyInfo` lists each strategy's
  `ParamDef`s (key, kind, range, choices, default, condition), and `ParamReader` reads them.
- Geometry picks are `ShapeRef`s: model id, face/edge/vertex type, a 1-based index hint and a
  signature (centroid, direction, measure). `cad::matchSubShape` finds them again after the
  model changes (DL-0005). The GUI makes them from a click in the 3D view. Holes come from
  `cad::findHoles`, and `sameSizeHoles` selects all holes of a size.

The rules of ADR-0004 (the output is what the user sees) and ADR-0009 (no test code in the
shipped programs) apply to anything an agent can do.

## Decision

### 1. One command layer, in `libs/document`

Every change to a project is a **command**: a name, JSON arguments described by a JSON Schema,
and a JSON result. The GUI, the CLI, the Python bindings and MCP all run the same commands, so
they cannot disagree.

```json
{"command": "operation.set",
 "args": {"operation": "Rough pocket",
          "parameters": {"stock_to_leave_xy": 0.3, "multiple_step_downs": true}}}
```

- **Where:** `libs/document` (`ocam/document/Commands.hpp`, namespace
  `ocam::document::commands`). The document library already owns `Project`, `Document` and the
  edit rules, and it is below every program in the module graph. No Qt.
- **What a command is:** a typed C++ function plus a JSON adapter generated from one
  declaration of its arguments. The declaration gives the schema, so the schema cannot drift
  from the code.
- **Three kinds,** each with its own entry point and transaction rule:

  | Kind | Works on | Entry point | Undo | In a batch |
  |---|---|---|---|---|
  | Project edit | `Project&` (`void setOperation(Project&, const SetOperationArgs&)`) | `run(Document&, name, args)`, `runBatch` | One step | Yes |
  | Document action | `Document&` (undo, redo, save, save as) | `runAction(Document&, name, args)` | None: it moves along or marks the history | No |
  | Tool-library command | `ToolLibrary&`, loaded from a `*.ocamtools` file and saved back | `runLibrary(path, name, args)` | None: outside any project | No |

  The catalog records each command's kind, and `commands` lists it. The front ends dispatch by
  kind: the CLI's `edit`, the Python `doc.edit` and MCP's `edit` call `run` or `runBatch`; document
  actions are their own Python methods and MCP tools (`undo`, `save`, ...) that call
  `runAction`, and the CLI runs `project new` and the save after `edit` through it;
  `oxcam-cli toollib edit`, `oxcam.ToolLibrary` and MCP's `toollib_edit` call
  `runLibrary`. Calling one kind's command through another kind's entry point is refused, naming
  the right one.
- **Running a project edit:** `run` validates the arguments against the schema, resolves names
  and ids, and applies the function inside one `Document::modify` step. The undo label is the
  command's label ("Edit Rough pocket"). Snapshot undo stays as it is: a command needs no
  inverse. Edits that bring in a file (`model.import`, `model.replace`, `setup.workholding`)
  read and import it before the step and hand the result to the document's caches, as
  `addImportedModel` does today; the step itself only changes the `Project`.
- **Batches are project edits only.** `runBatch(Document&, commands, label)` applies several
  project edits as **one** undo step: all of them or none. This needs a small addition to
  `Document`: a step that spans several changes. A batch writes no file: a document action or
  a tool-library command inside one is refused before anything runs ("save cannot be part of
  a batch: save after it"), so a failed batch never leaves a written file behind. Runtime
  caches (imported models by sha256) only grow and are keyed by content, so a batch that fails
  leaves nothing behind that matters. Saving is a separate call after the batch succeeds; the
  CLI's `edit` does exactly that (section 3).
- **Validation:** schema first (types, required fields, unknown keys refused). Then the domain:
  operation parameters against their `ParamDef` (kind, min, max, choices; unknown keys
  refused), references must exist. Finally `Project::validate()`: a command may not add a
  consistency problem (counted: a second one like one already there is added too). A refused
  command changes nothing and says why. What a command can make, the program opens again:
  preset overrides that the project file needs above 0 (speeds and feed rates) are refused at
  0 (amended after the phase 5 review). A turning tool's feed override is `feed_per_rev_mm`,
  any other tool's `feed_per_tooth_mm`: a drill's `feed_per_rev_mm`, which `operation.get`
  derives as that times its flutes, is refused as an override, so it cannot be set per tooth by
  mistake (ADR-0004). An operation's type changed through `fields` drops the old type's
  parameters, as the `type` argument does.
- **Names** (amended in phase 2): a name a command chooses itself is one no other object of
  its kind has ("Drill 2", "Op 1 (copy 2)"), so it can be used to refer to what it names. A
  name given is taken as it is, as the GUI takes it (adding two "Pocket" operations is
  common); referring to an object by a name several have is refused, asking for its id.
- **Objects by id or name:** an argument that names a setup, operation, tool or model takes its
  id or its unique name. Create commands return the new id and accept a name, so later
  commands in a batch can refer to it.
- **Reads are queries, not commands:** `project.get`, `project.check`, `setup.get`, `operation.get`,
  `model.faces`, `model.holes`, ... They never change the document and record no undo step.
- **The GUI moves onto commands.** New edits are written as commands and the GUI calls them.
  Existing `modify` lambdas move area by area (section 7). When the GUI's last edit is a
  command, `modify` with a lambda is no longer public outside `libs/document`, so a new edit
  cannot be written that agents cannot reach.
- **The property panel's edits** (amended in phase 2): the panel edits a copy of the project field
  by field, as it always has. `applyChange(Document&, label, change)` turns such a change into the
  commands that make it (`project.set`, `model.set`, `setup.set`, `operation.add`,
  `operation.set`, `operation.move`, the removes), run as one step with the panel's label, so a
  panel edit is checked as an agent's is, but for one thing: it may leave a consistency problem.
  The panel builds a setup in steps (stock "From model", then the model; origin "Picked point",
  then the pick) and shows the problems meanwhile, as it always has. Since phase 5 the change may
  also touch tools and holders, machines, posts, workholding and lathe fittings (their `.add`,
  `.set` and `.remove` commands) and reorder setups (`setup.move`); a change no command can
  express (a model added or its file changed, setups added, operations moved between setups) is
  refused, and `applyChange` checks that the commands it ran made exactly the change. To let a whole panel's change go through one command, `setup.set` and
  `operation.set` also take `fields`: a JSON merge patch (RFC 7386) in the project file's own form
  and units, which round-trips exactly.

Command names are `<object>.<verb>`. The first catalog:

| Object | Commands |
|---|---|
| project | `project.set` (name, units, notes) |
| model | `model.import`, `model.replace` (a revised STEP; references re-matched), `model.remove`, `model.set` (name, placement), `model.add_dovetail_blank`, `model.set_dovetail_blank` (a blank prepared for a dovetail fixture, generated from its sizes, its slots by `slot_offsets` along and `slot_across` across the dovetail; picks kept across a resize, DL-0113) |
| setup | `setup.add`, `setup.set` (machine, WCS origin and axes, work offset), `setup.stock`, `setup.workholding`, `setup.generate_soft_jaws` (a vise's soft jaws cut to the part it holds, with their blanks and the setup that machines them, DL-0145), `setup.machine_coolant` (the machine's coolants and coolant groups, DL-0116), `setup.remove`, `setup.duplicate` |
| operation | `operation.add`, `operation.set` (name, tool, preset, parameters, heights, preset overrides, enabled), `operation.geometry`, `operation.move`, `operation.paste`, `operation.duplicate`, `operation.remove` |
| folder (#194) | `folder.add` (empty, or grouping operations and folders; with a `pattern`, #220), `folder.rename`, `folder.set` (name, `pattern`), `folder.remove` (`operations`: `keep` or `delete`), `folder.move`, `folder.duplicate` |
| tool | `tool.add`, `tool.set`, `tool.remove`, `tool.from_library`, `preset.add`, `preset.set` |
| variable (#302) | `variable.add`, `variable.set` (name, value), `variable.remove`: the project's variables of its operations' formulas; `variable.list` lists them |
| what a project carries (phase 5) | `holder.*`, `machine.*`, `post.*`, `workholding.*`, `fitting.*`: `add`, `set`, `remove` each, in the file form; `setup.move` |

Document actions: `project.new`, `undo`, `redo`, `save`, `save_as`. Tool-library commands:
`toollib.new`, `toollib.add`, `toollib.set`, `toollib.remove` (on `*.ocamtools` files).

`commands` lists every command with its kind, schema and label; `operation.add` publishes one schema
per strategy, built from its `ParamDef`s.

Phase 2 named the placement command `model.set`, since it also renames the model, as `setup.set`
and `operation.set` do. `setup.stock` is `setup.set` with only the stock, kept for agents that look
for it by name. `setup.workholding` came with workholding in phase 5 (see phase 5 below).
`tool.remove` leaves the
operations that used the tool without one and lists them in its result (`operations_without_tool`);
the GUI's delete did not touch them before, which left them naming a tool that was gone.

### 2. Geometry an agent can name without a screen

An agent picks the same `ShapeRef`s the GUI does, by id instead of by click.

- **Ids:** `<model>@<rev>:f12`, `:e40`, `:v3` for face, edge and vertex 12, 40 and 3 (the
  1-based TopExp index the GUI's pick already uses), for example `bracket@3f9a1c:f12`.
  `<model>` is the model's id or unique name; `<rev>` is the first six hex digits of the
  sha256 of the model's STEP file. The same STEP bytes give the same indices, so an id names
  one face of one revision of the model.
- **Stale ids are refused.** A command checks every id's `<rev>` against the model's current
  file. When the model has been replaced since the query (by the agent, or by the user in the
  GUI), the command is refused, changing nothing: "stale id bracket@3f9a1c:f12: bracket is now
  revision 77b0e2, query again". An index is never applied to a different file than the one
  it was read from.
- **Queries describe geometry in words an agent can filter:**

  ```
  model.faces  {model, setup?, kind?: plane|cylinder|cone|sphere|surface, near?: [x,y,z], limit?}
  model.edges  {model, setup?, kind?: line|circle|curve, on_face?: face id, near?: [x,y,z], limit?}
  model.holes  {setup | operation, model?, bosses?: false}
  ```

  `near` sorts nearest first; `limit` (default 200) caps a long list, and the result says how
  many there are in all. `model.edges` also takes `on_face` (phase 5): only the edges that
  bound that face (`cad::faceEdges`, the face-to-edge query).

  Each result has the id, kind, point, direction, radius, area or length, in the setup's WCS
  when a setup is given, else the project frame. `model.holes` uses the tool axis of the setup
  or operation (`holesAlongToolAxis`), and returns per hole an id (`bracket@3f9a1c:h12`, named after
  its first wall face), entry point, direction, diameter, depth, bottom (through, flat, cone)
  and its wall faces.
- **Selecting:** `operation.geometry {operation, set|add|remove: [ids], side?}`. A hole id
  selects its wall faces, as a click does. Helpers mirror the GUI's: `{"same_size_as":
  "bracket@3f9a1c:h12", "same_z": true}` (`sameSizeHoles`), `{"loop_of":
  "bracket@3f9a1c:e40"}` (an outline from one edge). The command stores full `ShapeRef`s
  with signatures, exactly as a pick in the GUI does. An id that names a reference the
  operation already holds keeps the stored reference. `loop_of` (phase 5) selects, as a click on
  the edge does in the GUI, the loop of the planar face across the operation's tool axis that
  has the edge; with `loop_face`, the loop of that face that has it (`cad::faceEdgeLoops`).
- **Re-import:** `model.replace` swaps in a revised STEP file and re-matches every reference by
  signature (DL-0005). The result lists what moved to a new index and what broke. Broken
  references stay in the project, reported by `project.check` with the operation and the old
  geometry, until the agent or the user selects again. Ids from before a replace carry the old
  revision and are refused; the agent queries again. A project-file `fields` patch (section 1)
  may not bring in a face or edge either: only the property panel's own picks go that way.

### 3. The CLI

The existing subcommands stay. New ones are thin wrappers over the command layer:

```
oxcam-cli commands [--json]                          list commands and their schemas
oxcam-cli query <project.ocam> <query> [<args-json>]
oxcam-cli edit  <project.ocam> <command> [<args-json>] [-o out.ocam]
oxcam-cli edit  <project.ocam> --batch <edits.json | ->
oxcam-cli project new <out.ocam> [--name N] [--model part.step]
oxcam-cli toollib edit <tools.ocamtools> <command> [<args-json>]
```

For example:

```
oxcam-cli query part.ocam model.holes '{"setup":"Op 1"}' --json
oxcam-cli edit part.ocam operation.add '{"setup":"Op 1","type":"drill","name":"Drill 6.8",
    "tool":"T3 6.8 drill","geometry":{"same_size_as":"bracket@3f9a1c:h12"}}'
```

- **One file, one call:** `edit` opens the project, runs the command or batch as one
  project-edit step, and only when it succeeds saves the project (atomically, to the same file
  or `-o`). Nothing is written when any command fails. Undo and redo have no meaning across
  calls, so the CLI does not offer them; MCP and Python, which keep the document open, do.
- **Text by default, JSON with `--json`**, on every subcommand, old and new. With `--json`,
  stdout carries exactly one JSON object and logs go to stderr. Without it, output stays text
  for people: the CLI is also a tool for users, and today's output and scripts keep working.
  `--json` belongs to the program, so it may come before the subcommand or after it. Two
  subcommands already had a `--json <path>` option of their own (`project toolpaths --json
  <dir>`, `project simulate --json <file>`), which keeps its meaning; for those the flag goes
  before the subcommand: `oxcam-cli --json project simulate part.ocam`.
- **One shape of JSON output:** `{"ok": true, "exit_code": 0, "commands_version": 1,
  "result": {...}}`, or with problems found `"ok": false, "exit_code": 1` and the result.
  `project info --json` gives `project.get`'s result.
- **A project open in the GUI is not edited behind its back.** While a project is open, the
  GUI keeps a lock file next to it (`part.ocam.lock`, holding the process id and the computer
  name), removed when the project closes. `oxcam-cli edit` (and `project new` over an existing
  file), and the `save` and `save_as` document actions behind MCP and Python, check it:
  - held by a running GUI: refused, exit 2, with "part.ocam is open in OxCAM. Edit it there
    with `oxcam-cli mcp --attach`, or close it first.";
  - left by a GUI that is no longer running: a warning, then the edit goes ahead.

  Commands that only read (`query`, `project post`, `project simulate`, ...) ignore the lock.
  Without it, the GUI's next save would overwrite the CLI's edit, or the two copies would
  silently differ. The lock file is JSON: `{"pid": ..., "started": ..., "computer": ...,
  "program": "OxCAM"}`, written aside and moved in place only while there is no lock, so no
  reader sees half of one and of two windows opening a project only the first holds it (the
  second says so in its status bar). One that does not read, or whose process is gone on this
  computer (`started` tells a process given the same id since; on Windows from the system's
  list of processes when the process cannot be opened, on macOS from `proc_pidinfo`), is left
  over. Two programs taking over a left-over lock at once move it aside in one step (a rename),
  so only one removes it; a live lock moved aside by mistake is put back. One of this
  process is no obstacle. One from another computer is taken as held: `--ignore-lock` (CLI)
  or `ignore_lock` (`save`, `save_as`) writes anyway, for a computer that crashed. The
  message's `--attach` is the way to edit it: attached, an agent edits the project in the
  window, as one more step on its undo stack (section 5).
- **Not over what someone else wrote** (amended after the phase 5 review). `save` and `save_as`
  (MCP, Python) refuse to write over a file that is there and is not the project's own, and
  over the project's own file when another program saved it since it was opened or saved (its
  size, time and SHA-256 are kept), unless `overwrite: true`.
- **Exit codes** keep today's meaning and become documented: 0 done, 1 done but problems found
  (validation issues, simulation excess, `--verify` deviation), 2 refused (bad arguments, a
  command's validation, a file that does not read), 3 internal error. Usage errors from CLI11
  map to 2.
- **Errors** in `--json` mode:

  ```json
  {"ok": false, "exit_code": 2, "commands_version": 1,
   "error": {"code": "InvalidArgument", "command": "operation.set", "index": 1,
             "path": "/parameters/stock_to_leave_xy",
             "message": "Radial stock to leave of Rough pocket: 150 mm is above the maximum, 100 mm"}}
  ```

  `code` is the `ocam::ErrorCode` (or `Usage` for a command line CLI11 refuses), `index` the
  command's place in a batch, `path` a JSON pointer into its arguments. Messages name the
  value and where the user sets it, as generation errors already do.

### 4. The C++ API and the Python bindings

- **C++:** the typed command functions and their argument structs are the API
  (`ocam::document::commands`). `run`, `runBatch`, `runAction`, `runLibrary`, `catalog()` and the
  queries are the generic entry points every front end uses.
- **Python:** `Document` becomes editable. `oxcam.Document.new()`, `doc.edit(command, **args)`,
  `doc.batch([...])`, `doc.query(name, **args)`, `doc.undo()`, `doc.save(path)`, and
  `oxcam.ToolLibrary.open(path).edit(command, **args)` for tool-library files. Arguments and
  results are the same JSON as the CLI's, as dicts. The binding is generic over the catalog,
  so a new command needs no binding code; a `.pyi` stub generated from the catalog at build
  time gives editors the names and arguments. Phase 2 has the `Document` part; phase 5 added
  `oxcam.ToolLibrary` (`open`, `new`, `edit`, `data`, `problems`) and the stub: `oxcam-pyi`
  writes `_oxcam.pyi` from the catalog when the module is built, an overload per command, and
  it is installed with `py.typed`.

### 5. MCP

**Headless: `oxcam-cli mcp`**, an MCP server over stdio, in the program users already have.
There is no separate `oxcam-mcp`: one program means one thing to install and configure, one
set of checks, and no second copy of the CLI's argument handling. It keeps
documents open in memory, so an agent works the way a user does: open, edit, undo,
look, save. Tools (a small fixed set; the command schemas come from `describe_command`, so the
list stays short as commands grow):

| Tool | What it does |
|---|---|
| `open`, `new`, `save`, `close` | Documents by path |
| `list_commands`, `describe_command` | The catalog and one command's schema |
| `query` | Any query (project, setups, operations with their effective values, faces, edges, holes) |
| `edit` | A batch of project edits, one undo step, all or none; never saves |
| `undo`, `redo` | The document's undo stack |
| `toollib_edit` | A tool-library command on a `*.ocamtools` file |
| `generate` | Toolpaths of an operation or setup, with statistics and errors |
| `simulate` | Simulation report of a setup (and stock left on the part) |
| `post` | G-code with a post and options; optionally the NC program |
| `render` | A PNG of the project: view, size, what to show (part, stock, toolpaths of an operation, simulated stock at a position) |

Every tool answers with the CLI's `--json` envelope as its structured content (and the same as
text): `ok`, `exit_code`, `commands_version`, then `result` or `error`. A refusal is a tool
result with `isError` set, never a protocol error; protocol errors are for messages that are
not valid requests. A malformed message is answered, never ends the session.

Long tools report progress and honour MCP cancellation through `ProgressSink` and
`CancelToken`, and requests are answered while others run (as built in phase 4, below).

`new` takes the path the project will be saved to, so `save` needs none and the lock check
below applies to it. `save` refuses a file another running OxCAM holds open.

**A running GUI**, so an agent can work in the user's open project:

- **Off by default.** A setting in Preferences ("Let AI agents connect to this window").
- **Local only.** The GUI listens on a local socket (a Unix domain socket in the user's runtime
  folder, a named pipe on Windows) that only the user's account can open. No TCP port, so
  nothing on the network and no web page can reach it.
- **Same entry point.** `oxcam-cli mcp --attach` bridges stdio to the running GUI, so an agent
  is configured once. Attached, the same tools act on the GUI's document, and three more appear:
  `get_selection` (what the user has selected: "drill these"), `select` (shows the agent's
  picks in the view) and `screenshot` (the window or the 3D view as the user sees it).
- **Asked once per session.** The first time an agent connects after the GUI starts, the GUI
  asks the user. Once allowed, agents may connect until the GUI closes or the user withdraws it
  from the status bar; the next start asks again. Asking on every connection would interrupt the
  user each time an agent restarts; "always allow" would leave the window open to agents the
  user has forgotten about.
- **Visible.** While an agent is connected the status bar says so, with a button to
  disconnect it. Every agent edit is one step on the window's undo stack,
  labelled "Agent: <label>", and the window updates as it does after any edit.
- Edits run on the GUI thread, between the user's own edits, through the same command layer.

As built (phase 4):

- **One server.** The MCP server is in a new library, `libs/agent`, with the reports of the
  CLI's subcommands; it has no Qt and no OCCT of its own. `oxcam-cli mcp` serves it on stdio
  with projects of its own, the GUI on its local endpoint attached to its window
  (`agent::AttachedWindow`: the document, the selection, saving and the picture).
- **Requests answered while others run.** `generate`, `simulate`, `post` and `render` take a snapshot of
  the project where the documents live (in the GUI, its thread) and run on a thread of their
  own with a `CancelToken` and a progress sink: `notifications/progress` for a request that
  gives `_meta.progressToken` (at most one a percent, and one when the stage changes; the
  progress always increases). `render`'s snapshot has copies of the models' shapes of its
  own (`Document::drawingSnapshot`, made there too): drawing triangulates faces, and the
  window may be drawing the same shapes. OpenCASCADE's message printers, which `render` sends
  to stderr, are set up when the MCP server is made, not on the worker.
  `notifications/cancelled` stops one, which then gets no answer, as MCP says. Everything else
  runs where the documents live, in the order received; once a change (an edit, a save, an
  undo) has begun, a cancellation is ignored and it is answered, so that no change is made
  without an answer. Attached, the STEP and workholding files an edit imports
  (`model.import`, `model.replace`, `setup.workholding`, `workholding.add|set`) are imported on
  a thread of their own first, cancellable, and kept by the document; the edit then takes them
  from there, so the window stays responsive. A post's top level (its manifest, options and
  class, read when it is added or changed) is stopped after 5 seconds. A second request with
  the id of one still running is refused.
- **Finding the window.** Each window writes `agent-<pid>-<window>.json` (process, start time,
  project, whether agents may connect, endpoint) in `$XDG_RUNTIME_DIR/oxcam` (else
  `/tmp/oxcam-<uid>`, made 0700 and checked to be the user's own; also `/tmp/oxcam-<uid>` when
  the runtime folder is too deep for a socket's path), or `%TEMP%\oxcam-agents` on Windows, made
  with a DACL for the user alone and the system, and refused when another account owns it or it
  is a link. Not `%APPDATA%`: a packaged (MSIX) desktop app, an agent's among them, sees a
  private copy of it. The file is there while the window is open, the setting off included, so
  that `--attach` tells "not running" from "not allowed". The endpoint is there only while the
  setting is on: a socket beside the file, or the named pipe
  `oxcam-agent-<user>-<pid>-<window>-<random>`, both opened only by the user's account
  (`QLocalServer::UserAccessOption`). The window removes its files when it closes; the files of
  one that crashed are removed by the next window that starts or the next `--attach` that
  looks.
- **Who is at the other end.** Qt makes the pipe without `FILE_FLAG_FIRST_PIPE_INSTANCE` or
  `PIPE_REJECT_REMOTE_CLIENTS` and cannot take a pipe made otherwise (Qt 6.11,
  `qlocalserver_win.cpp`), so: the pipe's name has a random part (128 bits, new each time the
  window listens) that only the endpoint file holds, so nobody can make the pipe before the
  window does; the bridge opens it with `SECURITY_IDENTIFICATION` (the server cannot act as the
  user) and connects only when `GetNamedPipeServerProcessId` is the window's process and the
  pipe's owner the user; on Linux the socket's `SO_PEERCRED` (on macOS `LOCAL_PEERPID` and
  `getpeereid`) must be the window's process and the user. The window turns away a client that
  came over the network (SMB): one `GetNamedPipeClientComputerNameW` does not say is local
  (`ERROR_PIPE_LOCAL`) is taken as remote. A native first pipe instance with
  `PIPE_REJECT_REMOTE_CLIENTS` would not help: the flag is each instance's, Qt's instances
  would still lack it, and clients would connect to the native one, which nobody serves. The
  pipe's DACL (the user and the system alone) is what keeps other accounts out. The window
  names the
  program that connected, and the program that started it, in its question.
- **`oxcam-cli mcp --attach [--window <project path | process id>]`.** Without `--window`, the
  one window that lets agents connect. What the window cannot answer is answered by the bridge,
  as a tool error with a code: `NoWindow` (none runs, or none has that project; the message says
  what to do), `AgentsOff` (the setting is off; the message names it), `SeveralWindows` (lists
  them, for `--window`), `EndpointError` (the window could not listen, or what answers is not
  the window) and `Disconnected` (the window closed during the request). A `--window` of digits
  is a process id unless a file of that name exists. `initialize`,
  `ping` and `tools/list` are answered either way. The bridge looks for the window again at the
  next request, so an agent started before OxCAM attaches once the window is there.
- **Asking.** The handshake (`initialize`, `ping`, `tools/list`) is answered while the user is
  asked; tool calls wait for the answer, at most 16 of them and 1 MiB per agent, and at most two
  minutes, after which they are answered `WaitingForUser`. The question is not modal and may
  pop up while the user types, so Don't Allow is its default and escape button. When every
  agent it asks about has gone, it goes too, so that a later Allow lets in nobody else.
  Allowed, agents connect without asking until OxCAM closes or the user presses Disconnect in
  the status bar, after which the next connection is asked about again. Refused, tool calls are
  answered `NotAllowed` until the setting is turned off and on or OxCAM starts again. The
  setting is shared by every OxCAM, one window per process: each reads it again twice a second,
  when an agent connects and before each message, so turning it off anywhere stops them all.
- **Attached tools.** `open`, `new` and `close` are refused: the window has its own project,
  and a `project` argument must name it. Edits, `undo` and `redo` are refused while the
  simulation is open, which locks the program for the user too, and while a dialog or menu of
  the window is open: a dialog edits a copy of the project and applies it when it closes.
  `undo` and `redo` take back only an agent's own steps; the user's are theirs. `save` saves as
  the window does (its lock, recent projects, title). `select` takes an item of the tree (a setup,
  operation, model or tool, by id or name) and geometry ids (a hole's selects its first wall
  face), and what is not given is cleared; `get_selection` gives both back, as ids.
  `screenshot` is PNG image content, at most 4096 pixels a side, also written to `path` when
  given: the window with its 3D view drawn in, or the view alone. `save`, `select` and
  `toollib_edit` are refused when edits are (and while the window opens or imports a file, or
  the user drags an item of the tree).
- **Files an attached agent writes** (amended after the phase 5 review). `save` (to another
  path), `post`'s `output`, `render`'s and `screenshot`'s `path` and `toollib_edit`'s library
  take an absolute path of their own kind (`.ocam`, the post's extension, `.png`,
  `.ocamtools`). In the project's folder (a path that climbs out of it is outside) they are
  written; anywhere else the window asks the user first, and their No refuses the call. A file
  that is there is replaced only with `overwrite: true` (a tool library is edited in place).
  `oxcam-cli mcp` without `--attach` writes where the CLI would. The question when an agent
  connects says what an allowed agent can do, files included, and that any program running as
  the user can then connect.
- **Robustness.** A message is at most 64 MiB, 1 MiB before the user allows the agent; a
  malformed or larger one is answered with a parse error, and the session goes on. At most 8
  agents are connected at once. An agent that goes away in the middle of a request has what it
  ran cancelled and gets no answer; its session is dropped once that has stopped. When the
  window closes, it waits for what agents run to stop (they stop at their next cancellation
  check) before it goes.
- **Tests.** `gui.agent_attach` (`oxcam-gui-test --agent-attach-test` drives `oxcam-cli mcp
  --attach` against its own window: off by default, the question, queries, "Agent:" undo steps,
  undo, save, select and `get_selection`, screenshots, progress and cancellation, an agent killed
  mid-request, Disconnect, a refusal, and the endpoint files gone after exit and after a crash),
  and, since the review of phase 4, edits refused while a dialog or the simulation is open, the
  user's own step not undone, `select` clearing), `cli.mcp_attach_endpoint` (`AgentLink` itself
  on Qt's offscreen platform, so it runs on Windows through the named pipe too: the setting
  turned on and off by another OxCAM, the question's text and default, a second agent while
  asking, the question gone with its agents, `WaitingForUser`, the caps, a message over 64 MiB,
  progress that increases, the window closing during a request, several windows and
  `--window`, a project file named by digits, a pipe or socket served by another process, the
  pipe's DACL), `cli.mcp_attach_endpoint_deep` (the same with a runtime folder too deep for a
  socket's path), `cli.mcp_attach_no_window` and `cli.mcp_async` (progress, cancellation, a
  ping answered during a simulation). A client over SMB is not tested.

**Rendering without a window.** `render` draws with the GUI's own scene code, so an agent sees
the picture the user sees. The OCCT scene building (the presentations of models, stock,
toolpaths, the simulated stock, workholding and the machine, now in `OcctView`,
`ToolpathPrs` and `SimPrs`) moves out of the GUI into a new library, `libs/view`. It has no
Qt. The GUI keeps the Qt widget, input and window, and shows the scene `libs/view` builds;
`render` puts the same scene in an offscreen OCCT view and saves it as PNG.

This changes the module graph (`cmake/ModuleGraph.cmake`, ADR-0001):

- **OCCT** may be used by `cad` and `view`, and by no other library. `cad` keeps the B-rep
  (import, topology, picking); `view` uses only OCCT's visualisation toolkits (`TKV3d`,
  `TKOpenGl`, `TKService` and what they need).
- `view` depends on `foundation`, `geom2d`, `geom3d`, `cad`, `tooling`, `toolpath`, `machine`,
  `sim` and `document`; `oxcam-gui`, `oxcam-cli` and the Python bindings depend on it.
- Qt is still used only in `apps/opencam-gui`.
- `agent` (phase 4: the reports, the MCP server, the endpoints) depends on `document`, `view`,
  `post` and what they use; `oxcam-cli` and the GUI depend on it. No Qt, no OCCT of its own.

An offscreen view needs an OpenGL context. On a desktop it uses the normal driver; on a server
without a display it needs EGL (or a software OpenGL), which `render` reports by name when it
is missing.

As built (phase 3): `render`'s arguments are the same in `oxcam-cli render`, the MCP tool and
Python's `Document.render`: `setup`, `view` (`iso`, `top`, `bottom`, `front`, `back`, `left`,
`right`, as the setup's machine stands), `width` and `height` (16 to 4096 pixels, default 1200 x
800), `part`, `stock` and `fixtures` (each on by default), `toolpaths` (`all`, `none` or an
enabled operation, drawn emphasized; `none` by default with a simulation, as in the GUI's
simulation) and `simulation` (`{operation, move, tool}`: the simulated stock after `move` moves
of the operation, with the tool there; a move past the last shows the last, with a warning, and
`stock` does not hide it). The MCP tool returns the picture as PNG image content after the
envelope and writes it to `path` when given. Where there is no display (Linux without X), or the
OpenGL driver cannot draw offscreen or is older than OpenGL 2.1 (Windows' own "GDI Generic"),
`render` refuses with the error code `NoDisplay` or
`NoOpenGL` (only the display, the OpenGL driver and reading the picture back give those: a scene
that cannot be drawn is an error of its own; exit code 2; `oxcam.RenderUnavailable` in Python),
and macOS answers `Unsupported` until it has an offscreen window; nothing crashes.
OpenCASCADE's own messages go to stderr: stdout carries the JSON or the MCP stream. The view cube
in the GUI's corner is the window's, not the scene's, and is not drawn. The view is framed as
the GUI frames a project it opens: on the models, stock and WCS, with the toolpaths drawn after
(they may run past the edges); with none of those shown, on what is. The picture is the one the
GUI's 3D view shows on the same computer: where the OpenGL driver draws the GUI's shaded solids
as wireframe (as on the Linux test machine under Xvfb), `render` does too. EGL without X is not
done yet: run `render` under `xvfb-run` on a server. On Linux, `oxcam-cli` and the Python module
link OpenGL and X11 (`libGL.so.1`, `libX11.so.6`) for `render`, so they need those libraries to
load at all, as the GUI does; loading them only for `render` is left for later. The GUI's 3D
view builds its scene with the same `projectScene` and turns its camera with the same
`lookFromWorld`. `cmake/CheckOcctIncludes.cmake` (the `modulegraph.occt_includes` test) checks
that only `cad` and `view` include OpenCASCADE, and `view` only the visualisation packages: its
link list alone cannot, since `view` gets the modelling toolkits through `cad` and every
OpenCASCADE header is in one directory.

### 6. Rules

**ADR-0004.** A command stores the values it is given, exactly, where the user sees them.
No command fills in a speed or feed: a value the agent leaves out is 0 or unset, as in the
GUI, and generation refuses with the same message it gives the user. Create commands make the
same object the GUI's "New" makes, and return the whole object, so the agent sees every value
too. In particular, `tool.add` gives a new tool the same "Default" preset the GUI gives one:
starting values the user sees in the editor before anything uses them (ADR-0004 rule 6), and
that the agent sees in the result. Empty presets were rejected: the same action would then
make a different tool from the GUI than from an agent. `operation.get` returns each
parameter with its value, whether it is set or its `ParamDef` default, and the derived values
the editors show (spindle speed, feed rate). Defaults stay in the `ParamDef`s; commands read
them through `ParamReader`.

**ADR-0009.** This is a product feature in `apps/` and `libs/`. It never links or calls
`tests/gui` probes, and no option of `oxcam-gui-test` becomes an agent tool. The differences:

| | Test screenshots (`oxcam-gui-test`) | Agent pictures (`render`, `screenshot`) |
|---|---|---|
| Purpose | Checks and review images | Product feature |
| Code | Probes reach into windows' private widgets | Product functions with documented parameters |
| Shipped | Never | In `oxcam-cli` and `oxcam-gui` |
| Window | Needs one (`--quiet-windows`) | `render` needs none; `screenshot` shows the user's window |

The GUI's `screenshot` is the window grabbing its own view, written in the product. Where the
probes need the same image they may call it; the product never calls the probes. The MCP
server's tests live in `tests/`, and run `oxcam-cli mcp` from outside like the `cli.*` tests.

**Schema versioning.** The catalog carries an integer `commands_version`, separate from the
project file version. Adding a command, an optional argument or a result field does not change
it. Renaming or removing a command or argument, or changing what one means, raises it; the old
name stays as an alias for at least one release. A command marked `experimental` in the
catalog may still change. Results carry the version (`commands_version` in every envelope).
Commands write projects through the normal file format, so files made by agents need no special
handling.

### 7. Phases

1. **Look.** The command layer's core (`run`, schemas, errors), the queries (project,
   operations with effective values, faces, edges, holes), `--json` and structured errors on
   every CLI subcommand, `oxcam-cli commands` and `query`, and `oxcam-cli mcp` with `open`,
   `close`, `list_commands`, `describe_command`, `query`, `generate`, `simulate` and `post`.
   Agents can inspect and check projects and post them. Progress and cancellation of long MCP
   tools follow in phase 4, the `on_face` edge filter in phase 5.
2. **Author.** Project, model, setup (stock, WCS, machine), tool and operation commands,
   geometry selection, batches, `oxcam-cli edit`, editable Python, MCP `edit`, `undo`, `save`.
   The GUI's property panel and tree edits for these move onto the commands in the same phase.
   An agent can build a milling project from a STEP file to G-code. As built: the tree's
   add, delete, rename, duplicate, enable and move run commands; the panel's edits run through
   `applyChange` (section 1); the GUI holds the lock file. Still `modify` until phase 5: the
   tool library window, post settings, and importing a model (a background import, then
   `addImportedModel`). `loop_of` moves to phase 5 with `on_face`.
3. **See.** The scene code moves into `libs/view` and the GUI uses it from there; `render` to
   PNG without a window. As built: `libs/view` holds the presentations (`Scene`,
   `ToolpathPrs`, `SimPrs`), the simulated stock frames the simulation panel shows
   (`SimulationFrame`) and `render`; the stock solids moved into `cad` (`Primitives`), so `view`
   links only OCCT's visualisation toolkits, which the module graph checks. The GUI's 3D view
   keeps the widget, camera, input and view cube and shows `view::Scene`. `render` is in
   `oxcam-cli render`, the MCP tools and the Python bindings; a test compares it with the GUI's
   screenshot of the same project.
4. **The running GUI.** Local socket, `--attach`, selection, screenshot, the Preferences
   setting and the status indicator. As built: section 5, with progress and cancellation of
   the long tools and requests answered while others run, in `oxcam-cli mcp` too.
5. **The rest.** Workholding, lathe fittings, turret, posts, machines and tool libraries, until
   every GUI edit is a command and `modify` with a lambda is private. Also the face-to-edge
   query, with `on_face` and `loop_of`. As built: the commands of the catalog's last row, with
   `setup.workholding` (a template by id, a jaw set, or one from a `*.ocamhold` file) and
   `model.import`'s `fixture_of`; the tool-library commands, run by the tool library window, by
   `oxcam-cli toollib edit <file> <command> [args]`, by the MCP tool `toollib_edit` and by
   `oxcam.ToolLibrary`. The GUI imports a model in the background, keeps it
   (`Document::keepImported`) and runs `model.import`, which takes the kept file; the
   workholding dialog, the post settings, the tool library window and the turret go through
   `applyChange`. `Document::modify`, the model mutators and `addSetup` are private, with two
   friends: `DocumentEditor` (inside `libs/document/src`, for the commands) and
   `test::DocumentProbe` (`tests/support`, for tests that build fixtures); a source check
   (`cmake/CheckDocumentEdits.cmake`, the `modulegraph.document_edits` tests) fails the build
   when `modify` is public, when `Document` gains another friend, or when anything outside
   those two places names them. An end-to-end test builds a lathe project from a STEP file to
   G-code through `oxcam-cli` alone (`cli.lathe_edit_step_to_gcode`).

   Commands check what the window checks:
   - A post must load, its manifest id must be the only one in the project, and its id cannot
     change while a setup uses it.
   - A tool number used twice is a problem of the project or library (`validate`). An agent's
     command that adds one is refused, and the tool library window may still save one.
   - Fields given to a command are read as given, without the migrations of old files: a preset
     whose feeds are left out keeps them at 0 (ADR-0004).
   - `applyChange` and the tool library window's save compare with what the file form gives
     back, so values that do not survive the unit round trip (64 m/min, 75°) apply.

   The tool library window asks before it saves over a file that changed since it opened it.
   Attached to a window, MCP's `toollib_edit` is refused while a dialog, a menu or the
   simulation is open there, as `edit` is.

## Alternatives considered

- **Agents edit `project.json` directly.** No validation, no undo, and an agent cannot compute
  `ShapeRef` signatures. Rejected.
- **Drive the GUI by clicks and screenshots** (OS UI automation). Slow, needs a screen, breaks
  when a layout changes, and cannot name a face. Rejected.
- **Python first.** The bindings are optional and do not ship in the installer (ADR-0006 notes
  the cost of bundling CPython), and a second API in Python would drift from the GUI. Python
  stays a front end over the same commands.
- **Command objects with do/undo (`QUndoCommand` style).** Needs an inverse for every edit and
  Qt in the edit code. Snapshot undo (ADR-0002) already makes every edit undoable.
- **One MCP tool per command.** Fifty or more tools crowd an agent's context and grow with
  every command. A fixed set with `describe_command` scales.
- **A TCP port on localhost for the GUI.** Reachable by any local process and, through DNS
  rebinding, by web pages. A per-user local socket is not.
- **A separate `oxcam-mcp` program.** A second thing to install and configure for the same
  code. Rejected for `oxcam-cli mcp`.
- **A CPU rasterizer for `render`.** No OpenGL needed, but a second renderer whose pictures
  differ from the GUI's. Rejected for `libs/view`.
- **JSON as the CLI's default output.** Breaks today's users and scripts for no gain: agents
  pass `--json`.
- **Let the GUI reload a project the CLI edited.** Loses the user's unsaved edits or needs a
  merge. The lock file sends agents to `--attach` instead.
- **Separate CLI flags per field** (`--stepover 2`). Hundreds of flags that each need code
  and drift from the schema. The CLI takes the command's JSON instead.

## Consequences

- One place defines what an edit does. A bug fixed there is fixed for the GUI and for agents.
- Moving the GUI's edits onto commands is real work, spread over phases 2 and 5. Until it is
  done, an edit that is only a GUI lambda is something agents cannot do; the catalog shows
  exactly what they can.
- `render` needs the GUI's scene code moved into `libs/view` first, and a second library may
  now use OCCT.
- The command schemas are a public interface: changes to them need the versioning above, and
  each command needs tests of its validation and of its result.
- Agents can make the same mistakes users can (a wrong feed, a wrong hole). The safeguards are
  the user's: values shown in the GUI, generation refusing zeros, simulation, and undo.
