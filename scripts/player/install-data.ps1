# Kadesh XR: copy the Homeworld game data from your own Steam copy to the headset over USB.
#
# Usage (PowerShell):
#   powershell -ExecutionPolicy Bypass -File install-data.ps1 [-DataFolder "D:\...\Homeworld1Classic\Data"] [-Adb "C:\...\adb.exe"] [-Device SERIAL]
#
# -Device (or the ANDROID_SERIAL environment variable) picks the headset when several Android
# devices are connected.
#
# Without -DataFolder it looks in every Steam library (from the registry and
# steamapps\libraryfolders.vdf) for steamapps\common\Homeworld\Homeworld1Classic\Data
# (Homeworld Remastered Collection). Needs adb (Android platform-tools) and a headset in
# developer mode, connected by USB, with Kadesh XR installed.
param(
    [string]$DataFolder = "",
    [string]$Adb = "",
    [string]$Device = ""
)
$ErrorActionPreference = "Stop"

$AppId = "me.bowie.kadeshxr"
$Dest = "/sdcard/Android/data/$AppId/files"
$Files = @("Homeworld.big", "HW_Comp.vce", "HW_Music.wxd")

function Fail($msg) { Write-Host "Error: $msg" -ForegroundColor Red; exit 1 }

# --- adb ---
if (-not $Adb) {
    $cmd = Get-Command adb.exe -ErrorAction SilentlyContinue
    if ($cmd) { $Adb = $cmd.Source }
}
if (-not $Adb) {
    foreach ($c in @("$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe",
                     "$PSScriptRoot\platform-tools\adb.exe",
                     "$PSScriptRoot\adb.exe")) {
        if (Test-Path $c) { $Adb = $c; break }
    }
}
if (-not $Adb -or -not (Test-Path $Adb)) {
    Fail "adb.exe not found. Download Android platform-tools (https://developer.android.com/tools/releases/platform-tools), unzip it next to this script (platform-tools\adb.exe) or pass -Adb C:\path\to\adb.exe."
}

# --- which device ---
if (-not $Device) { $Device = "$env:ANDROID_SERIAL" }
$attached = @()
foreach ($line in @(& $Adb devices)) {
    if ("$line" -notmatch "^([^\t]+)\t(.+)$") { continue }     # header, adb's own messages
    $serial = $Matches[1]
    $state = $Matches[2].Trim()
    $model = "($state)"
    if ($state -eq "device") { $model = ((& $Adb -s $serial shell getprop ro.product.model) -join "").Trim() }
    $attached += New-Object PSObject -Property @{ Serial = $serial; State = $state; Model = $model }
}
$list = ($attached | ForEach-Object { "`n  $($_.Serial)  $($_.Model)" }) -join ""
if ($attached.Count -eq 0) {
    Fail "no headset found. Connect the headset by USB, put it on and allow USB debugging, then run this again."
}
if (-not $Device) {
    if ($attached.Count -gt 1) {
        Fail "several Android devices are connected. Unplug the others, or run again with -Device SERIAL:$list"
    }
    $Device = $attached[0].Serial
}
$chosen = @($attached | Where-Object { $_.Serial -eq $Device })
if ($chosen.Count -eq 0) { Fail "device $Device is not connected. Connected:$list" }
if ($chosen[0].State -ne "device") {
    Fail "the headset $Device is not ready ($($chosen[0].State)). Put it on and allow USB debugging, then run this again."
}

# --- find the data folder ---
function Find-DataFile($folder, $name) {
    # Windows file names are case-insensitive: homeworld.big matches Homeworld.big.
    $p = Join-Path $folder $name
    if (Test-Path -LiteralPath $p -PathType Leaf) { return (Get-Item -LiteralPath $p).FullName }
    return $null
}
function Test-DataFolder($folder) {
    foreach ($n in $Files) { if (-not (Find-DataFile $folder $n)) { return $false } }
    return $true
}

if (-not $DataFolder) {
    $libraries = New-Object System.Collections.Generic.List[string]
    foreach ($key in @("HKCU:\Software\Valve\Steam", "HKLM:\SOFTWARE\WOW6432Node\Valve\Steam", "HKLM:\SOFTWARE\Valve\Steam")) {
        try {
            $item = Get-ItemProperty -Path $key -ErrorAction Stop
            foreach ($prop in @("SteamPath", "InstallPath")) {
                if ($item.$prop) { $libraries.Add(($item.$prop -replace "/", "\")) }
            }
        } catch {}
    }
    $libraries.Add("${env:ProgramFiles(x86)}\Steam")
    $libraries.Add("$env:ProgramFiles\Steam")
    # Extra Steam libraries listed in libraryfolders.vdf: "path"  "D:\\SteamLibrary"
    foreach ($base in @($libraries)) {
        $vdf = Join-Path $base "steamapps\libraryfolders.vdf"
        if (Test-Path $vdf) {
            foreach ($m in (Select-String -Path $vdf -Pattern '"path"\s+"([^"]+)"' -AllMatches).Matches) {
                $libraries.Add(($m.Groups[1].Value -replace "\\\\", "\"))
            }
        }
    }
    foreach ($lib in ($libraries | Select-Object -Unique)) {
        $cand = Join-Path $lib "steamapps\common\Homeworld\Homeworld1Classic\Data"
        if ((Test-Path $cand) -and (Test-DataFolder $cand)) { $DataFolder = $cand; break }
    }
    if (-not $DataFolder) {
        Fail "Homeworld Remastered Collection data not found in your Steam libraries. Run again with -DataFolder set to the folder that contains homeworld.big, HW_Comp.vce and HW_Music.wxd (Steam > Homeworld Remastered Collection > Manage > Browse local files, then Homeworld1Classic\Data)."
    }
}
if (-not (Test-DataFolder $DataFolder)) {
    Fail "$DataFolder must contain homeworld.big (or Homeworld.big), HW_Comp.vce and HW_Music.wxd."
}
Write-Host "Game data: $DataFolder"

# --- push ---
& $Adb -s $Device shell mkdir -p $Dest | Out-Null
foreach ($name in $Files) {
    $src = Find-DataFile $DataFolder $name
    $size = (Get-Item -LiteralPath $src).Length
    $remote = ((& $Adb -s $Device shell stat -c %s "$Dest/$name" 2>$null) -join "").Trim()
    if ("$size" -eq $remote) { Write-Host "${name}: already on the headset"; continue }
    Write-Host ("Copying {0} -> {1}/{2} ({3} MB)" -f (Split-Path $src -Leaf), $Dest, $name, [math]::Round($size / 1MB))
    # The destination name fixes the case: Android is case-sensitive and needs Homeworld.big.
    & $Adb -s $Device push $src "$Dest/$name"
    if ($LASTEXITCODE -ne 0) { Fail "adb push failed for $name." }
    $remote = ((& $Adb -s $Device shell stat -c %s "$Dest/$name" 2>$null) -join "").Trim()
    if ("$size" -ne $remote) { Fail "${name}: size on the headset ($remote) differs from the source ($size)." }
}
Write-Host "Done. Start Kadesh XR from the headset's app library (on Quest: Unknown Sources)." -ForegroundColor Green
