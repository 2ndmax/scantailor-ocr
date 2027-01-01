# Run with Windows PowerShell 5.1 and PowerShell 7 on Windows. No analysis tools are needed.
$ErrorActionPreference = 'Stop'
$hostExe = (Get-Process -Id $PID).Path
$root = Join-Path ([IO.Path]::GetTempPath()) ('scantailor-run-' + [guid]::NewGuid().ToString('N'))
$analysis = Join-Path $root 'analysis'
try {
    New-Item -ItemType Directory -Path "$analysis\windows", "$root\support" | Out-Null
    Copy-Item -LiteralPath "$PSScriptRoot\..\run.ps1" -Destination $analysis
    Copy-Item "$PSScriptRoot\..\..\support\menu.ps1" "$root\support"
    # Real analysis scripts source common.ps1 and restore Stop even if the caller uses Continue.
    Set-Content -LiteralPath "$root\support\common.ps1" -Value '$ErrorActionPreference = "Stop"'
    $probe = @'
. "$PSScriptRoot\..\..\support\common.ps1"
cmd.exe /d /c "echo harmless-diagnostic 1>&2 & exit 0"
Write-Host 'reached-end'
'@
    $failures = @()
    foreach ($expected in 0, 2) {
        Set-Content -LiteralPath "$analysis\windows\fuzz.ps1" -Value @($probe, "exit $expected")
        # Capture diagnostics in the child process, without redirecting native stderr in PS 5.1.
        $stdout = "$root\out.txt"
        $stderr = "$root\err.txt"
        $process = Start-Process -FilePath $hostExe -WindowStyle Hidden -Wait -PassThru `
            -ArgumentList "-NoProfile -ExecutionPolicy Bypass -File `"$analysis\run.ps1`" -Run fuzz -Yes" `
            -RedirectStandardOutput $stdout -RedirectStandardError $stderr
        $output = [IO.File]::ReadAllText($stdout) + [IO.File]::ReadAllText($stderr)
        if ($process.ExitCode -ne $expected -or $output -notmatch 'reached-end' -or
            $output -notmatch 'harmless-diagnostic') {
            $failures += "Expected $expected, got $($process.ExitCode). Output: $output"
        }
    }
    # A successful last run must not mask an earlier failure in the group.
    New-Item -ItemType Directory "$analysis\wsl" | Out-Null
    Set-Content "$analysis\wsl\tsan.ps1" 'exit 1'
    Set-Content "$analysis\wsl\clazy.ps1" 'Write-Host "clazy completed"; exit 0'
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run tsan,clazy -Yes
    if ($LASTEXITCODE -ne 1 -or $output -notcontains 'clazy completed') {
        $failures += "Incorrect group result: $output"
    }
    # Metadata from this invocation must stay with its row, even across a repeated run.
    Set-Content "$analysis\windows\edg.ps1" 'param($RunResult) $RunResult.Known = 6; exit 0'
    Set-Content "$analysis\wsl\tsan.ps1" 'param($RunResult) $RunResult.FailedTests = 3; $RunResult.Reports = 360; exit 8'
    Set-Content "$analysis\wsl\gcc.ps1" 'exit 8'
    Set-Content "$analysis\wsl\valgrind.ps1" 'param($RunResult) $RunResult.Findings = 2; exit 42'
    New-Item -ItemType Directory "$analysis\support" | Out-Null
    Set-Content "$analysis\support\merge-findings.ps1" 'exit 0'
    Set-Content "$analysis\windows\msvc-zc-preprocessor.ps1" 'exit 0'
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run msvc-zc-preprocessor -Merge -Yes
    $header = [array]::IndexOf($output, 'Analysis summary')
    $longRun = $output[$header + 2]
    $merge = $output[$header + 3]
    if ($header -lt 0 -or $longRun -notmatch '^msvc-zc-preprocessor\s+Completed' -or
        $merge -notmatch '^merge\s+Completed' -or $longRun.IndexOf('Completed') -ne $merge.IndexOf('Completed') -or
        $longRun.Length -ne $merge.Length -or $output[$header + 4] -ne '' -or
        $output[$header + 5] -ne 'Technical failures: none') { throw "Misaligned summary: $output" }
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run edg,tsan,gcc,valgrind,clazy -Merge -Yes
    if ($LASTEXITCODE -ne 1) { throw 'Test failure was masked' }
    foreach ($pattern in '^edg\s+6 known diagnostics', '^tsan\s+3 tests failed.*360 reports',
            '^clazy\s+Completed\s+\d+:\d\d:\d\d', '^merge\s+Completed', '^Technical failures: gcc$',
            '^Known diagnostics: edg$', '^Failed tests \(CTest\): tsan \(3\)$', '^valgrind\s+2 findings') {
        if (!($output -match $pattern)) { throw "Missing $pattern in $output" }
    }
    if ($output -notcontains 'Result: technical failure or abort (exit code 1).') { throw "Mixed: $output" }
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run tsan,valgrind,clazy -Yes
    if ($LASTEXITCODE -ne 1 -or $output -notcontains 'Technical failures: none' -or
        $output -notcontains 'Result: completed with findings (exit code 1).') { throw "Findings: $output" }
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run edg -Yes
    if ($LASTEXITCODE -or $output -notcontains 'Technical failures: none') { throw "Known EDG: $output" }
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run tsan -Yes
    if ($LASTEXITCODE -ne 1 -or $output -notcontains 'Technical failures: none') { throw "CTest: $output" }
    Set-Content "$analysis\wsl\tsan.ps1" 'param($RunResult) $RunResult.FailedTests = 1; $RunResult.Reports = 1; exit 8'
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run tsan -Yes
    if ($LASTEXITCODE -ne 1 -or !($output -match '^tsan\s+1 test failed, 1 report')) { throw "Singular: $output" }
    Set-Content "$analysis\wsl\coverage.ps1" 'param($RunResult) $RunResult.CoverageTable = @("Code coverage", "Lines 80%"); exit 0'
    $output = & $hostExe -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1" -Run coverage,clazy -Yes
    if ($LASTEXITCODE -or $output[-2] -ne 'Code coverage' -or $output[-1] -ne 'Lines 80%') {
        throw "Coverage table missing after last run: $output"
    }
    if ($failures.Count) { throw ($failures -join [Environment]::NewLine) }
} finally {
    if ((Test-Path -LiteralPath $root) -and (Resolve-Path -LiteralPath $root).Path -eq $root) {
        Remove-Item -LiteralPath $root -Recurse -Force
    }
}
