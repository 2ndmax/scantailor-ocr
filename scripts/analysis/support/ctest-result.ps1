# A CTest exit code alone cannot distinguish failed tests from a broken invocation.
function Write-CTestResult([string]$Log, [int]$Code, [hashtable]$RunResult) {
    $skipped = 0
    $total = 0
    foreach ($line in [IO.File]::ReadLines($Log)) {
        if ($line -match '^\s*\d+/\d+\s+Test\s+#\d+:.*\*\*\*Skipped\b') { $skipped++ }
        if ($line -match '^\s*\d+% tests passed, (\d+) tests failed out of (\d+)\s*$') {
            $failed = [int]$Matches[1]
            $total = [int]$Matches[2]
        }
    }
    if (!$total -or $failed + $skipped -gt $total) {
        Write-Host "CTest: no complete test summary (exit code $Code)." -ForegroundColor Yellow
        return
    }
    $passed = $total - $failed - $skipped
    Write-Host "CTest: $total tests, $passed passed, $failed failed, $skipped skipped (exit code $Code)."
    if ($failed -gt 0 -and $Code -eq 8) { $RunResult.FailedTests = $failed }
}
