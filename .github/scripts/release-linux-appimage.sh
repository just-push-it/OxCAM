#!/usr/bin/env bash
# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Makes the two Linux downloads from a release build (#468): the .tar.gz (bin/, lib/, share/)
# and an AppImage, both from one AppDir.
#
# linuxdeploy copies into lib/ the libraries the programs need that a desktop system may not
# have (the xcb-util and xkbcommon-x11 libraries) and sets the programs' RPATH to $ORIGIN/../lib.
# It leaves out what its excludelist names: glibc, libGL/libOpenGL/libEGL, libX11/libxcb,
# fontconfig/freetype, so those stay the system's. Qt is linked into the programs statically
# (vcpkg's x64-linux triplet), so there are no Qt libraries or plugins to deploy and
# linuxdeploy-plugin-qt is not needed. The AppImage uses the static type-2 runtime, so it does
# not need libfuse2.
#
# Usage: release-linux-appimage.sh <build directory>, after `cmake --build <dir> --target
# package` has made the CPack .tar.gz there. Replaces that .tar.gz and adds the .AppImage.
set -euo pipefail

build=$(cd "$1" && pwd)
tools="${RUNNER_TEMP:-/tmp}/appimage-tools"
mkdir -p "$tools"

fetch() { # <url> <sha256> <file name>
    curl -fsSL --retry 3 -o "$tools/$3" "$1"
    echo "$2  $tools/$3" | sha256sum -c -
    chmod +x "$tools/$3"
}
fetch https://github.com/linuxdeploy/linuxdeploy/releases/download/1-alpha-20251107-1/linuxdeploy-x86_64.AppImage \
    c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d linuxdeploy
fetch https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage \
    ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 appimagetool
fetch https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 \
    2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d runtime

shopt -s nullglob
archives=("$build"/OxCAM-*-Linux-x86_64.tar.gz)
if [ ${#archives[@]} -ne 1 ]; then
    echo "Expected one OxCAM-*-Linux-x86_64.tar.gz in $build, found ${#archives[@]}." >&2
    exit 1
fi
name=$(basename "${archives[0]}" .tar.gz)
version=${name#OxCAM-}
version=${version%-Linux-x86_64}

appdir="$build/AppDir"
rm -rf "$appdir"
cmake --install "$build" --prefix "$appdir/usr"

# The tools are AppImages themselves; a container has no FUSE to mount them.
export APPIMAGE_EXTRACT_AND_RUN=1
# Keep the programs' symbol tables (Packaging.cmake strips only the debug information).
export NO_STRIP=1
"$tools/linuxdeploy" --appdir "$appdir" \
    --executable "$appdir/usr/bin/oxcam-gui" \
    --executable "$appdir/usr/bin/oxcam-cli" \
    --desktop-file "$appdir/usr/share/applications/oxcam.desktop" \
    --icon-file "$appdir/usr/share/icons/hicolor/256x256/apps/oxcam.png"

rm "${archives[0]}"
tar -C "$appdir" --owner=0 --group=0 --transform "flags=r;s|^usr|$name|" \
    -czf "$build/$name.tar.gz" usr

ARCH=x86_64 VERSION="$version" "$tools/appimagetool" --no-appstream \
    --runtime-file "$tools/runtime" "$appdir" "$build/OxCAM-$version-x86_64.AppImage"
ls -l "$build/$name.tar.gz" "$build/OxCAM-$version-x86_64.AppImage"
