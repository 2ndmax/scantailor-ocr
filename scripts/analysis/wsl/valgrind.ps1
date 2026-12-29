<#
.SYNOPSIS
  Run 15: Valgrind Memcheck in WSL (Ubuntu 26.04) - detects uninitialized memory reads, invalid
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
    [switch]$Yes,
    [hashtable]$RunResult = @{}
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

$leakKinds = 'definite,indirect,possible'
$testEnv = 'QT_QPA_PLATFORM=offscreen BOOST_TEST_COLOR_OUTPUT=no QT_ENABLE_REGEXP_JIT=0'
$memcheck = "valgrind --tool=memcheck --leak-check=full --show-leak-kinds=$leakKinds " +
            "--errors-for-leak-kinds=$leakKinds --track-origins=$trackOriginsValue --error-exitcode=42 --xml=yes"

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
    "# Test environment: $testEnv"
))

# Inspects a Boost.Test binary via --list_content (fast native call) to return its top-level suites
# sorted by test-case count descending (longest suites first for optimal parallel scheduling) and
# total test-case count.
function Get-BoostTestLayout([string]$WslBin) {
    $res = Get-WslOutput "-d $WslDistro --exec env QT_QPA_PLATFORM=offscreen `"$WslBin`" --list_content"
    $suites = New-Object System.Collections.Generic.List[object]
    $current = $null
    $totalCases = 0
    if ($res.Code -ne 0) { return $null }
    $lines = @($res.Lines)
    for ($i = 0; $i -lt $lines.Count; $i++) {
        $l = $lines[$i]
        if ($l -match '^([A-Za-z0-9_]+)\*?$') {
            $current = [pscustomobject]@{ Name = $Matches[1]; Cases = 0 }
            $suites.Add($current)
        } elseif ($l -match '^\s+\S.*\*$') {
            # Nested suites have children further indented. Count enabled leaves only.
            $indent = $l.Length - $l.TrimStart().Length
            if ($i + 1 -lt $lines.Count -and $lines[$i + 1] -match "^\s{$($indent + 1)}") { continue }
            $totalCases++
            if ($current) { $current.Cases++ }
        }
    }
    return [pscustomobject]@{
        Suites     = @($suites | Sort-Object Cases -Descending)
        TotalCases = $totalCases
    }
}

# The output of parallel suites is interleaved. Only completion events
# advance a counter. A test name identifies the latest event, not every worker.
function New-ValgrindProgress([string]$Label, [int]$Cases, [int]$Suites, [bool]$Qt) {
    $state = @{ Suites = 0; Started = 0; Finished = 0 }
    $total = if ($Cases -gt 0) { $Cases } else { '?' }
    return {
        param([string]$Line)
        if ($Qt) {
            if ($Line -notmatch '^INFO\s*:\s*.+::([^\(]+)\(.*\) entering\s*$') { return }
            $name = $Matches[1]
            if ($name -in 'initTestCase','cleanupTestCase') { return }
            $state.Started++
            return "$Label | Functions started $($state.Started)/$total | $name"
        }
        if ($Line -match 'Entering test case "([^"]+)"') {
            $state.Started++
            $event = "Started $($state.Started): $($Matches[1])"
        } elseif ($Line -match 'Leaving test case "([^"]+)"') {
            $state.Finished++
            $event = "Finished: $($Matches[1])"
        } elseif ($Suites -and $Line -match '^\[(\d+)/(\d+)\] (.+)$') {
            $state.Suites = [int]$Matches[1]
            $event = "Finished suite: $($Matches[3])"
        } else { return }
        $prefix = if ($Suites) { "Suites $($state.Suites)/$Suites | " } else { '' }
        $percent = if ($Cases -gt 0 -and $state.Finished -le $Cases) { " $([math]::Floor(100.0 * $state.Finished / $Cases))%" } else { '' }
        return "$Label | ${prefix}Cases $($state.Finished)/$total$percent | $event"
    }.GetNewClosure()
}

$xmlOutWsl = ConvertTo-WslPath $xmlOutWin
$vgJobs = [math]::Max(1, [math]::Min($ctx.Jobs, $ctx.Cores))
$overallRc = 0
$targetIndex = 0
foreach ($t in $targets) {
    $targetIndex++
    $label = "Valgrind [$targetIndex/$($targets.Count)] $t"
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
        Write-Host "$label ($suiteCount suites, $($layout.TotalCases) cases, -j $vgJobs)" -ForegroundColor Cyan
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
            "  $testEnv $memcheck " +
            '--xml-file="$XML_DIR/${TARGET}.${s}.xml" "$BIN" --run_test="$s" --log_level=test_suite'
            '}'
            'declare -A PIDS=()'
            'wait_one() {'
            '  local finished status'
            '  if wait -n -p finished; then status=0; else status=$?; fi'
            '  if (( status != 0 && (RC == 0 || RC == 42) )); then RC=$status; fi'
            '  DONE=$((DONE + 1))'
            '  echo "[$DONE/$TOTAL] ${PIDS[$finished]:-suite} (exit $status)"'
            '  unset "PIDS[$finished]"'
            '}'
            'for s in "${SUITES[@]}"; do'
            '  while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do'
            '    wait_one'
            '  done'
            '  run_one "$s" &'
            '  PIDS[$!]="$s"'
            'done'
            'while [ "${#PIDS[@]}" -gt 0 ]; do'
            '  wait_one'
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
        $progress = New-ValgrindProgress $label $layout.TotalCases $suiteCount $false
        $rc = Invoke-Streamed $cmd $log $label -NoCounts -ProgressLine $progress
        $reports = $layout.Suites | ForEach-Object { "$t.$($_.Name).xml" }
    } else {
        $totalCases = if ($layout) { $layout.TotalCases } else { 0 }
        $qt = $t -eq 'qt_tests'
        if ($qt) {
            $listed = Get-WslOutput "-d $WslDistro --exec env QT_QPA_PLATFORM=offscreen `"$bin`" -functions"
            if ($listed.Code -eq 0) {
                $totalCases = @($listed.Lines -match '^\w+\(\)$').Count
            }
        }
        $unit = if ($qt) { 'functions' } else { 'cases' }
        Write-Host "$label$(if ($totalCases -gt 0) { " ($totalCases $unit)" })" -ForegroundColor Cyan
        $xmlFile = "$xmlOutWsl/$t.xml"
        $testArgs = if ($qt) { ' -v1' } else { ' --log_level=test_suite' }
        $cmd = "$($ctx.WslCmd) env $testEnv " +
               "$memcheck --xml-file=`"$xmlFile`" `"$bin`"$testArgs"
        Add-LogLine $log "# Command: $cmd"
        $progress = New-ValgrindProgress $label $totalCases 0 $qt
        $rc = Invoke-Streamed $cmd $log $label -NoCounts -ProgressLine $progress
        $reports = @("$t.xml")
    }
    $findings = 0
    foreach ($report in $reports) {
        $path = Join-Path $xmlOutWin $report
        $xml = if (Test-Path -LiteralPath $path -PathType Leaf) { [IO.File]::ReadAllText($path, $Utf8) } else { '' }
        $findings += ([regex]::Matches($xml, '<error>')).Count
        if (!$xml.Contains('<state>FINISHED</state>')) {
            Write-Host "  Missing or incomplete Valgrind report: $report" -ForegroundColor Red
            Add-LogLine $log "# Missing or incomplete Valgrind report: $report"
            if ($rc -in 0,42) { $rc = 1 }
        }
    }
    Add-LogLine $log "# Exit code: $rc"
    if ($rc -ne 0 -and $overallRc -in 0,42) { $overallRc = $rc }
    $RunResult.Findings += $findings
    if ($rc -ne 0 -and ($rc -ne 42 -or !$findings)) {
        $RunResult.TechnicalFailure = $true
        Write-Host "  Technical failure in ${t} (exit code $rc). Findings recorded: $findings" -ForegroundColor Red
    } else {
        $color = if ($findings -gt 0) { 'Yellow' } else { 'Green' }
        Write-Host "  Valgrind findings for ${t}: $findings (exit code $rc)" -ForegroundColor $color
    }
}

Add-LogLine $log "`r`n# End: $(Get-Stamp)"
Write-RunEnd $overallRc ($logs | ForEach-Object { "Log: $_" })
exit $overallRc
