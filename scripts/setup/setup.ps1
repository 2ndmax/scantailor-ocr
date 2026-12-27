<#
.SYNOPSIS
  Central setup menu for ScanTailor OCR on Windows (build, analysis tools, WSL, overview, MCP).

.DESCRIPTION
  Single entry point for all setup scripts in scripts\setup\. Shows the status of every area and
  opens the chosen setup script (returning to this menu afterwards). With -Target, jumps directly
  to one area and optionally forwards -Steps and -Yes.

    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1
    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1 -Target wsl
    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1 -Target wsl -Steps 3,4 -Yes

.PARAMETER Target
  Jump directly to one setup script: windows, analysis, edg, wsl, overview, mcp.

.PARAMETER Steps
  Forwarded to the target script (with -Target).

.PARAMETER Yes
  Forwarded to the target script (with -Target and -Steps).
#>
param(
    [ValidateSet('', 'windows', 'analysis', 'edg', 'wsl', 'overview', 'mcp')]
    [string]$Target = '',
    [int[]]$Steps = @(),
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
. "$PSScriptRoot\support\setup-common.ps1"

$targets = @{
    windows  = "$PSScriptRoot\tasks\windows.ps1"
    analysis = "$PSScriptRoot\tasks\analysis.ps1"
    edg      = "$PSScriptRoot\tasks\edg.ps1"
    wsl      = "$PSScriptRoot\tasks\wsl.ps1"
    overview = "$PSScriptRoot\tasks\overview.ps1"
    mcp      = "$PSScriptRoot\tasks\mcp.ps1"
}

function Invoke-SubSetup([string]$ScriptPath, [int[]]$ForwardSteps = @(), [switch]$ForwardYes) {
    if ($ForwardSteps.Count -gt 0) {
        & $ScriptPath -Steps $ForwardSteps -Yes:$ForwardYes
    } else {
        & $ScriptPath
    }
    return ($LASTEXITCODE -eq 0)
}

if ($Target) {
    $ok = Invoke-SubSetup $targets[$Target] $Steps -ForwardYes:$Yes
    if ($ok) { exit 0 } else { exit 1 }
}

function Get-ComponentState([hashtable[]]$Parts) {
    $missing = @($Parts | Where-Object { -not $_.Present } | ForEach-Object { $_.Name })
    $state = if (-not $missing.Count) { 'done' }
             elseif ($missing.Count -eq $Parts.Count) { 'missing' }
             else { 'partial' }
    return @{ State = $state; Missing = $missing }
}

function Get-BuildState {
    return (Get-ComponentState @(
        @{ Name = 'Visual Studio'; Present = [bool]$Vs }
        @{ Name = 'vcpkg'; Present = [bool]($env:VCPKG_ROOT -and (Test-Path $env:VCPKG_ROOT)) }
    ))
}
function Get-EdgState {
    if (-not $env:EDG_ROOT) { $env:EDG_ROOT = [Environment]::GetEnvironmentVariable('EDG_ROOT', 'User') }
    $ready = [bool]($env:EDG_ROOT -and (Test-Path "$env:EDG_ROOT\build\msvc-release\bin\cpfe.exe"))
    return @{ State = $(if ($ready) { 'done' } else { 'missing' }); Missing = $(if ($ready) { @() } else { @('optional') }) }
}
function Get-WinAnalysisState {
    return (Get-ComponentState @(
        @{ Name = 'Clang'; Present = [bool]($Vs -and (Test-Path "$LlvmBin\clang-cl.exe")) }
        @{ Name = 'cppcheck'; Present = [bool](Find-Cppcheck) }
        @{ Name = 'cdb'; Present = [bool](Find-Cdb) }
    ))
}
function Get-WslState {
    if (-not (Test-Wsl)) { return @{ State = 'missing'; Missing = @('WSL') } }
    if (-not (Test-WslDistro)) { return @{ State = 'partial'; Missing = @($WslDistro) } }
    $missing = @()
    if (-not (Test-UbuntuPackages $UbuntuSetupPackages)) { $missing += 'build tools' }
    if (-not (Test-UbuntuAnalysisPackages)) { $missing += 'Clazy/Valgrind' }
    if (-not (Test-UbuntuCoveragePackages)) { $missing += 'Clang/LLVM' }
    return @{ State = $(if (-not $missing.Count) { 'done' } else { 'partial' }); Missing = $missing }
}
function Get-OverviewState {
    return (Get-ComponentState @(
        @{ Name = 'graphify'; Present = [bool](Find-Graphify) }
        @{ Name = 'clang-uml'; Present = [bool](Find-ClangUml) }
    ))
}
function Get-McpState {
    return (Get-ComponentState @(
        @{ Name = 'uv'; Present = [bool](Find-Uv) }
        @{ Name = 'tools\mcp\.venv'; Present = (Test-Path "$Root\tools\mcp\.venv\Scripts\python.exe") }
    ))
}

$script:AreaStates = @{}

$status = {
    $script:AreaStates = @{
        windows  = Get-BuildState
        analysis = Get-WinAnalysisState
        edg      = Get-EdgState
        wsl      = Get-WslState
        overview = Get-OverviewState
        mcp      = Get-McpState
    }
    $fmt = {
        param($label, $info, [switch]$Optional)
        $text = if ($info.State -eq 'done') { 'ready' }
                elseif ($Optional) { 'not installed (optional)' }
                else { "incomplete (missing: $($info.Missing -join ', '))" }
        '  {0,-24} {1}' -f $label, $text
    }
    @(
        'Overview of this machine:'
        (& $fmt 'Windows build'          $script:AreaStates.windows)
        (& $fmt 'Windows analysis tools' $script:AreaStates.analysis)
        (& $fmt 'EDG front end'          $script:AreaStates.edg -Optional)
        (& $fmt 'WSL & Linux tools'      $script:AreaStates.wsl)
        (& $fmt 'Overview tools'         $script:AreaStates.overview)
        (& $fmt 'MCP server'             $script:AreaStates.mcp)
        ''
        'Indented choices are available after opening a setup area.'
    )
}

$menu = @(
    @{ Group = 'Core build'
       Title = 'Windows build environment'
       Done  = { $script:AreaStates.windows.State }
       Preview = @('Visual Studio', 'Git + GitHub CLI', 'vcpkg + libraries', 'VCPKG_ROOT', 'Build ScanTailor OCR')
       Run   = { Invoke-SubSetup $targets.windows } }

    @{ Group = 'Code analysis'
       Title = 'Windows analysis tools'
       Done  = { $script:AreaStates.analysis.State }
       Preview = @('Clang, ASan, Fuzzer + .NET SDK', 'cppcheck', 'EDG setup', 'WSL setup', 'cdb debugger')
       PreviewExtra = '9) Run readiness'
       Run   = { Invoke-SubSetup $targets.analysis } }
    @{ Group = 'Code analysis'
       Title = 'EDG C++ front end (needs .NET SDK from step 2)'
       Done  = { $script:AreaStates.edg.State }
       Preview = @('Requirements', 'Get EDG + SoftFloat', 'Build both', 'EDG_ROOT', 'Verify compiler')
       Run   = { Invoke-SubSetup $targets.edg } }
    @{ Group = 'Code analysis'
       Title = "WSL and Linux analysis tools"
       Done  = { $script:AreaStates.wsl.State }
       Preview = @('Enable WSL', $WslDistro, 'Build, DEB and AppImage tools', 'Clazy + Valgrind', 'Clang + LLVM', 'Verify tools')
       Run   = { Invoke-SubSetup $targets.wsl } }

    @{ Group = 'Additional tools'
       Title = 'Overview diagrams'
       Done  = { $script:AreaStates.overview.State }
       Preview = @('uv', 'uv directories', 'graphify', 'Claude Code skill', 'clang-uml', 'Graphviz')
       PreviewExtra = '9) Tool versions'
       Run   = { Invoke-SubSetup $targets.overview } }
    @{ Group = 'Additional tools'
       Title = 'MCP server'
       Done  = { $script:AreaStates.mcp.State }
       Preview = @('Check CLI', 'uv', 'uv directories', 'Server packages', 'Claude Code', 'Claude Desktop', 'Antigravity')
       PreviewExtra = '9) Server status'
       Run   = { Invoke-SubSetup $targets.mcp } }
)

$ok = Invoke-StepMenu 'ScanTailor OCR - Setup' $status $menu @() -NoBatchConfirm
if ($ok) { exit 0 } else { exit 1 }
