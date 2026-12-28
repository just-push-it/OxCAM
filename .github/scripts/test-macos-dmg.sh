#!/usr/bin/env bash
# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Checks the macOS downloads as a user gets them (#590), on a runner that is thrown away
# afterwards: signature and Apple's approval, then OxCAM.app copied from the .dmg to Applications,
# started, given a project to open, and its oxcam-cli.
# Usage: test-macos-dmg.sh <folder with the downloads> <project.ocam> <signed|unsigned>
set -euo pipefail
shopt -s nullglob

dist=$(cd "$1" && pwd)
project=$2
expected=$3
if [ "${GITHUB_ACTIONS:-}" != true ]; then
    echo "This installs OxCAM in /Applications: it runs only on a GitHub runner." >&2
    exit 1
fi
dmgs=("$dist"/OxCAM-*.dmg)
archives=("$dist"/OxCAM-*-Darwin-*.tar.gz)
[ ${#dmgs[@]} -eq 1 ] && [ ${#archives[@]} -eq 1 ]
dmg=${dmgs[0]}
version=$(basename "$dmg")
version=${version#OxCAM-}
version=${version%%-Darwin-*}
app=/Applications/OxCAM.app
work=$(mktemp -d "$RUNNER_TEMP/oxcam-test.XXXXXX")

fail() {
    echo "FAILED: $*" >&2
    exit 1
}
# As a browser marks a download.
quarantine() { xattr -r -w com.apple.quarantine "0081;$(printf %x "$(date +%s)");Safari;" "$1"; }

quarantine "$dmg"
hdiutil attach -nobrowse -readonly -mountpoint "$work/volume" "$dmg"
[ "$(readlink "$work/volume/Applications")" = /Applications ] || fail "no link to Applications"
ditto "$work/volume/OxCAM.app" "$app"
hdiutil detach "$work/volume"
quarantine "$app"
mkdir "$work/archive"
tar -xzf "${archives[0]}" -C "$work/archive"
archive=$(echo "$work"/archive/OxCAM-*)
quarantine "$archive"

# The certificate's subject is somebody's legal name: keep it out of the log, whatever prints it.
signature=$(codesign --display --verbose=4 "$app" 2>&1)
subject=$(sed -n 's/^Authority=\(Developer ID Application: .*\)$/\1/p' <<< "$signature")
if [ -n "$subject" ]; then
    team=${subject##*\(}
    person=${subject#*: }
    for text in "$subject" "${person% (*}" "${team%)}"; do
        echo "::add-mask::$text"
    done
fi

echo "== Signature"
codesign --verify --deep --strict --verbose=2 "$app"
codesign --verify --strict --verbose=2 "$archive/bin/oxcam-gui"
codesign --verify --strict --verbose=2 "$archive/bin/oxcam-cli"
grep -q 'flags=.*runtime' <<< "$signature" || fail "no hardened runtime"

spctl --status || true
if [ "$expected" = signed ]; then
    [ -n "$subject" ] || fail "OxCAM.app has no Developer ID signature"
    grep -q '^Timestamp=' <<< "$signature" || fail "no secure timestamp"
    codesign --verify --strict --verbose=2 "$dmg"
    xcrun stapler validate "$app"
    xcrun stapler validate "$dmg"
    # Where Gatekeeper is switched off spctl accepts anything, so its reason counts.
    approved() { # <what> <spctl options>
        local verdict
        verdict=$(spctl --assess --verbose=2 "${@:2}" 2>&1) || true
        echo "$verdict"
        grep -q '^source=Notarized Developer ID$' <<< "$verdict" || fail "macOS does not accept $1"
    }
    approved "the app" --type execute "$app"
    approved "the .dmg" --type open --context context:primary-signature "$dmg"
    # A bare program carries no ticket: this asks Apple.
    for program in oxcam-gui oxcam-cli; do
        codesign --verify --strict --check-notarization -R='notarized' --verbose=2 \
            "$archive/bin/$program" || fail "Apple's approval of the archive's $program"
    done
else
    spctl --assess --type execute --verbose=2 "$app" || true
    # macOS keeps an unsigned download from starting until the user allows it, as this does.
    xattr -r -d com.apple.quarantine "$app"
    xattr -r -d com.apple.quarantine "$archive"
fi

echo "== oxcam-cli"
sudo ln -sf "$app/Contents/MacOS/oxcam-cli" /usr/local/bin/oxcam-cli
for cli in "$app/Contents/MacOS/oxcam-cli" /usr/local/bin/oxcam-cli "$archive/bin/oxcam-cli"; do
    "$cli" --version | tee "$work/version"
    grep -qF "oxcam-cli $version" "$work/version" || fail "$cli is not version $version"
    # Reads the project and the built-in machines, and writes with a built-in post.
    "$cli" project post "$project" -o "$work/program.nc" > "$work/post.log" 2>&1 ||
        { cat "$work/post.log" >&2; fail "$cli posts no program"; }
    [ -s "$work/program.nc" ] || fail "$cli wrote an empty program"
    rm "$work/program.nc"
done

echo "== OxCAM"
running() { pgrep -x oxcam-gui > /dev/null; }
wait_for() { # <seconds> <command>
    local i
    for ((i = 0; i < $1; i++)); do
        if "${@:2}"; then return 0; fi
        sleep 1
    done
    return 1
}
if [ "$expected" = signed ]; then
    # macOS asks once whether to open a downloaded app, also a notarized one, and nobody is here to
    # answer. 0x40 in the mark is that answer; the signature and the ticket are still checked.
    xattr -r -w com.apple.quarantine "00c1;$(printf %x "$(date +%s)");Safari;" "$app"
fi
# What is on the screen, what OxCAM printed, and the report macOS writes when a program crashes.
why() {
    screencapture -x "$RUNNER_TEMP/oxcam-failed.png" || true
    cat "$work/oxcam.log" || true
    sleep 5 # the report comes a moment later
    local report
    for report in ~/Library/Logs/DiagnosticReports/oxcam-gui*; do
        cut -c1-400 "$report" | head -n 200
    done
}
open --stdout "$work/oxcam.log" --stderr "$work/oxcam.log" "$app"
wait_for 60 running || fail "OxCAM did not start"
sleep 10
running || { why >&2; fail "OxCAM did not keep running"; }
pid=$(pgrep -x oxcam-gui)
screencapture -x "$RUNNER_TEMP/oxcam-started.png" || true

# A double-click on a project: Finder asks for the program the file type belongs to, as open does.
# OxCAM holds a lock file beside a project it has open.
opened() { [ -f "$1/part.ocam.lock" ]; }
mkdir "$work/running" "$work/closed"
cp "$project" "$work/running/part.ocam"
cp "$project" "$work/closed/part.ocam"
open "$work/running/part.ocam"
wait_for 60 opened "$work/running" ||
    { why >&2; fail "the open OxCAM did not open the project"; }
[ "$(pgrep -x oxcam-gui)" = "$pid" ] || fail "a second OxCAM started"
screencapture -x "$RUNNER_TEMP/oxcam-project.png" || true
kill "$pid"
stopped() { ! running; }
wait_for 30 stopped || fail "OxCAM did not stop"

open "$work/closed/part.ocam"
wait_for 60 opened "$work/closed" ||
    { why >&2; fail "OxCAM did not start with the project"; }
sleep 5
screencapture -x "$RUNNER_TEMP/oxcam-started-with-project.png" || true
pkill -x oxcam-gui
echo "All checks passed."
