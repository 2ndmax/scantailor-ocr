<#
.SYNOPSIS
  Setup 15: uv (>= 0.13.9) and UV_PYTHON_INSTALL_DIR / UV_TOOL_DIR outside AppData.

.DESCRIPTION
  Installs or updates uv from the official GitHub release (SHA-256 verified) into
  %USERPROFILE%\.local\bin (requiring at least version 0.13.9), and sets UV_PYTHON_INSTALL_DIR
  and UV_TOOL_DIR for your user account under %USERPROFILE%\.local\share\uv so sandboxed app
  packages such as Claude Desktop can find uv-managed Pythons and tools.
  Shared by both the overview tools (graphify, step 16) and the MCP server (step 19).

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\uv.ps1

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
$log = Join-Path $script:LogDir '15-uv.log'
New-Log $log 'setup 15: uv and uv directories' -KeepPrevious

$ok = $false
try {
    if (Install-Uv 'Used by graphify (step 16) and the MCP server (step 19).' $log) {
        $uv = Find-Uv
        $version = Get-ToolVersion $uv
        $versionOk = ($version -and ([version]$version -ge [version]$UvMinVersion))
        if (-not $versionOk) {
            Write-Host "uv $version is older than $UvMinVersion, which the MCP server needs." -ForegroundColor Yellow
            if (Install-Uv 'Required for the MCP server.' $log -Force) {
                $version = Get-ToolVersion (Find-Uv)
                $versionOk = ($version -and ([version]$version -ge [version]$UvMinVersion))
                if (-not $versionOk) { Write-Host "uv is still $version." -ForegroundColor Red }
            }
        }
        if ($versionOk) {
            $ok = Set-UvDirs 'graphify (step 16) and Claude Desktop MCP integration require these folders; run step 15 (uv) again and answer yes.' $log
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
