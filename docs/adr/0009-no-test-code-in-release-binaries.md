# ADR-0009: No test code in the shipped programs

- **Status:** accepted, amended 2026-12-03 (no marker check; see the end)
- **Date:** 2026-11-30

## Context

All OxCAM libraries are static (`ocam_add_library`), and the programs link them, so whatever a
library or an application source holds is in the program a user installs, used or not.

A review found test code in both:

- `oxcam-gui` held about 4,650 lines of test drivers behind about 95 command-line options
  (`--smoke-test`, `--screenshot-*`, `--*-test`), the 121 GUI checks ran the shipped program
  through them, and `HolderEditorCheck.cpp` was linked in.
- About 70 public methods of the GUI classes were called only by those drivers (`snapshot()`,
  `pickGaugeAt`, `setFolderOverride`, ...).
- The test memory cap (`tests/support/MemoryCap.cpp`) was compiled into `oxcam-gui` and
  `oxcam-cli`, reading `OCAM_MEMORY_CAP_GB` on users' machines.
- The libraries had API only tests use (`compareToolpaths`, the STEP cache counters,
  `viseTemplate`) and debug environment variables in the strategies, one of which
  (`OCAM_CE_MAX_ROUNDS`) changed toolpaths.

The maintainer's decision, 2026-11-30: test code does not live inside release binaries.

## Decision

The shipped programs and libraries hold only product code. The same checks run against the same
product code from programs and libraries of their own:

- **GUI.** The application's code is a library, `oxcam_gui_lib`; `oxcam-gui` is a short
  `main.cpp` on it that takes a file, `--help` and `--version`. The checks are a separate
  program, `oxcam-gui-test` (`tests/gui`), on the same library, with the same options and test
  names as before. Startup both share is in `AppStartup`.
- **What the checks need inside a window** (its private widgets, a click at a point) is in a
  **probe** class in `tests/gui/probes`, which the window's class names as a friend. A friend
  declaration produces no code. A method stays in the product class only when the product calls
  it.
- **Library helpers only tests use** go to `tests/support` (`ocam_test_support`).
- **Developer diagnostics** in the libraries (traces printed under an environment variable) are
  compiled only with the CMake option `OCAM_DEV_TRACES` (off by default). No environment
  variable changes what a release program computes.
- **Developer tools** (`oxcam-i18n-strings`) are built with the tests and never installed.
- **The test memory cap** is compiled only into test programs (`oxcam-gui-test` and the Catch2
  programs). Tests of a shipped program (the `cli.*` tests) run it through the launcher
  `oxcam-capped-run` (`tests/support/capped-run`), which caps it from outside.

### The check

`cmake/CheckReleaseClean.cmake` looks in a program for texts only test code has (its options,
its messages), as 8-bit and UTF-16 strings. The CTest tests `release.no_test_code_oxcam-gui` and
`release.no_test_code_oxcam-cli` (label `release`) run it in every CI build, and
`release.no_test_code_finds_markers` runs it on `oxcam-gui-test` to show it finds them. When
test code moves out of a program, its markers go into `tests/CMakeLists.txt` so it cannot come
back.

## Consequences

- A test hook can no longer be a public method or an option of the shipped program. Writing
  one means a probe (or a helper in `tests/support`) and a friend line in the class.
- The checks still exercise the real application code: `oxcam-gui-test` links the same
  `oxcam_gui_lib` that `oxcam-gui` does. They do not run the `oxcam-gui` binary itself, so its
  `main.cpp` is covered only by building it and by the marker check.
- Settings the checks change persist in their `--settings-dir`, so each check that sets one gets
  a folder of its own.
- The marker check finds only what it is told to look for; the rule in CONTRIBUTING.md
  (section 5) covers the rest in review.

## Amendment (2026-12-03): no marker check

The rule stands; the check described under "The check" is gone. Its three `release.*` tests
scanned the programs with CMake's `file(STRINGS)` and took 70 to 100 seconds each in every CI
build, for a rule review already enforces. Test code kept out of `apps/` and `libs/` is now a
matter for review (CONTRIBUTING.md, section 5); `cmake/CheckReleaseClean.cmake` and the marker
lists in `tests/CMakeLists.txt` were removed.
