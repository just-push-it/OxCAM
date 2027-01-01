// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Updating from the app (docs/design-log/0131-installer-and-updates.md): downloads a release's
// installer after the user has said yes, checks it twice (its hash in the release's signed
// SHA256SUMS, and the publisher's signature on it), runs it and closes OxCAM; the installer
// starts the new one. Anything wrong stops the update and says why.

#pragma once

#include "UpdateCheck.hpp"
#include "UpdateSystem.hpp"

#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <functional>
#include <memory>
#include <optional>

class QFile;
class QNetworkAccessManager;
class QProgressDialog;
class QWidget;

namespace ocam::gui {

/// What a release must be signed with. Both are needed.
struct UpdateIdentity {
    /// The base64 line of the project's minisign public key (Ed25519).
    QString manifestKey;
    Publisher publisher;
};

/// The project's own. nullopt until the project has a signing key and a publisher's certificate:
/// then nothing can be checked, so OxCAM installs nothing and only opens the release's page.
std::optional<UpdateIdentity> updateIdentity();

class AppUpdate : public QObject {
    Q_OBJECT

public:
    /// What of a release is downloaded.
    struct Files {
        QString version;
        QString installerName;
        QUrl installer;
        QUrl hashes;
        QUrl signature;
    };
    /// The files for this system, when the release has all of them.
    static std::optional<Files> filesOf(const UpdateCheck::Release& release);

    /// Deletes installers that earlier updates downloaded.
    static void removeDownloads();

    /// `mayClose` asks about unsaved changes: false keeps OxCAM open and stops the update.
    AppUpdate(Files files, UpdateIdentity identity, UpdateSystem system,
              std::function<bool()> mayClose, QWidget* window);
    ~AppUpdate() override;

    /// Downloads, checks and runs the installer, with a progress window that can cancel it. The
    /// object deletes itself at the end.
    void start();

protected:
    /// Keeps the progress window open while the installer starts.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void fetch(const QUrl& url, qint64 limit, std::function<void(QByteArray)> done);
    void fetchInstaller();
    void checkAndRun();
    void stop(const QString& why);
    /// Ends the update; unless the installer runs, what was downloaded is deleted.
    void finish(bool running = false);

    Files files_;
    UpdateIdentity identity_;
    UpdateSystem system_;
    std::function<bool()> mayClose_;
    QWidget* window_;
    QNetworkAccessManager* network_;
    QPointer<QNetworkReply> reply_;
    QProgressDialog* progress_ = nullptr;
    QByteArray hashes_;
    QString sha256_;
    std::unique_ptr<QFile> file_;
    std::shared_ptr<void> lock_;
    bool ended_ = false;
};

} // namespace ocam::gui
