// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Asks GitHub for OxCAM's newest release and says when it is newer than this program. oxcam-gui
// checks at startup at most once a day, unless Preferences turns it off ("updates/check");
// Help > Check for Updates asks at any time. Only the newest release's tag and page are read,
// and nothing about the user is sent. The last answer is kept in the settings ("updates/...")
// so the start hub can show it without asking again.

#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QUrl>
#include <optional>

class QNetworkAccessManager;

namespace ocam::gui {

class UpdateCheck : public QObject {
    Q_OBJECT

public:
    struct Release {
        QString version;
        QString url;
        /// Its downloads by name. Only an answer just received has them.
        QHash<QString, QUrl> files{};
    };

    explicit UpdateCheck(QObject* parent = nullptr);

    /// Whether oxcam-gui checks at startup (settings "updates/check", default true).
    static bool enabledAtStartup();
    static void setEnabledAtStartup(bool on);

    /// The newest release the last check found, when it is newer than this program.
    static std::optional<Release> knownNewer();

    /// Where all releases are listed.
    static QString releasesPage();

    /// Checks when checks at startup are on and the last one is a day old or more.
    void checkIfDue();
    /// Checks now; finished() says how it went.
    void checkNow();

signals:
    /// A check found a release newer than this program.
    void newerReleaseFound(const ocam::gui::UpdateCheck::Release& release);
    /// A check ended: newest is GitHub's newest release, empty with error on failure.
    void finished(const std::optional<ocam::gui::UpdateCheck::Release>& newest,
                  const QString& error);

private:
    QNetworkAccessManager* network_ = nullptr;
    bool busy_ = false;
};

} // namespace ocam::gui
