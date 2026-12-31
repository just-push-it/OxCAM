// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Help > Report a Bug (#384): what a report would say about this OxCAM, each line with a tick to
// leave it out. OxCAM sends nothing: the browser opens GitHub's bug form with the ticked lines
// filled in, or they are copied. Never put a project, file name or path in the lines.

#pragma once

#include <ocam/document/Project.hpp>

#include <QDialog>
#include <QString>
#include <QUrl>
#include <optional>
#include <utility>
#include <vector>

class QCheckBox;

namespace ocam::gui {

struct BugReportLine {
    QString field; ///< The field's id in .github/ISSUE_TEMPLATE/bug_report.yml.
    QString label;
    QString value;
};

/// The version and build and the operating system, and the machine and post of `setup`.
std::vector<BugReportLine> bugReportLines(const document::Project& project,
                                          const document::Setup* setup);

class BugReportDialog : public QDialog {
    Q_OBJECT

public:
    explicit BugReportDialog(const std::vector<BugReportLine>& lines, QWidget* parent = nullptr);

private:
    std::vector<BugReportLine> ticked() const;
    void openIssue();
    void copyReport() const;

    std::vector<std::pair<BugReportLine, QCheckBox*>> lines_;
};

} // namespace ocam::gui
