// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "UpdateCheck.hpp"

#include "UpdateSystem.hpp"

#include <ocam/foundation/Release.hpp>
#include <ocam/foundation/Version.hpp>

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>

namespace ocam::gui {
namespace {

const QString kCheckKey = QStringLiteral("updates/check");
const QString kLastCheckKey = QStringLiteral("updates/lastCheck");
const QString kVersionKey = QStringLiteral("updates/latestVersion");
const QString kUrlKey = QStringLiteral("updates/latestUrl");

const char* const kLatestApi = "https://api.github.com/repos/just-push-it/OxCAM/releases/latest";
constexpr int kTimeoutMs = 15000;
constexpr qint64 kSecondsBetweenChecks = 24 * 60 * 60;

QString thisVersion() {
    return QString::fromUtf8(kVersionString.data(), static_cast<qsizetype>(kVersionString.size()));
}

} // namespace

UpdateCheck::UpdateCheck(QObject* parent)
    : QObject(parent), network_(new QNetworkAccessManager(this)) {}

bool UpdateCheck::enabledAtStartup() {
    return QSettings().value(kCheckKey, true).toBool();
}

void UpdateCheck::setEnabledAtStartup(bool on) {
    QSettings().setValue(kCheckKey, on);
}

std::optional<UpdateCheck::Release> UpdateCheck::knownNewer() {
    if (!storePage().isEmpty()) {
        return std::nullopt;
    }
    const QSettings settings;
    const QString version = settings.value(kVersionKey).toString();
    if (!isNewerRelease(version.toStdString(), kVersionString)) {
        return std::nullopt;
    }
    return Release{version, settings.value(kUrlKey).toString()};
}

QString& UpdateCheck::storePageOfThisCopy() {
    static QString page = gui::storePage();
    return page;
}

QString UpdateCheck::storePage() {
    return storePageOfThisCopy();
}

QString UpdateCheck::releasesPage() {
    return QStringLiteral("https://github.com/just-push-it/OxCAM/releases");
}

void UpdateCheck::checkIfDue() {
    if (!enabledAtStartup() || !storePage().isEmpty()) {
        return;
    }
    const QDateTime last = QSettings().value(kLastCheckKey).toDateTime();
    if (last.isValid() && last.secsTo(QDateTime::currentDateTimeUtc()) < kSecondsBetweenChecks &&
        last <= QDateTime::currentDateTimeUtc()) {
        return;
    }
    checkNow();
}

void UpdateCheck::checkNow() {
    if (busy_) {
        return;
    }
    busy_ = true;
    // Every attempt counts towards the daily check, so a failing one is not retried at each start.
    QSettings().setValue(kLastCheckKey, QDateTime::currentDateTimeUtc());
    QNetworkRequest request{QUrl(QString::fromLatin1(kLatestApi))};
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("OxCAM/%1").arg(thisVersion()));
    request.setTransferTimeout(kTimeoutMs);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        busy_ = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError && status == 0) {
            emit finished(std::nullopt, reply->errorString());
            return;
        }
        if (status == 404) {
            emit finished(std::nullopt, tr("No release of OxCAM has been published yet."));
            return;
        }
        if (status != 200) {
            emit finished(std::nullopt, tr("GitHub answered with HTTP status %1.").arg(status));
            return;
        }
        const QByteArray body = reply->readAll();
        const auto release = parseGitHubRelease(std::string_view(body.constData(), body.size()));
        if (!release) {
            emit finished(std::nullopt, tr("GitHub's answer does not name a release."));
            return;
        }
        Release newest{QString::fromStdString(release->version),
                       QString::fromStdString(release->url)};
        for (const PublishedRelease::File& file : release->files) {
            newest.files.insert(QString::fromStdString(file.name),
                                QUrl(QString::fromStdString(file.url)));
        }
        QSettings settings;
        settings.setValue(kVersionKey, newest.version);
        settings.setValue(kUrlKey, newest.url);
        if (isNewerRelease(release->version, kVersionString)) {
            emit newerReleaseFound(newest);
        }
        emit finished(newest, {});
    });
}

} // namespace ocam::gui
