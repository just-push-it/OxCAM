// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What updating from the app (AppUpdate) needs of the operating system: whether this copy was
// installed by the installer, the publisher's signature on the new installer, and running it.
// Only Windows has an installer.

#pragma once

#include <QString>
#include <functional>
#include <memory>

class QObject;

namespace ocam::gui {

/// Who signs OxCAM's installers (Authenticode).
struct Publisher {
    /// The certificate's subject name (CN), exactly.
    QString name;
    /// An extended key usage (OID) the certificate must have. Microsoft's Artifact Signing
    /// renews the certificate every day but keeps this one for the project's profile.
    QString usage;
};

struct UpdateSystem {
    /// Whether this copy of OxCAM was installed by the installer (not unpacked from the ZIP).
    std::function<bool()> installed;
    /// Keeps `file` from being changed, moved or deleted until the result is released. nullptr
    /// when that fails.
    std::function<std::shared_ptr<void>(const QString& file)> lock;
    /// What is wrong with the publisher's signature on `file`; empty when it is good.
    std::function<QString(const QString& file, const Publisher& publisher)> checkPublisher;
    /// Runs the installer, which updates OxCAM and starts it again. Calls `started` once it has
    /// the user's permission and waits for OxCAM to close, or `failed` when it ended before
    /// that. The calls come through the event loop, while `context` lives.
    std::function<void(const QString& file, QObject* context, std::function<void()> started,
                       std::function<void()> failed)>
        run;
    /// Closes OxCAM without asking about unsaved changes (AppUpdate has asked).
    std::function<void()> quit;
};

/// The system's own. On other systems than Windows `installed` is always false.
UpdateSystem updateSystem();

/// The Microsoft Store's page of this copy (a ms-windows-store: URL) when it runs from the Store's
/// package, which only the Store updates. Empty for every other copy.
QString storePage();

/// Tells the installer and uninstaller (packaging/windows/oxcam.iss, AppMutex) that OxCAM is
/// open, until this process ends. Nothing on other systems than Windows.
void announceToInstaller();

} // namespace ocam::gui
