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

## Issues and PRs in plain words

Run the humanizer skill on every issue, pull request description and review reply before you
post it. Open with what the user will see change, in a machinist's words ("rest roughing no
longer recuts the corners the bigger tool already cleared, because it now allows for the tool's
corner radius"), then how. Internal names (bands, slack, `kShankTouch`) come after that, if at
all.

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

## Run the performance suite after toolpath changes

After any change to how a strategy cuts or how fast it generates, run
`bash ~/.oxcam/vm-test.sh --perf` on the test VMs ([tests/perf/README.md](tests/perf/README.md)).
It generates every operation of the reference projects, checks them in the simulation (no errors,
no gouges) and fails any that goes over its time budget. Put its table in the PR. Lower a budget
when a change makes its operation faster; raise one only with the reason in the PR.

## No test code in the shipped programs (ADR-0009)

Test code never goes in `apps/` or `libs/`: they are linked into what users install. See
[docs/adr/0009-no-test-code-in-release-binaries.md](docs/adr/0009-no-test-code-in-release-binaries.md).

- **GUI checks:** a new check is an option of `oxcam-gui-test` (`tests/gui/main.cpp`), never of
  `oxcam-gui`. When it needs something inside a window, add a method to that class's probe in
  `tests/gui/probes` (the class has `friend class test::XProbe;`). Do not add a public method
  to the class for it, and do not call something a test hook in the product.
- **Library helpers only tests use** go in `tests/support`. **Diagnostics** go behind
  `#if OCAM_DEV_TRACES`. No environment variable may change what a release program computes.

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

## UI changes: before and after screenshots in the PR

A pull request that changes anything the user sees (a window, a dialog, a panel, a menu, the 3D
view) shows **before and after screenshots** of each change in its description.

- Take them with `oxcam-gui-test` on the Debian VM (see above), never on the maintainer's
  desktop: "before" from `origin/main`, "after" from the PR's branch, of the same project and the
  same state. Crop to the part that changed.
- Commit them on the PR's branch under `docs/images/pr/` and embed them by that commit's SHA, so
  the link keeps working after they are removed:
  `![after](https://raw.githubusercontent.com/just-push-it/OxCAM/<sha>/docs/images/pr/<name>.png)`.
  Say in a line under them what changed.
- Remove `docs/images/pr/` in a later commit before the PR is merged: the images never reach
  main.
- When review changes the UI again, add new "after" screenshots and update the description.

## No text on screen that nobody asked for

Put on screen only the fields, labels and messages the issue or the maintainer asked for. Err on
the side of too little text, never "this might be helpful": no extra captions, hints, notes next
to a field ("at Ø…"), explanatory tooltips or intro lines. If you think some text would help,
ask in the PR rather than add it.

## Sensible defaults, and the user's settings win (ADR-0013)

OxCAM does not protect users from their own settings. Read
[docs/adr/0013-explicit-settings-win.md](docs/adr/0013-explicit-settings-win.md) before you
change what an operation does.

- **A setting the user made is used as set.** Never cap, clamp, trim or replace it with a
  built-in limit because the result might be unsafe or "wrong" (a drill with Depth "Full
  diameter" goes past a floor; a Z range the user limited is cut in full).
- **Defaults are the common, reasonable case.** Once the user changes one, stop second-guessing.
- **No quiet overrides.** When settings conflict, the more specific one wins, or say so clearly.
- **A setting doing its job is not an override.** With Avoid / trim on, what the tool can't
  reach is left out without a warning: that is what the user asked for. If nothing at all is
  left to cut, generation refuses with a message.
- **A built-in choice the user would reasonably want is a visible parameter**, defaulting to
  the expected behaviour.
- Refusing to generate with a clear message is fine when the output cannot work. Real bugs
  (gouges, collisions) are still fixed.
- When unsure whether something honours a setting or overrides it, ask the maintainer.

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
  ([ADR-0006](docs/adr/0006-javascript-post-processors.md)); see [docs/user/posts](docs/user/posts/README.md).
- When in doubt, ask the maintainer rather than assume.
