# Run with Windows PowerShell 5.1 and PowerShell 7 on Windows. No analysis tools are needed.
$ErrorActionPreference = 'Stop'
$hostExe = (Get-Process -Id $PID).Path
$root = Join-Path ([IO.Path]::GetTempPath()) ('scantailor-run-' + [guid]::NewGuid().ToString('N'))
$analysis = Join-Path $root 'analysis'
try {
    New-Item -ItemType Directory -Path "$analysis\windows", "$root\support" | Out-Null
    Copy-Item -LiteralPath "$PSScriptRoot\..\run.ps1" -Destination $analysis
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
    if ($failures.Count) { throw ($failures -join [Environment]::NewLine) }
} finally {
    if ((Test-Path -LiteralPath $root) -and (Resolve-Path -LiteralPath $root).Path -eq $root) {
        Remove-Item -LiteralPath $root -Recurse -Force
    }
}
