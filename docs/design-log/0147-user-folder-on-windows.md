# DL-0147: The user folder on Windows

- **Status:** implemented (#588)
- **Module:** libs/foundation (`UserFolder`), apps/opencam-gui (`UserFiles`)
- **Patent gate:** low; copying files
- **Author(s):** OxCAM contributors

## Problem

On Windows OxCAM kept its settings in the registry (`HKCU\Software\OxCAM\OxCAM`) and its libraries in
`%APPDATA%\OxCAM\OxCAM`. A program from the Microsoft Store gets private copies of both, which
Windows deletes with the program. Uninstalling would take the user's tools, machines and posts along,
and settings would not carry over between the Store's OxCAM and the installer's.

Measured on Windows Server 2022 and 2025, with a program running inside an OxCAM package:

| Written from inside the package | In the real place | After uninstalling |
|---|---|---|
| A file changed or added in an `%APPDATA%` folder that was there before | yes | stays |
| A new folder directly in `%APPDATA%` | no | gone |
| The registry: a value that was there before, a new key | no | gone |
| A new folder in the user's profile | yes | stays |

So the registry can't be used at all, and `%APPDATA%` only by luck.

## Choice

Both versions keep settings and libraries in one folder in the user's profile, `%USERPROFILE%\OxCAM`.
Windows redirects nothing outside AppData, and Microsoft documents that.

- **Turning the private copies off** in the package needs the restricted capability
  `unvirtualizedResources`. Microsoft describes it as meant for certain games, and developers of
  ordinary programs report that the Store refused it.
- **Staying in `%APPDATA%`** with a helper process that makes the real folder works around
  the rule. If Windows changed it, users would lose their libraries without a warning.
- **Documents** is often synchronised by OneDrive, which can hold files while OxCAM writes them.

Linux and macOS keep their folders.

## Approach

**The folder** has today's subfolders and the settings as `OxCAM.ini`. A folder is OxCAM's when it
has the file `oxcam-user-folder.txt`, or, if the user deleted that, `OxCAM.ini`. Any other
`%USERPROFILE%\OxCAM`, such as a copy of the source code, is left alone, and OxCAM uses
`%USERPROFILE%\OxCAM files\OxCAM`. A folder with neither file but with a subfolder named like one of
OxCAM's libraries (`posts`, `machines`) could be either: OxCAM names it and asks the user to add the
file or rename the folder, and makes no second folder with empty libraries. Caches stay in
`%LOCALAPPDATA%`: they can always be made again.

**The first start** of the window copies the earlier settings and libraries, else OpenCAM's (ADR-0005).
Nothing earlier is changed, moved or deleted, so an older OxCAM still works, with its own copy.

1. A lock file in the profile makes other starts wait. Only a program that has ended loses its lock.
2. The copy is made beside its final place, in `OxCAM.copying-<random>`. Settings that name a file in
   the earlier folder (tool libraries, folders last used) name the copy. Library files hold no paths.
3. Files are flushed to the disk, the marker is written last, and the folder is renamed. Windows does
   that in one step and never onto a folder that is there.

When a step fails, the copy is deleted, OxCAM says what failed and uses the earlier places. The next
start tries again and copies what is there by then. What a crash leaves behind is deleted by the next
copy.

**`oxcam-cli` and its MCP server** never copy, and only read there: the defaults for a post's options.
They read the user folder once it is there, and `%APPDATA%\OxCAM\OxCAM` until then. Both are complete
at any time.

## Sources

- Microsoft, *Understanding how packaged desktop apps run on Windows*.
  <https://learn.microsoft.com/windows/msix/desktop/desktop-to-uwp-behind-the-scenes>
- Microsoft, *Flexible virtualization*.
  <https://learn.microsoft.com/windows/msix/desktop/flexible-virtualization>
- Microsoft, *App capability declarations*.
  <https://learn.microsoft.com/windows/apps/package-and-deploy/app-capability-declarations>
- Microsoft, *MoveFileExW function*.
  <https://learn.microsoft.com/windows/win32/api/winbase/nf-winbase-movefileexw>

## Correctness and tests

`gui.user_files` runs the copy on folders of its own: that the earlier files stay as they are, saved
paths, a folder that isn't OxCAM's or has lost its files, a copy that fails or was interrupted, what
is saved after a failure, and starts at the same time. `test-windows-installer.ps1` does it with the
real registry and `%APPDATA%` on a runner.

## Known limitations

- An OxCAM before 0.6.0 that is used afterwards keeps its own copy: changes made there don't come
  over.
- After a failed copy OxCAM saves in the earlier places. If another OxCAM makes the folder before the
  next start, that start finds the folder and copies nothing more, so what was saved in between stays
  behind. For an installed OxCAM it is still in the earlier places. For the Store's, new settings are
  private to it and go when it is uninstalled.
