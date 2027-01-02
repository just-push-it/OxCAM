# Getting started

This page takes one part from a STEP file to a G-code program: import the model, check the
setup, give an operation a tool and something to cut, simulate it and post it. Each step links
to the page that covers it in depth.

!!! warning "Dry-run every program"
    The G-code has not been validated on a physical controller yet. Dry-run every program on
    your machine before you cut.

## Install

On Windows, install OxCAM from the
[Microsoft Store](https://apps.microsoft.com/store/detail/9P9F45VCHVS7). For macOS and Linux, download it from
[GitHub Releases](https://github.com/just-push-it/OxCAM/releases).

### Windows

OxCAM in the [Microsoft Store](https://apps.microsoft.com/store/detail/9P9F45VCHVS7) needs Windows 10
version 1903 or newer. Microsoft signs it and the Store keeps it up to date. The Store may get a
version a few days after GitHub, because Microsoft reviews each one.

You can also download the installer, `OxCAM-<version>-Windows-AMD64-setup.exe`, from
[GitHub Releases](https://github.com/just-push-it/OxCAM/releases). It needs the same Windows and an
administrator's permission. It is not signed, so Windows shows a warning about an unknown
publisher: in "Windows protected your PC", choose **More info**, then **Run anyway**.

The installer puts OxCAM in Program Files and in the Start menu. A double-click on a project
(`.ocam`) then opens it, and one on a tool library (`.ocamtools`) adds it to your
[tool libraries](tool-library.md) and shows it.

To update, run the newer version's installer. Close OxCAM first: the installer asks you to if it
is open. To uninstall, use **Settings > Apps** in Windows. Your projects, settings and libraries
stay as they are both times.

There is also a `.zip` with the same programs, for a PC where you can't install: see
[The archives](#the-archives).

### macOS

OxCAM needs macOS 15 or newer and a Mac with Apple silicon. Open
`OxCAM-<version>-Darwin-arm64.dmg` and drag OxCAM to Applications. The first time you start it,
macOS asks whether to open an app you downloaded.

A double-click on a project (`.ocam`) then opens it in OxCAM, and one on a tool library
(`.ocamtools`) adds it to your [tool libraries](tool-library.md) and shows it.

The command-line program is in the app: `/Applications/OxCAM.app/Contents/MacOS/oxcam-cli`.

To update, quit OxCAM and drag the newer version to Applications in its place. To uninstall, drag
OxCAM to the Trash. Your projects, settings and libraries stay as they are both times.

### The archives

The `.zip` for Windows and the `.tar.gz` for macOS and Linux need no installing. Unpack the
archive and run `bin/oxcam-gui`. The archive has the program, the command-line `oxcam-cli`, and in
`share/oxcam` the built-in posts, machines and setup sheet and a sample tool library. Keep the
archive's folders together: OxCAM reads its built-in posts and machines from `share/oxcam`. In the
macOS app those files are in `OxCAM.app/Contents/Resources`.

### Linux

OxCAM for Linux runs on Debian 12, Ubuntu 22.04 or newer, and on other distributions with glibc
2.35 or newer. Besides the archive there is an `.AppImage`, OxCAM in one file: make it
executable (`chmod +x OxCAM-*.AppImage`) and run it. It needs FUSE 3 (the `fuse3` package).

### Checking a download

Each release has a file `SHA256SUMS` with the SHA-256 hash of every download. To compare, run
`Get-FileHash <file>` in PowerShell on Windows, `shasum -a 256 <file>` on macOS or
`sha256sum <file>` on Linux.

### Newer releases

OxCAM asks GitHub for the newest release's version when it starts, at most once a day, and says
when there is one. Nothing about you or your projects is sent.
[Preferences](preferences.md#the-update-check) says how to turn it off.

## Import a model

OxCAM opens on its [start hub](main-window.md#the-start-hub). Click **Import STEP model** and
choose a STEP file (`.step` or `.stp`; AP203, AP214 or AP242). OxCAM makes a new project with the
model in it and adds a first setup for it.

You can also start `oxcam-gui` with the path of a STEP file or a project. In a project that is
already open, **File > Import STEP** (++ctrl+i++) adds another model.

The window now shows the model in the 3D view, the **Project** tree on the left and the
**Properties** panel on the right. Drag with the left button to orbit, drag with the middle
button to pan, and turn the wheel to zoom. ++f++ fits the model in the view.
[The main window](main-window.md) describes all of it.

Save the project with **File > Save** (++ctrl+s++). A project is one `.ocam` file with its
models in it, and OxCAM does not save on its own. See
[Project files and saving](project-files.md).

## Check the setup

A setup is one clamping of the part on one machine. Click **Setup 1** in the project tree to
show its page in the **Properties** panel, and go through it from the top:

1. **Machine**. The first setup of a new project is on the built-in
   **Generic 3-axis vertical machining centre**. Choose your own machine once you have made one
   in **Libraries > Machine Library**. See [Machines](machines.md).
2. **Stock**. Set the **Shape** and **Size** of the material the part is cut from. See
   [Stock and workholding](stock-and-workholding.md).
3. **Workholding**. **Set up...** chooses a vise, a chuck or a fixture plate. You can leave it
   for a first program; with workholding in the setup, OxCAM checks the toolpaths against it.
4. **WCS**. The work coordinate system is where the program's X0 Y0 Z0 is and which way its
   axes point. Set the work offset and the origin to match how you will touch off on the
   machine. See [The WCS](setups.md#the-wcs).

[Setups](setups.md) covers the whole page. A second clamping of the same part is a second setup:
**Setup > Add Setup**.

## Get a tool into the project

Operations use the project's own tools, and a new project has none. OxCAM lists no tool library
to begin with, so add one first:

1. Open **Libraries > Tool Libraries**.
2. Click **Import** and choose the sample library that comes with OxCAM, `sample-metric.ocamtools`.
   With the Windows installer it is in `share\oxcam\tool-libraries` in the folder OxCAM is installed in,
   normally `C:\Program Files\OxCAM`. In the macOS app it is in
   `OxCAM.app/Contents/Resources/tool-libraries`. In an archive it is in
   `share/oxcam/tool-libraries`, in the folder you unpacked. With the AppImage, run
   `./OxCAM-*.AppImage --appimage-extract 'usr/share/oxcam/tool-libraries/*'`: the library is then in
   `squashfs-root/usr/share/oxcam/tool-libraries`. Or click **New Library** and add your own tools with
   **New Tool**.
3. Check the tool's cutting preset. A preset holds the speeds, feeds and depths of cut for one
   material or job, and operations take their speeds and feeds only from a preset. The sample
   library's values are generic starting points: replace them with your tool vendor's data.

You do not have to copy tools into the project by hand. Choosing a library tool for an operation
copies it, as the next step shows. See [Tool library](tool-library.md).

## Add an operation

This example cuts a pocket. **Setup > Add Operation > 2D > 2D pocket** adds the operation to the
setup, selects it in the tree and opens its page. The **Toolpaths** buttons on the toolbar and
a setup's right-click menu have the same list. [Operations](operations.md) lists every
operation.

The page has tabs. Work through them left to right:

1. **Cutting**. Under **Tool**, choose **Select from library…**, pick an end mill that fits the
   pocket and click **Select**. The tool is copied into the project with its holder, and the
   operation takes its first **Cutting preset**. The speeds and feeds under it start at the
   preset's values, and a value you change here applies to this operation only.
2. **Geometry**. Click **Select**, click the pocket's floor in the 3D view, then **Done**.
   Other operations take other geometry: a 2D contour takes faces or edges, a hole operation
   takes hole faces.
3. **Heights**. Check where the tool retracts to and how deep it cuts.
4. **Settings**. Set how it cuts: the stock to leave, the entry into the material, the step
   downs.

OxCAM never fills in a speed or a feed. A value left at 0 that the toolpath needs stops the
toolpath from being generated, and the message names the value and where to set it.

A numeric field also takes a formula, such as `#tool_diameter * 0.4`: see
[Formulas and variables](formulas.md).

## Read the toolpath

OxCAM generates an operation's toolpath in the background whenever the operation or anything it
depends on changes, and draws it in the 3D view. The icon in front of the operation in the tree
says where it is:

| Icon | Meaning |
| --- | --- |
| Blue turning arc | The toolpath is being generated. |
| Green tick | The toolpath is ready. |
| Orange triangle | The toolpath has warnings. The operation's page lists them. |
| Red circle with a cross | No toolpath. The operation's page says why under **No toolpath**. |

A red cross on a first operation is most often a missing tool, a missing cutting preset, a feed
at 0 or no geometry. [Troubleshooting](troubleshooting.md#why-is-there-no-toolpath) explains the
messages.

**Setup > Regenerate Toolpaths** generates the setup's toolpaths again.

## Simulate

**Setup > Simulate** (++f5++) cuts the setup's stock with its toolpaths, in order, and checks
every move for collisions. The result shows in the 3D view and in the **Simulation** panel,
paused. With one of the setup's operations selected, it opens at that operation's start. Press
the play button or ++space++ to play.

The panel's **Collisions** list names each place where the holder, the shank or a rapid move met
material. Double-click a line to go there.

While the simulation is open the program is locked. Close the simulation panel to edit again.
See [Simulation](simulation.md).

## Post the program

**Setup > Post Process** (++ctrl+p++) writes the setup's program:

1. The **Post process** dialog opens. **Post** is the post processor that writes the program for
   your machine's control. Choose it, set its **Program options**, and click **Post**.
2. The **Posted program** window shows the program and any warnings. **Save As...** writes it to
   a file. Nothing is written to disk until you save.

When something stops the program, OxCAM shows **The program was not posted:** with one line per
problem and writes nothing. [Posting a program](posting.md) covers the dialog and the program,
and [Post processors](posts/README.md) covers the posts and how to write one for your machine.

Verify the program on the machine (dry run, single block, reduced rapids) before you cut.

## Where to go next

- A second side of the part: [Several setups](setups.md#several-setups).
- A vise or a chuck in the setup, and the checks against it:
  [Stock and workholding](stock-and-workholding.md) and [Keep-outs and collisions](keep-outs.md).
- Your own machine and its limits: [Machines](machines.md).
- Posting and simulating without the window: [The command line](cli.md).
