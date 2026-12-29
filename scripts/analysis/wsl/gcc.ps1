<#
.SYNOPSIS
  Run 12: GCC in WSL (Ubuntu 26.04) - strict warnings, -fanalyzer, and UBSan + ASan +
  _GLIBCXX_ASSERTIONS while all tests run.

.DESCRIPTION
  Builds the project with GCC in WSL in ~/scantailor-ocr-build from the sources in this repository:
    a) strict warnings: -DENABLE_CODE_ANALYSIS=ON plus GCC-only warnings -> 12-gcc-warnings.log
    b) static analyzer: -fanalyzer (unless -SkipAnalyzer)                -> 12-gcc-analyzer.log
    c) sanitizers: -fsanitize=address,undefined -D_GLIBCXX_ASSERTIONS    -> 12-gcc-sanitizers-build.log
       and runs all tests with ctest -V                                  -> 12-gcc-tests.log
  merge-findings.ps1 reads all logs.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\gcc.ps1

.PARAMETER SkipBuild
  Reuse the sanitizer build and only run the tests.

.PARAMETER WithAnalyzer
  Also run a separate GCC -fanalyzer build (builds without tests
  and single-threaded to avoid high RAM usage).

.PARAMETER OutDir
  Where the logs go. Default: results in scripts\analysis.

.PARAMETER Yes
  Start without asking.
#>
param(
    [switch]$SkipBuild,
    [switch]$WithAnalyzer,
    [string]$OutDir = '',
    [switch]$Yes,
    [hashtable]$RunResult = @{}
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\..\support\wsl-common.ps1"
. "$PSScriptRoot\..\support\ctest-result.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }

$ctx = Initialize-WslContext
$warningsDir = "$($ctx.BuildBase)/gcc-warnings"
$analyzerDir = "$($ctx.BuildBase)/gcc-analyzer"
$sanitizersDir = "$($ctx.BuildBase)/gcc-sanitizers"

$warningFlags = '-Wnull-dereference -Wduplicated-cond -Wduplicated-branches -Wlogical-op'
$analyzerFlags = '-fanalyzer -Wno-analyzer-too-complex'
$sanitizerFlags = '-fsanitize=address,undefined -fsanitize-recover=address -fno-omit-frame-pointer -D_GLIBCXX_ASSERTIONS'
$ubsanOptions = 'print_stacktrace=1:report_error_type=1:halt_on_error=0'
$asanOptions = 'halt_on_error=0:detect_leaks=1:handle_abort=1'
$header = Get-WslHeader $ctx 'g++ --version'

$intro = @(
    "Builds with GCC in WSL ($WslDistro): strict warnings, $(if ($WithAnalyzer) { '-fanalyzer, ' } else { '' })and"
    'UBSan + ASan + LSan + _GLIBCXX_ASSERTIONS, then runs all tests with ctest -V.'
)
if ($SkipBuild) {
    if ((Get-WslOutput "-d $WslDistro --exec test -f `"$sanitizersDir/CMakeCache.txt`"").Code -ne 0) {
        throw "$sanitizersDir holds no build: run without -SkipBuild first."
    }
    $intro += 'With -SkipBuild the existing sanitizer build is used and only the tests run.'
} else {
    $intro += "$($ctx.Jobs) compile jobs at once ($($ctx.Cores) cores, $($ctx.MemGb) GB memory in WSL)."
    $intro += "Build directories (in WSL, deleted first): $($ctx.BuildBase)/gcc-*"
}
if (-not (Confirm-Run 'Analysis: GCC in WSL' $intro "$OutDir\12-gcc-*.log")) {
    Write-Host 'Not started.'
    exit 1
}
New-Item -ItemType Directory -Force $OutDir | Out-Null

$totalSteps = if ($SkipBuild) { 1 } elseif ($WithAnalyzer) { 4 } else { 3 }
$stepNo = 0
$logs = @()
if (-not $SkipBuild) {
    $stepNo++
    $log = "$OutDir\12-gcc-warnings.log"
    $logs += $log
    New-Log $log '12: GCC, strict warnings (RelWithDebInfo, ENABLE_CODE_ANALYSIS)' ($header + @(
        "# Build directory: $warningsDir"
        "# CFLAGS/CXXFLAGS: $warningFlags"
    ))
    Write-Host ''
    Write-Host "Step $stepNo/${totalSteps}: Build with strict warnings" -ForegroundColor Cyan
    $rc = Invoke-WslBuild -Ctx $ctx -Log $log -BuildDir $warningsDir -CxxFlags $warningFlags -ExtraCmake '-DENABLE_CODE_ANALYSIS=ON'
    if ($rc -ne 0) { Write-RunEnd $rc @("Log: $log"); exit $rc }

    if ($WithAnalyzer) {
        $stepNo++
        $log = "$OutDir\12-gcc-analyzer.log"
        $logs += $log
        New-Log $log '12: GCC, static analyzer (-fanalyzer, without tests)' ($header + @(
            "# Build directory: $analyzerDir"
            "# CFLAGS/CXXFLAGS: $analyzerFlags"
        ))
        Write-Host ''
        Write-Host "Step $stepNo/${totalSteps}: Build with GCC -fanalyzer" -ForegroundColor Cyan
        $rc = Invoke-WslBuild -Ctx $ctx -Log $log -BuildDir $analyzerDir -CxxFlags $analyzerFlags -ExtraCmake '-DENABLE_CODE_ANALYSIS=OFF -DBUILD_TESTS=OFF' -MaxJobs 1
        if ($rc -ne 0) { Write-RunEnd $rc ($logs | ForEach-Object { "Log: $_" }); exit $rc }
    }

    $stepNo++
    $log = "$OutDir\12-gcc-sanitizers-build.log"
    $logs += $log
    New-Log $log '12: GCC with UBSan, ASan and _GLIBCXX_ASSERTIONS (RelWithDebInfo)' ($header + @(
        "# Build directory: $sanitizersDir"
        "# CFLAGS/CXXFLAGS: $sanitizerFlags"
    ))
    Write-Host ''
    Write-Host "Step $stepNo/${totalSteps}: Build with UBSan + ASan" -ForegroundColor Cyan
    $rc = Invoke-WslBuild -Ctx $ctx -Log $log -BuildDir $sanitizersDir -CxxFlags $sanitizerFlags -ExtraCmake '-DENABLE_CODE_ANALYSIS=OFF' -LdFlags '-fsanitize=address,undefined'
    if ($rc -ne 0) { Write-RunEnd $rc ($logs | ForEach-Object { "Log: $_" }); exit $rc }
}

$stepNo++
$log = "$OutDir\12-gcc-tests.log"
$logs += $log
New-Log $log '12: GCC with UBSan, ASan, LSan and _GLIBCXX_ASSERTIONS, all tests (ctest -V)' ($header + @(
    "# Build directory: $sanitizersDir"
    "# UBSAN_OPTIONS: $ubsanOptions"
    "# ASAN_OPTIONS: $asanOptions"
))
Write-Host ''
Write-Host "Step $stepNo/${totalSteps}: Run tests with sanitizers" -ForegroundColor Cyan
$test = "$($ctx.WslCmd) env UBSAN_OPTIONS=$ubsanOptions ASAN_OPTIONS=$asanOptions BOOST_TEST_COLOR_OUTPUT=no ctest --test-dir `"$sanitizersDir`" -j $($ctx.Jobs) -V --timeout 3600"
Add-LogLine $log "# Tests: $test`r`n"
$rc = Invoke-Streamed $test $log 'Running tests (UBSan/ASan/LSan)' -NoCounts
Add-LogLine $log "`r`n# Tests exit code: $rc (non-zero if any test failed)"
Add-LogLine $log "# End: $(Get-Stamp)"
$text = [IO.File]::ReadAllText($log, $Utf8)
$reports = ([regex]::Matches($text, 'runtime error:|ERROR: (Address|Leak)Sanitizer|Assertion .+ failed')).Count
Write-Host "Sanitizer reports and failed checks of the standard library: $reports"
Write-CTestResult $log $rc $RunResult
Write-RunEnd $rc ($logs | ForEach-Object { "Log: $_" })
exit $rc
