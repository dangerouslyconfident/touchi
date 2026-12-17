# Tests an installer build end to end: installs touchi silently and checks what
# Setup set up, upgrades it while it's running, then uninstalls it and checks
# that everything is gone. The release workflow runs it before publishing.
#
#   pwsh installer/test-installer.ps1 build/dist/touchi-setup-0.2.0.exe
#
# It refuses to run if touchi is already installed, and it leaves the settings
# in %APPDATA%\touchi alone. It does close a running touchi.
param([Parameter(Mandatory)][string]$Setup)
$ErrorActionPreference = 'Stop'

$Setup = (Resolve-Path $Setup).Path
if ((Split-Path $Setup -Leaf) -notmatch '^touchi-setup-(\d+\.\d+\.\d+)\.exe$') { throw "Not a touchi-setup-<version>.exe: $Setup" }
$version = $Matches[1]
$appDir = "$env:LOCALAPPDATA\Programs\touchi"
$app = "$appDir\touchi.exe"
$uninstallKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\{5BBBA2F8-AC52-4043-975A-2CA98BCEB466}_is1'
$runKey = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$shortcut = "$env:APPDATA\Microsoft\Windows\Start Menu\Programs\touchi.lnk"
$logs = Join-Path ([IO.Path]::GetTempPath()) "touchi-installer-test"
New-Item -ItemType Directory -Force $logs | Out-Null

function Check([bool]$ok, [string]$what) {
  if (-not $ok) { throw "FAILED: $what" }
  Write-Host "ok    $what"
}

function Wait-Until([scriptblock]$condition, [int]$seconds = 30) {
  $deadline = (Get-Date).AddSeconds($seconds)
  while (-not (& $condition)) {
    if ((Get-Date) -gt $deadline) { return $false }
    Start-Sleep -Milliseconds 250
  }
  $true
}

# Waits for Setup itself, not for the touchi it may start (Start-Process -Wait would).
function Invoke-Setup([string]$log, [string[]]$extra = @()) {
  $arguments = @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=$logs\$log") + $extra
  $p = Start-Process $Setup -ArgumentList $arguments -PassThru
  $p.WaitForExit()
  Check ($p.ExitCode -eq 0) "Setup exited cleanly ($log, code $($p.ExitCode))"
}

function Get-Touchi { @(Get-Process touchi -ErrorAction SilentlyContinue) }
function Get-RunValue { (Get-ItemProperty $runKey -ErrorAction SilentlyContinue).touchi }

Check (-not (Test-Path $uninstallKey)) "touchi isn't installed yet (uninstall it first to run this test)"
$settings = "$env:APPDATA\touchi\settings.ini"
$settingsBefore = if (Test-Path $settings) { (Get-FileHash $settings).Hash } else { $null }

Write-Host "-- fresh install of $version"
Invoke-Setup 'install.log' @('/TASKS=startup')
Check (Test-Path $app) "touchi.exe is in $appDir"
Check ((Get-Item $app).VersionInfo.FileVersion -eq $version) "touchi.exe is version $version"
Check ((Get-RunValue) -eq "`"$app`" --background") "starts at sign-in (Run key)"
Check (Test-Path $shortcut) "Start menu shortcut"
$entry = Get-ItemProperty $uninstallKey
Check ($entry.DisplayName -eq 'touchi' -and $entry.DisplayVersion -eq $version) "listed in Settings > Apps as touchi $version"

Write-Host "-- upgrade while touchi is running"
Start-Process $app -ArgumentList '--background'
Check (Wait-Until { (Get-Touchi).Count -eq 1 }) "touchi is running"
$before = (Get-Touchi)[0].Id
Invoke-Setup 'upgrade.log'
Check (Wait-Until { $t = Get-Touchi; $t.Count -eq 1 -and $t[0].Id -ne $before }) "Setup closed touchi and started it again"
Check ((Get-RunValue) -eq "`"$app`" --background") "sign-in entry kept"

Write-Host "-- uninstall"
$uninstaller = (Get-ItemProperty $uninstallKey).UninstallString.Trim('"')
Start-Process $uninstaller -ArgumentList '/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', "/LOG=$logs\uninstall.log"
# The uninstaller hands over to a temporary copy of itself, so wait for the result.
Check (Wait-Until { -not (Test-Path $uninstallKey) -and -not (Test-Path $appDir) } 60) "files and Settings > Apps entry removed"
Check ((Get-Touchi).Count -eq 0) "touchi closed"
Check ($null -eq (Get-RunValue)) "sign-in entry removed"
Check (-not (Test-Path $shortcut)) "Start menu shortcut removed"
if ($settingsBefore) {
  Check ((Get-FileHash $settings).Hash -eq $settingsBefore) "existing settings left as they were"
} else {
  Check (Test-Path $settings) "settings kept (a silent uninstall doesn't delete them)"
}
Write-Host "Installer test passed. Logs: $logs"
