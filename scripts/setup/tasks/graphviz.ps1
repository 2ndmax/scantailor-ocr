<#
.SYNOPSIS
  Setup 18: Graphviz (optional, for SVG export in overview run 03).

.DESCRIPTION
  Installs Graphviz via winget into C:\Program Files\Graphviz (tested version 16.1.1 or -Latest).
  Overview run 03's HTML report works without Graphviz; Graphviz adds SVG exports.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\graphviz.ps1

.PARAMETER Latest
  Install the newest Graphviz release instead of the tested version.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER AcceptAgreements
  Pass --accept-source-agreements and --accept-package-agreements to winget.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [switch]$Latest,
    [string]$LogDir = '',
    [switch]$AcceptAgreements,
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '18-graphviz.log'
New-Log $log 'setup 18: Graphviz' -KeepPrevious

$ok = $false
try {
    $installed = Get-ToolVersion (Find-Graphviz) '-V 2>&1'
    Write-Host 'Graphviz lets overview run 03 draw its graphs as SVG files as well; its web page draws them without.'
    $newest = Read-VersionChoice 'Graphviz' $GraphvizVersion -Latest:$Latest
    if ($installed -and -not $newest -and $installed -eq $GraphvizVersion) {
        Write-Host "Graphviz $installed is there: $(Find-Graphviz)"
        $ok = $true
    } else {
        if ($installed) { Write-Host "Graphviz $installed is there." }
        if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
            Write-Host 'winget (App Installer) is not available. Install Graphviz from https://graphviz.org/download/.' -ForegroundColor Yellow
        } else {
            $which = if ($newest) { 'the newest version of Graphviz' } else { "Graphviz $GraphvizVersion" }
            Write-Host "Installs $which with winget into $env:ProgramFiles\Graphviz. Windows asks for administrator rights."
            if (-not (Read-YesNo 'Install now?' $false)) {
                $ok = $true
            } else {
                # winget updates an installed Graphviz to the newest; --force lets it change to the tested version.
                $extraArgs = if (-not $newest) { @('--version', $GraphvizVersion, '--force') } else { @() }
                $rc = Invoke-Winget -Subcommand 'install' -Id $GraphvizId -ExtraArgs $extraArgs -Log $log -AcceptAgreements:$AcceptAgreements
                Update-Path
                $found = Find-Graphviz
                $version = Get-ToolVersion $found '-V 2>&1'
                if (-not $found -or (-not $newest -and $version -ne $GraphvizVersion)) {
                    if ($rc -ne 0) {
                        Write-Host "Installing Graphviz failed (winget exit code $rc)." -ForegroundColor Red
                    } else {
                        Write-Host "Graphviz $which is not in $env:ProgramFiles\Graphviz (found: '$version')." -ForegroundColor Red
                    }
                } else {
                    Write-Host "Graphviz $version`: $found"
                    $ok = $true
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
