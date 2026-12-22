# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Compiles packaging/windows/oxcam.iss into an installer from a staged release. Runs on a GitHub
# runner: it installs Inno Setup's compiler there, a pinned version checked by its hash.
param(
    # The staged folder, with bin\ and share\ in it.
    [Parameter(Mandatory)] [string] $Stage,
    [Parameter(Mandatory)] [string] $Version,
    # The installer to write, for example build\OxCAM-0.6.0-Windows-AMD64-setup.exe.
    [Parameter(Mandatory)] [string] $Output,
    # Hardly compressed, for tests.
    [switch] $Fast
)
$ErrorActionPreference = 'Stop'
if (-not $env:GITHUB_ACTIONS) { throw 'This script installs a compiler and is for GitHub runners only.' }

$innoUrl = 'https://github.com/jrsoftware/issrc/releases/download/is-7_1_1/innosetup-7.1.1-x64.exe'
$innoSha256 = '8a5a6711c3766a6e5fb74f280ba0e3551e719ce94538d901fdbd1f8f9920b3f0'
$inno = Join-Path $env:RUNNER_TEMP 'innosetup'
$iscc = Join-Path $inno 'ISCC.exe'
if (-not (Test-Path $iscc)) {
    $setup = Join-Path $env:RUNNER_TEMP 'innosetup.exe'
    Invoke-WebRequest -Uri $innoUrl -OutFile $setup -MaximumRetryCount 3 -RetryIntervalSec 10
    $actual = (Get-FileHash $setup -Algorithm SHA256).Hash
    if ($actual -ne $innoSha256) { throw "Inno Setup's download has the hash $actual, not $innoSha256." }
    $process = Start-Process $setup -Wait -PassThru -ArgumentList `
        '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/CURRENTUSER', "/DIR=`"$inno`""
    if ($process.ExitCode -ne 0) { throw "Inno Setup's installer ended with $($process.ExitCode)." }
}

$Stage = (Resolve-Path $Stage).Path
if (-not (Test-Path (Join-Path $Stage 'bin\oxcam-gui.exe'))) { throw "$Stage has no bin\oxcam-gui.exe." }
$fileList = Join-Path $env:RUNNER_TEMP 'installed-files.txt'
Get-ChildItem $Stage -Recurse -File |
    ForEach-Object { [IO.Path]::GetRelativePath($Stage, $_.FullName) } |
    Sort-Object | Set-Content $fileList -Encoding utf8BOM

$outputDir = Split-Path ([IO.Path]::GetFullPath($Output, $PWD.Path))
$outputName = [IO.Path]::GetFileNameWithoutExtension($Output)
$script = Join-Path $PSScriptRoot '..\..\packaging\windows\oxcam.iss'
$compression = if ($Fast) { 'lzma2/fast' } else { 'lzma2/max' }
& $iscc /Qp "/DCompression=$compression" "/DAppVersion=$Version" "/DStage=$Stage" "/DFileList=$fileList" `
    "/DOutputDir=$outputDir" "/DOutputName=$outputName" $script
if ($LASTEXITCODE -ne 0) { throw "ISCC ended with $LASTEXITCODE." }
Get-Item $Output | Select-Object Name, Length
