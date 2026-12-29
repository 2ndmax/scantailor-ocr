# Exercise the generated Bash command without requiring a project build.
$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ("vg-" + [guid]::NewGuid())
New-Item -ItemType Directory $root | Out-Null
try {
    # Capture both command paths with fake Boost suites and no WSL dependency.
    New-Item -ItemType Directory "$root\wsl", "$root\support" | Out-Null
    Copy-Item "$PSScriptRoot\..\wsl\valgrind.ps1" "$root\wsl"
    Set-Content "$root\support\common.ps1" -Value @'
function Initialize-WslContext([switch]$RequireAnalysisTools) { @{Jobs=2; Cores=2; BuildBase='/tmp'} }
function Get-WslHeader {}
function Confirm-Run { return $true }
function Get-Stamp {}
function New-Log {}
function Add-LogLine {}
function Write-RunEnd {}
function ConvertTo-WslPath { return $args[0] }
function Get-WslOutput {
    $lines = @()
    if ($args[0] -like '*math_tests*--list_content*') { $lines = 1..11 | ForEach-Object { "suite$_*", '    example*' } }
    if ($args[0] -like '*foundation_tests*--list_content*') { $lines = 'suite*','    nested*','        first*','    second*' }
    if ($args[0] -like '*qt_tests*-functions*') { $lines = @('first()', 'second()') }
    if ($args[0] -match 'cp "([^"]+)"') { Copy-Item $Matches[1] "$PSScriptRoot\..\runner.sh" }
    @{Code=0; Lines=$lines}
}
function Invoke-Streamed($CommandLine, $Log, $Activity, [switch]$NoCounts, [scriptblock]$ProgressLine) {
    Add-Content "$PSScriptRoot\..\commands" $CommandLine
    if (!$ProgressLine) { throw 'No persistent progress' }
    $target = ($Activity -split ' ')[-1]
    $xml = "$root\15-valgrind\$target"
    $finished = '<state>FINISHED</state>'
    if ($Activity -match 'math_tests') {
        $null = & $ProgressLine 'Entering test case "one"'
        $null = & $ProgressLine 'Leaving test case "one"; testing time: 23us'
        $null = & $ProgressLine '[1/11] suite1'
        $null = & $ProgressLine 'Entering test suite "suite2"'
        $line = & $ProgressLine 'Entering test case "two"'
        if ($line -notmatch 'Suites 1/11.*Cases 1/11.*two') { throw "Parallel: $line" }
        foreach ($i in 1..11) { Set-Content "$xml.suite$i.xml" $finished }
        Set-Content "$xml.suite1.xml" "<error></error>$finished"
        if ($incomplete) { Set-Content "$xml.suite2.xml" '<state>RUNNING</state>' }
        return $suiteExit
    } elseif ($Activity -match 'foundation_tests') {
        $null = & $ProgressLine 'Entering test case "first"'
        $null = & $ProgressLine 'Leaving test case "first"'
        $line = & $ProgressLine 'Entering test case "second"'
        if ($line -notmatch 'Cases 1/2 50%.*second') { throw "Serial: $line" }
    } elseif ($Activity -match 'qt_tests') {
        $null = & $ProgressLine 'INFO   : Example::initTestCase() entering'
        $line = & $ProgressLine 'INFO   : Example::first() entering'
        if ($line -notmatch 'Functions started 1/2.*first' -or $CommandLine -notmatch ' -v1') { throw "Qt: $line" }
    } else {
        $line = & $ProgressLine 'Entering test case "one"'
        if ($line -notmatch 'Cases 0/\?.*one') { throw "Serial: $line" }
    }
    if ($target -eq 'core_tests') {
        Set-Content "$xml.xml" "<error></error>$finished"
        return 42
    }
    Set-Content "$xml.xml" $finished
    return 0
}
$Utf8 = New-Object Text.UTF8Encoding($false)
'@
    Set-Content "$root\support\wsl-common.ps1" ''
    $incomplete = $true
    foreach ($suiteExit in 137,42) {
        $result = @{}
        $output = & "$root\wsl\valgrind.ps1" -OutDir $root -SkipBuild -Yes -IncludeQtTests -RunResult $result 6>&1
        $expected = if ($suiteExit -eq 137) { 137 } else { 1 }
        if ($LASTEXITCODE -ne $expected -or !$result.TechnicalFailure -or $result.Findings -ne 2) {
            throw "Incomplete suite hidden by findings: $LASTEXITCODE"
        }
        if (!($output -match 'math_tests.suite2.xml')) { throw 'Incomplete report not identified' }
        if (!($output -match 'Technical failure in math_tests')) { throw 'Technical failure not identified' }
    }
    $incomplete = $false
    $result = @{}
    & "$root\wsl\valgrind.ps1" -OutDir $root -SkipBuild -Yes -IncludeQtTests -RunResult $result *> $null
    if ($LASTEXITCODE -ne 42 -or $result.TechnicalFailure -or $result.Findings -ne 2) {
        throw 'Completed findings incorrectly marked as a technical failure'
    }
    $runner = Get-Content "$root\runner.sh" -Raw
    if ($runner -notmatch 'valgrind .*--xml-file=.*--run_test=') { throw 'Broken Bash line continuation' }
    foreach ($cmd in @($runner, (Get-Content "$root\commands" -First 1))) {
        if ($cmd -notmatch 'QT_ENABLE_REGEXP_JIT=0 valgrind ') { throw 'RegExp JIT still enabled' }
        foreach ($flag in 'show-leak-kinds', 'errors-for-leak-kinds') {
            if (!$cmd.Contains("--${flag}=definite,indirect,possible")) { throw "Incorrect $flag" }
        }
    }
    $log = Join-Path $root '15-valgrind-tests.log'
    Set-Content $log @('# ===== math_tests', '# Exit code: 127', '# ===== core_tests', '# Exit code: 0', '# End: done')
    & "$PSScriptRoot\..\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
    $report = Get-Content "$root\findings.md" -Raw
    if ($report -notmatch 'math_tests \(exit code 127\)' -or $report -match 'core_tests') {
        throw 'Missing or incorrect Valgrind failure in merged report'
    }
} finally {
    if ((Resolve-Path -LiteralPath $root).Path -eq $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
