# DL-0131: The Windows installer, the macOS app, signing and updates from the app

- **Status:** installer implemented (#384); updates from the app implemented and switched off until
  the project has its signing accounts; macOS app and its signing implemented (#590)
- **Module:** packaging/windows, packaging/macos, .github/workflows/release.yml, apps/opencam-gui
- **Patent gate:** low; ordinary use of published tools and standard signatures
- **Author(s):** OxCAM contributors

## Problem

Until 0.5.3 a Windows release was a ZIP. Nothing put OxCAM in the Start menu, `.ocam` files opened
in nothing, and updating meant unpacking another folder by hand. OxCAM needs an installer that

- installs into Program Files, adds a Start menu entry, registers project and tool library files
  and uninstalls cleanly, without touching projects, settings or libraries;
- can be signed in the release workflow, every executable part of it, by a service that signs from
  CI (Microsoft Artifact Signing is the route recommended in #384);
- can be run by OxCAM itself to update: with one permission prompt, over the installed version,
  opening OxCAM again afterwards as the ordinary user;
- can be released before the signing accounts exist.

## The four candidates

| | WiX (MSI) | MSIX | NSIS | Inno Setup |
|---|---|---|---|---|
| Released unsigned | Yes, with a warning | No. Windows refuses to install an unsigned package | Yes, with a warning | Yes, with a warning |
| What to sign | Our files and the `.msi`. Windows itself uninstalls, so there is no uninstaller to sign | The package only | Our files, the installer, and the uninstaller, which has to be extracted and signed in a separate build | Our files, the installer and the uninstaller. The compiler writes the uninstaller out for signing and takes it back (`SignedUninstaller`) |
| When the certificate's name changes | No effect | The publisher is part of the package's identity, so the next version is another app and doesn't update the old one | No effect | No effect |
| Upgrade over an older version | `MajorUpgrade`, with rollback if it fails | Built in | Written by hand | Built in by `AppId`. Files that are no longer shipped need a few lines of script |
| OxCAM is running | Restart Manager closes it | Windows closes it | Written by hand | `AppMutex` asks the user to close it |
| Open OxCAM again as the user, not as administrator | A custom action | Built in, by Windows | A plug-in | `runasoriginaluser` |
| Settings and libraries in `%APPDATA%` | Untouched | Windows can redirect new ones into the package's private copy and delete them when it is uninstalled | Untouched | Untouched |
| Licence | MS-RL. Since WiX 6 a maintenance fee for the built tools, for projects that make money | Part of Windows | zlib | Inno Setup License (BSD-like), any use |

## Choice: Inno Setup

**MSIX** is out for this download (the Microsoft Store has a package of its own,
[DL-0148](0148-microsoft-store-package.md)). It can't be installed unsigned, so it would hold the installer back until
the signing accounts exist. Its identity includes the publisher's name, which hasn't been decided
and may change. And its private copy of `%APPDATA%` works against "the uninstaller leaves your
libraries alone".

**WiX** makes the easiest package to sign and the only one with rollback, and an administrator can
deploy an MSI by group policy. Against it: Restart Manager would close OxCAM with unsaved changes,
restarting the program as the ordinary user takes custom actions, and the WiX tools from version 6
carry a fee. If shops ask for group policy deployment, an MSI can be added beside this installer.

**NSIS** would work, but upgrades, the check for a running program and the signed uninstaller would
all be our own script.

**Inno Setup** has each of those built in and runs silently. Its installer is an `.exe`, which
`azure/artifact-signing-action` and `WinVerifyTrust` handle like any other. What it lacks is
rollback of a failed upgrade: a setup that stops halfway has to be run again.

GPL programs may be distributed in it: the installer is a separate program that carries OxCAM's
files, not a work combined with them. The release builds use version 7.1.1, downloaded from its
GitHub release and checked against the SHA-256 in
[build-windows-installer.ps1](../../.github/scripts/build-windows-installer.ps1). It isn't in the
repository or in OxCAM's programs.

## Approach

**The installer** ([oxcam.iss](../../packaging/windows/oxcam.iss)) installs for all users in
`Program Files\OxCAM`, or a folder the user picks.

- **Files.** The staged release as it is: the same files as the ZIP. Every file is replaced, also
  by an "older" DLL, so an installation is always one release and never a mix.
- **Upgrades.** `AppId` never changes, so a new version installs over the old one. The installer
  leaves `installed-files.txt` beside the programs, and an upgrade deletes the files the earlier
  list names and the new one doesn't. A built-in post that is no longer shipped would otherwise
  still be offered. A file OxCAM didn't install is on no list and stays. The earlier list is copied
  to `files-to-remove.txt` before the first file is replaced and goes when the cleanup is done. After
  an interrupted upgrade, or when a file can't be deleted, the next setup goes on from it.
- **File types.** `.ocam` is `OxCAM.Project` and `.ocamtools` is `OxCAM.ToolLibrary`, both opened
  by `oxcam-gui "%1"`. OxCAM opens a tool library by adding it to the user's list and showing it.
  STEP files aren't registered, because they usually belong to the user's CAD program.
- **While OxCAM is open.** `oxcam-gui` holds the mutexes `OxCAM-GUI` and `Global\OxCAM-GUI`. Setup
  and Uninstall look for them and ask the user to close OxCAM; run silently with
  `/SUPPRESSMSGBOXES`, they stop instead. They never close the window themselves, because its
  project may have unsaved changes; Inno Setup's own offer to close programs is off
  (`CloseApplications=no`). Right before it replaces files, setup looks once more, for a window
  opened meanwhile and for `oxcam-cli`, which holds no mutex. When one runs, setup says so and stops
  with the installed version untouched.
- **Uninstalling** removes the files, the Start menu entry and the file types. Projects,
  settings and libraries (`%USERPROFILE%\OxCAM`, DL-0147) stay, so OxCAM installed again has them.

**The release workflow** builds in stages, so signing fits in without rearranging it: build,
stage (`release-stage.sh stage`), *sign the staged files*, archive and compile the installer from
the staged files, *sign the installer*, upload. A comment marks each signing step. On a clean
runner `test-windows-installer.ps1` then installs an earlier version, upgrades it, tries to install
while OxCAM is open, and uninstalls, checking what each step left behind. `SHA256SUMS`, with the
hash of every download, is made from the uploaded files, and the publish job checks them against
it.

**Signing**, once the accounts exist:

- Every `.exe` and `.dll` in the stage is signed, those of Qt, OpenCASCADE and the other libraries
  too, as #384 asks. A file that is already signed (Microsoft's Visual C++ runtime) keeps its
  signature.
- With `SignedUninstaller=yes` the first compilation writes the uninstaller to
  `SignedUninstallerDir` and stops. It is signed there, and the second compilation takes it up.
- The keys and the signing identity belong to a GitHub environment limited to `v*` tags. A manual
  run of the workflow can't sign.

**Linux** has a `.tar.gz` and an AppImage, and all downloads are in `SHA256SUMS`.

**macOS** ([build-macos-dmg.sh](../../.github/scripts/build-macos-dmg.sh)) has `OxCAM.app` in a
`.dmg`, and the `.tar.gz` for people who only want the command-line program or a folder.

- *The bundle.* `Contents/MacOS` holds `oxcam-gui` and `oxcam-cli`, `Contents/Resources` the data
  folder, where `dataDirectory()` finds it, with the licences and the icon. Qt, OpenCASCADE and the
  rest are linked into the programs, so there are no frameworks to carry.
  [Info.plist](../../packaging/macos/Info.plist.in) names `.ocam` and `.ocamtools`, as the Windows
  installer does. The oldest macOS it accepts is read from the program itself.
- *Opening a file.* The Finder sends a running program an event (`QFileOpenEvent`) and starts no second
  one. `MainWindow` takes it: the start hub gives way to the file, any other dialog, a sketch or
  a placement on the machine is left to finish first, and unsaved changes are asked about.
- *Signing.* `oxcam-cli` first, then the bundle, with the hardened runtime, a secure timestamp and no
  entitlements. Apple notarizes the app and the ticket is attached to it, then the same for the
  `.dmg`, so the app still has its ticket once it is copied out. The archive's programs are signed and
  notarized as well, but a bare program can't carry a ticket: macOS asks Apple for it.
- *The secrets.* `MACOS_CERTIFICATE_P12`, `MACOS_CERTIFICATE_PASSWORD`, `MACOS_NOTARY_KEY_P8`,
  `MACOS_NOTARY_KEY_ID` and `MACOS_NOTARY_ISSUER_ID`, repository secrets that only the signing step
  sees, and only for a pushed `v*` tag. A run started by hand makes unsigned downloads and gets no
  secrets, and the workflow never runs for pull requests or pushes to main. The certificate is in a keychain made for the
  step and deleted after it, also when it fails. A release tag without
  the secrets stops before the build and names the missing ones. The name on the certificate is
  masked in the logs. Anyone can still read it in the signature of a download.

**Updating from the app.** Help > Check for Updates downloads the installer after the user agrees,
and runs it only when two independent checks pass. Someone who can replace a release's files on
GitHub has neither key, and either key alone isn't enough.

1. *The hashes.* `SHA256SUMS.minisig` must be a valid Ed25519 signature of `SHA256SUMS` by the
   project's key. It is a prehashed [minisign](https://jedisct1.github.io/minisign/) signature,
   checked with libsodium ([ReleaseSignature.cpp](../../apps/opencam-gui/ReleaseSignature.cpp)).
   Its trusted comment, which is signed too, must be `OxCAM <version>`, so an old release's signed
   files can't be passed off as a new one, and the version must be newer than the one that is
   running. The installer isn't downloaded until this has passed. Its SHA-256 must then be the one
   listed.
2. *The publisher.* `WinVerifyTrust` must accept the installer's Authenticode signature, with
   revocation checked for the whole chain. The signing certificate must have the project's name and
   its own usage number (EKU). Artifact Signing renews its certificates every few days, so a
   certificate can't be pinned, but the number stays the same for one identity.

The installer is opened before the checks so that others may only read it, and stays open until it
runs. Nobody can swap it in between. OxCAM then asks about unsaved changes and starts the installer
with `/SILENT /OxCAMUpdate=<event>`. The installer sets that event as soon as it runs, which is
after Windows has asked for permission, and only then does OxCAM close. When the user refuses the
permission, OxCAM is still open with the project in it. At the end the installer opens the new
OxCAM as the ordinary user. A check that fails deletes the download, and OxCAM says which one it
was.

`updateIdentity()` in [AppUpdate.cpp](../../apps/opencam-gui/AppUpdate.cpp) holds the public key,
the publisher's name and the usage number. **All three are empty until the maintainer has them**,
and while one is empty OxCAM can check nothing, so it downloads nothing: Check for Updates opens the
release's page as before. It also does so for a copy from the ZIP, on macOS and Linux, and for a
release without the signature file.

## Sources

- Inno Setup 7.1.1 documentation (`AppMutex`, `SignedUninstaller`, `CloseApplications`,
  `runasoriginaluser`, exit codes). <https://jrsoftware.org/ishelp/>
- Inno Setup License. <https://jrsoftware.org/files/is/license.txt>
- WiX Toolset, Open Source Maintenance Fee.
  <https://github.com/wixtoolset/wix/blob/main/OSMFEULA.txt>
- NSIS Users Manual and licence. <https://nsis.sourceforge.io/Docs/>
- Microsoft, *Sign an MSIX package*; *Package identity overview*; *Understanding how packaged
  desktop apps run on Windows*. <https://learn.microsoft.com/windows/msix/>
- Microsoft, *Programmatic Identifiers* (file types).
  <https://learn.microsoft.com/windows/win32/shell/fa-progids>
- minisign, signature format. <https://jedisct1.github.io/minisign/>
- libsodium documentation. <https://doc.libsodium.org/>
- Microsoft, *WinVerifyTrust function*; *Example C Program: Verifying the Signature of a PE File*.
  <https://learn.microsoft.com/windows/win32/seccrypto/>
- Microsoft, *Artifact Signing trust models* (the usage number that identifies a publisher).
  <https://learn.microsoft.com/azure/artifact-signing/concept-trust-models>
- The signing research in the comments of #384.

## Correctness and tests

`.github/scripts/test-windows-installer.ps1`, in the release workflow, on a runner that is thrown
away afterwards. It refuses to run anywhere else. `gui.libraries_menu` opens a tool library as a
file.

`update.verification` checks signatures made by minisign itself, and refuses every damaged, foreign
or misdirected one. `gui.app_update` runs whole updates from local files with a stand-in for
Windows. `.github/scripts/test-windows-update.ps1`, in the `ci-msvc-gui` job, updates an installed
0.0.1 to 99.0.0 with real installers and a certificate that only the runner trusts, and checks that
an unsigned and an untrusted installer are refused. The test keys are made while the tests run or
have only their public half in `tests/`; none is in a shipped program (ADR-0009).

`.github/scripts/test-macos-dmg.sh`, on a clean runner, marks the `.dmg` as downloaded, checks the
signatures, the tickets and what Gatekeeper says, copies OxCAM to Applications, starts it, opens a
project by its file type with OxCAM running and closed, and posts a program with `oxcam-cli`.
`gui.file_open` sends the window the Finder's event in each of its states.

## Known limitations

- The macOS programs need the version of macOS they are built on, 15.
- The question macOS asks at the first start of a downloaded app is answered for the test, because
  nobody is there to click it.
- Until signing is set up, SmartScreen warns about the installer and Windows shows an unknown
  publisher when it asks for permission.
- No rollback when an upgrade fails halfway: run the installer again. It replaces every file and
  finishes the cleanup.
- The runner's account is an administrator without permission prompts, so the test doesn't cover
  the prompt itself, nor refusing it during an update.
- The two checks protect against a changed download. They can't protect against a program that
  already runs as the same user, which could as well change OxCAM's shortcuts.
- When `oxcam-cli` runs during an update, the installer says so and stops after OxCAM has closed. The
  user opens the old version again and repeats the update later.
- A copy unpacked from the ZIP isn't found or removed by the installer. Both can be used side by
  side, and share the user's settings and libraries.
