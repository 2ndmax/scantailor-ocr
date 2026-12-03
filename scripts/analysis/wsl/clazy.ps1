<#
.SYNOPSIS
  Run 14: Clazy (Qt-specific static analyzer) in WSL (Ubuntu 24.04).

.DESCRIPTION
  Builds ScanTailor OCR in WSL using clazy as the C++ compiler (~/scantailor-ocr-build/clazy) to
  check Qt 6 idioms, container detaching, signal/slot issues, and temporary-lifetime bugs.
  Output goes to 14-clazy.log and is merged by merge-findings.ps1.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\clazy.ps1
    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\clazy.ps1 -Level2

.PARAMETER Level2
  Enable level2 checks in addition to level0 and level1 (more thorough, more false positives).

.PARAMETER Checks
  Override CLAZY_CHECKS directly (default: level0,level1 or level0,level1,level2 with -Level2).

.PARAMETER OutDir
  Where the log goes. Default: results in scripts\analysis.

.PARAMETER Yes
  Start without asking.
#>
param(
    [switch]$Level2,
    [string]$Checks = '',
    [string]$OutDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\..\support\wsl-common.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }

$ctx = Initialize-WslContext -RequireAnalysisTools
$buildDir = "$($ctx.BuildBase)/clazy"

# Exclude non-pod-global-static (Boost.Test BOOST_AUTO_TEST_CASE macros) and qstring-ref
# (recommends QString::midRef(), which was removed in Qt 6).
$noiseFilters = 'no-non-pod-global-static,no-qstring-ref'

function Read-ClazyMode {
    Write-Host ''
    Write-Host 'Which Clazy checks?'
    Write-Host "  1  Standard (level0,level1,$noiseFilters)"
    Write-Host "  2  Extended (level0,level1,level2,$noiseFilters)"
    Write-Host '  Q  Quit'
    while ($true) {
        $typed = (Read-Host 'Choice [1]').Trim()
        if ($typed -match '^[qQ]$') {
            Write-Host 'Not started.'
            exit 1
        }
        if (-not $typed -or $typed -eq '1') { return $false }
        if ($typed -eq '2') { return $true }
        Write-Host 'Choose 1, 2 or Q.' -ForegroundColor Yellow
    }
}

if (-not $Checks) {
    if (-not $Level2 -and -not $Yes) {
        $Level2 = Read-ClazyMode
    }
    $Checks = if ($Level2) { "level0,level1,level2,$noiseFilters" } else { "level0,level1,$noiseFilters" }
}
$header = Get-WslHeader $ctx 'clazy --version'
$log = "$OutDir\14-clazy.log"

$intro = @(
    "Builds ScanTailor OCR with Clazy in WSL ($WslDistro) to run Qt-specific static checks."
    "Checks: $Checks"
    "$($ctx.Jobs) compile jobs at once ($($ctx.Cores) cores, $($ctx.MemGb) GB memory in WSL)."
    "Build directory (in WSL, deleted first): $buildDir"
)
if (-not (Confirm-Run 'Analysis run 14: Clazy (Qt analyzer) in WSL' $intro $log)) {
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
