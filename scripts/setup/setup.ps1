<#
.SYNOPSIS
  Central flat menu and runner for all ScanTailor OCR setup steps on Windows.

.DESCRIPTION
  Shows every setup step (01-20) on a single flat level grouped by area, with current status
  ([done], [missing], [check]) and the timestamp of the last log in logs\. Lets you run
  individual entries, comma-separated lists, whole groups (W, A, L, O, M), or print detailed
  tool versions and readiness (S / -Status).

    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1
    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1 -Status
    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1 -Group wsl -Yes
    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1 -Run uv,mcp-server -Yes

  Exit codes: 0 = steps completed, 1 = failed step or abort, 3010 = Windows restart required
  before continuing (e.g. right after enabling WSL).

.PARAMETER Run
  Run one or more setup steps directly without the menu, by ID (e.g. vs, vcpkg, wsl-build, uv)
  or menu number (e.g. 1, 11, 15).

.PARAMETER Group
  Run a whole group directly without the menu: windows, analysis, edg, wsl, overview, mcp, all.

.PARAMETER Status
  Show detailed tool versions, analysis run readiness, WSL packages and MCP client entries, then exit.

.PARAMETER Latest
  Forwarded to steps that choose between a tested version and the latest release (edg, graphify,
  clang-uml, graphviz).

.PARAMETER LogDir
  Where setup logs go. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string[]]$Run = @(),
    [ValidateSet('', 'windows', 'analysis', 'edg', 'wsl', 'overview', 'mcp', 'all')]
    [string]$Group = '',
    [switch]$Status,
    [switch]$Latest,
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\support\setup-common.ps1"
. "$PSScriptRoot\..\support\menu.ps1"
. "$PSScriptRoot\support\install-options.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$resolvedLogDir = $script:LogDir

function Test-VcpkgDone {
    $dir = if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { Join-Path (Get-DefaultBase) 'vcpkg' }
    if (-not $dir) { return $false }
    $userVal = [Environment]::GetEnvironmentVariable('VCPKG_ROOT', 'User')
    if ($userVal -ne $dir) { return $false }
    return [bool](Test-Path -LiteralPath "$dir\installed\x64-windows\share\qtbase" -ErrorAction SilentlyContinue)
}

$entries = @(
    @{ Id = 'vs'; Group = 'Windows build'; Indent = 0
       Title = 'Visual Studio (C++, CMake, Windows SDK)'
       Script = "$PSScriptRoot\tasks\vs.ps1"; Log = '01-vs.log'
       UsesWinget = $true
       Done = { [bool]($Vs -and -not @(Get-MissingVsComponents).Count) } }
    @{ Id = 'git'; Group = 'Windows build'; Indent = 0
       Title = 'Git and GitHub CLI (gh)'
       Script = "$PSScriptRoot\tasks\git.ps1"; Log = '02-git.log'
       UsesWinget = $true
       Done = { -not @(Get-MissingGitTools).Count } }
    @{ Id = 'vcpkg'; Group = 'Windows build'; Indent = 0
       Title = 'vcpkg, libraries & VCPKG_ROOT'
       Script = "$PSScriptRoot\tasks\vcpkg.ps1"; Log = '03-vcpkg.log'
       Done = { Test-VcpkgDone } }
    @{ Id = 'build'; Group = 'Windows build'; Indent = 0
       Title = 'Configure & build ScanTailor OCR (+ tessdata)'
       Script = "$PSScriptRoot\tasks\build.ps1"; Log = '04-build.log'
       Done = { [bool](Test-Path -LiteralPath "$Root\build\scantailor-ocr.exe" -ErrorAction SilentlyContinue) } }

    @{ Id = 'vs-analysis'; Group = 'Windows analysis tools'; Indent = 0
       Title = 'VS components (Clang, ASan, Fuzzer, .NET SDK)'
       Script = "$PSScriptRoot\tasks\vs-analysis.ps1"; Log = '05-vs-analysis.log'
       Done = { (Test-Sanitizers) -and (Test-NetSdk) } }
    @{ Id = 'cppcheck'; Group = 'Windows analysis tools'; Indent = 0
       Title = 'cppcheck static analyzer'
       Script = "$PSScriptRoot\tasks\cppcheck.ps1"; Log = '06-cppcheck.log'
       UsesWinget = $true
       Done = { [bool](Find-Cppcheck) } }
    @{ Id = 'edg'; Group = 'Windows analysis tools'; Indent = 0
       Title = 'EDG C++ front end & SoftFloat (optional)'
       Script = "$PSScriptRoot\tasks\edg.ps1"; Log = '07-edg.log'
       SupportsLatest = $true
       Preview = @('Tested commit (35b7c477)', 'Latest (main branch)')
       Done = { [bool](Get-Cpfe) } }
    @{ Id = 'cdb'; Group = 'Windows analysis tools'; Indent = 0
       Title = 'Debugger cdb (Windows SDK, manual modify)'
       Script = "$PSScriptRoot\tasks\cdb.ps1"; Log = '08-cdb.log'
       InteractiveOnly = $true
       Done = { [bool](Find-Cdb) } }

    @{ Id = 'wsl'; Group = 'WSL & Linux tools'; Indent = 0
       Title = 'Windows Subsystem for Linux (admin, restart)'
       Script = "$PSScriptRoot\tasks\wsl.ps1"; Log = '09-wsl.log'
       Done = { Test-Wsl } }
    @{ Id = 'ubuntu'; Group = 'WSL & Linux tools'; Indent = 0
       Title = "$WslDistro (into chosen folder)"
       Script = "$PSScriptRoot\tasks\ubuntu.ps1"; Log = '10-ubuntu.log'
       Done = { Test-WslDistro } }
    @{ Id = 'wsl-build'; Group = 'WSL & Linux tools'; Indent = 0
       Title = 'Ubuntu build, test, DEB & AppImage packages'
       Script = "$PSScriptRoot\tasks\wsl-packages.ps1"; ExtraParams = @{ Set = 'build' }; Log = '11-wsl-build.log'
       Done = { Test-UbuntuPackages $UbuntuSetupPackages } }
    @{ Id = 'wsl-analysis'; Group = 'WSL & Linux tools'; Indent = 0
       Title = 'Ubuntu analysis tools (Clazy, Valgrind)'
       Script = "$PSScriptRoot\tasks\wsl-packages.ps1"; ExtraParams = @{ Set = 'analysis' }; Log = '12-wsl-analysis.log'
       Done = { Test-UbuntuAnalysisPackages } }
    @{ Id = 'wsl-coverage'; Group = 'WSL & Linux tools'; Indent = 0
       Title = 'Ubuntu coverage tools (Clang, LLVM)'
       Script = "$PSScriptRoot\tasks\wsl-packages.ps1"; ExtraParams = @{ Set = 'coverage' }; Log = '13-wsl-coverage.log'
       Done = { Test-UbuntuCoveragePackages } }
    @{ Id = 'wsl-check'; Group = 'WSL & Linux tools'; Indent = 0
       Title = 'Verify GCC (UBSan/ASan, TSan) & Linux tools'
       Script = "$PSScriptRoot\tasks\wsl-check.ps1"; Log = '14-wsl-check.log'
       Done = { 'check' } }

    @{ Id = 'uv'; Group = 'Python / uv & Overview'; Indent = 0
       Title = "uv (>= $UvMinVersion) & UV_PYTHON/TOOL_DIR"
       Script = "$PSScriptRoot\tasks\uv.ps1"; Log = '15-uv.log'
       Done = { Test-UvReady } }
    @{ Id = 'graphify'; Group = 'Python / uv & Overview'; Indent = 0
       Title = 'graphify (+ optional Claude Code skill)'
       Script = "$PSScriptRoot\tasks\graphify.ps1"; Log = '16-graphify.log'
       SupportsLatest = $true
       Preview = @("Tested ($GraphifyVersion)", 'Latest')
       Done = { [bool](Find-Graphify) } }
    @{ Id = 'clang-uml'; Group = 'Python / uv & Overview'; Indent = 0
       Title = 'clang-uml diagram generator'
       Script = "$PSScriptRoot\tasks\clang-uml.ps1"; Log = '17-clang-uml.log'
       SupportsLatest = $true
       Preview = @("Tested ($ClangUmlVersion)", 'Latest')
       Done = { [bool](Find-ClangUml) } }
    @{ Id = 'graphviz'; Group = 'Python / uv & Overview'; Indent = 0
       Title = 'Graphviz (optional SVG export)'
       Script = "$PSScriptRoot\tasks\graphviz.ps1"; Log = '18-graphviz.log'
       SupportsLatest = $true; UsesWinget = $true
       Preview = @("Tested ($GraphvizVersion)", 'Latest')
       Done = { [bool](Find-Graphviz) } }

    @{ Id = 'mcp-server'; Group = 'MCP server'; Indent = 0
       Title = 'MCP server (check CLI & uv sync)'
       Script = "$PSScriptRoot\tasks\mcp-server.ps1"; Log = '19-mcp-server.log'
       Done = { [bool]((Test-Path -LiteralPath "$McpServerDir\.venv\Scripts\python.exe" -ErrorAction SilentlyContinue) -and (-not (Test-McpCli (Find-McpCli)))) } }
    @{ Id = 'mcp-clients'; Group = 'MCP server'; Indent = 0
       Title = 'Register MCP server in AI clients'
       Script = "$PSScriptRoot\tasks\mcp-clients.ps1"; Log = '20-mcp-clients.log'
       Preview = @('All detected', 'Claude Code', 'Claude Desktop', 'Antigravity'); PreviewFirst = 0
       Done = { Test-AnyMcpClientConfigured } }
)

$byId = @{}
foreach ($e in $entries) { $byId[$e.Id] = $e }

$groups = @{
    'windows'  = @('vs', 'git', 'vcpkg', 'build')
    'analysis' = @('vs-analysis', 'cppcheck', 'cdb')
    'edg'      = @('edg')
    'wsl'      = @('wsl', 'ubuntu', 'wsl-build', 'wsl-analysis', 'wsl-coverage', 'wsl-check')
    'overview' = @('uv', 'graphify', 'clang-uml', 'graphviz')
    'mcp'      = @('uv', 'mcp-server', 'mcp-clients')
    'all'      = @($entries | ForEach-Object { $_.Id })
}

function Get-EntryState($Entry) {
    $val = & $Entry.Done
    if ($val -is [string]) { return $val }
    if ($val) { return 'done' }
    return 'missing'
}

function Get-LastLogText($Entry) {
    $path = Join-Path $resolvedLogDir $Entry.Log
    if (-not (Test-Path -LiteralPath $path)) { return 'never' }
    $ts = (Get-Item -LiteralPath $path).LastWriteTime.ToString('yyyy-MM-dd HH:mm')
    if (-not (Select-String -LiteralPath $path -Pattern '^# End:' -Quiet)) { return "$ts (incomplete)" }
    return $ts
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

function Resolve-StepIds([string[]]$Tokens) {
    $ids = @()
    foreach ($token in $Tokens) {
        if ($token -match '^\d+$') {
            $n = [int]$token
            if ($n -ge 1 -and $n -le $entries.Count) {
                $ids += $entries[$n - 1].Id
            } else {
                Write-Host "No entry $n." -ForegroundColor Yellow
                return $null
            }
        } elseif ($byId.ContainsKey($token)) {
            $ids += $token
        } else {
            Write-Host "Unknown setup step '$token'." -ForegroundColor Red
            return $null
        }
    }
    return $ids
}

function Invoke-SelectedSteps([string[]]$Ids, [switch]$AutoYes, [switch]$BatchMode, [hashtable[]]$Options) {
    $rows = @()
    $failed = @()
    $overallRc = 0
    $index = 0
    foreach ($id in $Ids) {
        if (-not $byId.ContainsKey($id)) {
            Write-Host "Unknown setup step '$id'." -ForegroundColor Red
            return 1
        }
        $e = $byId[$id]
        $params = @{ LogDir = $resolvedLogDir }
        if ($e.ExtraParams) { foreach ($k in $e.ExtraParams.Keys) { $params[$k] = $e.ExtraParams[$k] } }
        if ($Options) { foreach ($k in $Options[$index].Keys) { $params[$k] = $Options[$index][$k] }; $index++ }
        if ($Latest -and $e.SupportsLatest -and -not $params.ContainsKey('Latest')) { $params.Latest = $true }
        if ($AutoYes -and -not ($BatchMode -and $e.InteractiveOnly)) { $params.Yes = $true }

        Write-Host ''
        Write-Host "== $($e.Title)" -ForegroundColor Cyan
        $timer = [Diagnostics.Stopwatch]::StartNew()
        $rawRc = Invoke-ChildScript $e.Script $params
        $elapsed = $timer.Elapsed
        # Refresh PATH and Visual Studio discovery so subsequent steps in a batch see newly installed tools.
        Update-Path
        if ($id -in 'vs', 'vs-analysis') { Find-VisualStudio }

        $stateText = if ($rawRc -eq 0) { 'Completed' }
                     elseif ($rawRc -eq 3010) { 'Restart required' }
                     else { 'Failed or aborted' }
        $duration = '{0:00}:{1:mm\:ss}' -f [math]::Floor($elapsed.TotalHours), $elapsed
        $rows += '{0,-16} {1,-22} {2,10} {3,5}' -f $id, $stateText, $duration, $rawRc

        if ($rawRc -eq 3010) {
            $overallRc = 3010
            break
        }
        if ($rawRc -ne 0) {
            $failed += $id
            $overallRc = 1
            break
        }
    }

    Write-Host ''
    Write-Host 'Setup summary' -ForegroundColor Cyan
    Write-Host ('{0,-16} {1,-22} {2,10} {3,5}' -f 'Step', 'Status', 'Duration', 'Exit')
    foreach ($row in $rows) { Write-Host $row }
    Write-Host ''
    if ($overallRc -eq 0) {
        Write-Host 'Result: completed (exit code 0).' -ForegroundColor Green
    } elseif ($overallRc -eq 3010) {
        Write-Host 'Result: restart Windows before running the remaining steps (exit code 3010).' -ForegroundColor Yellow
    } else {
        Write-Host "Result: failed or aborted at $($failed -join ', ') (exit code 1)." -ForegroundColor Red
    }
    return [int]$overallRc
}

# Non-interactive invocation via -Status / -Run / -Group.
if ($Status) {
    $rc = Invoke-ChildScript "$PSScriptRoot\support\status.ps1" @{}
    exit $rc
}
if ($Run.Count -gt 0 -or $Group) {
    $rawTokens = @()
    if ($Group) { $rawTokens += $groups[$Group] }
    foreach ($r in $Run) { $rawTokens += ($r -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
    $selected = Resolve-StepIds $rawTokens
    if ($null -eq $selected -or -not $selected.Count) { exit 1 }
    $rc = Invoke-SelectedSteps $selected -AutoYes:$Yes
    exit $rc
}

function Invoke-MenuBatch([string[]]$Ids) {
    if (-not $Ids.Count) { Write-Host 'No steps to run.'; return }
    if ($Yes) { [void](Invoke-SelectedSteps $Ids -AutoYes); return }
    $options = @()
    $plan = @()
    $wingetSteps = @()
    $notes = @()
    $vcpkgFolder = $env:VCPKG_ROOT
    foreach ($id in $Ids) {
        $entry = $byId[$id]
        $settings = @{}
        $description = $entry.Title
        if ($entry.SupportsLatest) {
            if ($Latest) {
                $settings.Latest = $true
                $description += " - $($entry.Preview[1])"
            } else {
                Write-Host "`n$description" -ForegroundColor Cyan
                Write-Host "  1  $($entry.Preview[0])"
                Write-Host "  2  $($entry.Preview[1])"
                Write-Host '  Q  Cancel batch'
                do { $choice = (Read-Host 'Choice [1]').Trim().ToLowerInvariant() } until ($choice -in '', '1', '2', 'q')
                if ($choice -eq 'q') { Write-Host 'Batch cancelled.'; return }
                $useLatest = ($choice -eq '2')
                if ($useLatest) { $settings.Latest = $true }
                $description += " - $($entry.Preview[[int]$useLatest])"
            }
        }
        if ($id -eq 'vs' -and -not (Get-AnyVsInstance)) {
            $index = Read-Choice 'Which edition of Visual Studio?' ($vsEditions | ForEach-Object { $_.Name })
            $settings.Edition = $vsEditions[$index].Key
            $description += " - $($vsEditions[$index].Name)"
        } elseif ($id -eq 'vcpkg' -or ($id -eq 'build' -and -not $vcpkgFolder)) {
            if (-not $vcpkgFolder) { $vcpkgFolder = Join-Path (Get-DefaultBase) 'vcpkg' }
            $vcpkgFolder = Read-CheckoutFolder 'Folder for vcpkg' $vcpkgFolder
        } elseif ($id -eq 'edg') {
            $default = if ($env:EDG_ROOT) { $env:EDG_ROOT } else { Join-Path (Get-DefaultBase) 'edgcpp' }
            $settings.EdgDir = Read-CheckoutFolder 'Folder for EDG (about 4 GB with its build)' $default
            $settings.SoftFloatDir = Read-SoftFloatFolder $settings.EdgDir
            $description += " - $($settings.EdgDir), $($settings.SoftFloatDir)"
        } elseif ($id -eq 'ubuntu' -and -not (Test-WslDistro)) {
            $settings.DistroDir = Read-Folder "Folder for $WslDistro" (Join-Path (Get-DefaultBase) "WSL\$WslDistro")
            $description += " - $($settings.DistroDir)"
        }
        if ($id -in 'vcpkg', 'build') {
            $settings.VcpkgDir = $vcpkgFolder
            $description += " - $vcpkgFolder"
        }
        if ($id -eq 'build') {
            $doTess = Read-YesNo 'Download German & English OCR traineddata if missing (~24 MB)?' $true -AlwaysAsk
            if ($doTess) { $settings.DownloadTessdata = $true } else { $settings.SkipTessdata = $true }
            $doTests = Read-YesNo 'Run CTest suite after build?' $false -AlwaysAsk
            if ($doTests) { $settings.RunTests = $true }
            $extras = @()
            if ($doTess) { $extras += 'tessdata' }
            if ($doTests) { $extras += 'tests' }
            if ($extras.Count) { $description += " ($($extras -join ', '))" }
        } elseif ($id -eq 'graphify') {
            $doSkill = Read-YesNo 'Set up /graphify skill for Claude Code?' $false -AlwaysAsk
            if ($doSkill) { $settings.ClaudeSkill = $true; $description += ' + Claude Code skill' }
            else { $settings.SkipClaudeSkill = $true }
        } elseif ($id -eq 'mcp-clients') {
            Write-Host "`n$description" -ForegroundColor Cyan
            Write-Host '  0  All detected clients'
            Write-Host '  1  Claude Code'
            Write-Host '  2  Claude Desktop'
            Write-Host '  3  Antigravity'
            Write-Host '  Q  Cancel batch'
            $picked = $null
            while ($null -eq $picked) {
                $choice = (Read-Host 'Choice [0]').Trim().ToLowerInvariant()
                if ($choice -eq 'q') { Write-Host 'Batch cancelled.'; return }
                if ($choice -in '', '0') { $picked = @('all'); break }
                $nums = @($choice -split '[,\s]+' | Where-Object { $_ -match '^[1-3]$' } | ForEach-Object { [int]$_ })
                if ($nums.Count) {
                    $map = @('claude-code', 'claude-desktop', 'antigravity')
                    $picked = @($nums | ForEach-Object { $map[$_ - 1] } | Select-Object -Unique)
                }
            }
            $settings.Clients = $picked
            $description += " - $($picked -join ', ')"
        }
        if ($entry.UsesWinget) {
            $settings.AcceptAgreements = $true
            $wingetSteps += $id
        }
        if ($entry.InteractiveOnly) {
            $notes += "$id opens a GUI installer that requires manual selection."
        }
        $plan += "  $id - $description"
        $options += $settings
    }
    Write-Host "`nPlanned setup steps" -ForegroundColor Cyan
    foreach ($line in $plan) { Write-Host $line }
    if ($wingetSteps.Count) {
        Write-Host "Winget package license agreements will be accepted for: $($wingetSteps -join ', ')" -ForegroundColor Yellow
    }
    foreach ($note in $notes) { Write-Host "Note: $note" -ForegroundColor DarkCyan }
    if (-not (Read-YesNo 'Start all selected steps without further prompts?' $true -AlwaysAsk)) {
        Write-Host 'Batch cancelled.'
        return
    }
    [void](Invoke-SelectedSteps $Ids -AutoYes -BatchMode -Options $options)
}

function Invoke-GroupKey([string]$GroupName) {
    $allIds = $groups[$GroupName]
    $pending = @($allIds | Where-Object { (Get-EntryState $byId[$_]) -ne 'done' })
    if (-not $pending.Count) {
        Write-Host "All steps in group '$GroupName' are already done. Enter a step number to re-run it." -ForegroundColor Green
        return
    }
    if ($pending.Count -gt 1 -and -not $Yes) {
        Invoke-MenuBatch $pending
    } else {
        [void](Invoke-SelectedSteps $pending -AutoYes:$Yes)
    }
}

# Interactive flat menu.
$labelWidth = [math]::Max(52, ($entries | ForEach-Object { ($_.Indent * 2) + $_.Title.Length } | Measure-Object -Maximum).Maximum + 2)
while ($true) {
    Write-Host ''
    Write-Host 'ScanTailor OCR - Setup' -ForegroundColor Cyan
    Write-Host "Logs folder: $resolvedLogDir"
    Write-Host 'For multiple steps, choose all options before starting.'
    $lastGroup = $null
    for ($i = 0; $i -lt $entries.Count; $i++) {
        $e = $entries[$i]
        if ($e.Group -ne $lastGroup) {
            Write-Host ''
            Write-Host "  $($e.Group)" -ForegroundColor DarkCyan
            $lastGroup = $e.Group
        }
        $pad = '  ' * $e.Indent
        $state = Get-EntryState $e
        $last = Get-LastLogText $e
        $label = ('{0}{1}' -f $pad, $e.Title).PadRight($labelWidth)
        $color = if ($state -eq 'missing') { 'DarkYellow' } else { 'Gray' }
        Write-Host ("  {0:00}  {1} [{2,-7}]  {3}" -f ($i + 1), $label, $state, $last) -ForegroundColor $color
        if ($e.Preview) {
            $first = if ($null -ne $e.PreviewFirst) { [int]$e.PreviewFirst } else { 1 }
            Write-MenuPreview $e.Preview -First $first
        }
    }
    Write-Host ''
    Write-Host '  Groups & actions' -ForegroundColor DarkCyan
    Write-Host '   W  Run pending Windows build steps (01-04)'
    Write-Host '   A  Run pending Windows analysis steps (05-06,08; 07 EDG optional)'
    Write-Host '   L  Run pending WSL & Linux steps (09-14)'
    Write-Host '   O  Run pending Overview steps (15-18)'
    Write-Host '   M  Run pending MCP steps (15,19-20)'
    Write-Host '   S  Show detailed tool versions & readiness'
    Write-Host '   Q  Quit'
    Write-Host ''
    $raw = Read-Host 'Choice (e.g. 04, 1-3,5, W, A, L, O, M, S, Q)'
    if ($null -eq $raw) { exit 0 }
    $typed = $raw.Trim()
    if ($typed -match '^[qQ]$') { exit 0 }
    if ($typed -match '^[sS]$') {
        [void](Invoke-ChildScript "$PSScriptRoot\support\status.ps1" @{})
        continue
    }
    if ($typed -match '^[wW]$') { Invoke-GroupKey 'windows'; continue }
    if ($typed -match '^[aA]$') { Invoke-GroupKey 'analysis'; continue }
    if ($typed -match '^[lL]$') { Invoke-GroupKey 'wsl'; continue }
    if ($typed -match '^[oO]$') { Invoke-GroupKey 'overview'; continue }
    if ($typed -match '^[mM]$') { Invoke-GroupKey 'mcp'; continue }

    $tokens = @(Expand-MenuSelection $typed $entries.Count -AllowIds)
    if (-not $tokens.Count) { continue }
    $ids = Resolve-StepIds $tokens
    if ($null -eq $ids -or -not $ids.Count) { continue }
    if ($ids.Count -gt 1 -and -not $Yes) {
        Invoke-MenuBatch $ids
    } else {
        [void](Invoke-SelectedSteps $ids -AutoYes:$Yes)
    }
}
