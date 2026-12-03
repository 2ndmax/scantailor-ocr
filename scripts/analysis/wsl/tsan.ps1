<#
.SYNOPSIS
  Run 13: ThreadSanitizer (TSan) in WSL (Ubuntu 24.04) - detects data races and lock-order
  inversions across all unit and integration tests.

.DESCRIPTION
  Builds ScanTailor OCR with GCC and -fsanitize=thread in ~/scantailor-ocr-build/gcc-tsan, then
  runs all tests with ctest -V. Reports go to 13-tsan-tests.log ("WARNING: ThreadSanitizer: ...")
  and are merged by merge-findings.ps1.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\tsan.ps1

.PARAMETER SkipBuild
  Reuse the existing TSan build and only run the tests.

.PARAMETER OutDir
  Where the logs go. Default: results in scripts\analysis.

.PARAMETER Yes
  Start without asking.
#>
param(
    [switch]$SkipBuild,
    [string]$OutDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\..\support\wsl-common.ps1"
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
    $intro += 'With -SkipBuild the existing TSan build is used and only the tests run.'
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
Write-Host 'Running tests under ThreadSanitizer' -ForegroundColor Cyan
# setarch x86_64 -R disables ASLR for ctest and all spawned test processes: on Linux 6.6+ /
# Ubuntu 24.04 (vm.mmap_rnd_bits=32), GCC 13's libtsan otherwise aborts with "unexpected memory mapping".
$testJobs = [math]::Max(1, [int][math]::Floor($ctx.Jobs / 2))
$test = "$($ctx.WslCmd) setarch x86_64 -R env TSAN_OPTIONS=$tsanOptions BOOST_TEST_COLOR_OUTPUT=no ctest --test-dir `"$buildDir`" -j $testJobs -V --timeout 3600"
Add-LogLine $log "# Tests: $test`r`n"
$rc = Invoke-Streamed $test $log "Running tests (TSan, -j $testJobs)" -NoCounts
Add-LogLine $log "`r`n# Tests exit code: $rc (non-zero if any test failed)"
Add-LogLine $log "# End: $(Get-Stamp)"
$text = [IO.File]::ReadAllText($log, $Utf8)
$reports = ([regex]::Matches($text, 'WARNING: ThreadSanitizer:')).Count
Write-Host "ThreadSanitizer reports: $reports"
Write-RunEnd $rc ($logs | ForEach-Object { "Log: $_" })
exit $rc
