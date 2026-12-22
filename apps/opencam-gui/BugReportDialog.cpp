// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "BugReportDialog.hpp"

#include "BuildInfo.hpp"
#include "PostChoices.hpp"

#include <ocam/document/PostSetup.hpp>
#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Version.hpp>

#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QSysInfo>
#include <QVBoxLayout>

namespace ocam::gui {
namespace {

QString text(std::string_view s) {
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

/// The name the setup's post gives itself, never its file's; none when it is missing or does not
/// load.
std::optional<QString> postName(const document::Project& project, const document::Setup& setup,
                                const machine::Machine& machine) {
    try {
        return text(document::postFor(project, setup, machine).manifest().name);
    } catch (const Error&) {
        // The machine's own post may be in the user's library, not copied to the project yet.
        const PostEntry standard = postEntries(project, setup, machine, nullptr).front();
        if (!setup.post && standard.library) {
            return text(standard.library->post.manifest().name);
        }
        return std::nullopt;
    }
}

} // namespace

QString versionAndBuild(std::string_view version, const BuildInfo& build) {
    QString out = text(version);
    if (!build.release) {
        out += QStringLiteral(", development build");
    }
    if (!build.commit.empty()) {
        out += QStringLiteral(" (%1%2)").arg(
            text(build.commit), build.changed ? QStringLiteral(", modified") : QString());
    }
    return out;
}

QUrl documentationUrl(std::string_view version, const BuildInfo& build) {
    return QUrl(QStringLiteral("https://just-push-it.github.io/OxCAM/%1/")
                    .arg(build.release ? text(version) : QStringLiteral("dev")));
}

std::vector<BugReportLine> bugReportLines(const document::Project& project,
                                          const document::Setup* setup) {
    std::vector<BugReportLine> lines;
    lines.push_back({QStringLiteral("version"), BugReportDialog::tr("Version"),
                     versionAndBuild(kVersionString, buildInfo())});
    lines.push_back({QStringLiteral("system"), BugReportDialog::tr("System"),
                     QStringLiteral("%1 (%2, %3)")
                         .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(),
                              QSysInfo::currentCpuArchitecture())});
    const machine::Machine* machine = setup ? document::findMachineFor(project, *setup) : nullptr;
    if (!machine) {
        return lines;
    }
    lines.push_back(
        {QStringLiteral("machine"), BugReportDialog::tr("Machine"), text(machine->name)});
    if (const auto post = postName(project, *setup, *machine)) {
        lines.push_back({QStringLiteral("post"), BugReportDialog::tr("Post"), *post});
    }
    return lines;
}

BugReportDialog::BugReportDialog(const std::vector<BugReportLine>& lines, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Report a Bug"));
    setObjectName(QStringLiteral("bugReportDialog"));
    auto* layout = new QVBoxLayout(this);
    auto* grid = new QGridLayout;
    grid->setColumnStretch(1, 1);
    for (const BugReportLine& line : lines) {
        const int row = grid->rowCount();
        auto* tick = new QCheckBox(line.label);
        tick->setObjectName(QStringLiteral("bugReport_") + line.field);
        tick->setChecked(true);
        auto* value = new QLabel(line.value);
        value->setTextFormat(Qt::PlainText);
        value->setWordWrap(true);
        value->setMinimumWidth(320);
        grid->addWidget(tick, row, 0, Qt::AlignTop);
        grid->addWidget(value, row, 1);
        lines_.emplace_back(line, tick);
    }
    layout->addLayout(grid);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* open = buttons->addButton(tr("Open GitHub Issue"), QDialogButtonBox::AcceptRole);
    open->setObjectName(QStringLiteral("bugReportOpen"));
    open->setDefault(true);
    auto* copy = buttons->addButton(tr("Copy Report"), QDialogButtonBox::ActionRole);
    copy->setObjectName(QStringLiteral("bugReportCopy"));
    connect(buttons, &QDialogButtonBox::accepted, this, &BugReportDialog::openIssue);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(copy, &QPushButton::clicked, this, &BugReportDialog::copyReport);
    layout->addWidget(buttons);
}

std::vector<BugReportLine> BugReportDialog::ticked() const {
    std::vector<BugReportLine> out;
    for (const auto& [line, tick] : lines_) {
        if (tick->isChecked()) {
            out.push_back(line);
        }
    }
    return out;
}

void BugReportDialog::openIssue() {
    // Encoded here: QUrlQuery leaves a '+' as it is, and GitHub reads that as a space.
    QByteArray url = "https://github.com/just-push-it/OxCAM/issues/new?template=bug_report.yml";
    for (const BugReportLine& line : ticked()) {
        url += '&' + line.field.toLatin1() + '=' + QUrl::toPercentEncoding(line.value);
    }
    // Stays open when there is no browser to open it, so the report can still be copied.
    if (QDesktopServices::openUrl(QUrl::fromEncoded(url))) {
        accept();
    }
}

void BugReportDialog::copyReport() const {
    QString report;
    for (const BugReportLine& line : ticked()) {
        report += QStringLiteral("%1: %2\n").arg(line.label, line.value);
    }
    QGuiApplication::clipboard()->setText(report);
}

} // namespace ocam::gui
