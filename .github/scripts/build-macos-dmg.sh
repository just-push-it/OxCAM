#!/usr/bin/env bash
# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Makes the two macOS downloads from a release build (#590): OxCAM.app in a .dmg, and the .tar.gz
# with bin/ and share/. Usage: build-macos-dmg.sh <build directory>, after
# `release-stage.sh stage` has put the release's files in its stage/ folder.
#
# Qt, OpenCASCADE and the other libraries are linked into the programs (vcpkg's arm64-osx triplet),
# so the bundle holds the two programs, the data folder and the icon, and no frameworks.
#
# With these five in the environment everything is signed and Apple notarizes it:
#   MACOS_CERTIFICATE_P12       a Developer ID Application certificate with its key, in base64
#   MACOS_CERTIFICATE_PASSWORD  its password
#   MACOS_NOTARY_KEY_P8         an App Store Connect API key, the .p8 file's text
#   MACOS_NOTARY_KEY_ID, MACOS_NOTARY_ISSUER_ID
# With none of them the downloads are unsigned. release.yml passes them only for a pushed release tag
# (docs/design-log/0131-installer-and-updates.md).
set -euo pipefail
shopt -s nullglob

here=$(cd "$(dirname "$0")" && pwd)
source=$(cd "$here/../.." && pwd)
build=$(cd "$1" && pwd)
staged=("$build"/stage/OxCAM-*-Darwin-*)
if [ ${#staged[@]} -ne 1 ]; then
    echo "Expected one OxCAM-*-Darwin-* in $build/stage, found ${#staged[@]}." >&2
    exit 1
fi
stage=${staged[0]}
name=$(basename "$stage")
version=${name#OxCAM-}
version=${version%%-Darwin-*}

# A space or newline pasted along with a secret. GitHub masks the value it has, so mask this one too.
trim() { # <variable>
    local value=${!1:-}
    value=${value#"${value%%[![:space:]]*}"}
    value=${value%"${value##*[![:space:]]}"}
    if [ "$value" != "${!1:-}" ]; then
        [ -z "$value" ] || echo "::add-mask::$value"
        printf -v "$1" %s "$value"
    fi
}
trim MACOS_CERTIFICATE_PASSWORD
trim MACOS_NOTARY_KEY_ID
trim MACOS_NOTARY_ISSUER_ID

present=()
missing=()
for secret in MACOS_CERTIFICATE_P12 MACOS_CERTIFICATE_PASSWORD MACOS_NOTARY_KEY_P8 \
    MACOS_NOTARY_KEY_ID MACOS_NOTARY_ISSUER_ID; do
    if [ -n "${!secret:-}" ]; then present+=("$secret"); else missing+=("$secret"); fi
done
if [ ${#present[@]} -gt 0 ] && [ ${#missing[@]} -gt 0 ]; then
    echo "Can't sign: missing ${missing[*]}." >&2
    exit 1
fi
signing=false
[ ${#missing[@]} -gt 0 ] || signing=true

umask 077
work=$(mktemp -d "${RUNNER_TEMP:-/tmp}/oxcam-dmg.XXXXXX")
keychain="$work/signing.keychain-db"
keychains=()
cleanup() {
    if [ ${#keychains[@]} -gt 0 ]; then
        security list-keychains -d user -s "${keychains[@]}" || true
    fi
    if [ -f "$keychain" ]; then
        security delete-keychain "$keychain" || true
    fi
    rm -rf "$work"
}
trap cleanup EXIT

# -- The certificate, in a keychain of its own

identity=- # an ad-hoc signature: it says nobody made it
timestamp=--timestamp=none
if $signing; then
    while IFS= read -r line; do
        line=${line#"${line%%[![:space:]]*}"}
        line=${line#\"}
        keychains+=("${line%\"}")
    done < <(security list-keychains -d user)

    # What each secret must look like, so a wrong one is named.
    if ! tr -d '[:space:]' <<< "$MACOS_CERTIFICATE_P12" | base64 -D > "$work/certificate.p12" \
        2> /dev/null || [ "$(head -c 1 "$work/certificate.p12" | xxd -p)" != 30 ]; then
        echo "MACOS_CERTIFICATE_P12 is not a .p12 file in base64." >&2
        exit 1
    fi
    printf '%s\n' "$MACOS_NOTARY_KEY_P8" > "$work/notary.p8"
    if ! openssl pkey -in "$work/notary.p8" -noout 2> /dev/null; then
        echo "MACOS_NOTARY_KEY_P8 is not the text of a .p8 key file." >&2
        exit 1
    fi
    if ! grep -Eqx '[A-Z0-9]{10}' <<< "$MACOS_NOTARY_KEY_ID"; then
        echo "MACOS_NOTARY_KEY_ID is not a key ID (10 capital letters and digits)." >&2
        exit 1
    fi
    if ! grep -Eqx '[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}' <<< "$MACOS_NOTARY_ISSUER_ID"; then
        echo "MACOS_NOTARY_ISSUER_ID is not an issuer ID (a UUID)." >&2
        exit 1
    fi
    keychain_password=$(openssl rand -hex 24)
    security create-keychain -p "$keychain_password" "$keychain"
    security set-keychain-settings "$keychain" # no locking while Apple takes its time
    security unlock-keychain -p "$keychain_password" "$keychain"
    if ! security import "$work/certificate.p12" -k "$keychain" -f pkcs12 \
        -P "$MACOS_CERTIFICATE_PASSWORD" -T /usr/bin/codesign > "$work/import.log" 2>&1; then
        echo "The certificate could not be imported. Are MACOS_CERTIFICATE_P12 (base64 of the .p12)" \
            "and MACOS_CERTIFICATE_PASSWORD right?" >&2
        grep -i 'error\|security:' "$work/import.log" >&2 || true
        exit 1
    fi
    rm "$work/certificate.p12"
    security set-key-partition-list -S apple-tool:,apple: -s -k "$keychain_password" \
        "$keychain" > /dev/null
    security list-keychains -d user -s "$keychain" "${keychains[@]}"

    # The certificate's subject is somebody's legal name: keep it out of the log, whatever prints it.
    subject=$(security find-identity -p codesigning "$keychain" |
        sed -n 's/^.*) \([0-9A-F]\{40\}\) "\(Developer ID Application: .*\)".*$/\1 \2/p' | sort -u)
    if [ -z "$subject" ] || [ "$(wc -l <<< "$subject")" -ne 1 ]; then
        echo "MACOS_CERTIFICATE_P12 must hold one Developer ID Application certificate with its key." >&2
        exit 1
    fi
    identity=${subject%% *}
    subject=${subject#* }
    team=${subject##*\(}
    person=${subject#*: }
    for text in "$subject" "${person% (*}" "${team%)}"; do
        echo "::add-mask::$text"
    done
    timestamp=--timestamp

    if ! xcrun notarytool history --key "$work/notary.p8" --key-id "$MACOS_NOTARY_KEY_ID" \
        --issuer "$MACOS_NOTARY_ISSUER_ID" > "$work/history.log" 2>&1; then
        echo "Apple does not accept the App Store Connect key (MACOS_NOTARY_KEY_P8," \
            "MACOS_NOTARY_KEY_ID, MACOS_NOTARY_ISSUER_ID):" >&2
        cat "$work/history.log" >&2
        exit 1
    fi
    echo "The certificate and the App Store Connect key work."
fi

sign() { # <file or bundle> [<codesign options>]
    codesign --force --sign "$identity" --options runtime "$timestamp" "${@:2}" "$1"
}

notarize() { # <.zip or .dmg>
    local result id status
    echo "Apple is checking $(basename "$1")."
    result=$(xcrun notarytool submit "$1" --key "$work/notary.p8" --key-id "$MACOS_NOTARY_KEY_ID" \
        --issuer "$MACOS_NOTARY_ISSUER_ID" --wait --timeout 2h --output-format json) || true
    id=$(plutil -extract id raw -o - - <<< "$result" 2> /dev/null) || id=
    status=$(plutil -extract status raw -o - - <<< "$result" 2> /dev/null) || status=
    if [ -z "$status" ] && [ -n "$id" ]; then
        echo "Apple received $(basename "$1") (submission $id) but did not answer within 2 hours." \
            "Run this job again later." >&2
        echo "$result" >&2
        exit 1
    fi
    if [ "$status" != Accepted ]; then
        echo "Apple did not accept $(basename "$1"): ${status:-no answer}." >&2
        echo "$result" >&2
        if [ -n "$id" ]; then
            xcrun notarytool log "$id" --key "$work/notary.p8" --key-id "$MACOS_NOTARY_KEY_ID" \
                --issuer "$MACOS_NOTARY_ISSUER_ID" >&2 || true
        fi
        exit 1
    fi
    echo "Apple accepted $(basename "$1")."
}

staple() { # <bundle or .dmg>; Apple may take a moment to publish the ticket
    local try
    for try in 1 2 3 4 5; do
        if xcrun stapler staple "$1"; then return; fi
        sleep $((try * 15))
    done
    echo "Apple's ticket could not be attached to $(basename "$1")." >&2
    exit 1
}

# -- OxCAM.app

umask 022
app="$work/image/OxCAM.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$stage/bin/oxcam-gui" "$stage/bin/oxcam-cli" "$app/Contents/MacOS/"
# ocam::dataDirectory() finds the data folder here from Contents/MacOS.
cp -R "$stage/share/oxcam/." "$app/Contents/Resources/"
cp -R "$stage/share/doc" "$app/Contents/Resources/doc"

icons="$work/OxCAM.iconset"
mkdir "$icons"
png="$source/apps/opencam-gui/icons/oxcam"
cp "$png-16.png" "$icons/icon_16x16.png"
cp "$png-32.png" "$icons/icon_16x16@2x.png"
cp "$png-32.png" "$icons/icon_32x32.png"
cp "$png-64.png" "$icons/icon_32x32@2x.png"
cp "$png-128.png" "$icons/icon_128x128.png"
cp "$png-256.png" "$icons/icon_128x128@2x.png"
cp "$png-256.png" "$icons/icon_256x256.png"
cp "$source/docs/branding/oxcam-badge-512.png" "$icons/icon_256x256@2x.png"
cp "$source/docs/branding/oxcam-badge-512.png" "$icons/icon_512x512.png"
iconutil --convert icns --output "$app/Contents/Resources/OxCAM.icns" "$icons"

# The macOS the programs were built for.
minimum=$(xcrun vtool -show-build "$app/Contents/MacOS/oxcam-gui" | awk '$1 == "minos" { print $2 }')
[ -n "$minimum" ]
sed -e "s/@VERSION@/$version/g" -e "s/@MINIMUM_SYSTEM@/$minimum/g" \
    "$source/packaging/macos/Info.plist.in" > "$app/Contents/Info.plist"
plutil -lint "$app/Contents/Info.plist"

# Each program first, then the bundle, whose signature covers everything in it. OxCAM needs no
# entitlements: it generates no code at run time and loads no libraries but the system's.
id=$(plutil -extract CFBundleIdentifier raw -o - "$app/Contents/Info.plist")
sign "$app/Contents/MacOS/oxcam-cli" --identifier "$id.cli"
sign "$app"
sign "$stage/bin/oxcam-cli" --identifier "$id.cli"
sign "$stage/bin/oxcam-gui" --identifier "$id"
codesign --verify --deep --strict "$app"

if $signing; then
    # The app, and the archive's programs, which can't carry a ticket: macOS asks Apple for theirs.
    mkdir "$work/notarize"
    cp -R "$app" "$stage" "$work/notarize/"
    ditto -c -k "$work/notarize" "$work/OxCAM.zip"
    notarize "$work/OxCAM.zip"
    staple "$app"
fi

# -- The downloads

bash "$here/release-stage.sh" archive "$build"

ln -s /Applications "$work/image/Applications"
dmg="$build/$name.dmg"
for try in 1 2 3; do # hdiutil now and then finds its own volume busy
    if hdiutil create -volname OxCAM -srcfolder "$work/image" -fs HFS+ -format UDZO -ov "$dmg"; then
        break
    fi
    [ "$try" -lt 3 ]
    sleep 10
done
if $signing; then
    codesign --sign "$identity" --timestamp "$dmg"
    notarize "$dmg"
    staple "$dmg"
fi
ls -l "$dmg" "$build/$name.tar.gz"
