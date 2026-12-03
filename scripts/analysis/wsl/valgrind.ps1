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
if (-not (Confirm-Run 'Analysis: Valgrind Memcheck in WSL' $intro "$OutDir\15-valgrind-*.log")) {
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

# Inspects a Boost.Test binary via --list_content (fast native call) to return its top-level suites
# sorted by test-case count descending (longest suites first for optimal parallel scheduling) and
# total test-case count.
function Get-BoostTestLayout([string]$WslBin) {
    $res = Get-WslOutput "-d $WslDistro --exec env QT_QPA_PLATFORM=offscreen `"$WslBin`" --list_content"
    $suites = New-Object System.Collections.Generic.List[object]
    $current = $null
    $totalCases = 0
    foreach ($l in $res.Lines) {
        if ($l -match '^([A-Za-z0-9_]+)\*?$') {
            $current = [pscustomobject]@{ Name = $Matches[1]; Cases = 0 }
            $suites.Add($current)
        } elseif ($l -match '^\s+[A-Za-z0-9_]+\*?$') {
            $totalCases++
            if ($current) { $current.Cases++ }
        }
    }
    return [pscustomobject]@{
        Suites     = @($suites | Sort-Object Cases -Descending)
        TotalCases = $totalCases
    }
}

function Get-ValgrindErrorCount([string]$Pattern) {
    $count = 0
    foreach ($f in Get-ChildItem -LiteralPath $xmlOutWin -Filter $Pattern -File -ErrorAction SilentlyContinue) {
        $count += ([regex]::Matches([IO.File]::ReadAllText($f.FullName, $Utf8), '<error>')).Count
    }
    return $count
}

$xmlOutWsl = ConvertTo-WslPath $xmlOutWin
$vgJobs = [math]::Max(1, [math]::Min($ctx.Jobs, $ctx.Cores))
$overallRc = 0
foreach ($t in $targets) {
    $bin = "$buildDir/$t"
    if ((Get-WslOutput "-d $WslDistro --exec test -x `"$bin`"").Code -ne 0) {
        Add-LogLine $log "`r`n# NOT RUN: $t (binary not found at $bin)"
        Write-Host "Skipping $t (not built)" -ForegroundColor Yellow
        continue
    }
    Write-Host ''
    Add-LogLine $log "`r`n# ===== $t"
    $layout = if ($t -eq 'qt_tests') { $null } else { Get-BoostTestLayout $bin }

    if ($layout -and $layout.Suites.Count -gt 10 -and $vgJobs -gt 1) {
        # Run suites in parallel across $vgJobs cores (longest suites first).
        $suiteCount = $layout.Suites.Count
        Write-Host "Valgrind: $t ($suiteCount suites, $($layout.TotalCases) cases, -j $vgJobs)" -ForegroundColor Cyan
        $runnerPath = "$buildDir/run-valgrind-$t.sh"
        $suiteList = ($layout.Suites | ForEach-Object { $_.Name }) -join ' '
        $sh = @(
            '#!/usr/bin/env bash'
            'set -u'
            "BIN=`"$bin`""
            "XML_DIR=`"$xmlOutWsl`""
            "TARGET=`"$t`""
            "JOBS=$vgJobs"
            "SUITES=($suiteList)"
            'TOTAL=${#SUITES[@]}'
            'DONE=0'
            'RC=0'
            'run_one() {'
            '  local s="$1"'
            '  QT_QPA_PLATFORM=offscreen BOOST_TEST_COLOR_OUTPUT=no valgrind --tool=memcheck \'
            "    --leak-check=full --show-leak-kinds=definite,indirect --track-origins=$trackOriginsValue \\"
            '    --error-exitcode=42 --xml=yes --xml-file="$XML_DIR/${TARGET}.${s}.xml" \'
            '    "$BIN" --run_test="$s" --log_level=test_suite'
            '}'
            'declare -A PIDS=()'
            'for s in "${SUITES[@]}"; do'
            '  while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do'
            '    if wait -n -p finished; then status=0; else status=$?; fi'
            '    [ "$status" -ne 0 ] && RC=$status'
            '    DONE=$((DONE + 1))'
            '    echo "[$DONE/$TOTAL] ${PIDS[$finished]:-suite}"'
            '    unset "PIDS[$finished]"'
            '  done'
            '  run_one "$s" &'
            '  PIDS[$!]="$s"'
            'done'
            'while [ "${#PIDS[@]}" -gt 0 ]; do'
            '  if wait -n -p finished; then status=0; else status=$?; fi'
            '  [ "$status" -ne 0 ] && RC=$status'
            '  DONE=$((DONE + 1))'
            '  echo "[$DONE/$TOTAL] ${PIDS[$finished]:-suite}"'
            '  unset "PIDS[$finished]"'
            'done'
            'exit $RC'
        ) -join "`n"
        $tmpSh = Join-Path ([IO.Path]::GetTempPath()) "st-vg-$t.sh"
        [IO.File]::WriteAllText($tmpSh, $sh + "`n", $Utf8)
        $tmpShWsl = ConvertTo-WslPath $tmpSh
        [void](Get-WslOutput "-d $WslDistro --exec cp `"$tmpShWsl`" `"$runnerPath`"")
        [void](Get-WslOutput "-d $WslDistro --exec chmod +x `"$runnerPath`"")
        Remove-Item -LiteralPath $tmpSh -ErrorAction SilentlyContinue

        $cmd = "$($ctx.WslCmd) bash `"$runnerPath`""
        Add-LogLine $log "# Command (parallel -j $vgJobs across $suiteCount suites): $cmd"
        $rc = Invoke-Streamed $cmd $log "Valgrind: $t" -NoCounts
        Add-LogLine $log "# Exit code: $rc"
        if ($rc -ne 0) { $overallRc = $rc }
        $findings = Get-ValgrindErrorCount "$t.*.xml"
    } else {
        $totalCases = if ($layout) { $layout.TotalCases } else { 0 }
        Write-Host "Valgrind: $t$(if ($totalCases -gt 0) { " ($totalCases cases)" })" -ForegroundColor Cyan
        $xmlFile = "$xmlOutWsl/$t.xml"
        $testArgs = if ($t -eq 'qt_tests') { '' } else { ' --log_level=test_suite' }
        $cmd = "$($ctx.WslCmd) env QT_QPA_PLATFORM=offscreen BOOST_TEST_COLOR_OUTPUT=no " +
               "valgrind --tool=memcheck --leak-check=full --show-leak-kinds=definite,indirect " +
               "--track-origins=$trackOriginsValue --error-exitcode=42 --xml=yes --xml-file=`"$xmlFile`" `"$bin`"$testArgs"
        Add-LogLine $log "# Command: $cmd"
        $rc = Invoke-Streamed $cmd $log "Valgrind: $t" -NoCounts -TotalTests $totalCases
        Add-LogLine $log "# Exit code: $rc"
        if ($rc -ne 0) { $overallRc = $rc }
        $findings = Get-ValgrindErrorCount "$t.xml"
    }
    $color = if ($findings -gt 0) { 'Yellow' } else { 'Green' }
    Write-Host "  Valgrind findings for ${t}: $findings (exit code $rc)" -ForegroundColor $color
}

Add-LogLine $log "`r`n# End: $(Get-Stamp)"
Write-RunEnd $overallRc ($logs | ForEach-Object { "Log: $_" })
exit $overallRc
