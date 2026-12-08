<#
.SYNOPSIS
  Restores a previous ProMatte installation backed up by Install-ProMatte-GTX1650.ps1.
  Never deletes user models or OBS scene configurations.
#>
[CmdletBinding()]
param(
    [string]$BackupDir = "",
    [switch]$ForceCloseObs
)

$ErrorActionPreference = "Stop"

Write-Host "============================================================" -ForegroundColor Cyan
Write-Host "  PROMATTE OPTIMIZED - GTX 1650 EDITION : Restore Backup" -ForegroundColor Cyan
Write-Host "============================================================" -ForegroundColor Cyan

# 1. Ensure OBS Studio is closed
$obsProcs = Get-Process -Name "obs64","obs32" -ErrorAction SilentlyContinue
if ($obsProcs) {
    if ($ForceCloseObs) {
        $obsProcs | ForEach-Object { $_.CloseMainWindow() | Out-Null }
        Start-Sleep -Seconds 3
        $obsProcs = Get-Process -Name "obs64","obs32" -ErrorAction SilentlyContinue
        if ($obsProcs) { $obsProcs | Stop-Process -Force }
    } else {
        Write-Host "Please close OBS Studio before restoring a backup, or pass -ForceCloseObs." -ForegroundColor Red
        exit 1
    }
}

# 2. Locate latest backup
$backupsRoot = Join-Path $env:LOCALAPPDATA "ProMatte-GTX1650-Backups"
if (-not $BackupDir) {
    if (-not (Test-Path $backupsRoot)) {
        throw "No backups found in $backupsRoot."
    }
    $latest = Get-ChildItem -Path $backupsRoot -Directory | Sort-Object Name -Descending | Select-Object -First 1
    if (-not $latest) {
        throw "No backup folders found in $backupsRoot."
    }
    $BackupDir = $latest.FullName
}

$manifestPath = Join-Path $BackupDir "backup-manifest.json"
if (-not (Test-Path $manifestPath)) {
    throw "Backup manifest not found: $manifestPath"
}
$manifest = Get-Content -Path $manifestPath -Raw | ConvertFrom-Json
Write-Host "Restoring backup from: $BackupDir (created $($manifest.Timestamp))" -ForegroundColor Yellow

# 3. Remove GTX 1650 Edition installation
if ($manifest.InstallLocation -and (Test-Path $manifest.InstallLocation)) {
    Remove-Item -Path $manifest.InstallLocation -Recurse -Force
    Write-Host "Removed GTX 1650 Edition from: $($manifest.InstallLocation)" -ForegroundColor Gray
}

# 4. Restore every backed-up item
foreach ($item in $manifest.BackedUpItems) {
    if (Test-Path $item.BackupPath) {
        $parent = Split-Path $item.OriginalPath -Parent
        if (-not (Test-Path $parent)) {
            New-Item -ItemType Directory -Force -Path $parent | Out-Null
        }
        if ($item.Type -eq "dir") {
            Copy-Item -Path $item.BackupPath -Destination $item.OriginalPath -Recurse -Force
        } else {
            Copy-Item -Path $item.BackupPath -Destination $item.OriginalPath -Force
        }
        Write-Host "Restored: $($item.OriginalPath)" -ForegroundColor Green
    }
}

Write-Host ""
Write-Host "Restore complete! User models and OBS scene settings were preserved." -ForegroundColor Green
