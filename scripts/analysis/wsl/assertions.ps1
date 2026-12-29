<#
.SYNOPSIS
  Run 17: Build with optimizations and C/C++ assertions in WSL and run all tests.
.PARAMETER SkipBuild
  Reuse the last assertion build without rebuilding changed sources.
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
$buildDir = "$($ctx.BuildBase)/gcc-assertions"
$header = (Get-WslHeader $ctx) + @("# Build directory: $buildDir")
$intro = @('Run all tests with C/C++ assertions enabled (RelWithDebInfo, ENABLE_ASSERTIONS=ON).')
if ($SkipBuild) {
    $check = Get-WslOutput "-d $WslDistro --exec grep -Fx ENABLE_ASSERTIONS:BOOL=ON `"$buildDir/CMakeCache.txt`""
    if ($check.Code -ne 0) { throw "No assertion build in $buildDir. Run without -SkipBuild first." }
    $intro += "Reuse the existing build in $buildDir."
} else {
    $intro += "Delete and rebuild $buildDir with $($ctx.Jobs) compile jobs."
}
if (-not (Confirm-Run 'Analysis: assertions in WSL' $intro "$OutDir\17-assertions-*.log")) { exit 1 }
New-Item -ItemType Directory -Force $OutDir | Out-Null

$logs = @()
if (-not $SkipBuild) {
    $log = "$OutDir\17-assertions-build.log"
    $logs += $log
    New-Log $log '17: GCC with assertions (RelWithDebInfo)' $header
    $rc = Invoke-WslBuild -Ctx $ctx -Log $log -BuildDir $buildDir -ExtraCmake '-DENABLE_ASSERTIONS=ON'
    if ($rc -ne 0) { Write-RunEnd $rc @("Log: $log"); exit $rc }
}

$log = "$OutDir\17-assertions-tests.log"
$logs += $log
New-Log $log '17: All tests with assertions (ctest -V)' $header
$test = "$($ctx.WslCmd) env BOOST_TEST_COLOR_OUTPUT=no ctest --test-dir `"$buildDir`" -j $($ctx.Jobs) -V --timeout 3600"
Add-LogLine $log "# Tests: $test`r`n"
$rc = Invoke-Streamed $test $log 'Running tests with assertions' -NoCounts
Add-LogLine $log "`r`n# Tests exit code: $rc (non-zero if any test failed)"
Add-LogLine $log "# End: $(Get-Stamp)"
Write-CTestResult $log $rc $RunResult
Write-RunEnd $rc ($logs | ForEach-Object { "Log: $_" })
exit $rc
