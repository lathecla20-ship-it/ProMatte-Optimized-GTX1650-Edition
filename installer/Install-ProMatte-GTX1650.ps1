<#
.SYNOPSIS
  Safe installer for PROMATTE OPTIMIZED - GTX 1650 EDITION (Windows x64).
  - Verifies OBS Studio is closed before modifying plugin files.
  - Auto-detects installed OBS Studio version (30-32 vs 33+) and selects the
    matching ABI binary (avoids LoadLibrary error 127).
  - Finds all existing ProMatte installations, creates a timestamped backup
    with version/hash manifest, and prevents duplicate plugin loading.
  - Never deletes user models or OBS scene configurations.
#>
[CmdletBinding()]
param(
    [string]$ObsDir = "",
    [string]$PackageRoot = $PSScriptRoot,
    [switch]$ForceCloseObs
)

$ErrorActionPreference = "Stop"

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  PROMATTE OPTIMIZED - GTX 1650 EDITION (Windows x64)" -ForegroundColor Cyan
Write-Host "  Safe Installer with Auto-OBS Detection & Automatic Backup" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan
Write-Host ""

# 1. Ensure OBS Studio is closed
$obsProcs = Get-Process -Name "obs64","obs32" -ErrorAction SilentlyContinue
if ($obsProcs) {
    if ($ForceCloseObs) {
        Write-Host "[1/6] Closing running OBS Studio processes..." -ForegroundColor Yellow
        $obsProcs | ForEach-Object { $_.CloseMainWindow() | Out-Null }
        Start-Sleep -Seconds 3
        $obsProcs = Get-Process -Name "obs64","obs32" -ErrorAction SilentlyContinue
        if ($obsProcs) { $obsProcs | Stop-Process -Force }
    } else {
        Write-Host "[!] OBS Studio is currently running." -ForegroundColor Yellow
        $ans = Read-Host "Close OBS Studio automatically now? (Y/N)"
        if ($ans -match '^[YySs]') {
            $obsProcs | ForEach-Object { $_.CloseMainWindow() | Out-Null }
            Start-Sleep -Seconds 3
            $obsProcs = Get-Process -Name "obs64","obs32" -ErrorAction SilentlyContinue
            if ($obsProcs) { $obsProcs | Stop-Process -Force }
        } else {
            Write-Host "Please close OBS Studio manually and re-run this installer." -ForegroundColor Red
            exit 1
        }
    }
}
Write-Host "[1/6] OBS Studio is closed." -ForegroundColor Green

# 2. Detect OBS Studio installation & version
if (-not $ObsDir) {
    $candidates = @(
        "C:\Program Files\obs-studio",
        "C:\Program Files (x86)\obs-studio"
    )
    try {
        $regPath = (Get-ItemProperty "HKLM:\SOFTWARE\OBS Studio" -ErrorAction SilentlyContinue).'(default)'
        if ($regPath) { $candidates = @($regPath) + $candidates }
    } catch {}
    foreach ($c in $candidates) {
        if (Test-Path (Join-Path $c "bin\64bit\obs64.exe")) {
            $ObsDir = $c
            break
        }
    }
}

$obsMajor = 33
$obsVersionStr = "unknown"
if ($ObsDir -and (Test-Path (Join-Path $ObsDir "bin\64bit\obs64.exe"))) {
    $vi = (Get-Item (Join-Path $ObsDir "bin\64bit\obs64.exe")).VersionInfo
    $obsVersionStr = "$($vi.FileMajorPart).$($vi.FileMinorPart).$($vi.FileBuildPart)"
    $obsMajor = $vi.FileMajorPart
    Write-Host "[2/6] Detected OBS Studio $obsVersionStr at: $ObsDir" -ForegroundColor Green
} else {
    Write-Host "[2/6] Could not auto-detect obs64.exe; defaulting to OBS 33+ package." -ForegroundColor Yellow
}

# Select matching ABI payload directory
$abiFolder = if ($obsMajor -ge 33) { "obs33" } else { "obs30-32" }
$payloadDir = Join-Path $PackageRoot $abiFolder
if (-not (Test-Path (Join-Path $payloadDir "bin\64bit\promatte.dll"))) {
    # Fallback: check if package root directly contains bin/64bit/promatte.dll
    if (Test-Path (Join-Path $PackageRoot "bin\64bit\promatte.dll")) {
        $payloadDir = $PackageRoot
    } elseif (Test-Path (Join-Path $PackageRoot "obs-plugins\64bit\promatte.dll")) {
        $payloadDir = $PackageRoot
    } else {
        throw "Could not locate compiled promatte.dll for ABI '$abiFolder' under '$PackageRoot'."
    }
}
Write-Host "      Selected ABI build: $abiFolder ($payloadDir)" -ForegroundColor Cyan

# 3. Locate all existing ProMatte installations to back up and prevent duplicates
$searchTargets = @(
    @{ Name = "ProgramData"; Path = Join-Path $env:ProgramData "obs-studio\plugins\promatte"; Type = "dir" },
    @{ Name = "AppDataPlugins"; Path = Join-Path $env:APPDATA "obs-studio\plugins\promatte"; Type = "dir" }
)
if ($ObsDir) {
    $searchTargets += @(
        @{ Name = "ObsBinDll"; Path = Join-Path $ObsDir "obs-plugins\64bit\promatte.dll"; Type = "file" },
        @{ Name = "ObsBinOrt"; Path = Join-Path $ObsDir "obs-plugins\64bit\onnxruntime.dll"; Type = "file" },
        @{ Name = "ObsBinDml"; Path = Join-Path $ObsDir "obs-plugins\64bit\DirectML.dll"; Type = "file" },
        @{ Name = "ObsData"; Path = Join-Path $ObsDir "data\obs-plugins\promatte"; Type = "dir" }
    )
}

$timestamp = Get-Date -Format "yyyyMMdd-HHmmss"
$backupRoot = Join-Path $env:LOCALAPPDATA "ProMatte-GTX1650-Backups\$timestamp"
$backedUpItems = @()

Write-Host "[3/6] Backing up any existing ProMatte installations..." -ForegroundColor Yellow
foreach ($t in $searchTargets) {
    if (Test-Path $t.Path) {
        if (-not (Test-Path $backupRoot)) {
            New-Item -ItemType Directory -Force -Path $backupRoot | Out-Null
        }
        $dest = Join-Path $backupRoot $t.Name
        if ($t.Type -eq "dir") {
            Copy-Item -Path $t.Path -Destination $dest -Recurse -Force
            $dll = Get-ChildItem -Path $t.Path -Filter "promatte.dll" -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
            $ver = if ($dll) { $dll.VersionInfo.FileVersion } else { "n/a" }
            $hash = if ($dll) { (Get-FileHash $dll.FullName -Algorithm SHA256).Hash } else { "n/a" }
        } else {
            New-Item -ItemType Directory -Force -Path (Split-Path $dest -Parent) | Out-Null
            Copy-Item -Path $t.Path -Destination $dest -Force
            $ver = (Get-Item $t.Path).VersionInfo.FileVersion
            $hash = (Get-FileHash $t.Path -Algorithm SHA256).Hash
        }
        $backedUpItems += @{
            Name         = $t.Name
            OriginalPath = $t.Path
            BackupPath   = $dest
            Type         = $t.Type
            FileVersion  = $ver
            Sha256       = $hash
        }
        Write-Host "      Backed up: $($t.Path)" -ForegroundColor Gray
    }
}

$installDest = Join-Path $env:ProgramData "obs-studio\plugins\promatte"
$manifest = @{
    Timestamp       = $timestamp
    ObsDir          = $ObsDir
    ObsVersion      = $obsVersionStr
    InstalledAbi    = $abiFolder
    InstallLocation = $installDest
    BackedUpItems   = $backedUpItems
}
New-Item -ItemType Directory -Force -Path $backupRoot | Out-Null
$manifest | ConvertTo-Json -Depth 5 | Set-Content -Path (Join-Path $backupRoot "backup-manifest.json") -Encoding UTF8
Write-Host "      Backup manifest saved to: $backupRoot\backup-manifest.json" -ForegroundColor Green

# 4. Remove duplicate ProMatte copies (never touching %APPDATA%\obs-studio\plugin_config\promatte!)
Write-Host "[4/6] Removing duplicate/older plugin binaries (preserving user models & configs)..." -ForegroundColor Yellow
foreach ($item in $backedUpItems) {
    if (Test-Path $item.OriginalPath) {
        Remove-Item -Path $item.OriginalPath -Recurse -Force -ErrorAction Stop
        Write-Host "      Removed old copy: $($item.OriginalPath)" -ForegroundColor Gray
    }
}

# 5. Install PROMATTE OPTIMIZED - GTX 1650 EDITION into %ProgramData%\obs-studio\plugins\promatte
Write-Host "[5/6] Installing ProMatte Optimized (GTX 1650 Edition) to $installDest..." -ForegroundColor Yellow
New-Item -ItemType Directory -Force -Path (Join-Path $installDest "bin\64bit") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $installDest "data") | Out-Null

$srcBin = if (Test-Path (Join-Path $payloadDir "bin\64bit")) {
    Join-Path $payloadDir "bin\64bit"
} else {
    Join-Path $payloadDir "obs-plugins\64bit"
}
$srcData = if (Test-Path (Join-Path $payloadDir "data\obs-plugins\promatte")) {
    Join-Path $payloadDir "data\obs-plugins\promatte"
} else {
    Join-Path $payloadDir "data"
}

Copy-Item -Path (Join-Path $srcBin "*") -Destination (Join-Path $installDest "bin\64bit") -Recurse -Force
Copy-Item -Path (Join-Path $srcData "*") -Destination (Join-Path $installDest "data") -Recurse -Force

# 6. Verify installation
$installedDll = Join-Path $installDest "bin\64bit\promatte.dll"
if (-not (Test-Path $installedDll)) {
    throw "Installation verification failed: $installedDll not found."
}
$installedHash = (Get-FileHash $installedDll -Algorithm SHA256).Hash
Write-Host "[6/6] Installation complete and verified!" -ForegroundColor Green
Write-Host "      Plugin DLL : $installedDll" -ForegroundColor White
Write-Host "      SHA-256    : $installedHash" -ForegroundColor Gray
Write-Host "      OBS ABI    : $abiFolder (OBS $obsVersionStr)" -ForegroundColor White
Write-Host "      Backup     : $backupRoot" -ForegroundColor White
Write-Host ""
Write-Host "User models in %APPDATA%\obs-studio\plugin_config\promatte\models were NOT modified." -ForegroundColor Cyan
Write-Host "You can now start OBS Studio and add/open 'ProMatte AI Background Removal (GTX 1650 Optimized)'." -ForegroundColor Green
