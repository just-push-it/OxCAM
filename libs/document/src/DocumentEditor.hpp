// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The command layer's access to Document's editing functions (ADR-0010 section 1): modify() and
// the model and setup functions are private to Document, so every edit outside libs/document is
// a command. Only the command layer's own sources include this header.

#pragma once

#include "ocam/document/Document.hpp"

#include <functional>
#include <optional>
#include <string>

namespace ocam::document {

class DocumentEditor {
public:
    static void modify(Document& doc, const std::string& label,
                       const std::function<void(Project&)>& change) {
        doc.modify(label, change);
    }
    static Uuid addImportedModel(Document& doc, ImportedModel imported) {
        return doc.addImportedModel(std::move(imported));
    }
    static Uuid addImportedFixture(Document& doc, ImportedModel imported, const Uuid& setupId) {
        return doc.addImportedFixture(std::move(imported), setupId);
    }
    static void removeModel(Document& doc, const Uuid& modelId) { doc.removeModel(modelId); }
    static ModelReplacement replaceModel(Document& doc, const Uuid& modelId,
                                         ImportedModel imported) {
        return doc.replaceModel(modelId, std::move(imported));
    }
    static Uuid addDovetailBlank(Document& doc, const std::string& name,
                                 const DovetailBlankSpec& spec, const Frame& placement) {
        return doc.addDovetailBlank(name, spec, placement);
    }
    static ModelReplacement setDovetailBlank(Document& doc, const Uuid& modelId,
                                             const DovetailBlankSpec& spec) {
        return doc.setDovetailBlank(modelId, spec);
    }
    static SoftJawsReport generateSoftJaws(Document& doc, const Uuid& setupId, CancelToken& cancel,
                                           ProgressSink& progress) {
        return doc.generateSoftJaws(setupId, cancel, progress);
    }
    static Uuid addSetup(Document& doc, const std::optional<Uuid>& modelId,
                         const std::function<Setup(const Setup&)>& given = {}) {
        return doc.addSetup(modelId, given);
    }
    /// The values formulas give `next`, settled as an edit of `baseline` settles them
    /// (applyChange's check).
    static void settleFormulas(Document& doc, Project& next, const Project& baseline) {
        doc.settleFormulas(next, baseline);
    }
};

} // namespace ocam::document
