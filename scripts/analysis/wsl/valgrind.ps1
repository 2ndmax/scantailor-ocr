<#
.SYNOPSIS
  Run 15: Valgrind Memcheck in WSL (Ubuntu 24.04) - detects uninitialized memory reads, invalid
  heap accesses, and memory leaks on the headless unit tests.

.DESCRIPTION
  Builds a normal RelWithDebInfo build (without sanitizers, which are incompatible with Valgrind)
  in ~/scantailor-ocr-build/gcc-valgrind, then runs the headless Boost.Test suites under
  valgrind --tool=memcheck --leak-check=full --track-origins=yes.
  Each test writes an XML report into <OutDir>\15-valgrind\ for merge-findings.ps1, plus a
  human-readable log in 15-valgrind-tests.log.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\valgrind.ps1

.PARAMETER SkipBuild
  Reuse the existing build and only run Valgrind on the tests.

.PARAMETER TrackOrigins
  Pass --track-origins=yes to Valgrind (2-3x slower, tracks where uninitialised values were
  allocated). Without -TrackOrigins and without -Yes, the script asks which mode to use.

.PARAMETER IncludeQtTests
  Also run qt_tests under Valgrind (offscreen Qt platform; slower and may show Qt/fontconfig noise).

.PARAMETER OutDir
  Where the logs and XML reports go. Default: results in scripts\analysis.

.PARAMETER Yes
  Start without asking (uses --track-origins=no unless -TrackOrigins is set).
#>
param(
    [switch]$SkipBuild,
    [switch]$TrackOrigins,
    [switch]$IncludeQtTests,
    [string]$OutDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\..\support\wsl-common.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }

$ctx = Initialize-WslContext -RequireAnalysisTools
$buildDir = "$($ctx.BuildBase)/gcc-valgrind"
$xmlOutWin = "$OutDir\15-valgrind"
$vgVersion = (Get-WslOutput "-d $WslDistro --exec valgrind --version").Lines | Select-Object -First 1
$header = (Get-WslHeader $ctx 'g++ --version') + @("# Valgrind: $vgVersion")

function Read-ValgrindMode {
    Write-Host ''
    Write-Host 'Which Valgrind mode?'
    Write-Host '  1  Standard (--track-origins=no, faster; finds all errors & leaks)'
    Write-Host '  2  Detailed (--track-origins=yes, 2-3x slower; also tracks allocation origin of uninit values)'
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

if (-not $TrackOrigins -and -not $Yes) {
    $TrackOrigins = Read-ValgrindMode
}
$trackOriginsValue = if ($TrackOrigins) { 'yes' } else { 'no' }

$targets = @('foundation_tests', 'math_tests', 'imageproc_tests', 'core_tests', 'dewarping_tests')
if ($IncludeQtTests) { $targets += 'qt_tests' }

$intro = @(
    "Builds ScanTailor OCR (RelWithDebInfo, no sanitizers) in WSL ($WslDistro) and runs"
    "Valgrind Memcheck (--track-origins=$trackOriginsValue) on: $($targets -join ', ')."
    'Checks for uninitialized memory reads, invalid accesses, and memory leaks.'
)
if ($SkipBuild) {
    if ((Get-WslOutput "-d $WslDistro --exec test -f `"$buildDir/CMakeCache.txt`"").Code -ne 0) {
        throw "$buildDir holds no build: run without -SkipBuild first."
    }
    $intro += 'With -SkipBuild the existing build is used and only Valgrind runs.'
} else {
    $intro += "$($ctx.Jobs) compile jobs at once ($($ctx.Cores) cores, $($ctx.MemGb) GB memory in WSL)."
    $intro += "Build directory (in WSL, deleted first): $buildDir"
}
if (-not (Confirm-Run 'Analysis run 15: Valgrind Memcheck in WSL' $intro "$OutDir\15-valgrind-*.log")) {
    Write-Host 'Not started.'
    exit 1
}
New-Item -ItemType Directory -Force $OutDir, $xmlOutWin | Out-Null
Get-ChildItem -LiteralPath $xmlOutWin -Filter '*.xml' -ErrorAction SilentlyContinue | Remove-Item -Force

$logs = @()
if (-not $SkipBuild) {
    $log = "$OutDir\15-valgrind-build.log"
    $logs += $log
    New-Log $log '15: GCC RelWithDebInfo build for Valgrind' ($header + @(
        "# Build directory: $buildDir"
    ))
    Write-Host ''
    Write-Host 'Building test targets for Valgrind' -ForegroundColor Cyan
    $rc = Invoke-WslBuild -Ctx $ctx -Log $log -BuildDir $buildDir `
        -ExtraCmake '-DENABLE_CODE_ANALYSIS=OFF' -BuildTargets ($targets -join ' ')
    if ($rc -ne 0) { Write-RunEnd $rc @("Log: $log"); exit $rc }
}

$log = "$OutDir\15-valgrind-tests.log"
$logs += $log
New-Log $log "15: Valgrind Memcheck ($($targets -join ', '))" ($header + @(
    "# Build directory: $buildDir"
    "# XML reports: $xmlOutWin"
))

$xmlOutWsl = ConvertTo-WslPath $xmlOutWin
$overallRc = 0
foreach ($t in $targets) {
    $bin = "$buildDir/$t"
    if ((Get-WslOutput "-d $WslDistro --exec test -x `"$bin`"").Code -ne 0) {
        Add-LogLine $log "`r`n# NOT RUN: $t (binary not found at $bin)"
        Write-Host "Skipping $t (not built)" -ForegroundColor Yellow
        continue
    }
    Write-Host ''
    Write-Host "Valgrind: $t" -ForegroundColor Cyan
    Add-LogLine $log "`r`n# ===== $t"
    $xmlFile = "$xmlOutWsl/$t.xml"
    $testArgs = if ($t -eq 'qt_tests') { '' } else { ' --log_level=test_suite' }
    $cmd = "$($ctx.WslCmd) env QT_QPA_PLATFORM=offscreen BOOST_TEST_COLOR_OUTPUT=no " +
           "valgrind --tool=memcheck --leak-check=full --show-leak-kinds=definite,indirect " +
           "--track-origins=$trackOriginsValue --error-exitcode=42 --xml=yes --xml-file=`"$xmlFile`" `"$bin`"$testArgs"
    Add-LogLine $log "# Command: $cmd"
    $rc = Invoke-Streamed $cmd $log "Valgrind: $t"
    Add-LogLine $log "# Exit code: $rc"
    if ($rc -ne 0) { $overallRc = $rc }
}

Add-LogLine $log "`r`n# End: $(Get-Stamp)"
Write-RunEnd $overallRc ($logs | ForEach-Object { "Log: $_" })
exit $overallRc
