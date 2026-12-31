<#
.SYNOPSIS
  Setup 06: cppcheck static analyzer (for analysis run 03).

.DESCRIPTION
  Installs cppcheck with winget into C:\Program Files\Cppcheck unless it is already installed.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\cppcheck.ps1

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER AcceptAgreements
  Pass --accept-source-agreements and --accept-package-agreements to winget.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string]$LogDir = '',
    [switch]$AcceptAgreements,
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '06-cppcheck.log'
$cppcheckFolder = "$env:ProgramFiles\Cppcheck"
New-Log $log 'setup 06: cppcheck' -KeepPrevious

$ok = $false
try {
    $found = Find-Cppcheck
    if ($found) {
        Write-Host "cppcheck: $found"
        $ok = $true
    } else {
        Write-Host "Installs cppcheck with winget into its standard folder $cppcheckFolder."
        Write-Host 'Windows asks for administrator rights.'
        if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
            Write-Host 'winget (App Installer) is not available. Install cppcheck from' -ForegroundColor Yellow
            Write-Host 'https://cppcheck.sourceforge.io/ into its standard folder.' -ForegroundColor Yellow
        } elseif (Read-YesNo 'Install now?' $false) {
            $rc = Invoke-Winget -Subcommand 'install' -Id 'Cppcheck.Cppcheck' -Log $log -AcceptAgreements:$AcceptAgreements
            if ($rc -ne 0) {
                Write-Host "Installing cppcheck failed (winget exit code $rc)." -ForegroundColor Red
            } else {
                $found = Find-Cppcheck
                if (-not $found) {
                    Write-Host "cppcheck is not in $cppcheckFolder." -ForegroundColor Red
                } else {
                    Write-Host "cppcheck: $found"
                    $ok = $true
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
