#!/usr/bin/env bash
# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# The release's files, in two steps, so they can be signed in between (#384):
#   release-stage.sh stage <build directory>
#       installs the build into <build directory>/stage/<package name>/
#   release-stage.sh archive <build directory>
#       packs that folder as <build directory>/<package name>.zip (Windows) or .tar.gz
# The package name is CPack's (cmake/Packaging.cmake), so `--target package` on a developer's
# machine makes an archive of the same name and layout.
set -euo pipefail

command=$1
build=$(cd "$2" && pwd)
name=$(sed -n 's/^set(CPACK_PACKAGE_FILE_NAME "\(.*\)")\r\{0,1\}$/\1/p' "$build/CPackConfig.cmake")
if [ -z "$name" ]; then
    echo "$build/CPackConfig.cmake names no package." >&2
    exit 1
fi

case "$command" in
    stage)
        rm -rf "$build/stage"
        cmake --install "$build" --prefix "$build/stage/$name"
        ;;
    archive)
        cd "$build/stage"
        case "$name" in
            *-Windows-*) cmake -E tar cf "$build/$name.zip" --format=zip "$name" ;;
            *) cmake -E tar czf "$build/$name.tar.gz" "$name" ;;
        esac
        ;;
    *)
        echo "Unknown command: $command" >&2
        exit 1
        ;;
esac
