<#
.SYNOPSIS
  Run 13: ThreadSanitizer (TSan) in WSL (Ubuntu 26.04) - detects data races and lock-order
  inversions across all unit and integration tests.

.DESCRIPTION
  Builds ScanTailor OCR with GCC and -fsanitize=thread in ~/scantailor-ocr-build/gcc-tsan, then
  checks the TSan runtime and runs all tests with ctest -V. Reports go to 13-tsan-tests.log
  ("WARNING: ThreadSanitizer: ...") and are merged by merge-findings.ps1.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\tsan.ps1

.PARAMETER SkipBuild
  Reuse the existing application build. Always rebuild and run the runtime checks.

.PARAMETER OutDir
  Where the logs go. Default: results in scripts\analysis.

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
if (-not $OutDir) { $OutDir = $ResultsDir }

$ctx = Initialize-WslContext
$buildDir = "$($ctx.BuildBase)/gcc-tsan"
$tsanFlags = '-fsanitize=thread -fno-omit-frame-pointer -D_GLIBCXX_ASSERTIONS'
$tsanOptions = 'halt_on_error=0:second_deadlock_stack=1'
$header = Get-WslHeader $ctx 'g++ --version'

$intro = @(
    "Builds ScanTailor OCR with GCC ThreadSanitizer in WSL ($WslDistro) and runs all tests"
    'to detect data races and deadlocks.'
)
if ($SkipBuild) {
    if ((Get-WslOutput "-d $WslDistro --exec test -f `"$buildDir/CMakeCache.txt`"").Code -ne 0) {
        throw "$buildDir holds no build: run without -SkipBuild first."
    }
    $intro += 'With -SkipBuild the existing TSan build is used for the checks and tests.'
} else {
    $intro += "$($ctx.Jobs) compile jobs at once ($($ctx.Cores) cores, $($ctx.MemGb) GB memory in WSL)."
    $intro += "Build directory (in WSL, deleted first): $buildDir"
}
if (-not (Confirm-Run 'Analysis: ThreadSanitizer (TSan) in WSL' $intro "$OutDir\13-tsan-*.log")) {
    Write-Host 'Not started.'
    exit 1
}
New-Item -ItemType Directory -Force $OutDir | Out-Null

$logs = @()
if (-not $SkipBuild) {
    $log = "$OutDir\13-tsan-build.log"
    $logs += $log
    New-Log $log '13: GCC with ThreadSanitizer (RelWithDebInfo)' ($header + @(
        "# Build directory: $buildDir"
        "# CFLAGS/CXXFLAGS: $tsanFlags"
    ))
    Write-Host ''
    Write-Host 'Building with ThreadSanitizer' -ForegroundColor Cyan
    $rc = Invoke-WslBuild -Ctx $ctx -Log $log -BuildDir $buildDir -CxxFlags $tsanFlags -ExtraCmake '-DENABLE_CODE_ANALYSIS=OFF' -LdFlags '-fsanitize=thread' -DisableAslr
    if ($rc -ne 0) { Write-RunEnd $rc @("Log: $log"); exit $rc }
}

$log = "$OutDir\13-tsan-tests.log"
$logs += $log
New-Log $log '13: ThreadSanitizer, all tests (ctest -V)' ($header + @(
    "# Build directory: $buildDir"
    "# TSAN_OPTIONS: $tsanOptions"
))
Write-Host ''
Write-Host 'Checking ThreadSanitizer thread joins and race detection' -ForegroundColor Cyan
$support = ConvertTo-WslPath "$PSScriptRoot\support"
$shim = "$buildDir/libtsan_clockjoin_shim.so"
$probe = "$buildDir/tsan_clockjoin_check"
$checkFailurePath = Join-Path $OutDir '13-tsan-check-failure.txt'
# Only the probe and CTest (including test children) get the preload. Never instrument the shim.
$testEnv = "setarch x86_64 -R env LD_PRELOAD=$shim TSAN_OPTIONS=$tsanOptions"
function Invoke-TsanCheck([string]$Step, [string]$Command, [switch]$ExpectRace) {
    $result = Get-WslOutput "-d $WslDistro --exec $Command"
    $output = $result.Lines -join "`n"
    $ok = $result.Code -eq 0 -and -not $output.Contains('WARNING: ThreadSanitizer:')
    if ($ExpectRace) {
        # A TSan internal CHECK can also exit with 66. Require our own race and normal completion.
        $ok = $result.Code -eq 66 -and $output.Contains('clockjoin check completed') -and
              $output -match 'SUMMARY: ThreadSanitizer: data race .*tsan_clockjoin_check\.c:' -and
              -not $output.Contains('CHECK failed')
    }
    Add-LogLine $log "# ${Step}: exit $($result.Code), passed=$ok"
    if (-not $ok) {
        # Keep diagnostics from the deliberate race out of the findings parser.
        Set-Content -LiteralPath $checkFailurePath -Value $output -Encoding UTF8
        Add-LogLine $log "# CTest was not started. See 13-tsan-check-failure.txt."
        throw "ThreadSanitizer check failed: $Step"
    }
}
Invoke-TsanCheck 'Build clockjoin helper' "gcc -O2 -fPIC -shared `"$support/tsan_clockjoin_shim.c`" -o $shim -ldl -pthread"
Invoke-TsanCheck 'Build TSan probe' "gcc -g -O1 -fsanitize=thread `"$support/tsan_clockjoin_check.c`" -o $probe -pthread"
Invoke-TsanCheck 'Thread reuse' "timeout 30 $testEnv $probe"
Invoke-TsanCheck 'Deliberate race' "timeout 30 $testEnv $probe --race" -ExpectRace
if (Test-Path -LiteralPath $checkFailurePath -PathType Leaf) {
    Remove-Item -LiteralPath $checkFailurePath
}

Write-Host 'Running tests under ThreadSanitizer' -ForegroundColor Cyan
$testJobs = [math]::Max(1, [int][math]::Floor($ctx.Jobs / 2))
$test = "$($ctx.WslCmd) $testEnv BOOST_TEST_COLOR_OUTPUT=no ctest --test-dir `"$buildDir`" -j $testJobs -V --timeout 3600"
Add-LogLine $log "# Tests: $test`r`n"
$rc = Invoke-Streamed $test $log "Running tests (TSan, -j $testJobs)" -NoCounts
Add-LogLine $log "`r`n# Tests exit code: $rc (non-zero if any test failed)"
Add-LogLine $log "# End: $(Get-Stamp)"
$text = [IO.File]::ReadAllText($log, $Utf8)
$reports = ([regex]::Matches($text, 'WARNING: ThreadSanitizer:')).Count
$RunResult.Reports = $reports
Write-Host "ThreadSanitizer reports: $reports"
Write-CTestResult $log $rc $RunResult
Write-RunEnd $rc ($logs | ForEach-Object { "Log: $_" })
exit $rc
