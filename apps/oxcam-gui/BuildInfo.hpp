// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Which build of OxCAM this is. The version alone does not say: a build of main has the last
// release's until the next one. cmake/WriteBuildInfo.cmake writes the values on every build.

#pragma once

#include <QString>
#include <QUrl>
#include <string_view>

namespace ocam::gui {

struct BuildInfo {
    std::string_view commit; ///< Short hash of the git commit; empty when not known.
    bool changed = false;    ///< Built with changes that are not in the commit.
    bool release = false;    ///< Built from the tag of this version, unchanged.
};

const BuildInfo& buildInfo();

/// The version and build, for a bug report: "0.6.0 (1234abcd)", or for a build that is no
/// release "0.6.0, development build (1234abcd, modified)".
QString versionAndBuild(std::string_view version, const BuildInfo& build);

/// Where the user documentation of this version is: a release's own copy, else the development
/// docs (DL-0130).
QUrl documentationUrl(std::string_view version, const BuildInfo& build);

} // namespace ocam::gui
