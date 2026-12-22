// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "AppUpdate.hpp"

#include "ReleaseSignature.hpp"

#include <ocam/foundation/Error.hpp>
#include <ocam/foundation/Release.hpp>
#include <ocam/foundation/Version.hpp>

#include <QCryptographicHash>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QProgressDialog>
#include <QStandardPaths>
#include <QTemporaryDir>

namespace ocam::gui {
namespace {

constexpr int kStalledMs = 30000;
constexpr qint64 kSmallFile = 1024 * 1024;

QString downloads() {
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
           QStringLiteral("/updates");
}

} // namespace

std::optional<UpdateIdentity> updateIdentity() {
    // Both come from the maintainer (#384): the public key of `minisign -G -E`, and the name and
    // usage of the certificate that signs the installers.
    const UpdateIdentity identity{};
    if (identity.manifestKey.isEmpty() || identity.publisher.name.isEmpty() ||
        identity.publisher.usage.isEmpty()) {
        return std::nullopt;
    }
    return identity;
}

std::optional<AppUpdate::Files> AppUpdate::filesOf(const UpdateCheck::Release& release) {
    Files files;
    files.version = release.version;
    files.installerName = QStringLiteral("OxCAM-%1-Windows-AMD64-setup.exe").arg(release.version);
    files.installer = release.files.value(files.installerName);
    files.hashes = release.files.value(QStringLiteral("SHA256SUMS"));
    files.signature = release.files.value(QStringLiteral("SHA256SUMS.minisig"));
    if (files.installer.isEmpty() || files.hashes.isEmpty() || files.signature.isEmpty()) {
        return std::nullopt;
    }
    return files;
}

void AppUpdate::removeDownloads() {
    QDir(downloads()).removeRecursively();
}

AppUpdate::AppUpdate(Files files, UpdateIdentity identity, UpdateSystem system,
                     std::function<bool()> mayClose, QWidget* window)
    : QObject(window), files_(std::move(files)), identity_(std::move(identity)),
      system_(std::move(system)), mayClose_(std::move(mayClose)), window_(window),
      network_(new QNetworkAccessManager(this)) {}

AppUpdate::~AppUpdate() = default;

void AppUpdate::start() {
    progress_ = new QProgressDialog(tr("Downloading OxCAM %1...").arg(files_.version), tr("Cancel"),
                                    0, 0, window_);
    progress_->setWindowTitle(tr("Check for Updates"));
    progress_->setWindowModality(Qt::WindowModal);
    progress_->setMinimumDuration(0);
    progress_->setAutoClose(false);
    progress_->setAutoReset(false);
    connect(progress_, &QProgressDialog::canceled, this, [this] { finish(); });
    progress_->show();

    // The hashes first: without a good signature on them the installer is not even downloaded.
    fetch(files_.hashes, kSmallFile, [this](QByteArray hashes) {
        hashes_ = std::move(hashes);
        fetch(files_.signature, kSmallFile, [this](const QByteArray& signature) {
            try {
                sha256_ = QString::fromStdString(
                    signedHash(hashes_.toStdString(), signature.toStdString(),
                               identity_.manifestKey.toStdString(), files_.version.toStdString(),
                               files_.installerName.toStdString()));
            } catch (const Error& e) {
                stop(QString::fromUtf8(e.what()));
                return;
            }
            if (!isNewerRelease(files_.version.toStdString(), kVersionString)) {
                stop(tr("OxCAM %1 is not newer than this one.").arg(files_.version));
                return;
            }
            fetchInstaller();
        });
    });
}

void AppUpdate::fetch(const QUrl& url, qint64 limit, std::function<void(QByteArray)> done) {
    QNetworkRequest request(url);
    request.setTransferTimeout(kStalledMs);
    reply_ = network_->get(request);
    connect(reply_, &QNetworkReply::downloadProgress, this, [this, limit](qint64 received) {
        if (received > limit) {
            reply_->abort();
        }
    });
    connect(reply_, &QNetworkReply::finished, this, [this, done = std::move(done)] {
        reply_->deleteLater();
        if (ended_) {
            return;
        }
        if (reply_->error() != QNetworkReply::NoError) {
            stop(tr("%1 could not be downloaded: %2")
                     .arg(reply_->url().fileName(), reply_->errorString()));
            return;
        }
        done(reply_->readAll());
    });
}

void AppUpdate::fetchInstaller() {
    // A new folder each time, so nothing else lies beside the installer when it runs.
    removeDownloads();
    QDir().mkpath(downloads());
    QTemporaryDir folder(downloads() + QStringLiteral("/XXXXXX"));
    folder.setAutoRemove(false); // the installer runs from it after OxCAM has closed
    file_ = std::make_unique<QFile>(folder.filePath(files_.installerName));
    if (!folder.isValid() || !file_->open(QIODevice::WriteOnly)) {
        stop(tr("The installer could not be saved: %1")
                 .arg(folder.isValid() ? file_->errorString() : folder.errorString()));
        return;
    }
    QNetworkRequest request(files_.installer);
    request.setTransferTimeout(kStalledMs);
    reply_ = network_->get(request);
    connect(reply_, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (total > 0 && !ended_) {
            constexpr qint64 kKiB = 1024;
            progress_->setMaximum(static_cast<int>(total / kKiB) + 1);
            progress_->setValue(static_cast<int>(received / kKiB));
        }
    });
    connect(reply_, &QNetworkReply::readyRead, this, [this] { file_->write(reply_->readAll()); });
    connect(reply_, &QNetworkReply::finished, this, [this] {
        reply_->deleteLater();
        if (ended_) {
            return;
        }
        if (reply_->error() != QNetworkReply::NoError) {
            stop(tr("%1 could not be downloaded: %2")
                     .arg(files_.installerName, reply_->errorString()));
            return;
        }
        file_->write(reply_->readAll());
        file_->close();
        if (file_->error() != QFileDevice::NoError) {
            stop(tr("The installer could not be saved: %1").arg(file_->errorString()));
            return;
        }
        checkAndRun();
    });
}

void AppUpdate::checkAndRun() {
    const QString path = file_->fileName();
    // From here until it runs nobody can change the file that is checked.
    lock_ = system_.lock(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!lock_ || !file_->open(QIODevice::ReadOnly) || !hash.addData(file_.get())) {
        stop(tr("The downloaded installer could not be read."));
        return;
    }
    file_->close();
    if (QString::fromLatin1(hash.result().toHex()) != sha256_) {
        stop(tr("The downloaded installer is not the one the release's signed hashes name."));
        return;
    }
    if (const QString problem = system_.checkPublisher(path, identity_.publisher);
        !problem.isEmpty()) {
        stop(problem);
        return;
    }
    if (!mayClose_()) {
        finish();
        return;
    }
    // Still in the way of the window: the project cannot change until OxCAM closes. The installer
    // can't be called back, so neither Escape nor the close button takes the progress window away.
    progress_->disconnect(this);
    progress_->installEventFilter(this);
    progress_->setLabelText(tr("Starting the installer..."));
    progress_->setCancelButton(nullptr);
    progress_->setRange(0, 0);
    system_.run(
        path, this,
        [this] {
            // The installer runs with permission and waits for OxCAM to close.
            const auto quit = system_.quit;
            finish(/*running=*/true);
            quit();
        },
        [this] { stop(tr("The installer did not start.")); });
}

bool AppUpdate::eventFilter(QObject* watched, QEvent* event) {
    if (watched == progress_ &&
        (event->type() == QEvent::Close || event->type() == QEvent::KeyPress)) {
        event->ignore();
        return true;
    }
    return QObject::eventFilter(watched, event);
}

void AppUpdate::stop(const QString& why) {
    if (ended_) {
        return;
    }
    const QString version = files_.version;
    QWidget* window = window_;
    finish();
    QMessageBox::warning(window, tr("Check for Updates"),
                         tr("OxCAM %1 was not installed. %2").arg(version, why));
}

void AppUpdate::finish(bool running) {
    if (ended_) {
        return;
    }
    ended_ = true;
    if (reply_ && reply_->isRunning()) {
        reply_->abort();
    }
    if (progress_) {
        progress_->disconnect(this);
        progress_->removeEventFilter(this);
        progress_->hide();
        progress_->deleteLater();
    }
    if (!running) {
        lock_.reset();
        file_.reset();
        removeDownloads();
    }
    deleteLater();
}

} // namespace ocam::gui
