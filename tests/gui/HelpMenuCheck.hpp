// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Help > Documentation and Help > Report a Bug (#384).

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>
#include <vector>

namespace ocam::gui {

class MainWindow;

/// Takes the web addresses the application opens, so that no browser starts.
class OpenedUrls : public QObject {
    Q_OBJECT

public:
    OpenedUrls();
    ~OpenedUrls() override;
    std::vector<QUrl> urls;

public slots:
    void open(const QUrl& url) { urls.push_back(url); }
};

/// --help-menu-test <template>, on a project with a setup. Documentation opens the release's docs
/// or, from a development build, the development docs. Report a Bug opens nothing by itself, fills
/// in only fields that .github/ISSUE_TEMPLATE/bug_report.yml (<template>) has, with the ticked
/// lines and nothing else, and copies the same lines. Neither says anything of the project.
/// Returns the exit code: 0 when every check passed; each check is printed.
int checkHelpMenu(MainWindow& window, const QString& issueTemplate, const QString& screenshot);

} // namespace ocam::gui
