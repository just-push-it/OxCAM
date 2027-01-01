<p align="center"><img src="docs/branding/oxcam-logo.png" alt="OxCAM, with its ox mascot" width="420"></p>

OxCAM is an open-source CAM program for milling machines and lathes. You give it a STEP model,
and it makes the toolpaths, simulates the cut and posts the G-code. It is written from scratch
under clean-room rules and licensed under the GPL.

[Documentation](https://just-push-it.github.io/OxCAM/latest/) ·
[Discord](https://discord.gg/kUUKaJesYF) ·
[Downloads](https://github.com/just-push-it/OxCAM/releases) ·
[Contributing](CONTRIBUTING.md)

![A part held in a vise on a milling machine table, with its toolpaths shown under the spindle and tool](docs/images/readme-image.png)

## Status

OxCAM is in active development, and the latest release is on
[GitHub Releases](https://github.com/just-push-it/OxCAM/releases). Milling in 2.5D and 3D,
turning, and a good part of multi-axis milling work from start to finish: you can import a
model, set it up, generate toolpaths, simulate the stock and post a program.

> **The G-code has not been validated on a physical controller yet.** Dry-run every program,
> and help by recording results in
> [docs/validation/controller-dry-runs.md](docs/validation/controller-dry-runs.md).

## What it does

The [documentation](https://just-push-it.github.io/OxCAM/latest/) describes the program and each
operation. Start with [Getting started](https://just-push-it.github.io/OxCAM/latest/getting-started/),
which takes you from a model to a G-code program.

### Projects, tools and workholding

OxCAM reads STEP files (AP203, AP214 and AP242) and finds the holes and flat faces in them. A
project (`*.ocam`) holds the models, setups, stock, work offsets and toolpaths, with undo and
redo. Setups can carry sketches drawn on a face or on the setup's plane.

Tool libraries (`*.ocamtools`) hold milling, drilling, turning and probe tools, their holders
(made from dimensions or from a vendor's STEP file) and cutting-data presets. Speeds, feeds,
step-downs and stepovers come from those presets, or from values you override in the operation.
OxCAM never fills one in for you. If a feed is left at zero, it refuses to generate and tells
you where to set it ([ADR-0004](docs/adr/0004-output-is-what-the-user-sees.md)).

You place vises, dovetails, plates, chucks, collets and soft jaws on the stock. For 3-axis
milling, an operation's Collisions setting decides what happens near them: Avoid / trim, the
default, trims the toolpath to keep clear; Fail refuses it; Disabled checks nothing.
Multi-axis and wrapped toolpaths are not trimmed: where they reach a fixture, OxCAM shows the
place and does not post them there ([DL-0034](docs/design-log/0034-fixtures-and-holders.md)).
Machines come from a machine library, with their models imported from STEP or STL.

Most numeric fields take a formula. A formula can use the tool, the cutting values, the part's
size, the setup's fields and variables you define for the project.

### Milling

- 2.5D: facing, pocketing (with rest machining), contours with leads and holding tabs,
  chamfers, 2D trace and plunge roughing.
- Holes: drilling, tapping, thread milling inside and out, boring and back boring.
- 3D: Z-level roughing and rest roughing, then parallel, waterline, contour, flat area, pencil
  and steep/shallow finishing, and a 3D edge break.
- Probing with a spindle probe (surface, width, circle and corner), as a first pass.
- Arcs (G2/G3) fitted on operations that don't make arcs on their own.
- Folders that repeat their operations over a linear or circular pattern, the 4th axis
  included.

### Multi-axis milling

- 3+2 indexed setups, and a tool orientation per operation.
- 4th-axis wrapped pockets and contours, a barrel cam's track included.
- Simultaneous 5-axis ball finishing and swarf milling.
- 4-axis machines and table-table, head-table and head-head 5-axis machines, posted with tool
  centre point control (G43.4) or inverse-time feeds (G93).

### Turning

- Lathe setups on bar stock: facing, OD and ID roughing and finishing with nose-radius
  compensation, grooving (OD, ID and face), threading (G32, multi-start and tapered) and
  parting off.
- Holes on the spindle axis, second-side setups, a tailstock and a steady rest.
- Live tools for holes, milling and wrapped pockets, using C, Y and polar or cylindrical
  interpolation.
- A bar pull and a transfer to the sub-spindle, posted as one program.

### Simulation and checks

The stock simulation covers every rotating tool, tilted and turning tools too, and keeps the
in-process stock of each operation. It compares the result with the part (gouges, at size,
excess) and checks the holders, shanks, rapids, fixtures and the machine itself for collisions.
On request, OxCAM reads a posted program back and checks it against its toolpaths:
`oxcam-cli project post --verify` or the MCP `post` tool's `verify` option.

### Posting

Post processors are JavaScript programs
([ADR-0006](docs/adr/0006-javascript-post-processors.md)). [data/posts](data/posts) has
built-in posts for a generic Fanuc-style mill, 4-axis mill and lathe, a Haas-style mill and
lathe, Centroid CNC12 mills and lathes, and MASSO G3 mills and lathes. Libraries > Posts lists
them next to your own posts and the project's, and has an editor. To customize a built-in post,
copy it to My Posts. The documentation explains
[how posting works and how to write a post](https://just-push-it.github.io/OxCAM/latest/posts/).

Between operations you can insert stops, dwells, messages, raw G-code, or snippets from a
library of your own G-code templates.

### Programs

- `oxcam-gui` is the desktop application (Qt 6). It has the 3D view, the project tree, the
  libraries, simulation playback and preferences, and it can be translated
  ([docs/translations.md](docs/translations.md)).
- `oxcam-cli` works on projects without a window: it can create, query, edit, generate,
  simulate, post and render them. `oxcam-cli mcp` lets an AI agent do the same over the Model
  Context Protocol, either on its own or attached to an open OxCAM window
  ([ADR-0010](docs/adr/0010-agent-access.md)).
- The `oxcam` Python package opens, edits, generates, simulates and posts projects.

Every algorithm has an entry in [docs/design-log](docs/design-log) with its references and its
limits.

### Planned

- Mill-turn with several channels: synchronised spindles and more than one turret. The
  sub-spindle transfer and live tools are there, but OxCAM can't write multi-channel programs
  yet.
- Swiss-type machines.
- Checking the built-in posts on real controllers.

## Downloads

[GitHub Releases](https://github.com/just-push-it/OxCAM/releases) has ready-built downloads.
Each one contains `oxcam-gui`, `oxcam-cli`, the built-in posts and tool libraries, and the
licence. The warning under [Status](#status) applies to these programs as well.

On Windows, install OxCAM from the [Microsoft Store](https://apps.microsoft.com/store/detail/9P9F45VCHVS7).
Microsoft signs it and the Store keeps it up to date. The Store may get a version a few days after
GitHub, because Microsoft reviews each one.

GitHub Releases also has an installer (`-setup.exe`) and a `.zip` with the same programs. They are
not signed, so Windows shows a warning about an unknown publisher. The installer puts OxCAM in
Program Files and the Start menu and opens `.ocam` and `.ocamtools` files with it. A newer one
installs over it, and the uninstaller leaves your projects, settings and libraries. To use the
`.zip`, unpack it and run `bin\oxcam-gui.exe`.

macOS 15 or newer (Apple silicon) has a `.dmg`: open it and drag OxCAM to Applications. It is
signed, and Apple has checked it. The `.tar.gz` has the same programs without the app: unpack it
and run `bin/oxcam-gui`.

Linux has two downloads with the same programs: the `.tar.gz` archive and an `.AppImage`. Both
run on Debian 12, Ubuntu 22.04 or newer, and on other distributions with glibc 2.35 or newer.
The AppImage is OxCAM in one file: make it executable (`chmod +x OxCAM-*.AppImage`) and run
it. It mounts itself with FUSE 3 (`fusermount3`, in the `fuse3` package). The archive's `lib/`
folder holds the X11 libraries a system may lack. Fonts, OpenGL and X11 itself come from the
system: on Debian and Ubuntu the packages `libgl1`, `libopengl0`, `libx11-xcb1` and
`fontconfig`.

`oxcam-cli` and the `oxcam` Python module need only OpenGL and X11 (`libGL.so.1` and
`libX11.so.6`, from `libgl1`). They need them for every subcommand, because one of them,
`render`, draws the project. On a server without a display, run `render` under `xvfb-run`.

Each release's `SHA256SUMS` file has the SHA-256 hash of every download.

OxCAM checks GitHub for a newer release at startup, at most once a day, and says when there is
one (in the start hub and the status bar). Only the newest release's version is read; nothing
about you or your projects is sent. Turn it off in Edit > Preferences; Help > Check for Updates
asks at any time.

## Community

The [OxCAM Discord server](https://discord.gg/kUUKaJesYF) is the place for questions, ideas and
showing what you've cut. Bugs and feature requests go in the
[issue tracker](https://github.com/just-push-it/OxCAM/issues); Help > Report a Bug starts an issue
with your version, system, machine and post filled in.

## Contributing

Read [CONTRIBUTING.md](CONTRIBUTING.md) first. Every commit needs a DCO `Signed-off-by` line,
and the clean-room rules are mandatory.

## Building from source

You need CMake 3.25 or later, Ninja, a C++20 compiler (MSVC 19.3x+, GCC 12+ or Clang 16+) and
[vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set. vcpkg installs the
dependencies listed in [vcpkg.json](vcpkg.json), among them OpenCASCADE, Clipper2, Eigen,
oneTBB, QuickJS-ng and Qt 6.

```bash
cmake --preset linux-gcc-headless
cmake --build --preset linux-gcc-headless
ctest --preset linux-gcc-headless
```

On Windows, build from an "x64 Native Tools" developer prompt (or after `vcvars64.bat`) with
the `msvc-headless` preset. `cmake --list-presets` shows them all.

| Presets | What they build |
|---|---|
| `*-headless` | Libraries, CLI and tests (Debug) |
| `*-gui` | The same plus the Qt 6 desktop application (Debug) |
| `*-release` | The GUI build, optimized (RelWithDebInfo). Use these for real work: the simulation is about 100× faster |
| `ci-*` | Optimized, with assertions kept and warnings as errors |
| `linux-clang-asan`, `linux-clang-fuzz` | Sanitizers and libFuzzer targets |

The first GUI build takes a long time because vcpkg compiles OpenCASCADE and Qt from source.
Later builds reuse its binary cache. Run the tests in parallel with
`ctest --preset <preset> -j N`.

To make a package, run `cmake --build --preset msvc-release --target package`. It writes a
relocatable ZIP (Windows) or TGZ named `OxCAM-<version>-<system>-<arch>`. The release workflow
installs the build into a staging folder instead and makes the downloads from that: the archives,
the Windows installer ([oxcam.iss](packaging/windows/oxcam.iss)) and the Linux `.AppImage`
([release-linux-appimage.sh](.github/scripts/release-linux-appimage.sh)). It also builds the package
for the Microsoft Store ([AppxManifest.xml](packaging/windows/store/AppxManifest.xml)) as the run's
`store-package` artifact, which is not part of the release.

### Python bindings

The bindings are optional and need nanobind:

```bash
python -m pip install nanobind
cmake --preset msvc-release -DOCAM_BUILD_PYTHON=ON -DPython_EXECUTABLE=/path/to/python
```

The package is written to `build/<preset>/python/oxcam`. Add `build/<preset>/python` to
`PYTHONPATH`; on Windows also set `OXCAM_DLL_DIR=build/<preset>/bin`.

### Running a build

```bash
build/msvc-gui/bin/oxcam-gui path/to/part.step     # GUI; without a file it opens the start hub
oxcam-cli project post build/<preset>/fixtures/sample_project.ocam -o part.nc --verify
oxcam-cli project simulate build/<preset>/fixtures/sample_project.ocam --resolution 0.5
```

The build generates test fixtures in `build/<preset>/fixtures/`: STEP files and sample projects
such as `plate32_project`, `shaft_project` and `rotary_project`. There is a sample tool library
in [data/tool-libraries](data/tool-libraries/sample-metric.ocamtools). Its cutting values are
generic starting points, so check them against your tool vendor's data.

### Releasing

1. Bump the version in `CMakeLists.txt` and `vcpkg.json`.
2. In [CHANGELOG.md](CHANGELOG.md), rename the `## Unreleased` heading to `## <version>` (for
   example `## 0.3.0`) and check that it describes every change users will notice. The start hub
   shows this section as "What's new" and the GitHub release uses it as its notes. The
   `release.changelog_describes_version` test fails while it is missing.
3. Merge that, then push a tag that matches the version (`v0.3.0` for version 0.3.0). The
   [release workflow](.github/workflows/release.yml) refuses a tag without its changelog
   section or without the secrets that sign the macOS app, builds the downloads, tests the Windows
   installer and the macOS app and publishes the release. Its notes start with the changelog section
   and put the Microsoft Store link first for Windows. Running
   copies of OxCAM find it on their next daily check. The
   [docs workflow](.github/workflows/docs.yml) then adds the release's copy of the documentation,
   taken from the tag, and points `latest` at it.
4. Start a new `## Unreleased` section for the next release.

### Repository layout

| Path | Contents |
|---|---|
| `libs/` | Core libraries (foundation, geom2d, geom3d, cad, tooling, machine, toolpath, strategies, sim, post, document). Each has a public `include/ocam/<lib>/` and a private `src/`. |
| `apps/` | `oxcam-cli` (headless) and `oxcam-gui` (Qt 6). |
| `bindings/python/` | The `oxcam` Python package (nanobind). |
| `data/` | Bundled machines, post processors (JavaScript), tooling blocks and a sample tool library. |
| `examples/` | An example post processor to start your own from (`examples/posts`). |
| `schemas/` | JSON Schemas for tool library, project, workholding and machine files. |
| `tests/` | Unit, golden-file, fixture and fuzz tests. |
| `translations/` | Qt Linguist translation files. |
| `docs/adr/` | Architecture decision records. |
| `docs/design-log/` | One entry per algorithm, with citations. |
| `docs/ip/` | Clean-room IP policy and patent-review records. |
| `docs/user/` | The user documentation site ([mkdocs.yml](mkdocs.yml)), post processors included. |
| `packaging/` | The Windows installer (Inno Setup), the Microsoft Store package (MSIX) and the macOS app's `Info.plist`. |
| `tools/` | Build tools: the generated tables of the user documentation, and its site with a copy for each release. |

[cmake/ModuleGraph.cmake](cmake/ModuleGraph.cmake) enforces the library layering when CMake
configures the build.

## License

GPL-3.0-or-later. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
