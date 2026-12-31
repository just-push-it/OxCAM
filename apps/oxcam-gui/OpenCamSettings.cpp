// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "OpenCamSettings.hpp"

#include "UserFiles.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>
#include <QVariant>

namespace ocam::gui {

namespace {

// The organization and application name OpenCAM kept its settings under.
const QString kOpenCam = QStringLiteral("OpenCAM");

// Copies the files of `from` (and its subfolders) that `to` does not have.
void copyMissingFiles(const QString& from, const QString& to) {
    QDirIterator it(from, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        const QString target = to + file.mid(from.size());
        if (!QFileInfo::exists(target)) {
            QDir().mkpath(QFileInfo(target).absolutePath());
            QFile::copy(file, target);
        }
    }
}

QString repointed(const QString& path, const QString& from, const QString& to) {
    const QString normalized = QDir::fromNativeSeparators(path);
    const QString folder = QDir::fromNativeSeparators(from);
    if (normalized.compare(folder, Qt::CaseInsensitive) == 0) {
        return QDir::toNativeSeparators(to);
    }
    const QString prefix = folder + QLatin1Char('/');
    if (!normalized.startsWith(prefix, Qt::CaseInsensitive)) {
        return path;
    }
    return QDir::toNativeSeparators(QDir::fromNativeSeparators(to) + QLatin1Char('/') +
                                    normalized.mid(prefix.size()));
}

} // namespace

QString applicationDataFolder(const QString& name) {
    const QString organization = QCoreApplication::organizationName();
    const QString application = QCoreApplication::applicationName();
    QCoreApplication::setOrganizationName(name);
    QCoreApplication::setApplicationName(name);
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QCoreApplication::setOrganizationName(organization);
    QCoreApplication::setApplicationName(application);
    return folder;
}

QVariant repointed(const QVariant& value, const QString& from, const QString& to) {
    if (value.typeId() == QMetaType::QString) {
        return repointed(value.toString(), from, to);
    }
    if (value.typeId() == QMetaType::QStringList) {
        QStringList list = value.toStringList();
        for (QString& s : list) {
            s = repointed(s, from, to);
        }
        return list;
    }
    return value;
}

bool importOpenCamSettings(bool copyData) {
    QSettings settings;
    if (!settings.allKeys().isEmpty()) {
        return false;
    }
    // OpenCAM's are where the system keeps settings, also when OxCAM's are in the user folder.
    const QSettings old(copyData ? QSettings::NativeFormat : QSettings::defaultFormat(),
                        QSettings::UserScope, kOpenCam, kOpenCam);
    const QStringList keys = old.allKeys();
    if (keys.isEmpty()) {
        return false;
    }
    QString oldData;
    QString newData;
    if (copyData) {
        oldData = applicationDataFolder(kOpenCam);
        newData = userDataFolder();
        if (oldData.isEmpty() || newData.isEmpty() || oldData == newData ||
            !QFileInfo(oldData).isDir()) {
            oldData.clear();
        } else {
            copyMissingFiles(oldData, newData);
        }
    }
    for (const QString& key : keys) {
        const QVariant value = old.value(key);
        settings.setValue(key, oldData.isEmpty() ? value : repointed(value, oldData, newData));
    }
    settings.sync();
    return true;
}

} // namespace ocam::gui
