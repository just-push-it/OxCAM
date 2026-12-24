// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The tests' access to Document's editing functions (ADR-0009, ADR-0010 section 1): modify() and
// the model and setup functions are private to Document, so the programs edit a project only by
// commands. A test that builds a project directly goes through here:
//
//     test::edit(doc).modify("Label", [](Project& p) { ... });

#pragma once

#include <ocam/document/Document.hpp>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace ocam::test {

class DocumentProbe {
public:
    explicit DocumentProbe(document::Document& doc) : doc_(doc) {}

    void modify(const std::string& label, const std::function<void(document::Project&)>& change) {
        doc_.modify(label, change);
    }
    Uuid addImportedModel(document::ImportedModel imported) {
        return doc_.addImportedModel(std::move(imported));
    }
    Uuid addImportedFixture(document::ImportedModel imported, const Uuid& setupId) {
        return doc_.addImportedFixture(std::move(imported), setupId);
    }
    void removeModel(const Uuid& modelId) { doc_.removeModel(modelId); }
    document::ModelReplacement replaceModel(const Uuid& modelId, document::ImportedModel imported) {
        return doc_.replaceModel(modelId, std::move(imported));
    }
    Uuid addDovetailBlank(const std::string& name, const document::DovetailBlankSpec& spec,
                          const document::Frame& placement = {}) {
        return doc_.addDovetailBlank(name, spec, placement);
    }
    document::ModelReplacement setDovetailBlank(const Uuid& modelId,
                                                const document::DovetailBlankSpec& spec) {
        return doc_.setDovetailBlank(modelId, spec);
    }
    document::SoftJawsReport generateSoftJaws(const Uuid& setupId) {
        CancelToken cancel;
        NullProgress progress;
        return doc_.generateSoftJaws(setupId, cancel, progress);
    }
    Uuid importModel(const std::filesystem::path& path, CancelToken& cancel,
                     ProgressSink& progress) {
        return doc_.importModel(path, cancel, progress);
    }
    Uuid addSetup(const std::optional<Uuid>& modelId) { return doc_.addSetup(modelId); }
    /// Puts `project` in place as it is, not kept by modify (a WCS origin left where it is), and
    /// not undoable: as a file read with it would.
    void putProject(document::Project project) { doc_.project_ = std::move(project); }

private:
    document::Document& doc_;
};

/// The editing functions of `doc`, for a test.
inline DocumentProbe edit(document::Document& doc) {
    return DocumentProbe(doc);
}

} // namespace ocam::test
