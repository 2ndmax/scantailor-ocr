<#
.SYNOPSIS
  Setup 16: graphify (for overview run 01) and optional /graphify Claude Code skill.

.DESCRIPTION
  Installs graphifyy as a uv tool with Python 3.13 (tested version 0.9.112 or -Latest), updates
  PATH via "uv tool update-shell", and optionally sets up the /graphify skill for Claude Code
  ("graphify install").

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\graphify.ps1

.PARAMETER Latest
  Install the newest graphifyy release instead of the tested version.

.PARAMETER ClaudeSkill
  Install the /graphify skill for Claude Code without asking.

.PARAMETER SkipClaudeSkill
  Skip the /graphify skill for Claude Code without asking.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [switch]$Latest,
    [switch]$ClaudeSkill,
    [switch]$SkipClaudeSkill,
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '16-graphify.log'
New-Log $log 'setup 16: graphify' -KeepPrevious

$ok = $false
try {
    $uv = Find-Uv
    if (-not $uv) {
        Write-Host 'uv is missing; run setup step 15 (uv) first.' -ForegroundColor Red
    } elseif (-not (Test-UvDirs)) {
        Write-Host 'UV_PYTHON_INSTALL_DIR and UV_TOOL_DIR are not set; run setup step 15 (uv) first and answer yes.' -ForegroundColor Red
    } else {
        $installed = Get-ToolVersion (Find-Graphify)
        $newest = Read-VersionChoice 'graphify' $GraphifyVersion -Latest:$Latest
        $toolOk = $false
        if ($installed -and -not $newest -and $installed -eq $GraphifyVersion) {
            Write-Host "graphify $installed is there: $(Find-Graphify)"
            $toolOk = $true
        } else {
            if ($installed) { Write-Host "graphify $installed is there." }
            $package = if ($newest) { 'graphifyy' } else { "graphifyy==$GraphifyVersion" }
            Write-Host "Installs $package (the package of graphify is called graphifyy) with Python $GraphifyPython."
            if (Read-YesNo 'Install now?' $true) {
                $upgrade = if ($newest) { ' --upgrade' } else { '' }
                $install = "`"$uv`" tool install --force$upgrade --python $GraphifyPython $package"
                if ((Invoke-Shown $install $log) -eq 0 -and
                    (Invoke-Shown "`"$uv`" tool update-shell" $log) -eq 0) {
                    Update-Path
                    $graphify = Find-Graphify
                    if (-not $graphify) {
                        Write-Host "graphify is not in $(Get-UvToolBin)." -ForegroundColor Red
                    } else {
                        Write-Host "graphify $(Get-ToolVersion $graphify): $graphify"
                        $toolOk = $true
                    }
                }
            }
        }
        if ($toolOk) {
            $ok = $true
            $graphify = Find-Graphify
            $doSkill = if ($SkipClaudeSkill) { $false }
                       elseif ($ClaudeSkill) { $true }
                       elseif (Test-Path $ClaudeGraphifySkill) { $false }
                       elseif ($Unattended) { $false }
                       else {
                           Write-Host 'Lets Claude Code build and ask the graph with /graphify: copies the skill of graphify to'
                           Write-Host "$(Split-Path $ClaudeGraphifySkill) and adds a short section naming it to"
                           Write-Host "$env:USERPROFILE\.claude\CLAUDE.md. Nothing in the repository changes."
                           Read-YesNo 'Set up /graphify skill for Claude Code?' $false
                       }
            if ($doSkill) {
                if ((Invoke-Shown "`"$graphify`" install" $log) -ne 0 -or -not (Test-Path $ClaudeGraphifySkill)) {
                    $ok = $false
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
