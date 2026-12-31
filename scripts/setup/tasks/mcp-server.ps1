<#
.SYNOPSIS
  Setup 19: MCP server (check scantailor-ocr-cli and run uv sync in tools\mcp).

.DESCRIPTION
  Verifies that scantailor-ocr-cli.exe exists and supports --profile-list (schema version 1),
  checks uv (>= 0.13.9), installs Python and the MCP server packages from tools\mcp\uv.lock
  into tools\mcp\.venv, and runs "scantailor-ocr-mcp --help" to confirm startup.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\mcp-server.ps1

.PARAMETER Cli
  Path to scantailor-ocr-cli.exe, instead of searching SCANTAILOR_OCR_CLI / build\ / PATH.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string]$Cli = '',
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '19-mcp-server.log'
New-Log $log 'setup 19: MCP server (CLI check and uv sync)' -KeepPrevious

$ok = $false
try {
    $exe = Find-McpCli $Cli
    $problem = Test-McpCli $exe
    if ($problem) {
        Write-Host "scantailor-ocr-cli: $problem$(if ($exe) { " ($exe)" })." -ForegroundColor Red
        Write-Host 'Setup step 04 (build) builds it into build\, or pass its path with -Cli.'
    } else {
        Write-Host "scantailor-ocr-cli: $exe"
        $uv = Find-Uv
        $uvVer = Get-ToolVersion $uv
        if (-not $uv -or -not $uvVer -or ([version]$uvVer -lt [version]$UvMinVersion)) {
            Write-Host "uv >= $UvMinVersion is missing; run setup step 15 (uv) first." -ForegroundColor Red
        } else {
            Write-Host "Installs Python and the packages of the server from uv.lock into $McpServerDir\.venv."
            if (Read-YesNo 'Install now?' $true) {
                # --locked: exactly the versions in uv.lock; fails instead of changing the lock file.
                if ((Invoke-Shown "`"$uv`" sync --locked --directory `"$McpServerDir`"" $log) -eq 0 -and
                    (Invoke-Shown "`"$uv`" run --directory `"$McpServerDir`" $McpServerProgram --help" $log) -eq 0) {
                    Write-Host 'The server starts.'
                    $ok = $true
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
