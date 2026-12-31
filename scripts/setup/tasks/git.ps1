<#
.SYNOPSIS
  Setup 02: Git and GitHub CLI (gh).

.DESCRIPTION
  Checks whether Git and GitHub CLI (gh) are installed, installs any missing tool via winget,
  and reminds about global Git identity and GitHub CLI authentication.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\git.ps1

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
$log = Join-Path $script:LogDir '02-git.log'
New-Log $log 'setup 02: Git and GitHub CLI' -KeepPrevious

$ok = $true
try {
    $missing = @(Get-MissingGitTools)
    if ($missing.Count) {
        Write-Host "Missing: $(($missing | ForEach-Object { $_.Name }) -join ', ')"
        Write-Host 'Git is not needed for the build, but with it step 03 gets vcpkg with its history, so it'
        Write-Host 'can be updated (without Git it comes as a ZIP); EDG (step 07) needs Git as well.'
        Write-Host 'gh is the command line for GitHub (pull requests, releases).'
        if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
            Write-Host 'winget (App Installer) is not available. Install them from https://git-scm.com/download/win' -ForegroundColor Yellow
            Write-Host 'and https://cli.github.com/.' -ForegroundColor Yellow
            $ok = $false
        } else {
            Write-Host 'Installs them with winget into their standard folders:'
            $missing | ForEach-Object { Write-Host "  $($_.Name): $($_.Folder)" }
            Write-Host 'This means accepting the license terms, which winget shows; Windows may ask for'
            Write-Host 'administrator rights.'
            if (-not (Read-YesNo 'Install now?' $false)) {
                $ok = $false
            } else {
                foreach ($tool in $missing) {
                    $rc = Invoke-Winget -Subcommand 'install' -Id $tool.Id -Log $log -AcceptAgreements:$AcceptAgreements
                    if ($rc -ne 0) {
                        Write-Host "Installing $($tool.Name) failed (winget exit code $rc)." -ForegroundColor Red
                        $ok = $false
                        break
                    }
                }
                if ($ok) {
                    Update-Path
                    $missing = @(Get-MissingGitTools)
                    if ($missing.Count) {
                        Write-Host "Installed, but not found: $(($missing | ForEach-Object { $_.Name }) -join ', '). Open a new window." -ForegroundColor Red
                        $ok = $false
                    }
                }
            }
        }
    }
    if ($ok) {
        foreach ($tool in $GitTools) {
            $version = cmd /c "$($tool.Command) --version 2>nul" | Select-Object -First 1
            $folder = Split-Path (Get-Command $tool.Command).Source
            Write-Host "$($tool.Name): $version ($folder)"
        }
        # Only hints: both concern the user's own accounts.
        if (-not (cmd /c 'git config --global user.name 2>nul') -or -not (cmd /c 'git config --global user.email 2>nul')) {
            Write-Host 'Before the first commit, set your name and e-mail address for Git:' -ForegroundColor Yellow
            Write-Host '  git config --global user.name "Your Name"' -ForegroundColor Yellow
            Write-Host '  git config --global user.email "you@example.com"' -ForegroundColor Yellow
        }
        cmd /c 'gh auth status >nul 2>&1'
        if ($LASTEXITCODE -ne 0) {
            Write-Host 'gh is not signed in to GitHub; to sign in, run: gh auth login' -ForegroundColor Yellow
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
