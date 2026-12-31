# Exercise the reports through the public merge script, without installed analysis tools.
$ErrorActionPreference = 'Stop'
$dir = Join-Path ([IO.Path]::GetTempPath()) ("test-findings-" + [guid]::NewGuid())
$source = Join-Path (Resolve-Path "$PSScriptRoot\..\..\..").Path 'src\core\tests\Example.cpp'
function Merge-Logs {
    & "$PSScriptRoot\..\support\merge-findings.ps1" -AnalysisDir $dir -Yes *> $null
    Import-Csv "$dir\findings.csv" -Delimiter ';'
}
function Check($condition, $why) {
    if (!$condition) { throw $why }
}
try {
    New-Item -ItemType Directory $dir | Out-Null
    Set-Content "$dir\07-ubsan-tests.log" @(
        '# ===== core_tests.exe --log_level=test_suite'
        'Running 929 test cases...'
        "${source}(602): Entering test case `"rollback`""
        'unknown location(0): fatal error: in "Cache/rollback": memory access violation at 0x12c'
        "${source}(642): last checkpoint"
        'Test is aborted'
        'Test is aborted'
        '*** 1 failure is detected in the test module "Master Test Suite"'
        '# Exit code: 201'
        '# Program end: now'
        '# ===== qt_tests.exe'
        'Totals: 4 passed, 0 failed, 0 skipped'
        '# Exit code: 0'
        '# End: now'
    )
    $rows = @(Merge-Logs)
    Check ($rows.Count -eq 1) 'Expected one aborted test despite repeated abort and summary lines'
    $row = $rows[0]
    Check ($row.Check -eq 'test-aborted' -and $row.Runs -eq '07' -and $row.Status -eq 'Review') 'Missing abort'
    Check ($row.File -eq 'src/core/tests/Example.cpp' -and $row.Line -eq 642) 'Lost last checkpoint'
    foreach ($s in 'core_tests.exe','Cache/rollback','memory access violation','201','07-ubsan-tests.log','checkpoint','1 of 929') {
        Check ($row.Message.Contains($s)) "Missing $s in CSV"
        Check ((Get-Content "$dir\findings.md" -Raw).Contains($s)) "Missing $s in Markdown"
    }

    Set-Content "$dir\07-ubsan-tests.log" @(
        '# ===== math_tests.exe'
        '# Start 1 of 3 failed while loading (exit code -1073741502); started again. Its stderr:'
        '*** No errors detected'
        '# Exit code: 0'
        '# ===== core_tests.exe'
        "${source}(12): error: in `"Suite/first`": check failed"
        "${source}(12): error: in `"Suite/second`": another failure"
        '*** 2 failures are detected in the test module "Master Test Suite"'
        '# Exit code: 201'
        '# ===== qt_tests.exe'
        'FAIL!  : DialogTest::save() expected a | b'
        "   Loc: [$source(55)]"
        'Totals: 5 passed, 1 failed, 0 skipped'
        '# Exit code: 1'
        '# End: now'
    )
    Set-Content "$dir\12-assertions-tests.log" @(
        '   Start  1: core_tests'
        '   Start  2: cli_project'
        "1: ${source}(31): error: in `"Suite/other`": failed"
        '1/3 Test #2: cli_project ....***Timeout 2.00 sec'
        '2/3 Test #1: core_tests .....***Failed 0.02 sec'
        '3/3 Test #3: optional .......***Skipped 0.01 sec'
        '33% tests passed, 2 tests failed out of 3'
        '# Tests exit code: 8 (non-zero if any test failed)'
        '# End: now'
    )
    Set-Content "$dir\16-coverage-tests.log" @('1/1 Test #1: cli_only ....***Failed 1.0 sec',
        '0% tests passed, 1 tests failed out of 1','# Tests exit code: 8','# End: now')
    Set-Content "$dir\09-appverif-lowres.log" @('# ===== low.exe','# Exit code: 1','# End: now')
    Set-Content "$dir\15-valgrind-tests.log" @('# ===== vg_test','*** No errors detected','# Exit code: 42','# End: now')
    $rows = @(Merge-Logs)
    Check ($rows.Count -eq 6) "Expected 6 distinct failures, got $($rows.Count)"
    Check (@($rows | Where-Object Line -eq 12).Count -eq 2) 'Same-line test cases were merged'
    Check (@($rows | Where-Object { $_.Line -eq 55 -and $_.Message -match 'DialogTest::save' }).Count -eq 1) 'Qt location'
    Check (@($rows | Where-Object { $_.Check -eq 'test-timeout' -and $_.Message -match 'cli_project' }).Count -eq 1) 'CTest timeout'
    Check (@($rows | Where-Object Runs -eq '16').Count -eq 1) 'Coverage CTest failure'

    Set-Content "$dir\07-ubsan-tests.log" @('# ===== one.exe','# Exit code: -1073741819',
        '# NOT RUN: one.exe printed no test summary','# ===== two.exe','# TIMEOUT after 60 minutes',
        '# Exit code: 1','# NOT RUN: two.exe printed no test summary','# ===== three.exe','Running 3 test cases...')
    Set-Content "$dir\12-assertions-tests.log" @('# Tests exit code: 8','# End: now')
    Set-Content "$dir\16-coverage-tests.log" @('100% tests passed, 0 tests failed out of 5','# Tests exit code: 0','# End: now')
    Set-Content "$dir\10-mcp.log" @('FAILED tests/test_a.py::test_a - failed','FAILED tests/test_a.py::test_b - failed',
        '# pytest exit code: 1','# End: now')
    $rows = @(Merge-Logs)
    Check ($rows.Count -eq 6) "Missing or duplicate fallback diagnostics ($($rows.Count))"
    foreach ($name in 'one.exe','two.exe','three.exe','CTest','test_a.py::test_a','test_a.py::test_b') {
        Check (@($rows | Where-Object { $_.Message.Contains($name) }).Count -eq 1) "Expected one finding for $name"
    }

    Set-Content "$dir\07-ubsan-tests.log" @('# ===== qt_tests.exe','Totals: 1 passed, 1 failed, 0 skipped',
        '# Exit code: 0','# ===== core_tests.exe','*** 1 failure is detected','# Exit code: 201','# End: now')
    Set-Content "$dir\12-assertions-tests.log" @('   Start  1: interrupted')
    Set-Content "$dir\15-valgrind-tests.log" @('# NOT RUN: absent (binary not found)','# End: now')
    Set-Content "$dir\10-mcp.log" @('# Step: pytest -v --tb=short')
    $rows = @(Merge-Logs)
    Check ($rows.Count -eq 5) 'Summary-only failure, missing program or truncated log not reported'
    Check (@($rows | Where-Object Check -eq 'test-aborted').Count -eq 2) 'Expected interrupted CTest and pytest'
    Check (@($rows | Where-Object Check -eq 'test-not-run').Count -eq 1) 'Expected missing program'

    Set-Content "$dir\13-tsan-tests.log" '# CTest was not started. See 13-tsan-check-failure.txt.'
    Set-Content "$dir\09-appverif-tests.log" @('# ===== core_tests.exe','# Exit code: c0000005','# End: now')
    $rows = @(Merge-Logs)
    Check (@($rows | Where-Object { $_.Runs -eq '13' -and $_.Check -eq 'test-not-run' }).Count -eq 1) 'TSan preflight'
    Check (@($rows | Where-Object { $_.Runs -eq '09' -and $_.Check -eq 'test-aborted' }).Count -eq 1) 'Verifier crash'
    Remove-Item -LiteralPath "$dir\13-tsan-tests.log","$dir\09-appverif-tests.log"

    Set-Content "$dir\07-ubsan-tests.log" @('# ===== core_tests.exe','*** No errors detected','# Exit code: 0','# End: now')
    Set-Content "$dir\12-assertions-tests.log" @('1/2 Test #1: skipped ...***Skipped 0.00 sec',
        '2/2 Test #2: okay .... Passed 0.02 sec','100% tests passed, 0 tests failed out of 2','# End: now')
    Set-Content "$dir\10-mcp.log" @('# pytest exit code: 0','# End: now')
    Set-Content "$dir\15-valgrind-tests.log" @('# ===== example','# Exit code: 0','# End: now')
    Check (@(Merge-Logs).Count -eq 0) 'Passing or skipped tests produced findings'
    Check (!(Get-Content "$dir\findings.md" -Raw).Contains('## Failed or incomplete tests')) 'Stale failure section'
    Write-Host 'Test failure reporting passed.'
} finally {
    Remove-Item -LiteralPath $dir -Recurse -Force
}
