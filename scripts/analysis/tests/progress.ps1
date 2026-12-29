# Replay a build without starting a compiler.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\..\support\common.ps1"
function Test-Stream([string[]]$Lines, [int]$ExitCode, [hashtable]$Options) {
    $file = [IO.Path]::GetTempFileName()
    $log = [IO.Path]::GetTempFileName()
    try {
        [IO.File]::WriteAllLines($file, $Lines, $Utf8)
        $output = @(Invoke-Streamed "type `"$file`" & exit /b $ExitCode" $log @Options 6>&1)
        if ($output[-1] -ne $ExitCode) { throw 'Incorrect exit code' }
        if (Compare-Object $Lines (Get-Content $log)) { throw 'Changed raw log' }
        return $output -join ' '
    } finally {
        Remove-Item -LiteralPath $file, $log
    }
}
$lines = '[755/757] Building CXX object main.cpp.o', '[756/757] Linking CXX executable color_detect'
$failed = Test-Stream $lines 1 @{Activity='Building'}
if ($failed -notmatch '\[756/757\] 99% Linking color_detect' -or $failed -match '100%') { throw $failed }
$ok = Test-Stream $lines 0 @{Activity='Building'}
if ($ok -notmatch 'Build completed successfully. 100%' -or $ok -match '757/757') { throw $ok }
$vg = Test-Stream @('start', 'other output') 0 @{
    Activity = 'Valgrind'
    NoCounts = $true
    ProgressLine = { param($Line) if ($Line -eq 'start') { return 'Cases 1/2' } }
}
if ($vg -notmatch 'Cases 1/2') { throw $vg }
