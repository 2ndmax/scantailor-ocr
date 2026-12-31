<#
.SYNOPSIS
  Setup 10: Ubuntu 26.04 in WSL (installed into a chosen folder with a non-root user).

.DESCRIPTION
  Installs Ubuntu-26.04 into a folder you choose ("wsl --install --distribution Ubuntu-26.04
  --location <folder> --no-launch") and configures the default non-root Linux user (default: dev)
  in /etc/wsl.conf without Ubuntu's interactive first-run prompt.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\ubuntu.ps1

.PARAMETER DistroDir
  The folder of Ubuntu. Default: asked, suggesting D:\WSL\Ubuntu-26.04 or C:\WSL\Ubuntu-26.04.

.PARAMETER WslUser
  Default Linux user name created in Ubuntu (non-root, added to sudo). Default: dev.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string]$DistroDir = '',
    [string]$WslUser = 'dev',
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($WslUser -eq 'root' -or $WslUser -notmatch '^[a-z_][a-z0-9_-]{0,31}$') {
    throw "Invalid -WslUser '$WslUser': must be a non-root Linux user name (lowercase letters, digits, _ or -)."
}
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '10-ubuntu.log'
New-Log $log "setup 10: $WslDistro in WSL" -KeepPrevious

$ok = $false
try {
    if (Test-WslDistro) {
        Write-Host "$WslDistro is there."
        $ok = $true
    } elseif (-not (Test-Wsl)) {
        Write-Host 'WSL is missing: run setup step 09 (wsl) first and restart Windows.' -ForegroundColor Red
    } else {
        $defaultDir = if ($DistroDir) { [IO.Path]::GetFullPath($DistroDir).TrimEnd('\') }
                      else { Join-Path (Get-DefaultBase) "WSL\$WslDistro" }
        $folder = if ($DistroDir) { $defaultDir } else { Read-Folder "Folder for $WslDistro" $defaultDir }
        if ((Test-Path $folder) -and (Get-ChildItem -LiteralPath $folder -Force | Select-Object -First 1)) {
            Write-Host "$folder is not empty; choose an empty or new folder." -ForegroundColor Red
        } else {
            Write-VirtualMachineNote
            Write-Host "Installs $WslDistro into $folder (a download of about 400 MB) and creates the default"
            Write-Host "Linux user '$WslUser' (non-root, without an interactive password prompt)."
            if (Read-YesNo 'Install now?' $false) {
                New-Item -ItemType Directory -Force $folder | Out-Null
                $install = "`"$WslExe`" --install --distribution $WslDistro --location `"$folder`" --no-launch"
                if ((Invoke-Shown $install $log) -ne 0 -or -not (Test-WslDistro)) {
                    Write-Host "$WslDistro is not installed; see the messages above." -ForegroundColor Red
                } else {
                    # Create the default non-root user and configure /etc/wsl.conf via root so Ubuntu's
                    # interactive OOBE prompt is bypassed and unattended setup works.
                    $userSetup = "set -e; (id -u '$WslUser' >/dev/null 2>&1 || useradd -m -s /bin/bash -G sudo '$WslUser'); " +
                                 "touch /etc/wsl.conf; " +
                                 "if grep -q '^\[user\]' /etc/wsl.conf; then " +
                                 "sed -i '/^\[user\]/,/^\[/{s/^default=.*/default=$WslUser/}' /etc/wsl.conf; " +
                                 "grep -q '^default=$WslUser$' /etc/wsl.conf || sed -i '/^\[user\]/a default=$WslUser' /etc/wsl.conf; " +
                                 "else printf '\n[user]\ndefault=$WslUser\n' >> /etc/wsl.conf; fi"
                    if ((Invoke-Shown "`"$WslExe`" -d $WslDistro -u root --exec /bin/sh -c `"$userSetup`"" $log) -ne 0) {
                        Write-Host "Failed to configure default Linux user '$WslUser'." -ForegroundColor Red
                    } elseif ((Invoke-Shown "`"$WslExe`" --terminate $WslDistro" $log) -ne 0) {
                        Write-Host "Failed to restart $WslDistro after user configuration." -ForegroundColor Red
                    } else {
                        $who = (Get-WslOutput "-d $WslDistro --exec whoami").Lines | Select-Object -First 1
                        Add-LogLine $log "# Default WSL user: $who"
                        if ($who -ne $WslUser) {
                            Write-Host "Expected default WSL user '$WslUser', got '$who'." -ForegroundColor Red
                        } else {
                            Write-Host "$WslDistro is installed (default user: $WslUser)."
                            $ok = $true
                        }
                    }
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
