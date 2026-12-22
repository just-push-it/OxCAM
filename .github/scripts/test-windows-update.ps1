# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Updating from the app with real installers (docs/design-log/0131-installer-and-updates.md):
# installs OxCAM 0.0.1 and lets the app update it to 99.0.0. The installer is signed with a
# certificate made here, which only this machine trusts, and the hashes with a key oxcam-gui-test
# makes. For a GitHub-hosted runner only: it adds that certificate to the machine's trusted roots.
param(
    # The staged folder, with bin\ and share\ in it.
    [Parameter(Mandatory)] [string] $Stage,
    # oxcam-gui-test.exe of the same build.
    [Parameter(Mandatory)] [string] $TestProgram,
    # A project to have open.
    [Parameter(Mandatory)] [string] $Project
)
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted') { throw 'This test is for GitHub-hosted runners only.' }

$script:failures = 0
function Assert-That([string] $What, [bool] $Ok) {
    if ($Ok) { Write-Host "  ok    $What" }
    else { Write-Host "::error::$What"; $script:failures++ }
}
function Get-InstalledVersion {
    (Get-ItemProperty 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' |
        Where-Object { $_.PSObject.Properties['DisplayName'] -and $_.DisplayName -eq 'OxCAM' }).DisplayVersion
}

$work = Join-Path $env:RUNNER_TEMP 'update-test'
$releaseDir = Join-Path $work 'release'
New-Item -ItemType Directory -Force $releaseDir | Out-Null
$old = Join-Path $work 'old-setup.exe'
$new = Join-Path $releaseDir 'OxCAM-99.0.0-Windows-AMD64-setup.exe'
& "$PSScriptRoot\build-windows-installer.ps1" -Stage $Stage -Version 0.0.1 -Output $old -Fast
& "$PSScriptRoot\build-windows-installer.ps1" -Stage $Stage -Version 99.0.0 -Output $new -Fast

# The name and usage are AppUpdateCheck.cpp's.
$certificate = New-SelfSignedCertificate -Subject 'CN=OxCAM Test Publisher' -Type Custom `
    -KeyUsage DigitalSignature -CertStoreLocation Cert:\CurrentUser\My `
    -TextExtension '2.5.29.37={text}1.3.6.1.5.5.7.3.3,1.3.6.1.4.1.311.97.990309390.766961637'
$cer = Join-Path $work 'publisher.cer'
Export-Certificate -Cert $certificate -FilePath $cer | Out-Null

$setup = Start-Process $old -Wait -PassThru -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART'
Assert-That 'OxCAM 0.0.1 is installed' ($setup.ExitCode -eq 0 -and (Get-InstalledVersion) -eq '0.0.1')
$bin = Join-Path $env:ProgramFiles 'OxCAM\bin'
Copy-Item $TestProgram $bin
$open = Join-Path $work 'part.ocam'
Copy-Item $Project $open

function Invoke-Update([string] $Name) {
    $log = Join-Path $work "$Name.txt"
    $process = Start-Process "$bin\oxcam-gui-test.exe" -PassThru -RedirectStandardOutput $log -ArgumentList `
        '--settings-dir', "`"$work\settings`"", '--smoke-test', "`"$open`"", '--app-update-real', "`"$releaseDir`""
    if (-not $process.WaitForExit(120000)) { $process.Kill(); Write-Host 'The app did not end.' }
    $said = Get-Content $log -Raw
    Write-Host "  $Name`: exit code $($process.ExitCode); $said"
    [pscustomobject]@{ ExitCode = $process.ExitCode; Said = "$said" }
}

$result = Invoke-Update 'unsigned'
Assert-That 'an unsigned installer is refused' ($result.ExitCode -eq 1 -and $result.Said -like '*is not signed*')

$signed = Set-AuthenticodeSignature -FilePath $new -Certificate $certificate -HashAlgorithm SHA256
if (-not $signed.SignerCertificate) { throw "Signing failed: $($signed.StatusMessage)" }
$result = Invoke-Update 'untrusted'
Assert-That 'a certificate nobody vouches for is refused' ($result.ExitCode -eq 1 -and $result.Said -like '*does not trust*')
Assert-That 'OxCAM 0.0.1 is still installed' ((Get-InstalledVersion) -eq '0.0.1')

Import-Certificate $cer -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
$result = Invoke-Update 'signed'
Assert-That 'the app hands over to the signed installer' ($result.ExitCode -eq 0)
$started = $null
for ($i = 0; $i -lt 60 -and -not $started; $i++) {
    Start-Sleep 1
    $started = Get-Process oxcam-gui -ErrorAction SilentlyContinue | Where-Object MainWindowTitle | Select-Object -First 1
}
Assert-That 'OxCAM 99.0.0 is installed' ((Get-InstalledVersion) -eq '99.0.0')
Assert-That "the new OxCAM was started (title: $($started.MainWindowTitle))" ($null -ne $started -and $started.Path -eq "$bin\oxcam-gui.exe")
if ($started) { Stop-Process $started -Force }

if ($script:failures) { throw "$($script:failures) check(s) failed." }
Write-Host 'Every check passed.'
