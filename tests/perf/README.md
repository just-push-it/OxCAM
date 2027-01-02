# Toolpath performance suite

Run it after any change to the toolpaths. It generates every operation of the reference projects
in [projects/](projects), times each one, and simulates each setup. An operation fails when it
doesn't generate, when its simulation reports an error, when its moves gouge the part, or when it
takes longer than its budget. If the part can't be meshed for the gouge check, the setup's
operations fail too.

The projects cover every milling strategy in the 2D, Holes and 3D menus at least once (the
`covers` list in [cases.json](cases.json)); a strategy left out of them fails the run.
`pocket_test.ocam` is the part from issue #371: a pocket with two posts and a hole. Its rest rough and Flat areas are those of issue #435, and its "3D rough, no wall pass" (the 3D rough with Pass along walls off) is that of issue #489.
`cross_holes_lathe.ocam` is a turned bar with holes across it and in its face. The outline turning works on
has thousands of points there, and working it out is in the time of its first operation, Face.

## Running it

On the test VMs, from any checkout:

```bash
bash ~/.oxcam/vm-test.sh --perf            # the whole suite
bash ~/.oxcam/vm-test.sh --perf 'pocket'   # the operations whose "<project>: <operation>" matches
```

With a regex, a setup whose operations weren't all run isn't simulated: only the times count.

It builds the working tree, runs the suite while it holds the VM, and prints a table:

```text
Reference work: 0.61 s (-2%)

Operation                        Time      Budget   Change  Result
fillet_pocket_3d: Rough        8.81 s     20.0 s        -  ok
dome_3d: Rest rough            21.4 s     70.0 s        -  ok
```

Change is against the last run on the same VM: each build folder keeps its times in
`perf-history.json`. On any other build with the tests, run `tests/perf/run.sh <build folder>`.

The VMs share their host's cores. While the other VMs are busy, every operation can take up to
twice as long with the same code (#439). Above the table, `Reference work` is the time of a fixed
piece of polygon work in Clipper2 alone (none of OxCAM's code, so a slower OxCAM doesn't move
it), measured before and after the run, and its change since the last run. When
it moved by more than a quarter, the line says so: the changes in the table are then partly the
host's. Run again when the VMs are quieter before you read a slowdown into them.

CTest and CI don't run it: timings need a quiet machine, and CI machines vary too much.

## Budgets

Each operation's budget, in seconds, is in `cases.json`: about twice its slowest time in a few
runs on the test VMs, and at least 5 s. Every enabled operation needs one. An operation still
running at three times its budget is stopped and fails. When a change makes an operation faster,
lower its budget in the same pull request. When a change makes one slower on purpose, raise it and
say why in the pull request.

## Adding a case

Make or change the project in OxCAM (or with `oxcam-cli edit`), save it in `projects/`, and add
its operations' budgets to `cases.json`. A project whose operations are meant to cut into the
part (back boring a counterbore the model doesn't have) says why under `gouges`, and its gouges
aren't checked. A gouge that's a known bug goes under `known_gouges`, by operation, with its
issue: the table shows it but the run doesn't fail. It covers only what that operation gouges. Take it out when the fix lands.
