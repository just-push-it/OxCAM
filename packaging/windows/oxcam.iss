; SPDX-FileCopyrightText: OxCAM contributors
; SPDX-License-Identifier: GPL-3.0-or-later
;
; The Windows installer (docs/design-log/0131-installer-and-updates.md), an Inno Setup script.
; .github/scripts/build-windows-installer.ps1 compiles it from a staged release and passes:
;   AppVersion  the version, for example 0.6.0
;   Stage       the staged folder (bin\, share\)
;   FileList    a text file naming every file of Stage, one relative path per line
;   OutputDir, OutputName   where the installer goes

#define AppExe "bin\oxcam-gui.exe"
#define Mutexes "OxCAM-GUI,Global\OxCAM-GUI"

[Setup]
; Windows and later installers know OxCAM by this id. Never change it: a new id would install a
; second OxCAM beside the first.
AppId={{B9671CAF-B55B-4391-9563-92A8498752A1}
AppName=OxCAM
AppVersion={#AppVersion}
AppVerName=OxCAM {#AppVersion}
AppPublisher=OxCAM contributors
AppPublisherURL=https://github.com/just-push-it/OxCAM
VersionInfoVersion={#AppVersion}
SetupArchitecture=x64
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Windows 10 1903: the first with icuuc.dll, which Qt needs.
MinVersion=10.0.18362
PrivilegesRequired=admin
DefaultDirName={autopf}\OxCAM
DisableProgramGroupPage=yes
WizardStyle=modern dynamic
SetupIconFile=..\..\apps\opencam-gui\icons\oxcam.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName=OxCAM
OutputDir={#OutputDir}
OutputBaseFilename={#OutputName}
Compression=lzma2/max
SolidCompression=yes
ChangesAssociations=yes
; The window holds these while it runs (apps/opencam-gui/main.cpp). Setup and Uninstall then ask
; the user to close it, and never close it themselves: a project may have unsaved changes.
AppMutex={#Mutexes}
CloseApplications=no

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"

[Files]
; ignoreversion: always this release's DLLs, also over ones that say they are newer.
Source: "{#Stage}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs
Source: "{#FileList}"; DestDir: "{app}"; DestName: "installed-files.txt"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\OxCAM"; Filename: "{app}\{#AppExe}"

[Registry]
Root: HKA; Subkey: "Software\Classes\.ocam"; ValueType: string; ValueData: "OxCAM.Project"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\OxCAM.Project"; ValueType: string; ValueData: "OxCAM project"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\OxCAM.Project\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},0"
Root: HKA; Subkey: "Software\Classes\OxCAM.Project\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""
Root: HKA; Subkey: "Software\Classes\.ocamtools"; ValueType: string; ValueData: "OxCAM.ToolLibrary"; Flags: uninsdeletevalue uninsdeletekeyifempty
Root: HKA; Subkey: "Software\Classes\OxCAM.ToolLibrary"; ValueType: string; ValueData: "OxCAM tool library"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\OxCAM.ToolLibrary\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},0"
Root: HKA; Subkey: "Software\Classes\OxCAM.ToolLibrary\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,OxCAM}"; Flags: postinstall nowait skipifsilent

[UninstallDelete]
Type: files; Name: "{app}\files-to-remove.txt"

[Code]
// AppMutex looks only when Setup starts. This looks again right before the files are replaced, and
// for oxcam-cli too, which has no mutex: Windows lets nobody write to a program that runs.
function IsInUse(const Path: String): Boolean;
begin
  Result := False;
  if FileExists(Path) then
    try
      TFileStream.Create(Path, fmOpenReadWrite or fmShareDenyNone).Free;
    except
      Result := True;
    end;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if CheckForMutexes('{#Mutexes}') or IsInUse(ExpandConstant('{app}\{#AppExe}')) then
    Result := 'OxCAM is running. Close it, then install again.'
  else if IsInUse(ExpandConstant('{app}\bin\oxcam-cli.exe')) then
    Result := 'oxcam-cli is running. Close it, then install again.';
end;

// An upgrade removes the files the earlier version installed and this one no longer has (a
// built-in post that is gone would still be listed). installed-files.txt names them, so a file
// that OxCAM did not install is never touched. files-to-remove.txt has the earlier names from
// before the first file is replaced until they are dealt with: when Setup is interrupted or a file
// can't be deleted, the next Setup goes on with it.
var
  EarlierFiles: TArrayOfString;

function FileListPath: String;
begin
  Result := ExpandConstant('{app}\installed-files.txt');
end;

function ToRemovePath: String;
begin
  Result := ExpandConstant('{app}\files-to-remove.txt');
end;

function StaysInside(const Path: String): Boolean;
begin
  Result := (Path <> '') and (Path[1] <> '\') and (Pos('..', Path) = 0) and (Pos(':', Path) = 0);
end;

procedure NoteEarlierFiles;
var
  Pending: TArrayOfString;
  I, Count: Integer;
begin
  LoadStringsFromFile(FileListPath, EarlierFiles);
  LoadStringsFromFile(ToRemovePath, Pending);
  Count := GetArrayLength(EarlierFiles);
  SetArrayLength(EarlierFiles, Count + GetArrayLength(Pending));
  for I := 0 to GetArrayLength(Pending) - 1 do
    EarlierFiles[Count + I] := Pending[I];
  if (GetArrayLength(EarlierFiles) > 0) and
     not SaveStringsToUTF8File(ToRemovePath, EarlierFiles, False) then
    RaiseException('Could not write ' + ToRemovePath);
end;

procedure RemoveFilesNoLongerShipped;
var
  Current: TStringList;
  Left: TArrayOfString;
  I: Integer;
  Path, Dir: String;
begin
  Current := TStringList.Create;
  try
    Current.CaseSensitive := False;
    Current.LoadFromFile(FileListPath);
    Current.Sorted := True;
    for I := 0 to GetArrayLength(EarlierFiles) - 1 do
    begin
      Path := ExpandConstant('{app}\') + EarlierFiles[I];
      if StaysInside(EarlierFiles[I]) and (Current.IndexOf(EarlierFiles[I]) < 0) and
         FileExists(Path) then
      begin
        if DeleteFile(Path) then
        begin
          Log('No longer shipped, deleted: ' + EarlierFiles[I]);
          // Its folder too, when that was the last file in it.
          Dir := ExtractFileDir(EarlierFiles[I]);
          while (Dir <> '') and RemoveDir(ExpandConstant('{app}\') + Dir) do
            Dir := ExtractFileDir(Dir);
        end
        else
        begin
          Log('No longer shipped, could not be deleted: ' + EarlierFiles[I]);
          SetArrayLength(Left, GetArrayLength(Left) + 1);
          Left[GetArrayLength(Left) - 1] := EarlierFiles[I];
        end;
      end;
    end;
  finally
    Current.Free;
  end;
  if GetArrayLength(Left) = 0 then
    DeleteFile(ToRemovePath)
  else
    SaveStringsToUTF8File(ToRemovePath, Left, False);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then
    NoteEarlierFiles
  else if CurStep = ssPostInstall then
    RemoveFilesNoLongerShipped;
end;
