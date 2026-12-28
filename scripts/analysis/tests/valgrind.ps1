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
    if ($args[0] -like '*math_tests*--list_content*') { $lines = 1..11 | ForEach-Object { "suite$_" } }
    if ($args[0] -match 'cp "([^"]+)"') { Copy-Item $Matches[1] "$PSScriptRoot\..\runner.sh" }
    @{Code=0; Lines=$lines}
}
function Invoke-Streamed { Add-Content "$PSScriptRoot\..\commands" $args[0]; return 0 }
$Utf8 = New-Object Text.UTF8Encoding($false)
'@
    Set-Content "$root\support\wsl-common.ps1" ''
    & "$root\wsl\valgrind.ps1" -OutDir $root -SkipBuild -Yes *> $null
    $runner = Get-Content "$root\runner.sh" -Raw
    if ($runner -notmatch 'valgrind .*--xml-file=.*--run_test=') { throw 'Broken Bash line continuation' }
    foreach ($cmd in @($runner, (Get-Content "$root\commands" -First 1))) {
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
