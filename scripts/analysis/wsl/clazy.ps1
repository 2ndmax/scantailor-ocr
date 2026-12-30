<#
.SYNOPSIS
  Run 14: Clazy (Qt-specific static analyzer) in WSL (Ubuntu 26.04).

.DESCRIPTION
  Builds ScanTailor OCR in WSL using clazy as the C++ compiler (~/scantailor-ocr-build/clazy) to
  check Qt 6 idioms, container detaching, signal/slot issues, and temporary-lifetime bugs.
  Output goes to 14-clazy.log and is merged by merge-findings.ps1.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\clazy.ps1
    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\clazy.ps1 -Extended
    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\clazy.ps1 -Level2

.PARAMETER Extended
  Add level2 except qstring-allocations and function-args-by-value.

.PARAMETER Level2
  Enable level2 checks in addition to level0 and level1 (more thorough, more false positives).

.PARAMETER Checks
  Replace the entire profile with a custom CLAZY_CHECKS list.

.PARAMETER OutDir
  Where the log goes. Default: results in scripts\analysis.

.PARAMETER Yes
  Start without asking.
#>
param(
    [switch]$Level2,
    [switch]$Extended,
    [string]$Checks = '',
    [string]$OutDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\..\support\wsl-common.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }

$ctx = Initialize-WslContext -RequireAnalysisTools
$buildDir = "$($ctx.BuildBase)/clazy"

. "$PSScriptRoot\..\support\clazy-profiles.ps1"
if (!$Checks) {
    if ($Level2 -and $Extended) { throw 'Choose either -Extended or -Level2.' }
    $selected = if ($Level2) { $clazyProfiles[2] }
                elseif ($Extended) { $clazyProfiles[1] }
                elseif ($Yes) { $clazyProfiles[0] }
                else { Read-ClazyProfile }
    if (!$selected) { Write-Host 'Cancelled.'; exit 0 }
    $Checks = $selected.Checks
}
$header = Get-WslHeader $ctx 'clazy --version'
$log = "$OutDir\14-clazy.log"

$intro = @(
    "Builds ScanTailor OCR with Clazy in WSL ($WslDistro) to run Qt-specific static checks."
    "Checks: $Checks"
    "$($ctx.Jobs) compile jobs at once ($($ctx.Cores) cores, $($ctx.MemGb) GB memory in WSL)."
    "Build directory (in WSL, deleted first): $buildDir"
)
if (-not (Confirm-Run 'Analysis: Clazy (Qt analyzer) in WSL' $intro $log)) {
    Write-Host 'Not started.'
    exit 1
}
New-Item -ItemType Directory -Force $OutDir | Out-Null

New-Log $log "14: Clazy ($Checks)" ($header + @(
    "# Build directory: $buildDir"
    "# CLAZY_CHECKS: $Checks"
))
Write-Host ''
Write-Host "Building with Clazy ($Checks)" -ForegroundColor Cyan
$rc = Invoke-WslBuild -Ctx $ctx -Log $log -BuildDir $buildDir `
    -ExtraCmake '-DCMAKE_CXX_COMPILER=clazy -DENABLE_CODE_ANALYSIS=OFF' `
    -ExtraEnv "`"CLAZY_CHECKS=$Checks`""
$text = [IO.File]::ReadAllText($log, $Utf8)
$warnings = ([regex]::Matches($text, '\[-Wclazy-')).Count
Write-Host "Clazy warnings: $warnings"
Write-RunEnd $rc @("Log: $log")
exit $rc
