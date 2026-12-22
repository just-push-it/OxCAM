# DL-0131: The Windows installer, signing and updates from the app

- **Status:** installer implemented (#384); signing waits for the project's signing accounts;
  updates from the app proposed
- **Module:** packaging/windows, .github/workflows/release.yml, apps/opencam-gui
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

**MSIX** is out for now. It can't be installed unsigned, so it would hold the installer back until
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
  `%APPDATA%\OxCAM` and the settings under `HKEY_CURRENT_USER\Software\OxCAM` stay, so OxCAM
  installed again has them.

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

**macOS and Linux.** For now they get what they had: a `.tar.gz` for macOS, unsigned, and a
`.tar.gz` and an AppImage for Linux. All of them are in `SHA256SUMS`. A `.dmg` waits for the Apple
Developer ID, because an unsigned one opens with the same warning as the archive.

**Updating from the app** comes in a second step. OxCAM will download the installer after the user
agrees, and run it only when two independent checks pass: `SHA256SUMS` carries a valid Ed25519
(minisign) signature by the project's key and names the installer's hash, and the installer has a
valid Authenticode signature by the project's publisher. Until both keys exist, Check for Updates
opens the release's page as before.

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
- The signing research in the comments of #384.

## Correctness and tests

`.github/scripts/test-windows-installer.ps1`, in the release workflow, on a runner that is thrown
away afterwards. It refuses to run anywhere else. `gui.libraries_menu` opens a tool library as a
file.

## Known limitations

- Until signing is set up, SmartScreen warns about the installer and Windows shows an unknown
  publisher when it asks for permission.
- No rollback when an upgrade fails halfway: run the installer again. It replaces every file and
  finishes the cleanup.
- The runner's account is an administrator without permission prompts, so the test doesn't cover
  the prompt itself.
- A copy unpacked from the ZIP isn't found or removed by the installer. Both can be used side by
  side, and share the user's settings and libraries.
