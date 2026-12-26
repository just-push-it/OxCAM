# SPDX-FileCopyrightText: OxCAM contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Installs, upgrades and uninstalls OxCAM silently, and checks what each step left on the system.
# For a GitHub-hosted Windows runner only: it writes to Program Files and the registry.
param(
    # An installer made from the same files with the version 0.0.1 and one file more,
    # share\oxcam\posts\no-longer-shipped.js.
    [Parameter(Mandatory)] [string] $Earlier,
    [Parameter(Mandatory)] [string] $Installer,
    [Parameter(Mandatory)] [string] $Version,
    # A project to open with the installed programs.
    [Parameter(Mandatory)] [string] $Project
)
$ErrorActionPreference = 'Stop'
if ($env:RUNNER_ENVIRONMENT -ne 'github-hosted') { throw 'This test is for GitHub-hosted runners only.' }

$script:failures = 0
function Assert-That([string] $What, [bool] $Ok) {
    if ($Ok) { Write-Host "  ok    $What" }
    else { Write-Host "::error::$What"; $script:failures++ }
}
function Invoke-Setup([string] $File, [string] $Log) {
    $process = Start-Process $File -PassThru -ArgumentList `
        '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=`"$env:RUNNER_TEMP\$Log`""
    if (-not $process.WaitForExit(600000)) { $process.Kill(); throw "$File did not end." }
    $process.ExitCode
}
# Setup and Uninstall end with an error for other reasons too: the log says that it was OxCAM.
function Test-Refused([string] $File, [string] $Log) {
    (Invoke-Setup $File $Log) -ne 0 -and
        (Select-String -Quiet -SimpleMatch 'detected that OxCAM is currently running' "$env:RUNNER_TEMP\$Log")
}
# The window whose title has $Title, once it is there.
function Wait-Window([string] $Title) {
    for ($i = 0; $i -lt 60; $i++) {
        Start-Sleep 1
        $found = Get-Process oxcam-gui -ErrorAction SilentlyContinue |
            Where-Object MainWindowTitle -like "*$Title*" | Select-Object -First 1
        if ($found) { return $found }
    }
}
function Get-Installed {
    @(Get-ItemProperty 'HKLM:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' |
        Where-Object { $_.PSObject.Properties['DisplayName'] -and $_.DisplayName -eq 'OxCAM' })
}
function Get-Default([string] $Key) {
    if (Test-Path "HKLM:\Software\Classes\$Key") { (Get-Item "HKLM:\Software\Classes\$Key").GetValue('') }
}

$app = Join-Path $env:ProgramFiles 'OxCAM'
$gui = Join-Path $app 'bin\oxcam-gui.exe'
$cli = Join-Path $app 'bin\oxcam-cli.exe'
$startMenu = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\OxCAM.lnk'
$dropped = Join-Path $app 'share\oxcam\posts\no-longer-shipped.js'

Write-Host "What the user has: a project, settings, a library, and a file of their own beside OxCAM"
$documents = Join-Path $env:USERPROFILE 'Documents\OxCAM test'
New-Item -ItemType Directory -Force $documents, "$env:APPDATA\OxCAM\OxCAM\posts" | Out-Null
$ownProject = Join-Path $documents 'my part.ocam'
$ownPost = "$env:APPDATA\OxCAM\OxCAM\posts\mine.js"
Copy-Item $Project $ownProject
Set-Content $ownPost '// mine'
New-Item -Force 'HKCU:\Software\OxCAM\OxCAM\installer-test' | Out-Null
Set-ItemProperty 'HKCU:\Software\OxCAM\OxCAM\installer-test' kept 'yes'
Set-ItemProperty 'HKCU:\Software\OxCAM\OxCAM' installer-test-library "$env:APPDATA\OxCAM\OxCAM\tool-libraries\mine.ocamtools"
$projectHash = (Get-FileHash $ownProject).Hash
function Assert-UserFiles {
    Assert-That 'the project is unchanged' ((Test-Path $ownProject) -and (Get-FileHash $ownProject).Hash -eq $projectHash)
    Assert-That 'the user''s post is there' (Test-Path $ownPost)
    Assert-That 'the settings are there' ((Get-ItemProperty 'HKCU:\Software\OxCAM\OxCAM\installer-test').kept -eq 'yes')
    Assert-That 'the user''s file beside OxCAM is there' (Test-Path "$app\my notes.txt")
}

Write-Host 'Install 0.0.1'
Assert-That 'setup ends with 0' ((Invoke-Setup $Earlier 'install.log') -eq 0)
Assert-That 'the programs are in Program Files' ((Test-Path $gui) -and (Test-Path $cli))
Assert-That 'Windows lists OxCAM 0.0.1' ((Get-Installed).Count -eq 1 -and (Get-Installed)[0].DisplayVersion -eq '0.0.1')
Assert-That 'the Start menu opens oxcam-gui' ((Test-Path $startMenu) -and
    (New-Object -ComObject WScript.Shell).CreateShortcut($startMenu).TargetPath -eq $gui)
foreach ($type in @{ '.ocam' = 'OxCAM.Project'; '.ocamtools' = 'OxCAM.ToolLibrary' }.GetEnumerator()) {
    Assert-That "$($type.Key) files belong to OxCAM" ((Get-Default $type.Key) -eq $type.Value)
    Assert-That "$($type.Key) files open in oxcam-gui" (
        (Get-Default "$($type.Value)\shell\open\command") -eq "`"$gui`" `"%1`"")
}
Assert-That 'the file only 0.0.1 has is there' (Test-Path $dropped)
Set-Content "$app\my notes.txt" 'mine'

Write-Host 'Upgrade while oxcam-cli runs'
$guiHash = (Get-FileHash $gui).Hash
$listHash = (Get-FileHash "$app\installed-files.txt").Hash
# Open like this, a file can't be written to or deleted: as when it is a program that runs.
$held = [IO.File]::Open($cli, 'Open', 'Read', 'Read')
Assert-That 'setup refuses' ((Invoke-Setup $Installer 'refused-cli.log') -ne 0)
$held.Dispose()
Assert-That 'its log names oxcam-cli' (Select-String -Quiet -SimpleMatch 'oxcam-cli is running' "$env:RUNNER_TEMP\refused-cli.log")
Assert-That 'OxCAM 0.0.1 is untouched' ((Get-Installed)[0].DisplayVersion -eq '0.0.1' -and (Get-FileHash $gui).Hash -eq $guiHash -and
    (Get-FileHash "$app\installed-files.txt").Hash -eq $listHash)

Write-Host "Upgrade to $Version while a file it no longer has can't be deleted"
$toRemove = "$app\files-to-remove.txt"
$held = [IO.File]::Open($dropped, 'Open', 'Read', 'Read')
Assert-That 'setup ends with 0' ((Invoke-Setup $Installer 'upgrade.log') -eq 0)
$held.Dispose()
Assert-That 'the file is noted for the next setup' ((Test-Path $dropped) -and
    "$(Get-Content $toRemove -ErrorAction SilentlyContinue)" -eq 'share\oxcam\posts\no-longer-shipped.js')
Assert-That 'the next setup ends with 0' ((Invoke-Setup $Installer 'again.log') -eq 0)
Assert-That 'nothing is left to delete' (-not (Test-Path $toRemove))
Assert-That "Windows lists OxCAM $Version, once" ((Get-Installed).Count -eq 1 -and (Get-Installed)[0].DisplayVersion -eq $Version)
Assert-That 'the file only 0.0.1 had is gone' (-not (Test-Path $dropped))
$listed = Get-Content "$app\installed-files.txt"
Assert-That "all $($listed.Count) files are there" (@($listed | Where-Object { -not (Test-Path (Join-Path $app $_)) }).Count -eq 0)
Assert-UserFiles
$said = & $cli --version
Assert-That "oxcam-cli runs and says $Version (it says $said)" ("$said" -like "*$Version*")
& $cli project info $ownProject | Out-Null
Assert-That 'oxcam-cli reads the project' ($LASTEXITCODE -eq 0)

Write-Host 'The first start can''t copy a file: OxCAM says so and goes on with the old ones'
$folder = Join-Path $env:USERPROFILE 'OxCAM'
$held = [IO.File]::Open($ownPost, 'Open', 'Read', 'None')
Start-Process $gui "`"$ownProject`""
$message = Wait-Window 'OxCAM'
Assert-That "a message comes first (title: $($message.MainWindowTitle))" ($message.MainWindowTitle -eq 'OxCAM')
$message.CloseMainWindow() | Out-Null
$window = Wait-Window 'my part'
Assert-That 'then OxCAM opens' ($null -ne $window)
$held.Dispose()
Assert-That 'there is no new folder' (-not (Test-Path $folder) -and -not (Get-ChildItem $env:USERPROFILE -Force -Filter 'OxCAM.copying*'))
& $cli project info $ownProject | Out-Null
Assert-That 'oxcam-cli still runs' ($LASTEXITCODE -eq 0)
if ($window) { Assert-That 'it closes' ($window.CloseMainWindow() -and $window.WaitForExit(30000)) }

Set-Content "$env:APPDATA\OxCAM\OxCAM\posts\after the failure.js" '// saved in the old folder'

Write-Host 'The next start copies the settings and libraries, with two windows opened at once'
# What it copies: also what the start before wrote.
$old = @(Get-ChildItem "$env:APPDATA\OxCAM\OxCAM" -Recurse -File | ForEach-Object { "$($_.FullName) $((Get-FileHash $_.FullName).Hash)" })
$atOnce = Join-Path $documents 'at once.ocam'
Copy-Item $Project $atOnce
Start-Process $gui "`"$ownProject`""
Start-Process $gui "`"$atOnce`""
$windows = @((Wait-Window 'my part'), (Wait-Window 'at once'))
Assert-That 'both windows open' (@($windows | Where-Object { $_ }).Count -eq 2)
Assert-That 'the folder is there, complete' (Test-Path "$folder\oxcam-user-folder.txt")
Assert-That 'with the user''s post' ("$(Get-Content "$folder\posts\mine.js" -ErrorAction SilentlyContinue)" -eq '// mine')
Assert-That 'and what was saved after the failure' (Test-Path "$folder\posts\after the failure.js")
Assert-That 'and the settings' (Select-String -Quiet -Pattern '^kept=yes$' "$folder\OxCAM.ini")
$library = Select-String -Pattern '^installer-test-library=' "$folder\OxCAM.ini"
Assert-That "a setting that named a library in the old folder names the copy ($($library.Line))" (
    $library.Line -like '*OxCAM\\tool-libraries\\mine.ocamtools' -and $library.Line -notlike '*Roaming*')
Assert-That 'nothing unfinished is left' (-not (Get-ChildItem $env:USERPROFILE -Force | Where-Object Name -match '^OxCAM\.copying|oxcam-user-folder'))
foreach ($each in $windows) { if ($each) { $each.CloseMainWindow() | Out-Null; $each.WaitForExit(30000) | Out-Null } }
Assert-That 'the settings are used: they have a project first opened now' (Select-String -Quiet -SimpleMatch 'at once.ocam' "$folder\OxCAM.ini")
Assert-That 'the old libraries are unchanged' ("$old" -eq "$(@(Get-ChildItem "$env:APPDATA\OxCAM\OxCAM" -Recurse -File | ForEach-Object { "$($_.FullName) $((Get-FileHash $_.FullName).Hash)" }))")

Write-Host 'The file that marks the folder is deleted: the folder is still used'
Remove-Item "$folder\oxcam-user-folder.txt"
Start-Process $gui "`"$ownProject`""
$window = Wait-Window 'my part'
Assert-That 'it opens without a message' ($null -ne $window)
if ($window) { Assert-That 'it closes' ($window.CloseMainWindow() -and $window.WaitForExit(30000)) }
Assert-That 'the file is there again' (Test-Path "$folder\oxcam-user-folder.txt")
Assert-That 'there is no second folder' (-not (Test-Path "$env:USERPROFILE\OxCAM files"))

Write-Host 'Double-click the project, and install while OxCAM is open'
Start-Process $ownProject
$window = Wait-Window 'my part'
Assert-That "oxcam-gui opened it (title: $($window.MainWindowTitle))" ($null -ne $window)
if ($window) {
    Assert-That 'it is the installed one' ($window.Path -eq $gui)
    Assert-That 'setup refuses while it runs' (Test-Refused $Installer 'refused.log')
    Assert-That 'the uninstaller refuses while it runs' (Test-Refused "$app\unins000.exe" 'refused-uninstall.log')
    $window.Refresh()
    Assert-That 'OxCAM is still open' (-not $window.HasExited)
    Assert-That 'OxCAM is still installed' ((Test-Path $gui) -and (Get-Installed).Count -eq 1)

    # A second window, without administrator rights as on a user's PC, and the first one closed.
    $secondProject = Join-Path $documents 'second part.ocam'
    Copy-Item $Project $secondProject
    runas /trustlevel:0x20000 "`"$gui`" `"$secondProject`""
    $second = Wait-Window 'second part'
    Assert-That "a second window opens (runas ended with $LASTEXITCODE)" ($null -ne $second)
    Stop-Process $window -Force
    $window.WaitForExit()
    if ($second) {
        Assert-That 'setup refuses while only the second runs' (Test-Refused $Installer 'refused-second.log')
        Stop-Process $second -Force
        $second.WaitForExit()
    }
}

Write-Host 'Uninstall'
Assert-That 'the uninstaller ends with 0' ((Invoke-Setup "$app\unins000.exe" 'uninstall.log') -eq 0)
Start-Sleep 5 # the uninstaller deletes itself last
$left = @(Get-ChildItem $app -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object Name)
Assert-That "only the user's file is left in Program Files (left: $left)" ("$left" -eq 'my notes.txt')
Assert-That 'Windows no longer lists OxCAM' ((Get-Installed).Count -eq 0)
Assert-That 'the Start menu entry is gone' (-not (Test-Path $startMenu))
foreach ($key in '.ocam', '.ocamtools', 'OxCAM.Project', 'OxCAM.ToolLibrary') {
    Assert-That "$key is no longer registered" (-not (Test-Path "HKLM:\Software\Classes\$key"))
}
Assert-That 'the copied settings and post are there' ((Test-Path "$folder\OxCAM.ini") -and (Test-Path "$folder\posts\mine.js"))
Assert-UserFiles

if ($script:failures) { throw "$($script:failures) check(s) failed." }
Write-Host 'Every check passed.'
