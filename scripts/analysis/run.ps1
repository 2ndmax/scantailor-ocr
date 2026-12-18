<#
.SYNOPSIS
  Central menu and runner for all ScanTailor OCR analysis runs (Windows and WSL) and merging
  their findings.

.DESCRIPTION
  Shows all analysis runs grouped by platform and kind, with tool readiness and the timestamp of
  the last run in results\. Lets you run individual entries, comma-separated lists, whole groups
  (Windows static, WSL), and merge-findings.ps1.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1
    powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1 -Group wsl -Merge -Yes
    powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1 -Run msvc-analyze,clang-tidy -Merge -Yes

.PARAMETER Run
  Run one or more named runs directly without the menu (e.g. msvc-analyze, clang-tidy, gcc,
  tsan, clazy, valgrind).

.PARAMETER Group
  Run a whole group directly without the menu: windows-static, windows-runtime, windows, wsl, all.

.PARAMETER Merge
  Run merge-findings.ps1 after the selected runs finish.

.PARAMETER SkipBuild
  Forwarded to runs that support -SkipBuild (sanitizers, appverifier, gcc, tsan, valgrind).

.PARAMETER OutDir
  Where logs and merged findings go. Default: scripts\analysis\results.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string[]]$Run = @(),
    [ValidateSet('', 'windows-static', 'windows-runtime', 'windows', 'wsl', 'all')]
    [string]$Group = '',
    [switch]$Merge,
    [switch]$SkipBuild,
    [string]$OutDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\support\result-paths.ps1"
if (-not $OutDir) { $OutDir = Join-Path $PSScriptRoot 'results' }

function Test-ClangClReady { return [bool]($Vs -and (Test-Path "$LlvmBin\clang-cl.exe")) }
function Test-SanitizersReady {
    return [bool]((Test-ClangClReady) -and
        (Test-Path "$LlvmBin\..\lib\clang\*\lib\windows\clang_rt.asan_dynamic-x86_64.lib") -and
        (Test-Path "$Vs\VC\Tools\MSVC\*\lib\x64\stl_asan.lib"))
}
function Test-FuzzerReady {
    return [bool]($Vs -and (Test-Path "$Vs\VC\Tools\MSVC\*\lib\x64\clang_rt.fuzzer_MD-x86_64.lib"))
}
function Test-EdgReady {
    if (-not $env:EDG_ROOT) { $env:EDG_ROOT = [Environment]::GetEnvironmentVariable('EDG_ROOT', 'User') }
    return [bool]($env:EDG_ROOT -and (Test-Path "$env:EDG_ROOT\build\msvc-release\bin\cpfe.exe"))
}
function Test-McpAnalysisReady {
    $venvBin = "$Root\tools\mcp\.venv\Scripts"
    if (-not (Test-Path "$venvBin\pytest.exe") -or -not (Test-Path "$venvBin\ruff.exe")) { return $false }
    $fromEnv = @($env:SCANTAILOR_OCR_CLI, [Environment]::GetEnvironmentVariable('SCANTAILOR_OCR_CLI', 'User'))
    return [bool](Find-Tool 'scantailor-ocr-cli' ($fromEnv + @("$Root\build\scantailor-ocr-cli.exe")))
}

$entries = @(
    @{ Id = 'msvc-analyze'; Group = 'Static analysis (Windows)'; Indent = 0
       Title = 'MSVC /W4 /analyze (base build for 2-4)'
       Script = "$PSScriptRoot\windows\msvc-analyze.ps1"; Log = '01-msvc-analyze.log'
       Ready = { [bool]$Vs }; SupportsSkipBuild = $false }
    @{ Id = 'clang-tidy'; Group = 'Static analysis (Windows)'; Indent = 0
       Preview = @('Standard (.clang-tidy)', 'Extended (extra bug and clarity checks)')
       Title = 'clang-tidy (uses MSVC analyze build)'
       Script = "$PSScriptRoot\windows\clang-tidy.ps1"; Log = '02-clang-tidy.log'
       Ready = { [bool]($Vs -and (Test-Path "$LlvmBin\clang-tidy.exe")) }; SupportsSkipBuild = $false }
    @{ Id = 'cppcheck'; Group = 'Static analysis (Windows)'; Indent = 0
       Title = 'cppcheck (uses MSVC analyze build)'
       Script = "$PSScriptRoot\windows\cppcheck.ps1"; Log = '03-cppcheck.xml'
       Ready = { [bool](Find-Cppcheck) }; SupportsSkipBuild = $false }
    @{ Id = 'edg'; Group = 'Static analysis (Windows)'; Indent = 0
       Title = 'EDG C++ front end (uses MSVC analyze build)'
       Script = "$PSScriptRoot\windows\edg.ps1"; Log = '04-edg.log'
       Ready = { Test-EdgReady }; SupportsSkipBuild = $false }
    @{ Id = 'msvc-cxx20'; Group = 'Static analysis (Windows)'; Indent = 0
       Title = 'MSVC C++20 (/W4)'
       Script = "$PSScriptRoot\windows\msvc-cxx20.ps1"; Log = '05-msvc-cxx20.log'
       Ready = { [bool]$Vs }; SupportsSkipBuild = $false }
    @{ Id = 'msvc-zc-preprocessor'; Group = 'Static analysis (Windows)'; Indent = 0
       Title = 'MSVC /Zc:preprocessor (/W4)'
       Script = "$PSScriptRoot\windows\msvc-zc-preprocessor.ps1"; Log = '06-msvc-zc-preprocessor.log'
       Ready = { [bool]$Vs }; SupportsSkipBuild = $false }
    @{ Id = 'clang-cl'; Group = 'Static analysis (Windows)'; Indent = 0
       Title = 'clang-cl (/W4)'
       Script = "$PSScriptRoot\windows\clang-cl.ps1"; Log = '07-clang-cl.log'
       Ready = { Test-ClangClReady }; SupportsSkipBuild = $false }

    @{ Id = 'sanitizers'; Group = 'Runtime & fuzzing (Windows)'; Indent = 0
       Title = 'clang-cl UBSan + ASan (tests)'
       Script = "$PSScriptRoot\windows\sanitizers.ps1"; Log = '08-ubsan-tests.log'; BuildLog = '08-ubsan-build.log'
       Ready = { Test-SanitizersReady }; SupportsSkipBuild = $true }
    @{ Id = 'fuzz'; Group = 'Runtime & fuzzing (Windows)'; Indent = 0
       Title = 'MSVC libFuzzer + ASan'
       Script = "$PSScriptRoot\windows\fuzz.ps1"; Log = '09-fuzz.log'; BuildLog = '09-fuzz-build.log'
       Ready = { Test-FuzzerReady }; SupportsSkipBuild = $false }
    @{ Id = 'appverifier'; Group = 'Runtime & fuzzing (Windows)'; Indent = 0
       Title = 'Application Verifier (admin)'
       Script = "$PSScriptRoot\windows\appverifier.ps1"; Log = '10-appverif-tests.log'; BuildLog = '10-appverif-build.log'
       Ready = { [bool]((Find-AppVerif) -and (Find-Cdb)) }; SupportsSkipBuild = $true }
    @{ Id = 'mcp'; Group = 'Runtime & fuzzing (Windows)'; Indent = 0
       Title = 'Python MCP server (ruff + pytest against CLI)'
       Script = "$PSScriptRoot\windows\mcp.ps1"; Log = '11-mcp.log'
       Ready = { Test-McpAnalysisReady }; SupportsSkipBuild = $false }

    @{ Id = 'gcc'; Group = 'Linux / WSL analysis'; Indent = 0
       Title = 'GCC warnings, UBSan + ASan + LSan + _GLIBCXX_ASSERTIONS'
       Script = "$PSScriptRoot\wsl\gcc.ps1"; Log = '12-gcc-tests.log'; BuildLog = '12-gcc-warnings.log'
       Ready = { Test-UbuntuPackages }; SupportsSkipBuild = $true }
    @{ Id = 'tsan'; Group = 'Linux / WSL analysis'; Indent = 0
       Title = 'ThreadSanitizer (data races & deadlocks)'
       Script = "$PSScriptRoot\wsl\tsan.ps1"; Log = '13-tsan-tests.log'; BuildLog = '13-tsan-build.log'
       Ready = { Test-UbuntuPackages }; SupportsSkipBuild = $true }
    @{ Id = 'clazy'; Group = 'Linux / WSL analysis'; Indent = 0
       Preview = @('Standard (levels 0 + 1)', 'Extended (adds level 2)')
       Title = 'Clazy (Qt 6 static analyzer)'
       Script = "$PSScriptRoot\wsl\clazy.ps1"; Log = '14-clazy.log'
       Ready = { (Test-UbuntuPackages) -and (Test-UbuntuAnalysisPackages) }; SupportsSkipBuild = $false }
    @{ Id = 'valgrind'; Group = 'Linux / WSL analysis'; Indent = 0
       Preview = @('Standard', 'Detailed (track origins of uninitialized values)')
       Title = 'Valgrind Memcheck (uninit reads & leaks)'
       Script = "$PSScriptRoot\wsl\valgrind.ps1"; Log = '15-valgrind-tests.log'; BuildLog = '15-valgrind-build.log'
       Ready = { (Test-UbuntuPackages) -and (Test-UbuntuAnalysisPackages) }; SupportsSkipBuild = $true }
    @{ Id = 'coverage'; Group = 'Linux / WSL analysis'; Indent = 0
       Title = 'Clang/LLVM code coverage (text + HTML report)'
       Script = "$PSScriptRoot\wsl\coverage.ps1"; Log = '16-coverage.log'; BuildLog = '16-coverage-build.log'
       Ready = { (Test-UbuntuPackages) -and (Test-UbuntuCoveragePackages) }; SupportsSkipBuild = $true }
)

$byId = @{}
foreach ($e in $entries) { $byId[$e.Id] = $e }

$groups = @{
    'windows-static'  = @('msvc-analyze', 'clang-tidy', 'cppcheck', 'edg', 'msvc-cxx20', 'msvc-zc-preprocessor', 'clang-cl')
    'windows-runtime' = @('sanitizers', 'fuzz', 'appverifier', 'mcp')
    'windows'         = @('msvc-analyze', 'clang-tidy', 'cppcheck', 'edg', 'msvc-cxx20', 'msvc-zc-preprocessor', 'clang-cl', 'sanitizers', 'fuzz', 'appverifier', 'mcp')
    'wsl'             = @('gcc', 'tsan', 'clazy', 'valgrind', 'coverage')
    'all'             = @($entries | ForEach-Object { $_.Id })
}

function Get-LastRunText($Entry) {
    $mainPath = Resolve-AnalysisResult $OutDir $Entry.Log
    $buildPath = if ($Entry.BuildLog) { Resolve-AnalysisResult $OutDir $Entry.BuildLog } else { $null }
    $hasMain = Test-Path -LiteralPath $mainPath
    $hasBuild = $buildPath -and (Test-Path -LiteralPath $buildPath)
    if (-not $hasMain -and -not $hasBuild) { return 'never' }

    if ($hasBuild -and (-not $hasMain -or ((Get-Item -LiteralPath $buildPath).LastWriteTime -gt (Get-Item -LiteralPath $mainPath).LastWriteTime))) {
        $ts = (Get-Item -LiteralPath $buildPath).LastWriteTime.ToString('yyyy-MM-dd HH:mm')
        $failed = Select-String -LiteralPath $buildPath -Pattern '^# (Configure|Build) exit code: [1-9]' -Quiet
        if ($failed) { return "$ts (build failed)" }
        return "$ts (build only)"
    }
    return (Get-Item -LiteralPath $mainPath).LastWriteTime.ToString('yyyy-MM-dd HH:mm')
}

function Invoke-SelectedRuns([string[]]$Ids, [switch]$RunMerge, [switch]$AutoYes) {
    $overallRc = 0
    foreach ($id in $Ids) {
        if (-not $byId.ContainsKey($id)) {
            Write-Host "Unknown run '$id'." -ForegroundColor Red
            return 1
        }
        $e = $byId[$id]
        Write-Host ''
        Write-Host "== $($e.Title)" -ForegroundColor Cyan
        $params = @{ OutDir = $OutDir }
        if ($AutoYes) { $params['Yes'] = $true }
        if ($SkipBuild -and $e.SupportsSkipBuild) { $params['SkipBuild'] = $true }
        & $e.Script @params
        if ($LASTEXITCODE -ne 0) {
            Write-Host "Run '$id' ended with exit code $LASTEXITCODE." -ForegroundColor Yellow
            $overallRc = $LASTEXITCODE
        }
    }
    if ($RunMerge) {
        Write-Host ''
        Write-Host '== Merge findings' -ForegroundColor Cyan
        $mParams = @{ AnalysisDir = $OutDir }
        if ($AutoYes) { $mParams['Yes'] = $true }
        & "$PSScriptRoot\merge-findings.ps1" @mParams
        if ($LASTEXITCODE -ne 0 -and $overallRc -eq 0) { $overallRc = $LASTEXITCODE }
    }
    return $overallRc
}

# Non-interactive invocation via -Run / -Group / -Merge.
if ($Run.Count -gt 0 -or $Group -or $Merge) {
    $selected = @()
    if ($Group) { $selected += $groups[$Group] }
    foreach ($r in $Run) { $selected += ($r -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
    $rc = Invoke-SelectedRuns $selected -RunMerge:$Merge -AutoYes:$Yes
    exit $rc
}

# Interactive menu. Read the same target order and durations as the fuzz submenu.
. "$PSScriptRoot\support\fuzz-options.ps1"
$fuzzChoices = @('All targets') + @($targets | ForEach-Object { $_.Name -replace '^fuzz_', '' -replace '_', ' ' })
$durations = @($minuteChoices | ForEach-Object { "$_ min" }) + 'Other (1-1440 min)'
while ($true) {
    Write-Host ''
    Write-Host 'ScanTailor OCR - Code Analysis' -ForegroundColor Cyan
    Write-Host "Results folder: $OutDir"
    Write-Host 'Indented choices open for individual runs. Multiple runs use defaults.'
    $lastGroup = $null
    for ($i = 0; $i -lt $entries.Count; $i++) {
        $e = $entries[$i]
        if ($e.Group -ne $lastGroup) {
            Write-Host ''
            Write-Host "  $($e.Group)" -ForegroundColor DarkCyan
            $lastGroup = $e.Group
        }
        $pad = '  ' * $e.Indent
        $state = if (& $e.Ready) { 'ready' } else { 'missing' }
        $last = Get-LastRunText $e
        $label = ("{0}{1}" -f $pad, $e.Title).PadRight(52)
        $color = if ($state -eq 'ready') { 'Gray' } else { 'DarkYellow' }
        Write-Host ("  {0:00}  {1} [{2,-7}]  {3}" -f ($i + 1), $label, $state, $last) -ForegroundColor $color
        if ($e.Preview) { Write-MenuPreview $e.Preview }
        if ($e.Id -eq 'fuzz') {
            Write-MenuPreview $fuzzChoices -First 0
            Write-MenuPreview $durations -Extra "(per target, default $defaultMinutes min)"
        }
    }
    Write-Host ''
    Write-Host '  Groups & actions' -ForegroundColor DarkCyan
    Write-Host '   W  Run all ready Windows static checks (01-07) + merge'
    Write-Host '   L  Run all ready WSL checks (12-16) + merge'
    Write-Host '   M  Merge findings into findings.md & findings.csv'
    Write-Host '   Q  Quit'
    Write-Host ''
    $typed = (Read-Host 'Choice (e.g. 11, 12,13, W, L, M, Q)').Trim()
    if ($typed -match '^[qQ]$') { exit 0 }
    if ($typed -match '^[mM]$') {
        [void](Invoke-SelectedRuns @() -RunMerge)
        continue
    }
    if ($typed -match '^[wW]$') {
        $ids = @($groups['windows-static'] | Where-Object { & $byId[$_].Ready })
        [void](Invoke-SelectedRuns $ids -RunMerge -AutoYes)
        continue
    }
    if ($typed -match '^[lL]$') {
        $ids = @($groups['wsl'] | Where-Object { & $byId[$_].Ready })
        [void](Invoke-SelectedRuns $ids -RunMerge -AutoYes)
        continue
    }
    $nums = @($typed -split '[,\s]+' | Where-Object { $_ -match '^\d+$' } | ForEach-Object { [int]$_ })
    if (-not $nums.Count) { continue }
    $ids = @()
    foreach ($n in $nums) {
        if ($n -ge 1 -and $n -le $entries.Count) { $ids += $entries[$n - 1].Id }
        else { Write-Host "No entry $n." -ForegroundColor Yellow }
    }
    if ($ids.Count) {
        $doMerge = Read-YesNo 'Merge findings afterwards?' $true
        [void](Invoke-SelectedRuns $ids -RunMerge:$doMerge -AutoYes:($ids.Count -gt 1))
    }
}
