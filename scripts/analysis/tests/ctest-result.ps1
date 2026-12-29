$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\support\ctest-result.ps1"
$file = [IO.Path]::GetTempFileName()
try {
    function Check-CTest([string[]]$Lines, [int]$Code, [int]$Failures, [string]$Expected) {
        Set-Content -LiteralPath $file -Value $Lines
        $result = @{}
        $output = Write-CTestResult $file $Code $result 6>&1
        if ([int]$result.FailedTests -ne $Failures -or ($output -join ' ') -notmatch $Expected) {
            throw "Unexpected CTest status: $output"
        }
    }
    Check-CTest '96% tests passed, 3 tests failed out of 80' 8 3 '77 passed, 3 failed.*exit code 8'
    Check-CTest '100% tests passed, 0 tests failed out of 80' 0 0 '80 passed, 0 failed'
    Check-CTest @('1/2 Test #1: optional .... ***Skipped 0.01 sec','100% tests passed, 0 tests failed out of 2') 0 0 '1 passed, 0 failed, 1 skipped'
    Check-CTest '8: 96% tests passed, 3 tests failed out of 80' 8 0 'no complete'
    Check-CTest 'Error: build directory missing' 8 0 'no complete'
} finally { Remove-Item -LiteralPath $file }
