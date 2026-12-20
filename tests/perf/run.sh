#!/bin/bash
# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs the toolpath performance suite (README.md) with a build that has the tests:
#   tests/perf/run.sh <build dir> [--only <regex>]
# The times of each run are kept in <build dir>/perf-history.json, for the change since the last
# run on that machine. On the test VMs, `bash ~/.oxcam/vm-test.sh --perf` builds and runs this.
set -u
[ $# -ge 1 ] || { echo "usage: tests/perf/run.sh <build dir> [--only <regex>]"; exit 2; }
build=$(cd "$1" && pwd) || exit 1
shift
here=$(cd "$(dirname "$0")" && pwd)
perf="$build/bin/oxcam-perf"
[ -x "$perf" ] || { echo "PERF-FAILED no $perf: build the tests first"; exit 1; }
exec "$perf" --cases "$here/cases.json" --history "$build/perf-history.json" "$@"
