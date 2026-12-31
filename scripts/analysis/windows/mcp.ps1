<#
.SYNOPSIS
  Run 10: Python MCP server (tools\mcp) - runs ruff lint, ruff format check, optional mypy, and
  pytest (unit + CLI integration tests) against scantailor-ocr-cli.exe.

.DESCRIPTION
  Uses the virtual environment created by scripts\setup\setup.ps1 -Run mcp-server (tools\mcp\.venv) and
  scantailor-ocr-cli.exe (from -Cli, SCANTAILOR_OCR_CLI, or build\scantailor-ocr-cli.exe).
  Writes all output to 10-mcp.log (picked up by merge-findings.ps1).

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\mcp.ps1

.PARAMETER Cli
  Path to scantailor-ocr-cli.exe. Default: SCANTAILOR_OCR_CLI env var or build\scantailor-ocr-cli.exe.

.PARAMETER OutDir
  Where the log goes. Default: results in scripts\analysis.

.PARAMETER Yes
  Start without asking.
#>
param(
    [string]$Cli = '',
    [string]$OutDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }

$mcpDir = Join-Path $Root 'tools\mcp'
$venvBin = Join-Path $mcpDir '.venv\Scripts'
$ruff = Join-Path $venvBin 'ruff.exe'
$pytest = Join-Path $venvBin 'pytest.exe'
$mypy = Join-Path $venvBin 'mypy.exe'
$python = Join-Path $venvBin 'python.exe'

if (-not (Test-Path -LiteralPath $pytest) -or -not (Test-Path -LiteralPath $ruff)) {
    throw "MCP server venv is not set up ($venvBin): run scripts\setup\setup.ps1 -Run uv,mcp-server first."
}

$cliExe = $Cli
if (-not $cliExe) {
    $fromEnv = @($env:SCANTAILOR_OCR_CLI, [Environment]::GetEnvironmentVariable('SCANTAILOR_OCR_CLI', 'User'))
    $cliExe = Find-Tool 'scantailor-ocr-cli' ($fromEnv + @("$Root\build\scantailor-ocr-cli.exe"))
}
if (-not $cliExe -or -not (Test-Path -LiteralPath $cliExe -PathType Leaf)) {
    throw 'scantailor-ocr-cli.exe not found: build the project first or pass -Cli.'
}

$log = Join-Path $OutDir '10-mcp.log'
$intro = @(
    'Runs ruff (lint + format check), optional mypy, and pytest (unit + CLI integration tests)'
    'for the Python MCP server in tools\mcp.'
    "CLI: $cliExe"
)
if (-not (Confirm-Run 'Analysis: Python MCP server (ruff + pytest)' $intro $log)) {
    Write-Host 'Not started.'
    exit 1
}
New-Item -ItemType Directory -Force $OutDir | Out-Null

$pyVer = (& $python --version 2>&1 | Select-Object -First 1)
$ruffVer = (& $ruff --version 2>&1 | Select-Object -First 1)
$pytestVer = (& $pytest --version 2>&1 | Select-Object -First 1)
New-Log $log '10: Python MCP server (ruff + pytest)' @(
    "# Directory: $mcpDir"
    "# Python: $pyVer"
    "# Ruff: $ruffVer"
    "# Pytest: $pytestVer"
    "# CLI: $cliExe"
)

$overallRc = 0
$savedEnv = Save-EnvVars @('SCANTAILOR_OCR_CLI', 'PYTHONUTF8', 'PYTHONUNBUFFERED')
$env:SCANTAILOR_OCR_CLI = $cliExe
$env:PYTHONUTF8 = '1'
$env:PYTHONUNBUFFERED = '1'

try {
    # Invoke-Streamed launches cmd /c using the process working directory, not PowerShell's Push-Location.
    $cd = "cd /d `"$mcpDir`" &&"

    # 1. Ruff lint
    Write-Host ''
    Write-Host 'Running ruff check' -ForegroundColor Cyan
    $cmd = "$cd `"$ruff`" check --output-format=concise src tests"
    Add-LogLine $log "# Step: $cmd`r`n"
    $rc = Invoke-Streamed $cmd $log 'ruff check' -NoCounts
    Add-LogLine $log "`r`n# ruff check exit code: $rc`r`n"
    if ($rc -ne 0) { $overallRc = $rc }

    # 2. Ruff format check
    Write-Host ''
    Write-Host 'Running ruff format --check' -ForegroundColor Cyan
    $cmd = "$cd `"$ruff`" format --check src tests"
    Add-LogLine $log "# Step: $cmd`r`n"
    $rc = Invoke-Streamed $cmd $log 'ruff format --check' -NoCounts
    Add-LogLine $log "`r`n# ruff format exit code: $rc`r`n"
    if ($rc -ne 0 -and $overallRc -eq 0) { $overallRc = $rc }

    # 3. Optional mypy
    if (Test-Path -LiteralPath $mypy) {
        Write-Host ''
        Write-Host 'Running mypy' -ForegroundColor Cyan
        $cmd = "$cd `"$mypy`" src"
        Add-LogLine $log "# Step: $cmd`r`n"
        $rc = Invoke-Streamed $cmd $log 'mypy src' -NoCounts
        Add-LogLine $log "`r`n# mypy exit code: $rc`r`n"
        if ($rc -ne 0 -and $overallRc -eq 0) { $overallRc = $rc }
    }

    # 4. Pytest (with coverage if pytest-cov is installed)
    Write-Host ''
    Write-Host 'Running pytest (unit + CLI integration tests)' -ForegroundColor Cyan
    & $python -c "import importlib.util, sys; sys.exit(0 if importlib.util.find_spec('pytest_cov') else 1)"
    $hasCov = ($LASTEXITCODE -eq 0)
    $covArgs = if ($hasCov) { ' --cov=scantailor_ocr_mcp --cov-report=term-missing' } else { '' }
    $cmd = "$cd `"$pytest`" -v --tb=short$covArgs"
    Add-LogLine $log "# Step: $cmd`r`n"
    $rc = Invoke-Streamed $cmd $log 'pytest' -NoCounts
    Add-LogLine $log "`r`n# pytest exit code: $rc`r`n"
    if ($rc -ne 0 -and $overallRc -eq 0) { $overallRc = $rc }
} finally {
    Restore-EnvVars $savedEnv
}

Add-LogLine $log "# End: $(Get-Stamp)"
Write-RunEnd $overallRc @("Log: $log")
exit $overallRc
