# OxCAM: instructions for coding agents

Read [CONTRIBUTING.md](CONTRIBUTING.md) for the clean-room, design-log and code rules. The rule
below overrides convenience everywhere in this repository.

## Lint locally before you push or open a PR

Run the same checks as the CI `lint` job ([.github/workflows/ci.yml](.github/workflows/ci.yml))
and fix every failure before `git push` or opening a pull request. Never push to find out.

- **clang-format 18** (the CI version; other versions format differently):
  `clang-format-18 --dry-run --Werror $(git ls-files '*.cpp' '*.hpp' '*.h')`
- **REUSE**: `reuse lint`
- **DCO**: every commit carries a `Signed-off-by:` line (`git commit -s`).

If a tool is missing locally, say so and get it (or run the checks on the Debian VM) rather
than skip the check.

## Reply on review comments you address

When you fix a review comment on a pull request (CodeRabbit or a person), reply on that
comment's thread once the fix is pushed, so it is easy to see what has been addressed:
"Fixed in `<commit>`: <what changed>". If you skip a comment, reply there with the reason.
Reply in the thread (`gh api repos/<owner>/<repo>/pulls/<pr>/comments/<id>/replies -f body=...`),
not as a new PR comment.

## Bump `kToolpathRevision` when toolpaths change

Projects save their generated toolpaths (`cache/toolpaths.json`) under a key of the inputs, the
program version and `kToolpathRevision`
([Generate.hpp](libs/document/include/ocam/document/Generate.hpp)). A change that makes any
strategy cut differently from the same inputs (a fix, a new default, a different ordering or
link) must bump it in the same PR and add a line to the list above it; otherwise reopened
projects keep showing the old toolpaths until a parameter changes. While iterating between
commits the key does not change from build to build: use **Regenerate Toolpaths** to see a
new build's output.

## No test code in the shipped programs (ADR-0009)

Test code never goes in `apps/` or `libs/`: they are linked into what users install. See
[docs/adr/0009-no-test-code-in-release-binaries.md](docs/adr/0009-no-test-code-in-release-binaries.md).

- **GUI checks:** a new check is an option of `oxcam-gui-test` (`tests/gui/main.cpp`), never of
  `oxcam-gui`. When it needs something inside a window, add a method to that class's probe in
  `tests/gui/probes` (the class has `friend class test::XProbe;`). Do not add a public method
  to the class for it, and do not call something a test hook in the product.
- **Library helpers only tests use** go in `tests/support`. **Diagnostics** go behind
  `#if OCAM_DEV_TRACES`. No environment variable may change what a release program computes.
- When you move test code out of a program, add its marker texts to `OCAM_TEST_CODE_MARKERS`
  in [tests/CMakeLists.txt](tests/CMakeLists.txt), so the `release.*` tests keep it out.

## Looking at the app: screenshots with `oxcam-gui-test`

To see a project, a toolpath or the simulation (when troubleshooting or checking a change), run
`oxcam-gui-test`, not `oxcam-gui`: `oxcam-gui` only opens a file. `oxcam-gui-test` is built in
`build/<preset>/bin` with the tests and runs the same application code. For example:

- `oxcam-gui-test --quiet-windows --smoke-test <project.ocam> --screenshot <out.png>` saves the
  3D view; `--screenshot-window` saves the whole window.
- `--screenshot-sim <out.png> --sim-position <op>:<move>` (with `--smoke-test`) saves the
  simulated stock at that playback position.

The header of [tests/gui/main.cpp](tests/gui/main.cpp) lists every option, `--help` prints
them, and [tests/gui/CMakeLists.txt](tests/gui/CMakeLists.txt) has working command lines.
`--quiet-windows` keeps the windows off the screen and out of the focus.

## The output is exactly what the user sees (ADR-0004)

OxCAM's output drives machine tools. **Every speed and feed in a toolpath or G-code program
must be a value the user can see where they set it, exactly as shown, 100% of the time.**
See [docs/adr/0004-output-is-what-the-user-sees.md](docs/adr/0004-output-is-what-the-user-sees.md).

- **Never** add a fallback, default, minimum or derived substitute for a speed or feed the user
  left at 0. Zero means zero.
- If a zero cannot work in the output (a feed move with no feed, no spindle speed), **refuse to
  generate** with a message naming the value and where to set it. Do not invent a number.
- **Never** scale, clamp or compensate a feed or speed between the preset and the output
  (no arc feed compensation, no automatic slow-downs). If a behaviour must change a feed, make
  it a visible, labelled parameter the user controls.
- Show derived values (spindle speed, feed rate, tapping feed) in the editors next to their
  inputs. Plunge, ramp and lead feeds are their own values, set by the user. Never show a value
  as a fixed text ("at the feed rate"): what the output uses is a value the user can change.
- A parameter's default lives only in its `ParamDef`; read parameters through `ParamReader`,
  never with a second literal default.
- **Post processors are exempt** (ADR-0004 amendment, 2026-10-24). The rule covers everything
  up to the NC program handed to the post. A post is the user's customization for one machine
  and may change the output, feeds and speeds included. Posts are JavaScript programs only
  ([ADR-0006](docs/adr/0006-javascript-post-processors.md)); see [docs/posts](docs/posts/README.md).
- When in doubt, ask the maintainer rather than assume.
