// SPDX-FileCopyrightText: OxCAM contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "UpdateSystem.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <qt_windows.h>
// After qt_windows.h:
#include <appmodel.h>
#include <sddl.h>
#include <shellapi.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>

#include <QTimer>
#include <QUuid>
#include <cstddef>
#include <string>
#include <vector>
#endif

namespace ocam::gui {

#ifdef Q_OS_WIN
namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("ocam::gui::UpdateSystem", text);
}

/// A handle that closes itself.
std::shared_ptr<void> own(HANDLE handle) {
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        return nullptr;
    }
    return {handle, [](void* h) {
                CloseHandle(h);
            }};
}

std::wstring nativePath(const QString& file) {
    return QDir::toNativeSeparators(file).toStdWString();
}

/// Security attributes from a security descriptor string; the descriptor is freed with them.
class Security {
public:
    explicit Security(const wchar_t* descriptor) {
        ConvertStringSecurityDescriptorToSecurityDescriptorW(
            descriptor, SDDL_REVISION_1, &attributes_.lpSecurityDescriptor, nullptr);
    }
    ~Security() { LocalFree(attributes_.lpSecurityDescriptor); }
    Security(const Security&) = delete;
    Security& operator=(const Security&) = delete;
    SECURITY_ATTRIBUTES* get() { return &attributes_; }

private:
    SECURITY_ATTRIBUTES attributes_{sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE};
};

QString subjectName(PCCERT_CONTEXT certificate) {
    char oid[] = szOID_COMMON_NAME;
    const DWORD size = CertGetNameStringW(certificate, CERT_NAME_ATTR_TYPE, 0, oid, nullptr, 0);
    std::wstring name(size, L'\0');
    CertGetNameStringW(certificate, CERT_NAME_ATTR_TYPE, 0, oid, name.data(), size);
    return QString::fromWCharArray(name.c_str());
}

bool hasUsage(PCCERT_CONTEXT certificate, const QString& usage) {
    DWORD size = 0;
    if (!CertGetEnhancedKeyUsage(certificate, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, nullptr,
                                 &size)) {
        return false; // a certificate without the extension
    }
    std::vector<std::byte> buffer(size);
    auto* usages = reinterpret_cast<CERT_ENHKEY_USAGE*>(buffer.data());
    if (!CertGetEnhancedKeyUsage(certificate, CERT_FIND_EXT_ONLY_ENHKEY_USAGE_FLAG, usages,
                                 &size)) {
        return false;
    }
    for (DWORD i = 0; i < usages->cUsageIdentifier; ++i) {
        if (usage == QLatin1String(usages->rgpszUsageIdentifier[i])) {
            return true;
        }
    }
    return false;
}

/// What is wrong with the first signer of a file WinVerifyTrust found good.
QString signerProblem(HANDLE state, const Publisher& publisher) {
    const CRYPT_PROVIDER_DATA* data = WTHelperProvDataFromStateData(state);
    CRYPT_PROVIDER_SGNR* signer =
        data ? WTHelperGetProvSignerFromChain(const_cast<CRYPT_PROVIDER_DATA*>(data), 0, FALSE, 0)
             : nullptr;
    if (!signer || signer->csCertChain == 0 || !signer->pasCertChain[0].pCert) {
        return tr("Windows does not say who signed the installer.");
    }
    PCCERT_CONTEXT certificate = signer->pasCertChain[0].pCert;
    const QString name = subjectName(certificate);
    if (publisher.name.isEmpty() || name != publisher.name) {
        return tr("The installer is signed by \"%1\", not by OxCAM's publisher.").arg(name);
    }
    if (publisher.usage.isEmpty() || !hasUsage(certificate, publisher.usage)) {
        return tr("The installer's certificate has the publisher's name but is not OxCAM's.");
    }
    return {};
}

QString publisherProblem(const QString& file, const Publisher& publisher) {
    const std::wstring path = nativePath(file);
    WINTRUST_FILE_INFO info{};
    info.cbStruct = sizeof(info);
    info.pcwszFilePath = path.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &info;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT | WTD_DISABLE_MD2_MD4;
    data.dwUIContext = WTD_UICONTEXT_INSTALL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const HWND noWindow = static_cast<HWND>(INVALID_HANDLE_VALUE);
    const LONG result = WinVerifyTrust(noWindow, &action, &data);

    QString problem;
    switch (result) {
    case ERROR_SUCCESS:
        problem = signerProblem(data.hWVTStateData, publisher);
        break;
    case TRUST_E_NOSIGNATURE:
        problem = tr("The installer is not signed.");
        break;
    case TRUST_E_BAD_DIGEST:
        problem = tr("The installer was changed after it was signed.");
        break;
    case CERT_E_REVOKED:
    case CRYPT_E_REVOKED:
        problem = tr("The installer's certificate was revoked.");
        break;
    case CERT_E_REVOCATION_FAILURE:
    case CRYPT_E_REVOCATION_OFFLINE:
    case CRYPT_E_NO_REVOCATION_CHECK:
        problem = tr("Windows could not find out whether the installer's certificate was revoked.");
        break;
    default:
        problem = tr("Windows does not trust the installer's signature: %1")
                      .arg(qt_error_string(static_cast<int>(result)));
        break;
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(noWindow, &action, &data);
    return problem;
}

std::shared_ptr<void> lockFile(const QString& file) {
    // Others may only read it: no writing, renaming or deleting while this is open.
    return own(CreateFileW(nativePath(file).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
}

void runInstaller(const QString& file, QObject* context, std::function<void()> started,
                  std::function<void()> failed) {
    // The installer sets this event once it runs with the user's permission (oxcam.iss). Any
    // account may set it: the permission may be given with an administrator's own.
    const QString eventName =
        QStringLiteral("OxCAM-update-") + QUuid::createUuid().toString(QUuid::Id128);
    Security anyoneMaySet(L"D:(A;;0x100002;;;WD)(A;;GA;;;SY)(A;;GA;;;BA)");
    const auto event = own(CreateEventW(anyoneMaySet.get(), TRUE, FALSE,
                                        reinterpret_cast<const wchar_t*>(eventName.utf16())));
    const std::wstring path = nativePath(file);
    const std::wstring parameters =
        (QStringLiteral("/SILENT /NORESTART /OxCAMUpdate=") + eventName).toStdWString();
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpFile = path.c_str();
    info.lpParameters = parameters.c_str();
    info.nShow = SW_SHOWNORMAL;
    std::shared_ptr<void> process;
    if (event && ShellExecuteExW(&info)) {
        process = own(info.hProcess);
    }
    auto* poll = new QTimer(context);
    QObject::connect(poll, &QTimer::timeout, context, [=] {
        if (event && WaitForSingleObject(event.get(), 0) == WAIT_OBJECT_0) {
            poll->deleteLater();
            poll->stop();
            started();
        } else if (!process || WaitForSingleObject(process.get(), 0) == WAIT_OBJECT_0) {
            poll->deleteLater();
            poll->stop();
            failed();
        }
    });
    poll->start(100);
}

} // namespace
#endif

UpdateSystem updateSystem() {
    UpdateSystem system;
#ifdef Q_OS_WIN
    system.installed = [] {
        // The installer leaves this list beside bin/; the ZIP has none.
        return QFileInfo::exists(QCoreApplication::applicationDirPath() +
                                 QStringLiteral("/../installed-files.txt"));
    };
    system.lock = lockFile;
    system.checkPublisher = publisherProblem;
    system.run = runInstaller;
#else
    system.installed = [] {
        return false;
    };
#endif
    system.quit = [] {
        QCoreApplication::exit(0);
    };
    return system;
}

QString storePage() {
#ifdef Q_OS_WIN
    UINT32 size = 0;
    if (GetCurrentPackageFamilyName(&size, nullptr) != APPMODEL_ERROR_NO_PACKAGE) {
        return QStringLiteral("ms-windows-store://pdp/?ProductId=9P9F45VCHVS7");
    }
#endif
    return {};
}

void announceToInstaller() {
#ifdef Q_OS_WIN
    // One mutex for this session and one for all; everyone may look at them, also an installer
    // run as another user. Windows removes them when the process ends.
    Security anyoneMayLook(L"D:(A;;0x100000;;;WD)(A;;GA;;;SY)(A;;GA;;;BA)");
    // Asking for no more than that, every further window holds them too: CreateMutexW would ask for
    // all access and get nothing, and closing the first window would hide the others.
    CreateMutexExW(anyoneMayLook.get(), L"OxCAM-GUI", 0, SYNCHRONIZE);
    CreateMutexExW(anyoneMayLook.get(), L"Global\\OxCAM-GUI", 0, SYNCHRONIZE);
#endif
}

} // namespace ocam::gui
