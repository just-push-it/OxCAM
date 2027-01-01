# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Installs the Microsoft Store package beside the installer's OxCAM, upgrades and uninstalls it,
# and checks what each step left on the system. The package is signed with a certificate made here,
# which only this machine trusts. For a GitHub-hosted Windows runner only.
param(
    # The staged folder, with bin\ and share\ in it.
    [Parameter(Mandatory)] [string] $Stage,
    # The unsigned package made from it by build-windows-store-package.ps1. It isn't changed.
    [Parameter(Mandatory)] [string] $Package,
    # The installer made from it by build-windows-installer.ps1.
    [Parameter(Mandatory)] [string] $Installer,
    [Parameter(Mandatory)] [string] $Version,
    # A project to open with the installed programs.
    [Parameter(Mandatory)] [string] $Project
)
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted') { throw 'This test is for GitHub-hosted runners only.' }
Import-Module Appx -UseWindowsPowerShell -WarningAction SilentlyContinue

$script:failures = 0
function Assert-That([string] $What, [bool] $Ok) {
    if ($Ok) { Write-Host "  ok    $What" }
    else { Write-Host "::error::$What"; $script:failures++ }
}
# The window whose title has $Title, once it is there.
function Wait-Window([string] $Title) {
    for ($i = 0; $i -lt 90; $i++) {
        Start-Sleep 1
        $found = Get-Process oxcam-gui -ErrorAction SilentlyContinue |
            Where-Object MainWindowTitle -like "*$Title*" | Select-Object -First 1
        if ($found) { return $found }
    }
}
# Closes a window as its user would, so that it saves its settings.
function Close-Window($Process) {
    $Process.CloseMainWindow() | Out-Null
    if (-not $Process.WaitForExit(30000)) { Stop-Process $Process -Force; return $false }
    $true
}
function Get-Default([string] $Key) {
    if (Test-Path "HKLM:\Software\Classes\$Key") { (Get-Item "HKLM:\Software\Classes\$Key").GetValue('') }
}

$work = Join-Path $env:RUNNER_TEMP 'store-test'
New-Item -ItemType Directory -Force $work | Out-Null
$sdk = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\signtool.exe" |
    Sort-Object { [version] $_.Directory.Parent.Name } | Select-Object -Last 1 -ExpandProperty DirectoryName

# What the package calls itself.
Add-Type -AssemblyName System.IO.Compression.FileSystem
$zip = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $Package))
$reader = [IO.StreamReader]::new($zip.GetEntry('AppxManifest.xml').Open())
$identity = ([xml] $reader.ReadToEnd()).Package.Identity
$reader.Dispose(); $zip.Dispose()

Write-Host 'Make an earlier package, and sign both for this machine'
$earlierStage = Join-Path $work 'earlier'
Copy-Item $Stage $earlierStage -Recurse
Set-Content "$earlierStage\share\oxcam\posts\no-longer-shipped.js" '// only in 0.0.1'
$earlier = Join-Path $work 'earlier.msix'
& "$PSScriptRoot\build-windows-store-package.ps1" -Stage $earlierStage -Version 0.0.1 -Output $earlier
$new = Join-Path $work 'new.msix'
Copy-Item $Package $new
$certificate = New-SelfSignedCertificate -Type Custom -Subject $identity.Publisher -KeyUsage DigitalSignature `
    -CertStoreLocation Cert:\CurrentUser\My `
    -TextExtension '2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}'
Export-Certificate -Cert $certificate -FilePath "$work\publisher.cer" | Out-Null
Import-Certificate "$work\publisher.cer" -CertStoreLocation Cert:\LocalMachine\TrustedPeople | Out-Null
foreach ($file in $earlier, $new) {
    & "$sdk\signtool.exe" sign /fd SHA256 /sha1 $certificate.Thumbprint $file
    if ($LASTEXITCODE -ne 0) { throw "signtool ended with $LASTEXITCODE." }
}

Write-Host "What the user has: the installer's OxCAM, and projects"
$setup = Start-Process $Installer -Wait -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'
Assert-That 'the installer ends with 0' ($setup.ExitCode -eq 0)
$documents = Join-Path $env:USERPROFILE 'Documents\OxCAM store test'
New-Item -ItemType Directory -Force $documents | Out-Null
$ownProject = Join-Path $documents 'my part.ocam'
Copy-Item $Project $ownProject
$otherProject = Join-Path $documents 'other part.ocam'
Copy-Item $Project $otherProject
$third = Join-Path $documents 'third part.ocam'
Copy-Item $Project $third
$folder = Join-Path $env:USERPROFILE 'OxCAM'
if (Test-Path $folder) { throw "$folder is there already." }

Write-Host 'Install the earlier package beside it'
Add-AppxPackage $earlier
$installed = Get-AppxPackage -Name $identity.Name
$alias = "$env:LOCALAPPDATA\Microsoft\WindowsApps\oxcam-cli.exe"
Assert-That "Windows lists it (version $($installed.Version))" ("$($installed.Version)" -eq '1.0.1.0')
Assert-That 'the terminal finds oxcam-cli' (Test-Path $alias)
foreach ($type in @{ '.ocam' = 'OxCAM.Project'; '.ocamtools' = 'OxCAM.ToolLibrary' }.GetEnumerator()) {
    Assert-That "$($type.Key) files still belong to the installer's OxCAM too" ((Get-Default $type.Key) -eq $type.Value)
}

Write-Host "Upgrade it to $($identity.Version)"
Add-AppxPackage $new
$installed = Get-AppxPackage -Name $identity.Name
Assert-That 'Windows lists the new version, once' (@($installed).Count -eq 1 -and "$($installed.Version)" -eq $identity.Version)
Assert-That 'the file only the earlier one had is gone' (
    -not (Test-Path "$($installed.InstallLocation)\share\oxcam\posts\no-longer-shipped.js"))
$said = & $alias --version
Assert-That "oxcam-cli runs and says $Version (it says $said)" ("$said" -like "*$Version*")
& $alias project info $ownProject | Out-Null
Assert-That 'oxcam-cli reads a project in Documents' ($LASTEXITCODE -eq 0)

Write-Host 'What an earlier version kept'
# Kept by an OxCAM before 0.6.0, which the first start copies (docs/design-log/0147-user-folder-on-windows.md).
$oldPost = "$env:APPDATA\OxCAM\OxCAM\posts\mine.js"
New-Item -ItemType Directory -Force (Split-Path $oldPost) | Out-Null
Set-Content $oldPost '// mine'
New-Item -Force 'HKCU:\Software\OxCAM\OxCAM\store-test' | Out-Null
Set-ItemProperty 'HKCU:\Software\OxCAM\OxCAM\store-test' kept 'yes'
function Test-Setting([string] $Text) {
    [bool] (Select-String -Quiet -SimpleMatch $Text "$folder\OxCAM.ini" -ErrorAction SilentlyContinue)
}

Write-Host 'Open the project in the package'
function Start-Packaged([string] $File, [string] $Title = [IO.Path]::GetFileNameWithoutExtension($File)) {
    # A file type's program, chosen in Open with: Windows runs it with the file.
    Start-Process "shell:AppsFolder\$($installed.PackageFamilyName)!OxCAM" -ArgumentList "`"$File`""
    Wait-Window $Title
}
$held = [IO.File]::Open($oldPost, 'Open', 'Read', 'None')
$message = Start-Packaged $ownProject 'OxCAM'
Assert-That "its first start can't copy a file and says so (title: $($message.MainWindowTitle))" ($message.MainWindowTitle -eq 'OxCAM')
$message.CloseMainWindow() | Out-Null
$window = Wait-Window 'my part'
Assert-That "then it opens (title: $($window.MainWindowTitle))" ($null -ne $window)
if (-not $window) { throw 'The package does not start.' }
Assert-That 'it is the package''s program' ($window.Path -like "$($installed.InstallLocation)\*")
$held.Dispose()
$mutex = $null
Assert-That 'it does not hold up the installer' (
    -not [Threading.Mutex]::TryOpenExisting('OxCAM-GUI', [ref] $mutex))
Assert-That 'there is no new folder' (-not (Test-Path $folder))
Assert-That 'it closes' (Close-Window $window)

Write-Host 'Its next start copies again, with what it saved after the failure'
$window = Start-Packaged $third
Assert-That 'it opens without a message' ($null -ne $window)
Assert-That 'the folder is there, with the post' ((Test-Path "$folder\oxcam-user-folder.txt") -and
    "$(Get-Content "$folder\posts\mine.js" -ErrorAction SilentlyContinue)" -eq '// mine')
Assert-That 'with the settings of the earlier version' (Test-Setting 'kept=yes')
Assert-That 'and the project opened after the failure' (Test-Setting 'my part.ocam')
Assert-That 'it closes' (Close-Window $window)

Write-Host 'The installer''s OxCAM has the same settings'
Start-Process "$env:ProgramFiles\OxCAM\bin\oxcam-gui.exe" "`"$otherProject`""
$window = Wait-Window 'other part'
Assert-That 'it opens' ($null -ne $window)
if ($window) {
    Assert-That 'it is the installer''s program' ($window.Path -like "$env:ProgramFiles\OxCAM\*")
    Assert-That 'the installer sees that it is open' ([Threading.Mutex]::TryOpenExisting('OxCAM-GUI', [ref] $mutex))
    if ($mutex) { $mutex.Dispose() }
    Assert-That 'it closes' (Close-Window $window)
}
Assert-That 'its project joined the package''s' ((Test-Setting 'third part.ocam') -and (Test-Setting 'other part.ocam'))
$window = Start-Packaged $ownProject
Assert-That 'the package opens again' ($null -ne $window)

Write-Host 'Uninstall the installer''s OxCAM while the package''s is open'
$uninstall = Start-Process "$env:ProgramFiles\OxCAM\unins000.exe" -Wait -PassThru -ArgumentList `
    '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'
Assert-That 'the uninstaller ends with 0' ($uninstall.ExitCode -eq 0)
Assert-That 'the package''s window is still open' (-not $window.HasExited)
Assert-That 'it closes' (Close-Window $window)

Write-Host 'Double-click the project: only the package is left to open it'
Start-Process $ownProject
$window = Wait-Window 'my part'
Assert-That "it opened (title: $($window.MainWindowTitle))" ($null -ne $window)
if ($window) {
    Assert-That 'it is the package''s program' ($window.Path -like "$($installed.InstallLocation)\*")
    Assert-That 'it closes' (Close-Window $window)
}

Write-Host 'Uninstall the package'
Get-AppxPackage -Name $identity.Name | Remove-AppxPackage
Assert-That 'Windows no longer lists it' ($null -eq (Get-AppxPackage -Name $identity.Name))
Assert-That 'the terminal no longer finds oxcam-cli' (-not (Test-Path $alias))
Assert-That 'the project is there' (Test-Path $ownProject)
Assert-That 'the settings and the post are there' ((Test-Setting 'my part.ocam') -and (Test-Path "$folder\posts\mine.js"))
Assert-That 'the old post and settings are as they were' ("$(Get-Content $oldPost)" -eq '// mine' -and
    (Get-ItemProperty 'HKCU:\Software\OxCAM\OxCAM\store-test').kept -eq 'yes')

if ($script:failures) { throw "$($script:failures) check(s) failed." }
Write-Host 'Every check passed.'
