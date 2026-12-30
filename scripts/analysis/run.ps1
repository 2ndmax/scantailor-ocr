<#
.SYNOPSIS
  Central menu and runner for all ScanTailor OCR analysis runs (Windows and WSL) and merging
  their findings.

.DESCRIPTION
  Shows all analysis runs grouped by platform and kind, with tool readiness and the timestamp of
  the last run in results\. Lets you run individual entries, comma-separated lists, whole groups
  (Windows static, WSL), and merge existing findings.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1
    powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1 -Group wsl -Merge -Yes
    powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1 -Run msvc-analyze,clang-tidy -Merge -Yes

  Exit codes: 0 = runs completed, 1 = failed run or
  abort (any non-zero exit code from a run other than fuzz is reported as 1), 2 = completed
  with open findings reported by fuzz (priority: 1 > 2 > 0).

.PARAMETER Run
  Run one or more named runs directly without the menu (e.g. msvc-analyze, clang-tidy, gcc,
  tsan, clazy, valgrind, coverage, assertions).

.PARAMETER Group
  Run a whole group directly without the menu: windows-static, windows-runtime, windows, wsl, all.

.PARAMETER Merge
  Merge findings into findings.md and findings.csv after the selected runs finish (or standalone).

.PARAMETER SkipBuild
  Forwarded to runs that support -SkipBuild (sanitizers, appverifier, gcc, tsan, valgrind, coverage, assertions).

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
       ModeSwitch = 'Extended'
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
       Title = 'Clazy (Qt 6 static analyzer)'
       Script = "$PSScriptRoot\wsl\clazy.ps1"; Log = '14-clazy.log'
       Ready = { (Test-UbuntuPackages) -and (Test-UbuntuAnalysisPackages) }; SupportsSkipBuild = $false }
    @{ Id = 'valgrind'; Group = 'Linux / WSL analysis'; Indent = 0
       ModeSwitch = 'TrackOrigins'
       Preview = @('Standard', 'Detailed (track origins of uninitialized values)')
       Title = 'Valgrind Memcheck (uninit reads & leaks)'
       Script = "$PSScriptRoot\wsl\valgrind.ps1"; Log = '15-valgrind-tests.log'; BuildLog = '15-valgrind-build.log'
       Ready = { (Test-UbuntuPackages) -and (Test-UbuntuAnalysisPackages) }; SupportsSkipBuild = $true }
    @{ Id = 'coverage'; Group = 'Linux / WSL analysis'; Indent = 0
       Title = 'Clang/LLVM code coverage (text + HTML report)'
       Script = "$PSScriptRoot\wsl\coverage.ps1"; Log = '16-coverage.log'; BuildLog = '16-coverage-build.log'
       Ready = { (Test-UbuntuPackages) -and (Test-UbuntuCoveragePackages) }; SupportsSkipBuild = $true }
    @{ Id = 'assertions'; Group = 'Linux / WSL analysis'; Indent = 0
       Title = 'GCC: optimized build and tests with C/C++ assertions enabled'
       Script = "$PSScriptRoot\wsl\assertions.ps1"; Log = '17-assertions-tests.log'; BuildLog = '17-assertions-build.log'
       Ready = { Test-UbuntuPackages }; SupportsSkipBuild = $true }
)

$byId = @{}
foreach ($e in $entries) { $byId[$e.Id] = $e }

$groups = @{
    'windows-static'  = @('msvc-analyze', 'clang-tidy', 'cppcheck', 'edg', 'msvc-cxx20', 'msvc-zc-preprocessor', 'clang-cl')
    'windows-runtime' = @('sanitizers', 'fuzz', 'appverifier', 'mcp')
    'windows'         = @('msvc-analyze', 'clang-tidy', 'cppcheck', 'edg', 'msvc-cxx20', 'msvc-zc-preprocessor', 'clang-cl', 'sanitizers', 'fuzz', 'appverifier', 'mcp')
    'wsl'             = @('gcc', 'tsan', 'clazy', 'valgrind', 'coverage', 'assertions')
    'all'             = @($entries | ForEach-Object { $_.Id })
}

function Get-LastRunText($Entry) {
    $mainPath = Join-Path $OutDir $Entry.Log
    $buildPath = if ($Entry.BuildLog) { Join-Path $OutDir $Entry.BuildLog } else { $null }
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

# Status priority: 1 (findings, failure or abort) > 2 (open fuzz findings) > 0 (clean).
function Merge-RunStatus([int]$Current, [int]$Candidate) {
    if ($Current -eq 1 -or $Candidate -eq 1) { return 1 }
    if ($Current -eq 2 -or $Candidate -eq 2) { return 2 }
    return 0
}

function Show-RunStatus([int]$Rc, [bool]$HasTechnicalFailures) {
    Write-Host ''
    if ($Rc -eq 0) {
        Write-Host 'Result: completed (exit code 0).' -ForegroundColor Green
    } elseif ($Rc -eq 2) {
        Write-Host 'Result: completed with open fuzz findings (exit code 2).' -ForegroundColor Yellow
    } elseif ($HasTechnicalFailures) {
        Write-Host 'Result: technical failure or abort (exit code 1).' -ForegroundColor Red
    } else {
        Write-Host 'Result: completed with findings (exit code 1).' -ForegroundColor Yellow
    }
}

# Runs a child .ps1 script without leaking its success-stream output, reusing stale $LASTEXITCODE,
# or inspecting the bounded global $Error history. Emitted PowerShell errors and uncaught
# exceptions take precedence over native/script exit codes (returning 1); handled or suppressed
# errors and native stderr diagnostics do not trigger a failure by themselves.
function Invoke-ChildScript([string]$ScriptPath, [hashtable]$Params) {
    $global:LASTEXITCODE = 0
    $status = @{ HadError = $false }
    try {
        # Keep Out-Default directly after the script. With ForEach-Object here, Windows
        # PowerShell 5.1 redirects native stderr into the pipeline and Stop can abort
        # the child before it sets its exit code. Inspect each record as it is bound
        # to Out-Default, then pass it through for normal display.
        & $ScriptPath @Params 2>&1 | Out-Default -InputObject {
            if ($_ -is [System.Management.Automation.ErrorRecord] -and
                $_.FullyQualifiedErrorId -notin 'NativeCommandError', 'NativeCommandErrorMessage') {
                $status.HadError = $true
            }
            $_
        }
    } catch [System.Management.Automation.PipelineStoppedException] {
        throw
    } catch {
        $Host.UI.WriteErrorLine($_.Exception.Message)
        return 1
    }
    if ($status.HadError) { return 1 }
    return [int]$global:LASTEXITCODE
}

function Invoke-SelectedRuns([string[]]$Ids, [switch]$RunMerge, [switch]$AutoYes, [hashtable[]]$Options) {
    $technical = @()
    $known = @()
    $failedTests = @()
    $rows = @()
    $coverageTable = @()
    $index = 0
    $overallRc = 0
    if ($RunMerge) { $Ids += 'merge' }
    foreach ($id in $Ids) {
        $result = @{}
        if ($id -eq 'merge' -and $RunMerge) {
            $title = 'Merge findings'
            $scriptPath = "$PSScriptRoot\support\merge-findings.ps1"
            $params = @{ AnalysisDir = $OutDir }
        } else {
            if (!$byId.ContainsKey($id)) {
                Write-Host "Unknown run '$id'." -ForegroundColor Red
                return 1
            }
            $e = $byId[$id]
            $title = $e.Title
            $scriptPath = $e.Script
            $params = @{ OutDir = $OutDir }
            if ($Options) { $params += $Options[$index++] }
            if ($SkipBuild -and $e.SupportsSkipBuild) { $params.SkipBuild = $true }
            # A fresh object keeps old logs and earlier runs out of this summary.
            if ($id -in 'edg','tsan','gcc','assertions','coverage','valgrind') { $params.RunResult = $result }
        }
        Write-Host ''
        Write-Host "== $title" -ForegroundColor Cyan
        if ($AutoYes) { $params.Yes = $true }
        $timer = [Diagnostics.Stopwatch]::StartNew()
        $rawRc = Invoke-ChildScript $scriptPath $params
        $elapsed = $timer.Elapsed
        if ($id -eq 'coverage') { $coverageTable = $result.CoverageTable }
        $normRc = if (!$rawRc) { 0 } elseif ($id -eq 'fuzz' -and $rawRc -eq 2) { 2 } else { 1 }
        $overallRc = Merge-RunStatus $overallRc $normRc

        $status = 'Completed'
        if ($rawRc -eq 0 -and $result.Known) {
            $known += $id
            $status = if ($result.Known -eq 1) { '1 known diagnostic' } else { "$($result.Known) known diagnostics" }
        } elseif ($normRc -eq 2) {
            $status = 'Open fuzz findings'
        } elseif ($rawRc -eq 8 -and $result.FailedTests) {
            $failedTests += "$id ($($result.FailedTests))"
            $status = if ($result.FailedTests -eq 1) { '1 test failed' } else { "$($result.FailedTests) tests failed" }
            if ($result.ReportFailed) {
                $technical += $id
                $status += ', report failed'
            }
        } elseif ($rawRc -eq 42 -and $result.Findings -and !$result.TechnicalFailure) {
            $status = if ($result.Findings -eq 1) { '1 finding' } else { "$($result.Findings) findings" }
        } elseif ($rawRc) {
            $technical += $id
            $status = 'Failed or aborted'
        }
        if ($result.ContainsKey('Reports')) {
            if ($result.Reports -eq 1) { $status += ', 1 report' } else { $status += ", $($result.Reports) reports" }
        }
        $duration = '{0:00}:{1:mm\:ss}' -f [math]::Floor($elapsed.TotalHours), $elapsed
        $rows += '{0,-18} {1,-38} {2,10} {3,5}' -f $id, $status, $duration, $rawRc
    }
    Write-Host ''
    Write-Host 'Analysis summary' -ForegroundColor Cyan
    Write-Host ('{0,-18} {1,-38} {2,10} {3,5}' -f 'Run','Status','Duration','Exit')
    foreach ($row in $rows) { Write-Host $row }
    $hasTechnicalFailures = $technical.Count -gt 0
    if (!$hasTechnicalFailures) { $technical = @('none') }
    if (!$known.Count) { $known = @('none') }
    if (!$failedTests.Count) { $failedTests = @('none') }
    Write-Host "Technical failures: $($technical -join ', ')"
    Write-Host "Known diagnostics: $($known -join ', ')"
    Write-Host "Failed tests (CTest): $($failedTests -join ', ')"
    Show-RunStatus $overallRc $hasTechnicalFailures
    if ($coverageTable) {
        Write-Host ''
        foreach ($row in $coverageTable) { Write-Host $row }
    }
    return [int]$overallRc
}

# Non-interactive invocation via -Run / -Group / -Merge.
if ($Run.Count -gt 0 -or $Group -or $Merge) {
    $selected = @()
    if ($Group) { $selected += $groups[$Group] }
    foreach ($r in $Run) { $selected += ($r -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
    $rc = Invoke-SelectedRuns $selected -RunMerge:$Merge -AutoYes:$Yes
    exit $rc
}

function Invoke-MenuBatch([string[]]$Ids) {
    if (!$Ids.Count) { Write-Host 'No runs ready.'; return }
    if ($Yes) { [void](Invoke-SelectedRuns $Ids -AutoYes); return }
    $options = @()
    $plan = @()
    foreach ($id in $Ids) {
        $entry = $byId[$id]
        $settings = @{}
        $description = $entry.Title
        if ($id -eq 'clazy') {
            . "$PSScriptRoot\support\clazy-profiles.ps1"
            $clazyChoice = Read-ClazyProfile
            if (!$clazyChoice) { Write-Host 'Batch cancelled.'; return }
            $settings.Checks = $clazyChoice.Checks
            $description += " - $($clazyChoice.Label)"
        } elseif ($entry.ModeSwitch) {
            Write-Host "`n$description" -ForegroundColor Cyan
            Write-Host "  1  $($entry.Preview[0])"
            Write-Host "  2  $($entry.Preview[1])"
            Write-Host '  Q  Cancel batch'
            do { $choice = (Read-Host 'Choice [1]').Trim() } until ($choice -in '', '1', '2', 'q')
            if ($choice -eq 'q') { Write-Host 'Batch cancelled.'; return }
            $extended = $choice -eq '2'
            $settings[$entry.ModeSwitch] = $extended
            $description += " - $($entry.Preview[[int]$extended])"
        } elseif ($id -eq 'fuzz') {
            Write-Host "`n$description" -ForegroundColor Cyan
            $fuzzDir = Join-Path $OutDir '09-fuzz'
            $numbers = @(Read-Targets)
            if (!$numbers.Count) { Write-Host 'Batch cancelled.'; return }
            $settings.Only = @($numbers | ForEach-Object { $targets[$_ - 1].Name })
            $settings.Minutes = Read-Minutes $numbers.Count
            if (!$settings.Minutes) { Write-Host 'Batch cancelled.'; return }
            $description += " - $($settings.Only -join ', '), $($settings.Minutes) min per target"
        }
        $plan += "  $id - $description"
        $options += $settings
    }
    Write-Host "`nPlanned analysis runs" -ForegroundColor Cyan
    foreach ($line in $plan) { Write-Host $line }
    if (!(Read-YesNo 'Start all selected runs without further prompts?' $true -AlwaysAsk)) {
        Write-Host 'Batch cancelled.'
        return
    }
    [void](Invoke-SelectedRuns $Ids -AutoYes -Options $options)
}

# Interactive menu. Read the same target order and durations as the fuzz submenu.
. "$PSScriptRoot\support\fuzz-options.ps1"
$fuzzChoices = @('All targets') + @($targets | ForEach-Object { $_.Name -replace '^fuzz_', '' -replace '_', ' ' })
$durations = @($minuteChoices | ForEach-Object { "$_ min" }) + 'Other (1-1440 min)'
while ($true) {
    Write-Host ''
    Write-Host 'ScanTailor OCR - Code Analysis' -ForegroundColor Cyan
    Write-Host "Results folder: $OutDir"
    Write-Host 'For multiple runs, choose all options before starting.'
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
    Write-Host '   W  Run all ready Windows static checks (01-07)'
    Write-Host '   L  Run all ready WSL checks (12-17)'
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
        Invoke-MenuBatch $ids
        continue
    }
    if ($typed -match '^[lL]$') {
        $ids = @($groups['wsl'] | Where-Object { & $byId[$_].Ready })
        Invoke-MenuBatch $ids
        continue
    }
    $nums = @($typed -split '[,\s]+' | Where-Object { $_ -match '^\d+$' } | ForEach-Object { [int]$_ })
    if (-not $nums.Count) { continue }
    $ids = @()
    foreach ($n in $nums) {
        if ($n -ge 1 -and $n -le $entries.Count) { $ids += $entries[$n - 1].Id }
        else { Write-Host "No entry $n." -ForegroundColor Yellow }
    }
    if ($ids.Count -gt 1 -and -not $Yes) {
        Invoke-MenuBatch $ids
    } elseif ($ids.Count) {
        [void](Invoke-SelectedRuns $ids -AutoYes:$Yes)
    }
}
