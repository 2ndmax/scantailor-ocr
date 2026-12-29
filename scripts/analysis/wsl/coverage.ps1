<#
.SYNOPSIS
  Run 16: Clang/LLVM source-based code coverage in WSL (Ubuntu 26.04) - measures line, region,
  function and branch coverage across all tests and writes both a text summary and an HTML report.

.DESCRIPTION
  Builds ScanTailor OCR with Clang (-fprofile-instr-generate -fcoverage-mapping) in
  ~/scantailor-ocr-build/clang-coverage, runs all tests with ctest -j, merges the .profraw files
  with llvm-profdata, and generates:
    - 16-coverage.log           (llvm-cov report table for src/, excluding tests/third_party)
    - 16-coverage-html\index.html (interactive source-annotated HTML coverage report)
    - 16-coverage-build.log     (CMake configure + build log)
    - 16-coverage-tests.log     (ctest -V output)

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\coverage.ps1

.PARAMETER SkipBuild
  Reuse the existing Clang coverage build and only re-run tests + report generation.

.PARAMETER OutDir
  Where the logs and HTML report go. Default: results in scripts\analysis.

.PARAMETER Yes
  Start without asking.
#>
param(
    [switch]$SkipBuild,
    [string]$OutDir = '',
    [switch]$Yes,
    [hashtable]$RunResult = @{}
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\..\support\wsl-common.ps1"
. "$PSScriptRoot\..\support\ctest-result.ps1"
. "$PSScriptRoot\..\support\coverage-console.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }

$ctx = Initialize-WslContext -RequireCoverageTools
$buildDir = "$($ctx.BuildBase)/clang-coverage"
$cliBin = "$buildDir/scantailor-ocr-cli"
$covFlags = '-O1 -g -fprofile-instr-generate -fcoverage-mapping'
$header = Get-WslHeader $ctx 'clang++ --version'

$intro = @(
    "Builds ScanTailor OCR with Clang source-based coverage in WSL ($WslDistro), runs all tests,"
    'and produces a text summary (16-coverage.log) plus an HTML report (16-coverage-html\index.html).'
)
if ($SkipBuild) {
    if ((Get-WslOutput "-d $WslDistro --exec test -f `"$buildDir/CMakeCache.txt`"").Code -ne 0) {
        throw "$buildDir holds no build: run without -SkipBuild first."
    }
    if ((Get-WslOutput "-d $WslDistro --exec test -f `"$cliBin`"").Code -ne 0) {
        throw "Expected CLI binary not found: $cliBin. Run without -SkipBuild to rebuild."
    }
    if ((Get-WslOutput "-d $WslDistro --exec test -x `"$cliBin`"").Code -ne 0) {
        throw "Expected CLI binary is not executable: $cliBin. Run without -SkipBuild to rebuild."
    }
    $intro += 'With -SkipBuild the existing coverage build is used and only tests + report run.'
} else {
    $intro += "$($ctx.Jobs) compile jobs at once ($($ctx.Cores) cores, $($ctx.MemGb) GB memory in WSL)."
    $intro += "Build directory (in WSL, deleted first): $buildDir"
}
if (-not (Confirm-Run 'Analysis: Clang/LLVM code coverage in WSL' $intro "$OutDir\16-coverage*.log")) {
    Write-Host 'Not started.'
    exit 1
}
New-Item -ItemType Directory -Force $OutDir | Out-Null

$logs = @()
if (-not $SkipBuild) {
    $buildLog = "$OutDir\16-coverage-build.log"
    $logs += $buildLog
    New-Log $buildLog '16: Clang with source-based code coverage' ($header + @(
        "# Build directory: $buildDir"
        "# CFLAGS/CXXFLAGS: $covFlags"
    ))
    Write-Host ''
    Write-Host 'Building with Clang code coverage' -ForegroundColor Cyan
    $extraCmake = '-DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DENABLE_CODE_ANALYSIS=OFF'
    $rc = Invoke-WslBuild -Ctx $ctx -Log $buildLog -BuildDir $buildDir -CxxFlags $covFlags `
        -ExtraCmake $extraCmake -LdFlags '-fprofile-instr-generate -fcoverage-mapping' -ExtraEnv 'LLVM_PROFILE_FILE=/dev/null'
    if ($rc -ne 0) { Write-RunEnd $rc @("Log: $buildLog"); exit $rc }
}

# Clean old profile data so -SkipBuild never mixes runs.
$profrawDir = "$buildDir/profraw"
$profdata = "$buildDir/coverage.profdata"
[void](Get-WslOutput "-d $WslDistro --exec rm -rf `"$profrawDir`" `"$profdata`"")
[void](Get-WslOutput "-d $WslDistro --exec mkdir -p `"$profrawDir`"")

$testLog = "$OutDir\16-coverage-tests.log"
$logs += $testLog
New-Log $testLog '16: Clang code coverage, all tests (ctest -V)' ($header + @(
    "# Build directory: $buildDir"
    "# LLVM_PROFILE_FILE: $profrawDir/%p-%m.profraw"
))
Write-Host ''
Write-Host 'Running tests with coverage instrumentation' -ForegroundColor Cyan
$testJobs = [math]::Max(1, [int][math]::Floor($ctx.Jobs / 2))
# Run ctest via a bash script so Windows cmd.exe (used by Invoke-Streamed) never strips %p-%m%.
$ctestScript = @"
#!/usr/bin/env bash
export LLVM_PROFILE_FILE="$profrawDir/%p-%m.profraw"
export QT_QPA_PLATFORM=offscreen
export BOOST_TEST_COLOR_OUTPUT=no
exec ctest --test-dir "$buildDir" -j $testJobs -V --timeout 1800
"@ -replace "`r`n", "`n"
$ctestScriptWin = Join-Path $OutDir '.run-ctest.sh'
$ctestScriptWsl = ConvertTo-WslPath $ctestScriptWin
[IO.File]::WriteAllText($ctestScriptWin, $ctestScript + "`n", $Utf8)
$test = "$($ctx.WslCmd) bash `"$ctestScriptWsl`""
Add-LogLine $testLog "# Tests: $test`r`n"
try {
    $testRc = Invoke-Streamed $test $testLog "Running tests (coverage, -j $testJobs)" -NoCounts
} finally {
    Remove-Item -LiteralPath $ctestScriptWin -Force -ErrorAction SilentlyContinue
}
Add-LogLine $testLog "`r`n# Tests exit code: $testRc (non-zero if any test failed)"
Add-LogLine $testLog "# End: $(Get-Stamp)"

# Merge raw profiles and collect all instrumented executables (tests + CLI).
Write-Host ''
Write-Host 'Generating llvm-cov report and HTML output' -ForegroundColor Cyan
$reportLog = "$OutDir\16-coverage.log"
$logs += $reportLog
$htmlDirWin = "$OutDir\16-coverage-html"
if (Test-Path -LiteralPath $htmlDirWin) { Remove-Item -LiteralPath $htmlDirWin -Recurse -Force }
New-Item -ItemType Directory -Force $htmlDirWin | Out-Null
$htmlDirWsl = ConvertTo-WslPath $htmlDirWin

$covScript = @"
#!/usr/bin/env bash
set -euo pipefail
shopt -s nullglob
profraws=("$profrawDir"/*.profraw)
if [ `${#profraws[@]} -eq 0 ]; then
  echo "No .profraw files were produced in $profrawDir." >&2
  exit 1
fi

cli_bin="$cliBin"
if [ ! -f "`$cli_bin" ]; then
  echo "Expected CLI binary not found: `$cli_bin" >&2
  exit 1
fi
if [ ! -x "`$cli_bin" ]; then
  echo "Expected CLI binary is not executable: `$cli_bin" >&2
  exit 1
fi

llvm-profdata merge -sparse "`${profraws[@]}" -o "$profdata"

bins=()
for f in "$buildDir"/*_tests; do
  if [ -x "`$f" ] && [ -f "`$f" ]; then
    bins+=("`$f")
  fi
done
bins+=("`$cli_bin")

obj_args=("`${bins[0]}")
for ((i=1; i<`${#bins[@]}; i++)); do
  obj_args+=(-object="`${bins[`$i]}")
done

ignore_re='(/tests/|/third_party/|_autogen/|/usr/)'
llvm-cov report "`${obj_args[@]}" -instr-profile="$profdata" -ignore-filename-regex="`$ignore_re" "$($ctx.Source)/src"
llvm-cov show "`${obj_args[@]}" -instr-profile="$profdata" -ignore-filename-regex="`$ignore_re" \
  -format=html -show-branches=percent -show-line-counts-or-regions -output-dir="$htmlDirWsl" "$($ctx.Source)/src"
"@ -replace "`r`n", "`n"

$covScriptWin = Join-Path $OutDir '.run-cov.sh'
$covScriptWsl = ConvertTo-WslPath $covScriptWin
[IO.File]::WriteAllText($covScriptWin, $covScript + "`n", $Utf8)
try {
    $covRes = Get-WslOutput "-d $WslDistro --exec bash `"$covScriptWsl`""
} finally {
    Remove-Item -LiteralPath $covScriptWin -Force -ErrorAction SilentlyContinue
}
$reportRc = $covRes.Code

New-Log $reportLog '16: Clang/LLVM code coverage report (src/)' ($header + @(
    "# Build directory: $buildDir"
    "# CLI binary: $cliBin"
    "# HTML report: $htmlDirWin\index.html"
    "# Tests exit code: $testRc"
))
Add-LogLine $reportLog ($covRes.Lines -join "`r`n")
Add-LogLine $reportLog "`r`n# Report exit code: $reportRc"
Add-LogLine $reportLog "# End: $(Get-Stamp)"

if ($reportRc -eq 0) {
    $totalLine = $covRes.Lines | Where-Object { $_ -match '^TOTAL\s' } | Select-Object -Last 1
    Write-CoverageProgress $totalLine $RunResult
    Write-Host "HTML report: $htmlDirWin\index.html" -ForegroundColor Cyan
} else {
    Write-Host 'llvm-cov report generation failed:' -ForegroundColor Red
    $covRes.Lines | Select-Object -Last 20 | ForEach-Object { Write-Host $_ }
}

$rc = if ($testRc -ne 0) { $testRc } else { $reportRc }
Write-CTestResult $testLog $testRc $RunResult
if ($reportRc -ne 0) { $RunResult.ReportFailed = $true }
Write-RunEnd $rc ($logs | ForEach-Object { "Log: $_" })
if (!$PSBoundParameters.ContainsKey('RunResult')) {
    foreach ($row in $RunResult.CoverageTable) { Write-Host $row }
}
exit $rc
