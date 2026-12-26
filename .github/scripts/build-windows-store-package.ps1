# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Packs a staged release as the unsigned MSIX package for the Microsoft Store
# (docs/design-log/0148-microsoft-store-package.md). Needs the Windows SDK, which GitHub's
# runners have. It installs nothing.
param(
    # The staged folder, with bin\ and share\ in it.
    [Parameter(Mandatory)] [string] $Stage,
    # OxCAM's version, for example 0.6.0.
    [Parameter(Mandatory)] [string] $Version,
    # The package to write, for example build\store.msix.
    [Parameter(Mandatory)] [string] $Output
)
$ErrorActionPreference = 'Stop'

# The Store takes no version that starts with 0 and keeps the fourth number for itself: OxCAM 0.6.0
# is package 1.6.0.0, and OxCAM 1.0.0 will be 2.0.0.0.
$parts = [version] $Version
$packageVersion = "$($parts.Major + 1).$($parts.Minor).$([Math]::Max($parts.Build, 0)).0"

$Stage = (Resolve-Path $Stage).Path
if (-not (Test-Path "$Stage\bin\oxcam-gui.exe")) { throw "$Stage has no bin\oxcam-gui.exe." }
$Output = [IO.Path]::GetFullPath($Output, $PWD.Path)
$repository = (Resolve-Path "$PSScriptRoot\..\..").Path
$sdk = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\10.*\x64\makeappx.exe" |
    Sort-Object { [version] $_.Directory.Parent.Name } | Select-Object -Last 1
if (-not $sdk) { throw 'The Windows SDK (makeappx.exe) was not found.' }
function Invoke-Sdk([string] $Tool) {
    $said = & (Join-Path $sdk.DirectoryName $Tool) @args
    if ($LASTEXITCODE -ne 0) { throw "$Tool ended with $LASTEXITCODE.`n$($said -join "`n")" }
}

$work = Join-Path ([IO.Path]::GetTempPath()) "oxcam-store-$([guid]::NewGuid().ToString('N'))"
$layout = Join-Path $work 'layout'
New-Item -ItemType Directory $layout | Out-Null
try {
    Copy-Item "$Stage\*" $layout -Recurse
    $assets = (New-Item -ItemType Directory "$layout\Assets").FullName

    # The logos, from the badge. Windows picks a file by the scale or size in its name.
    Add-Type -AssemblyName System.Drawing
    $badge = [Drawing.Image]::FromFile("$repository\docs\branding\oxcam-badge-512.png")
    foreach ($logo in @{ StoreLogo = 50; Square44x44Logo = 44; Square150x150Logo = 150 }.GetEnumerator()) {
        foreach ($scale in 100, 200) {
            $size = $logo.Value * $scale / 100
            $bitmap = [Drawing.Bitmap]::new([int] $size, [int] $size)
            $graphics = [Drawing.Graphics]::FromImage($bitmap)
            $graphics.InterpolationMode = 'HighQualityBicubic'
            $graphics.PixelOffsetMode = 'HighQuality'
            $graphics.DrawImage($badge, 0, 0, $size, $size)
            $graphics.Dispose()
            $bitmap.Save("$assets\$($logo.Key).scale-$scale.png", [Drawing.Imaging.ImageFormat]::Png)
            $bitmap.Dispose()
        }
    }
    $badge.Dispose()
    # The taskbar's and Explorer's sizes are the window's own icons, without a plate behind them.
    foreach ($size in 16, 24, 32, 48, 256) {
        foreach ($form in '', '_altform-unplated', '_altform-lightunplated') {
            Copy-Item "$repository\apps\opencam-gui\icons\oxcam-$size.png" `
                "$assets\Square44x44Logo.targetsize-$size$form.png"
        }
    }

    $manifest = Get-Content "$repository\packaging\windows\store\AppxManifest.xml" -Raw
    Set-Content "$layout\AppxManifest.xml" $manifest.Replace('@VERSION@', $packageVersion) -Encoding utf8NoBOM

    # resources.pri tells Windows which logo files there are.
    Invoke-Sdk makepri.exe createconfig /cf "$work\priconfig.xml" /dq en-US /pv 10.0.0 /o
    [xml] $config = Get-Content "$work\priconfig.xml"
    # One package, not one for each scale.
    $config.resources.SelectNodes('packaging') | ForEach-Object { $config.resources.RemoveChild($_) | Out-Null }
    $config.Save("$work\priconfig.xml")
    New-Item -ItemType Directory "$work\pri" | Out-Null
    Copy-Item "$layout\Assets", "$layout\AppxManifest.xml" "$work\pri" -Recurse
    Invoke-Sdk makepri.exe new /pr "$work\pri" /cf "$work\priconfig.xml" /mn "$layout\AppxManifest.xml" `
        /of "$layout\resources.pri" /o

    New-Item -ItemType Directory -Force (Split-Path $Output) | Out-Null
    Invoke-Sdk makeappx.exe pack /d $layout /p $Output /h SHA256 /o
}
finally {
    Remove-Item $work -Recurse -Force
}
Write-Host "Package version $packageVersion"
Get-Item $Output | Select-Object Name, Length
