<#
.SYNOPSIS
  Setup 08: Debugger cdb from "Debugging Tools for Windows" (for Application Verifier, run 09).

.DESCRIPTION
  The Visual Studio Installer installs the Windows SDK without Debugging Tools for Windows and
  cannot add them. This script opens the installed Windows SDK's own setup with /modify so you
  can tick "Debugging Tools for Windows". Application Verifier itself comes with Windows 11.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\cdb.ps1

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation (aborts if cdb is missing because the SDK GUI needs manual ticks).
#>
param(
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '08-cdb.log'
New-Log $log 'setup 08: Debugger cdb (Debugging Tools for Windows)' -KeepPrevious

# The setup of the newest installed Windows SDK, as Windows keeps it for changing the installation
# (Settings > Apps), or $null.
function Find-WindowsSdkSetup {
    $keys = 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*',
            'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*'
    $sdk = Get-ItemProperty $keys -ErrorAction SilentlyContinue |
        Where-Object { $_.DisplayName -like 'Windows Software Development Kit - Windows 10.*' -and
                       $_.BundleCachePath -and (Test-Path $_.BundleCachePath) } |
        Sort-Object { [version]$_.DisplayVersion } | Select-Object -Last 1
    if ($sdk) { return $sdk.BundleCachePath }
    return $null
}

$ok = $false
try {
    $found = Find-Cdb
    if ($found) {
        Write-Host "cdb: $found"
        $ok = $true
    } else {
        $setup = Find-WindowsSdkSetup
        if (-not $setup) {
            Write-Host 'No installed Windows SDK found. Setup step 01 (vs) installs it with Visual Studio;' -ForegroundColor Yellow
            Write-Host 'then run this step again.' -ForegroundColor Yellow
        } else {
            Write-Host 'The Visual Studio Installer installs the Windows SDK without the "Debugging Tools for Windows"'
            Write-Host "and cannot add them. This step opens the SDK's own setup to change the installation:"
            Write-Host "  $setup"
            Write-Host 'There tick "Debugging Tools for Windows", leave the other ticks as they are, and click'
            Write-Host '"Change". The setup downloads them; Windows asks for administrator rights.'
            if ($Unattended) {
                Write-Host 'Debugging Tools for Windows require manual selection in Windows SDK setup; aborted in unattended mode.' -ForegroundColor Yellow
            } elseif (Read-YesNo 'Open the setup now?' $false) {
                Add-LogLine $log "# $(Get-Stamp) $setup /modify"
                # REVIEW-NOTE (2026-11): opening the SDK setup interactively waits until the GUI is closed ->
                # unattended mode aborts above instead of hanging without a person at the desktop.
                # /modify, as Windows itself passes for "Modify" in Settings > Apps. Without it, the setup takes
                # the SDK as not installed and offers to install it anew or only to download it into a folder.
                $p = Start-Process -FilePath $setup -ArgumentList '/modify' -Wait -PassThru
                Add-LogLine $log "# Exit code: $($p.ExitCode)"
                $found = Find-Cdb
                if (-not $found) {
                    Write-Host 'cdb is still missing: tick "Debugging Tools for Windows" in the setup.' -ForegroundColor Red
                } else {
                    Write-Host "cdb: $found"
                    $ok = $true
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
