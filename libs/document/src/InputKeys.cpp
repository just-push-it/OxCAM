// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "InputKeys.hpp"

#include "ocam/document/ProjectIo.hpp"
#include "ocam/document/Stock.hpp"

namespace ocam::document {

void leaveOutOfKey(tooling::ToolLibrary& tools) {
    tools.name.clear();
    tools.folders.clear();
    for (tooling::Tool& t : tools.tools) {
        t.name.clear();
        t.comment.clear();
        t.folder.clear();
        t.vendor.clear();
        t.partNumber.clear();
        t.productUrl.clear();
        t.insertPartNumber.clear();
        t.insertUrl.clear();
        for (tooling::CuttingPreset& preset : t.presets) {
            preset.name.clear(); // the operation picks it by id
        }
    }
    for (tooling::Holder& h : tools.holders) {
        h.name.clear();
        h.comment.clear();
        h.vendor.clear();
        h.partNumber.clear();
    }
}

void leaveOutOfKey(Project& subset) {
    subset.name.clear();
    subset.notes.clear();
    subset.part.clear();
    subset.material.clear();
    subset.programmer.clear();
    for (ModelEntry& m : subset.models) {
        m.name.clear();
        m.sourcePath.clear();
        m.variableName.clear(); // what formulas read by it is in the key (Generate.cpp)
    }
    // Folders only group operations in the project tree (#194): nothing generated depends on
    // them, so adding, renaming or nesting one, or moving an operation into one, keeps the keys
    // (#219). The order of Setup::operations, which rest machining and the stock follow, stays.
    // A pattern folder's pattern is hashed by the keys for its own operations (DL-0121).
    // The post and its option values are read only when posting (#316): choosing them in the
    // Post Process dialog keeps every toolpath and simulation. The one thing generating asks the
    // post, whether it takes a peck tapping cycle, toolpathInputKey hashes on its own.
    for (Setup& s : subset.setups) {
        s.name.clear();
        s.folders.clear();
        // The settings and the part say what the stock is, but for a part turned from its axes:
        // the same settings had a larger stock in a project from before 0.6 (#554). That one
        // keeps the keys it was saved with; stock worked out since is in them.
        if (s.workedOut && (!s.workedOut->earlier.empty() || !isMeasuredTurned(subset, s))) {
            s.workedOut.reset();
        }
        s.post.reset();
        s.postOptions = Json::object();
        for (Operation& o : s.operations) {
            o.name.clear();
            o.comment.clear();
            o.folder.reset();
        }
    }
    leaveOutOfKey(subset.tools);
}

std::string keyText(const Project& subset) {
    Json j = toJson(subset);
    // The project version these keys have had: a file saved in a later one that says the same is
    // not another input (DL-0143).
    j["version"] = 9;
    return dumpJson(j);
}

} // namespace ocam::document
