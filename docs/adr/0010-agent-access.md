# ADR-0010: Agent access: one command layer for the GUI, CLI, Python and MCP

- **Status:** proposed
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
- **What a command is:** a typed C++ function (`void setOperation(Project&, const
  SetOperationArgs&)`) plus a JSON adapter generated from one declaration of its arguments. The
  declaration gives the schema, so the schema cannot drift from the code.
- **Running one:** `run(Document&, name, args)` validates the arguments against the schema,
  resolves names and ids, and applies the function inside one `Document::modify` step. The undo
  label is the command's label ("Edit Rough pocket"). Snapshot undo stays as it is: a command
  needs no inverse.
- **Batches:** `runBatch(Document&, commands, label)` applies several commands as **one** undo
  step: all of them or none. This needs a small addition to `Document`: a step that spans
  several changes. Runtime caches (imported models by sha256) only grow and are keyed by
  content, so a batch that fails leaves nothing behind that matters.
- **Validation:** schema first (types, required fields, unknown keys refused). Then the domain:
  operation parameters against their `ParamDef` (kind, min, max, choices; unknown keys
  refused), references must exist, names must be unique. Finally `Project::validate()`: a
  command may not add a consistency problem. A refused command changes nothing and says why.
- **Objects by id or name:** an argument that names a setup, operation, tool or model takes its
  id or its unique name. Create commands return the new id and accept a name, so later
  commands in a batch can refer to it.
- **Reads are queries, not commands:** `project.get`, `setup.get`, `operation.get`,
  `model.faces`, `model.holes`, ... They never change the document and record no undo step.
- **The GUI moves onto commands.** New edits are written as commands and the GUI calls them.
  Existing `modify` lambdas move area by area (section 7). When the GUI's last edit is a
  command, `modify` with a lambda is no longer public outside `libs/document`, so a new edit
  cannot be written that agents cannot reach.

Command names are `<object>.<verb>`. The first catalog:

| Object | Commands |
|---|---|
| project | `project.new`, `project.set` (name, units, notes) |
| model | `model.import`, `model.replace` (a revised STEP; references re-matched), `model.remove`, `model.place` |
| setup | `setup.add`, `setup.set` (machine, WCS origin and axes, work offset), `setup.stock`, `setup.workholding`, `setup.remove`, `setup.duplicate` |
| operation | `operation.add`, `operation.set` (name, tool, preset, parameters, heights, preset overrides, enabled), `operation.geometry`, `operation.move`, `operation.duplicate`, `operation.remove` |
| tool | `tool.add`, `tool.set`, `tool.remove`, `tool.from_library`, `preset.add`, `preset.set` |
| tool library | `toollib.new`, `toollib.add`, `toollib.set` (edit `*.ocamtools` files, no project) |
| document | `undo`, `redo`, `save` |

`commands` lists every command with its schema and label; `operation.add` publishes one schema
per strategy, built from its `ParamDef`s.

### 2. Geometry an agent can name without a screen

An agent picks the same `ShapeRef`s the GUI does, by id instead of by click.

- **Ids:** `<model>:f12`, `<model>:e40`, `<model>:v3` for face, edge and vertex 12, 40 and 3
  (the 1-based TopExp index the GUI's pick already uses); `<model>` is the model's id or unique
  name. Ids are stable for one model file: the same STEP bytes give the same indices.
- **Queries describe geometry in words an agent can filter:**

  ```
  model.faces  {model, kind?: plane|cylinder|cone|..., normal?, near?: [x,y,z]}
  model.edges  {model, kind?: line|circle|..., on_face?: "bracket:f7"}
  model.holes  {setup | operation, bosses?: false}
  ```

  Each result has the id, kind, point, direction, radius, area or length, in the setup's WCS
  when a setup is given, else the project frame. `model.holes` uses the tool axis of the setup
  or operation (`holesAlongToolAxis`), and returns per hole an id (`bracket:h12`, named after
  its first wall face), entry point, direction, diameter, depth, bottom (through, flat, cone)
  and its wall faces.
- **Selecting:** `operation.geometry {operation, set|add|remove: [ids], side?}`. A hole id
  selects its wall faces, as a click does. Helpers mirror the GUI's: `{"same_size_as":
  "bracket:h12", "same_z": true}` (`sameSizeHoles`), `{"loop_of": "bracket:e40"}` (an
  outline from one edge). The command stores full `ShapeRef`s with signatures, exactly as a
  pick in the GUI does.
- **Re-import:** `model.replace` swaps in a revised STEP file and re-matches every reference by
  signature (DL-0005). The result lists what moved to a new index and what broke. Broken
  references stay in the project, reported by `project.check` with the operation and the old
  geometry, until the agent or the user selects again. Ids from before a replace are stale:
  the agent queries again.

### 3. The CLI

The existing subcommands stay. New ones are thin wrappers over the command layer:

```
oxcam-cli commands [--json]                          list commands and their schemas
oxcam-cli query <project.ocam> <query> [<args-json>]
oxcam-cli edit  <project.ocam> <command> [<args-json>] [-o out.ocam]
oxcam-cli edit  <project.ocam> --batch <edits.json | ->
oxcam-cli project new <out.ocam> [--name N] [--model part.step]
```

For example:

```
oxcam-cli query part.ocam model.holes '{"setup":"Op 1"}' --json
oxcam-cli edit part.ocam operation.add '{"setup":"Op 1","type":"drill","name":"Drill 6.8",
    "tool":"T3 6.8 drill","geometry":{"same_size_as":"bracket:h12"}}'
```

- **One file, one call:** `edit` opens the project, runs the command or batch, and saves
  atomically. A batch is all or nothing; nothing is written when any command fails.
- **`--json`** on every subcommand, old and new: stdout carries exactly one JSON object, logs go
  to stderr. Without it, output stays text for people.
- **Exit codes** keep today's meaning and become documented: 0 done, 1 done but problems found
  (validation issues, simulation excess, `--verify` deviation), 2 refused (bad arguments, a
  command's validation, a file that does not read), 3 internal error. Usage errors from CLI11
  map to 2.
- **Errors** in `--json` mode:

  ```json
  {"ok": false,
   "error": {"code": "InvalidArgument", "command": "operation.set", "index": 1,
             "path": "/parameters/stock_to_leave_xy",
             "message": "Stock to leave (XY) of Rough pocket: 150 mm is above the maximum, 100 mm"}}
  ```

  `code` is the `ocam::ErrorCode`, `index` the command's place in a batch, `path` a JSON
  pointer into its arguments. Messages name the value and where the user sets it, as
  generation errors already do.

### 4. The C++ API and the Python bindings

- **C++:** the typed command functions and their argument structs are the API
  (`ocam::document::commands`). `run`, `runBatch`, `catalog()` and the queries are the generic
  entry points every front end uses.
- **Python:** `Document` becomes editable. `oxcam.Document.new()`, `doc.edit(command, **args)`,
  `doc.batch([...])`, `doc.query(name, **args)`, `doc.undo()`, `doc.save(path)`. Arguments and
  results are the same JSON as the CLI's, as dicts. The binding is generic over the catalog,
  so a new command needs no binding code; a `.pyi` stub generated from the catalog at build
  time gives editors the names and arguments.

### 5. MCP

**Headless: `oxcam-cli mcp`**, an MCP server over stdio, in the program users already have. It
keeps documents open in memory, so an agent works the way a user does: open, edit, undo,
look, save. Tools (a small fixed set; the command schemas come from `describe_command`, so the
list stays short as commands grow):

| Tool | What it does |
|---|---|
| `open`, `new`, `save`, `close` | Documents by path |
| `list_commands`, `describe_command` | The catalog and one command's schema |
| `query` | Any query (project, setups, operations with their effective values, faces, edges, holes) |
| `edit` | A batch of commands, one undo step, all or none |
| `undo`, `redo` | The document's undo stack |
| `generate` | Toolpaths of an operation or setup, with statistics and errors |
| `simulate` | Simulation report of a setup (and stock left on the part) |
| `post` | G-code with a post and options; optionally the NC program |
| `render` | A PNG of the project: view, size, what to show (part, stock, toolpaths of an operation, simulated stock at a position) |

Long tools report progress and honour MCP cancellation through `ProgressSink` and
`CancelToken`.

**A running GUI**, so an agent can work in the user's open project:

- **Off by default.** A setting in Preferences ("Let AI agents connect to this window").
- **Local only.** The GUI listens on a local socket (a Unix domain socket in the user's runtime
  folder, a named pipe on Windows) that only the user's account can open. No TCP port, so
  nothing on the network and no web page can reach it.
- **Same entry point.** `oxcam-cli mcp --attach` bridges stdio to the running GUI, so an agent
  is configured once. Attached, the same tools act on the GUI's document, and three more appear:
  `get_selection` (what the user has selected: "drill these"), `select` (shows the agent's
  picks in the view) and `screenshot` (the window or the 3D view as the user sees it).
- **Visible.** The first connection asks the user. While an agent is connected the status bar
  says so, with a button to disconnect it. Every agent edit is one step on the window's undo
  stack, labelled "Agent: <label>", and the window updates as it does after any edit.
- Edits run on the GUI thread, between the user's own edits, through the same command layer.

### 6. Rules

**ADR-0004.** A command stores the values it is given, exactly, where the user sees them.
No command fills in a speed or feed: a value the agent leaves out is 0 or unset, as in the
GUI, and generation refuses with the same message it gives the user. Create commands make the
same object the GUI's "New" makes (its starting values are visible values, ADR-0004 rule 6),
and return the whole object, so the agent sees every value too. `operation.get` returns each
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
catalog may still change. Results carry the version. Commands write projects through the
normal file format, so files made by agents need no special handling.

### 7. Phases

1. **Look.** The command layer's core (`run`, schemas, errors), the queries (project,
   operations with effective values, faces, edges, holes), `--json` and structured errors on
   every CLI subcommand, and `oxcam-cli mcp` with `open`, `query`, `generate`, `simulate` and
   `post`. Agents can inspect and check projects and post them.
2. **Author.** Project, model, setup (stock, WCS, machine), tool and operation commands,
   geometry selection, batches, `oxcam-cli edit`, editable Python, MCP `edit`, `undo`, `save`.
   The GUI's property panel and tree edits for these move onto the commands in the same phase.
   An agent can build a milling project from a STEP file to G-code.
3. **See.** `render` to PNG without a window.
4. **The running GUI.** Local socket, `--attach`, selection, screenshot, the Preferences
   setting and the status indicator.
5. **The rest.** Workholding, lathe fittings, turret, posts, machines and tool libraries, until
   every GUI edit is a command and `modify` with a lambda is private.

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
- **Separate CLI flags per field** (`--stepover 2`). Hundreds of flags that each need code
  and drift from the schema. The CLI takes the command's JSON instead.

## Consequences

- One place defines what an edit does. A bug fixed there is fixed for the GUI and for agents.
- Moving the GUI's edits onto commands is real work, spread over phases 2 and 5. Until it is
  done, an edit that is only a GUI lambda is something agents cannot do; the catalog shows
  exactly what they can.
- The command schemas are a public interface: changes to them need the versioning above, and
  each command needs tests of its validation and of its result.
- Agents can make the same mistakes users can (a wrong feed, a wrong hole). The safeguards are
  the user's: values shown in the GUI, generation refusing zeros, simulation, and undo.

## Open questions for the maintainer

1. **One program or two:** `oxcam-cli mcp` (proposed) or a separate `oxcam-mcp`?
2. **Rendering without a window.** OCCT's offscreen view needs an OpenGL context (EGL or
   OSMesa on a server), and the OCCT visualisation code is in the GUI today. Options: move the
   scene building into a library allowed to use OCCT next to `cad` (a change to the module
   graph's rule that only `cad` uses OCCT), or draw meshes with a small CPU rasterizer. Which?
3. **GUI consent:** ask on every connection, once per session, or offer "always allow"?
4. **Tools an agent creates:** the GUI's starting "Default" preset values (proposed, visible and
   returned), or empty presets so the agent must set every speed and feed?
5. **CLI output:** text by default with `--json` (proposed), or JSON by default?
6. **A project open in the GUI and edited by `oxcam-cli edit`:** ignore (proposed: use
   `--attach` for open projects), warn through a lock file, or have the GUI reload?
