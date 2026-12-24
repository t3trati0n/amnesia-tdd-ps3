# Unattended test run on a real PS3 (HEN + webMAN MOD FTP/HTTP).
#   powershell -ExecutionPolicy Bypass -File ps3-test.ps1 -Ip <address> [-Seconds 150] [-Direct 1]
# Copies EBOOT.BIN onto the console, starts the game with an autotest.cfg that
# makes it quit by itself after -Seconds (or after a 90 s hang), then pulls
# hpl.log back to .\ps3logs. -Direct 1 skips the menus into a new game.
# The game is started by pressing Cross on webMAN's virtual pad, so leave the
# XMB cursor on the game's icon; the game quits back to that icon.
param(
    [Parameter(Mandatory=$true)][string]$Ip,
    [string]$Eboot = "EBOOT.BIN",
    [int]$Seconds = 150,
    [int]$Direct = 0,
    [string]$Map = "",
    [string]$Start = "",
    [switch]$Shots
)
$ErrorActionPreference = "Stop"
$ftp = "ftp://$Ip"
$logRemote = "/dev_hdd0/data/Amnesia/Main/hpl.log"
$cfgRemote = "/dev_hdd0/data/Amnesia/autotest.cfg"
$outDir = Join-Path (Get-Location) "ps3logs"
New-Item -ItemType Directory -Force $outDir | Out-Null

function Web([string]$path) {
    & curl.exe -s --connect-timeout 5 -m 20 "http://$Ip$path" -o NUL -w "%{http_code}"
}

if ((Web "/cpursx.ps3") -ne "200") { throw "webMAN is not answering at $Ip (is the PS3 on, at the XMB, with HEN enabled?)" }
if (-not (Test-Path $Eboot)) { throw "missing $Eboot" }

Write-Host "Uploading EBOOT.BIN..."
& curl.exe -s --connect-timeout 5 -T $Eboot "$ftp/dev_hdd0/game/AMNE00001/USRDIR/EBOOT.BIN"
if ($LASTEXITCODE -ne 0) { throw "EBOOT upload failed ($LASTEXITCODE)" }

$cfg = Join-Path $env:TEMP "autotest.cfg"
$token = Get-Date -Format "HHmmss"
$line = "$Seconds $Direct $token"
if ($Map -ne "") { $line = "$line $Map $Start" }
Set-Content -Path $cfg -Value $line -Encoding ascii
# -Shots: frame dumps (only in builds made with PS3_FRAME_DUMPS or PS3_SHADER_DEBUG)
# go to /dev_hdd0/data/Amnesia/shots when that folder exists.
if ($Shots) { & curl.exe -s --connect-timeout 5 "$ftp/" -Q "MKD /dev_hdd0/data/Amnesia/shots" -o NUL 2>$null }
& curl.exe -s --connect-timeout 5 -T $cfg "$ftp$cfgRemote"
& curl.exe -s --connect-timeout 5 "$ftp/" -Q "DELE $logRemote" -o NUL 2>$null

Write-Host "Starting the game (quits itself after $Seconds s, direct=$Direct)..."
# webMAN can only mount an HDD game, not start it, so press Cross on the
# virtual pad (leave the XMB cursor on the game icon).
Web "/pad.ps3?cross" | Out-Null

$deadline = (Get-Date).AddSeconds($Seconds + 240)
$local = Join-Path $outDir "hpl-latest.log"
$done = $false
$fresh = $false
Start-Sleep 20
while ((Get-Date) -lt $deadline) {
    Start-Sleep 10
    & curl.exe -s --connect-timeout 5 -m 30 "$ftp$logRemote" -o $local 2>$null
    # Only trust a log from this run (the delete above may not work).
    if ((Test-Path $local) -and (Select-String -Path $local -SimpleMatch "[ps3 autotest] run $token" -Quiet)) {
        $fresh = $true
        if (Select-String -Path $local -SimpleMatch "[ps3 quit]" -Quiet) { $done = $true; break }
    }
}
if (-not $done) {
    # webMAN's exit-game command froze the console once, so don't use it.
    Write-Host "No quit line before the deadline. The game may still be running or frozen."
}
# Leave normal play unaffected: "0 0" turns the autotest off.
Set-Content -Path $cfg -Value "0 0" -Encoding ascii
& curl.exe -s --connect-timeout 5 -T $cfg "$ftp$cfgRemote"

if (-not $fresh) { Write-Host "No log from this run: the game did not start (is the XMB cursor on its icon?)"; exit 1 }
if (-not (Test-Path $local)) { Write-Host "No hpl.log on the PS3: the game did not start (is the XMB cursor on its icon?)"; exit 1 }
$stamp = Get-Date -Format "yyyyMMdd-HHmmss"
if ($Shots) {
    $shotDir = Join-Path $outDir "shots-$stamp"
    New-Item -ItemType Directory -Force $shotDir | Out-Null
    $names = & curl.exe -s --connect-timeout 5 -l "$ftp/dev_hdd0/data/Amnesia/shots/"
    foreach ($n in $names) {
        $n = $n.Trim()
        if ($n -like "*.tga") { & curl.exe -s --connect-timeout 5 "$ftp/dev_hdd0/data/Amnesia/shots/$n" -o (Join-Path $shotDir $n) }
    }
    # Remove the folder's files so later normal play writes no dumps.
    foreach ($n in $names) { $n = $n.Trim(); if ($n -like "*.tga") { & curl.exe -s "$ftp/" -Q "DELE /dev_hdd0/data/Amnesia/shots/$n" -o NUL 2>$null } }
    & curl.exe -s "$ftp/" -Q "RMD /dev_hdd0/data/Amnesia/shots" -o NUL 2>$null
    Write-Host "Shots: $shotDir"
}
Copy-Item $local (Join-Path $outDir "hpl-$stamp.log")
Write-Host "Log: $outDir\hpl-$stamp.log"
Select-String -Path $local -Pattern "\[ps3 (hang|quit|physics|autotest)\]|Loading map|Loading complete|prof\] [0-9]" | ForEach-Object { $_.Line } | Select-Object -First 60
