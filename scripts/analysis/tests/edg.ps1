# Replay the Ninja/EDG log contract without either executable.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\..\support\common.ps1"
$log = [IO.Path]::GetTempFileName()
$inputFile = [IO.Path]::GetTempFileName()
try {
    $known = '"D:\Qt6\QtCore/qrunnable.h", line 26: error #2422: defaulted default constructor cannot be constexpr because the corresponding implicitly declared default constructor would not be constexpr'
    $lines = @('[1/2] EDG a.cpp','FAILED: [code=2] e0001 ', $known,
        '1 error detected in the compilation of "a.cpp".','[2/2] EDG b.cpp',
        'ninja: build stopped: cannot make progress due to previous errors.')
    [IO.File]::WriteAllLines($inputFile, $lines, $Utf8)
    $out = @(Invoke-Streamed "type `"$inputFile`" & exit /b 2" $log EDG 6>&1)
    if (($out -join ' ') -notmatch '0 warnings, 1 errors?') { throw 'EDG diagnostics not counted' }
    . "$PSScriptRoot\..\support\edg-result.ps1"
    function Check-Edg([string[]]$Text, [bool]$Expected, [int]$Code = 2) {
        [IO.File]::WriteAllLines($log, $Text, $Utf8)
        $result = Get-EdgResult $log $Code @('a.cpp','b.cpp')
        if ($result.KnownOnly -ne $Expected) { throw "Unexpected EDG classification: $Text" }
    }
    # A shared source is compiled once per target.
    [IO.File]::WriteAllLines($log, ($lines -replace 'b.cpp','a.cpp'), $Utf8)
    if (!(Get-EdgResult $log 2 @('a.cpp','a.cpp')).KnownOnly) { throw 'Duplicate translation unit' }
    Check-Edg $lines $true
    Check-Edg $lines $false 1
    Check-Edg $lines[0..3] $false
    Check-Edg ($lines -replace 'b.cpp','a.cpp') $false
    Check-Edg ($lines -replace '2422','1111') $false
    Check-Edg ($lines -replace 'QtCore','project') $false
    Check-Edg ($lines -replace 'e0001','e0002') $false
    Check-Edg ($lines + 'FAILED: [code=2] e0002') $false
    Check-Edg ($lines + 'ninja: error: interrupted') $false
    Check-Edg ($lines + '"b.cpp", line 2: error #3: something else') $false
} finally {
    Remove-Item -LiteralPath $log, $inputFile
}
