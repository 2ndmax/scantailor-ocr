<#
.SYNOPSIS
  Setup 09: Windows Subsystem for Linux (WSL).

.DESCRIPTION
  Checks hardware virtualization and installs WSL ("wsl --install --no-distribution").
  Requires administrator rights and a Windows restart before installing Ubuntu (step 10).
  Exits 0 if WSL is already installed, 3010 if WSL was just installed and a restart is required,
  or 1 on failure/cancellation.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\wsl.ps1

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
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
$log = Join-Path $script:LogDir '09-wsl.log'
New-Log $log 'setup 09: Windows Subsystem for Linux' -KeepPrevious

$rc = 1
try {
    if (Test-Wsl) {
        Write-Host "WSL is there: $((Get-WslOutput '--version').Lines | Select-Object -First 1)"
        $rc = 0
    } elseif (-not (Test-Virtualization)) {
        Write-Host 'The virtualization of the processor is switched off. Switch it on in the BIOS/UEFI' -ForegroundColor Red
        Write-Host '(often called "Intel VT-x", "Intel Virtualization Technology" or "SVM Mode"), then' -ForegroundColor Red
        Write-Host 'run this step again.' -ForegroundColor Red
    } else {
        Write-VirtualMachineNote
        Write-Host 'Installs WSL with "wsl --install --no-distribution", without a Linux (step 10).'
        Write-Host 'Windows asks for administrator rights; restart Windows afterwards.'
        if (Read-YesNo 'Install now?' $false) {
            Add-LogLine $log "# $(Get-Stamp) wsl.exe --install --no-distribution (as administrator)"
            $process = Start-Process -FilePath 'wsl.exe' -ArgumentList '--install', '--no-distribution' -Verb RunAs -Wait -PassThru
            Add-LogLine $log "# Exit code: $($process.ExitCode)"
            if ($process.ExitCode -notin 0, 3010) {
                Write-Host "The installation ended with exit code $($process.ExitCode)." -ForegroundColor Red
            } else {
                Write-Host 'WSL is installed. Restart Windows, then run step 10 (ubuntu).' -ForegroundColor Yellow
                $rc = 3010
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
exit $rc
