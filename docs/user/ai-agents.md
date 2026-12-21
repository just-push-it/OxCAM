# AI agents

An AI agent can work on an OxCAM project through the Model Context Protocol (MCP). `oxcam-cli mcp`
is the MCP server: an MCP client starts it and talks to it over stdin and stdout. It runs in one
of two ways.

| Command | What the agent works on |
| --- | --- |
| `oxcam-cli mcp` | Project files, without a window. The agent opens, edits and saves `.ocam` files itself. |
| `oxcam-cli mcp --attach` | The project open in OxCAM's window. You see each change as it is made, and can undo it. |

Everything runs on your computer. Nothing is open to the network.

## Connecting a client

In your MCP client, add a server that runs one of the two commands over stdio. Give the full
path of `oxcam-cli` (it is in OxCAM's `bin` folder) if that folder is not on your `PATH`:

```sh
oxcam-cli mcp --attach
```

With several OxCAM windows open, name the one to attach to by its project's path or by its
process id:

```sh
oxcam-cli mcp --attach --window C:\jobs\bracket.ocam
```

## Letting agents connect to the window

Attaching is off until you turn it on.

1. In **Edit > Preferences > General**, tick **Let AI agents connect to this window** and click
   **OK**. The setting applies to every OxCAM window, and unticking it in any of them
   disconnects the agents from all of them.
2. Start the agent with `oxcam-cli mcp --attach`.
3. The first time an agent connects after OxCAM starts, OxCAM asks **An AI agent asks to
   connect to this window.** and names the program that connected. Click **Allow** only if you
   started this agent. **Don't Allow** is the default button, so Enter or Esc turns it away.

Once you allow one, any program running as you can connect too, until OxCAM closes or you
disconnect them. Only your user account can connect.

After **Don't Allow**, agents are refused until you untick and tick the preference again, or
start OxCAM again.

The status bar shows the state while agents are allowed: **AI agent asking to connect**,
**AI agent connected** (or the number of agents connected), or **AI agents allowed** when none is
connected. **Disconnect** beside it disconnects every agent from the window; the next one that
connects is asked about again.

## What an agent can do

An agent works with these tools:

| Tool | What it does |
| --- | --- |
| `open`, `new`, `close` | Open a project file, make a new one (with a STEP file imported when given), close one. |
| `list_commands`, `describe_command` | The catalog of queries and edits, and one command's arguments. They are the same commands as [`oxcam-cli commands`](cli.md#commands) lists. |
| `query` | Reads the project: its summary, a check for problems, its variables, a sketch, the inspection plan, a setup, an operation, a model's faces, edges and holes. Changes nothing. |
| `edit` | Runs one edit or a batch of them as one undo step, all or none. Never saves. |
| `undo`, `redo` | Undo and redo. |
| `save` | Writes the project to its file, or to another one. |
| `toollib_edit` | Changes a tool library file (`.ocamtools`) and saves it. |
| `generate` | Generates the toolpaths of the project, a setup or an operation, and reports moves, lengths, times, warnings and errors. |
| `simulate` | Simulates a setup and reports the volume removed, collisions, gouges and stock left. |
| `post` | Posts a setup to G-code, returned as text or written to a file. |
| `render` | A PNG of the project as the 3D view shows it, drawn without a window. |

Attached to the window, three more:

| Tool | What it does |
| --- | --- |
| `get_selection` | What you have selected: the item in the project tree, and the faces, edges and vertices picked in the 3D view. |
| `select` | Selects an item in the project tree and geometry in the 3D view, to show you what it means. |
| `screenshot` | A PNG of the window as you see it, or of the 3D view alone. |

An agent does not set speeds and feeds for you. As everywhere in OxCAM, a speed or feed left
at 0 stays 0, and generating a toolpath with one is refused.

## Working in the window

Each edit an agent makes is one step in **Edit > Undo**, named **Agent: ...**, so you can undo
it like your own changes. The agent's own `undo` and `redo` work only on an agent's step and
leave your steps alone.

An agent's edit is refused, with the reason, while the window cannot take it:

- the simulation is open;
- a dialog or a menu is open;
- the window is opening or importing a file;
- you are dragging an item in the project tree.

When an agent saves, the status bar says **Saved** with the file's name and **(AI agent)**.

### Where an agent writes files

Attached to the window, an agent writes files (the project, G-code, pictures, tool libraries)
in the project's folder. For a file anywhere else, OxCAM asks **An AI agent asks to write ...
outside the project's folder:** and shows the path. **Don't Allow** is the default. G-code
must have the extension of the post that wrote it. An existing file is replaced only when the
agent asks to overwrite it.

## Working on files without a window

`oxcam-cli mcp` without `--attach` needs no OxCAM window and no preference. The agent opens the
projects it works on, and writes files wherever its own account can.

It does not write a project behind a window's back. `save` is refused while the file is open in
an OxCAM window (see
[Opening a project in two places](main-window.md#opening-a-project-in-two-places)), and over a
file that another program saved since the agent opened it, unless the agent asks to overwrite.

## When attaching fails

`oxcam-cli mcp --attach` still starts when it cannot reach a window, and answers each tool call
with an error that says why:

| Error | Meaning |
| --- | --- |
| `NoWindow` | OxCAM is not running, or no window has the project named with `--window` open. |
| `AgentsOff` | OxCAM runs but **Let AI agents connect to this window** is off. |
| `SeveralWindows` | Several windows let agents connect. Start the agent with `--window`. |
| `NotAllowed` | You answered **Don't Allow**. |
| `Disconnected` | The window closed, or you disconnected the agent, during the request. |

The status bar says **AI agents cannot connect:** with the reason when the window itself cannot
listen for agents.
