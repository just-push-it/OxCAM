# DL-0148: The Microsoft Store package

- **Status:** implemented (#588)
- **Module:** packaging/windows/store, .github (release workflow and scripts), apps/opencam-gui (`UpdateCheck`)
- **Patent gate:** low; Microsoft's packaging tools
- **Author(s):** OxCAM contributors

## Problem

Windows warns about the installer until OxCAM has a code-signing certificate. Microsoft signs what it
distributes through its Store, and the Store updates it. The Store needs an MSIX package of the same
programs, which may be on the same PC as the installer's OxCAM ([DL-0131](0131-installer-and-updates.md)).

## Approach

**The package** holds the files of the Windows archive and
[AppxManifest.xml](../../packaging/windows/store/AppxManifest.xml).
[build-windows-store-package.ps1](../../.github/scripts/build-windows-store-package.ps1) draws the
logos from the badge and packs it with the Windows SDK. It is x64, for Windows 10 1903 and newer like
the installer, and has both file types and `oxcam-cli` as a command. Its only capability is
`runFullTrust`, which every ordinary desktop program in a package needs.

**The version** can't be OxCAM's own: the Store takes none that starts with 0 and keeps the fourth
number for itself. The first number is OxCAM's plus one, so 0.6.0 is 1.6.0.0 and 1.0.0 will be 2.0.0.0.
OxCAM itself still says 0.6.0.

**The name and publisher** in the manifest are what Partner Center gave OxCAM. They are not secret:
Windows shows them for every installed package. The Store refuses a package with others.

**The release workflow** builds and tests the package and keeps it as an artifact of the run. It is
unsigned, so nobody could install it from the release page. A person submits it. A failure of this
job doesn't hold up the release.

**Updates.** OxCAM asks Windows when it starts whether it runs from a package
(`GetCurrentPackageFamilyName`), so the same program files serve both. In the package it never asks
GitHub, has no preference for that, and **Check for Updates** opens its Store page by OxCAM's
Store ID, as Microsoft recommends.

**Beside the installer's OxCAM** nothing clashes: the package registers its file types and its command
for itself, and Windows asks which program opens a project. The package's window doesn't hold the
installer's mutex, since the installer replaces none of its files. Settings and libraries are shared
in the user folder ([DL-0147](0147-user-folder-on-windows.md)).

## Sources

- Microsoft, *Package manifest schema reference*.
  <https://learn.microsoft.com/uwp/schemas/appxpackage/uapmanifestschema/schema-root>
- Microsoft, *App package requirements for MSIX app*.
  <https://learn.microsoft.com/windows/apps/publish/publish-your-app/msix/app-package-requirements>
- Microsoft, *App capability declarations*.
  <https://learn.microsoft.com/windows/apps/package-and-deploy/app-capability-declarations>
- Microsoft, *Launch the Microsoft Store app*.
  <https://learn.microsoft.com/windows/apps/develop/launch/launch-store-app>
- Microsoft, *GetCurrentPackageFamilyName function*.
  <https://learn.microsoft.com/windows/win32/api/appmodel/nf-appmodel-getcurrentpackagefamilyname>

## Correctness and tests

[test-windows-store-package.ps1](../../.github/scripts/test-windows-store-package.ps1) signs the package
for a GitHub runner with a certificate made there. It installs it beside the installer's OxCAM,
upgrades it, opens projects, shares settings, uninstalls each version and checks what is left.
`gui.app_update` checks the update commands as they are in the Store's copy.

## Known limitations

- The tests run on Windows Server. Windows 10 and 11 have not been tried.
- After switching from the installer's version, both stay installed until the user removes one.
