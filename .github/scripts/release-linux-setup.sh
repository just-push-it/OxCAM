#!/bin/bash
# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Prepares an Ubuntu 22.04 container (run as root) to build the Linux release archive. Built
# there, the programs need glibc 2.35, so they run on Ubuntu 22.04, Debian 12 and anything newer
# (#469). The compiler is GCC 13, as in CI, from Ubuntu's toolchain PPA: 22.04's GCC 12 stops on
# a false -Wmaybe-uninitialized in Clipper2, whose port builds with -Werror. The release links
# GCC 13's C++ library statically (release.yml), so the system's older one does not matter. The release workflow runs it right after the
# checkout, which downloads the sources instead of cloning them while the container has no git.
set -euo pipefail
export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends ca-certificates gnupg software-properties-common
add-apt-repository -y ppa:ubuntu-toolchain-r/test
apt-get install -y --no-install-recommends \
    git curl zip unzip tar xz-utils make perl gcc-13 g++-13 \
    ninja-build autoconf autoconf-archive automake libtool pkg-config bison flex gperf \
    python3 python3-pip python3-venv \
    libx11-dev libxext-dev libxi-dev libxrandr-dev libxcursor-dev libxinerama-dev libxrender-dev \
    libx11-xcb-dev '^libxcb.*-dev' libxkbcommon-dev libxkbcommon-x11-dev libgl1-mesa-dev \
    libglu1-mesa-dev libegl1-mesa-dev libfontconfig1-dev
update-alternatives --install /usr/bin/gcc gcc /usr/bin/gcc-13 100 --slave /usr/bin/g++ g++ /usr/bin/g++-13
update-alternatives --install /usr/bin/cc cc /usr/bin/gcc-13 100
update-alternatives --install /usr/bin/c++ c++ /usr/bin/g++-13 100
# The project needs CMake 3.25; Ubuntu 22.04 has 3.22.
python3 -m pip install --disable-pip-version-check cmake==3.31.6
