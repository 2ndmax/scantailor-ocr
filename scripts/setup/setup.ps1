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

function Test-BuildReady {
    return [bool]($Vs -and $env:VCPKG_ROOT -and (Test-Path $env:VCPKG_ROOT))
}
function Test-EdgReady {
    if (-not $env:EDG_ROOT) { $env:EDG_ROOT = [Environment]::GetEnvironmentVariable('EDG_ROOT', 'User') }
    return [bool]($env:EDG_ROOT -and (Test-Path "$env:EDG_ROOT\build\msvc-release\bin\cpfe.exe"))
}
function Test-WinAnalysisReady {
    return [bool]($Vs -and (Test-Path "$LlvmBin\clang-cl.exe") -and (Find-Cppcheck) -and (Find-Cdb))
}
function Test-WslReady {
    return [bool]((Test-UbuntuPackages $UbuntuSetupPackages) -and (Test-UbuntuAnalysisPackages) -and
                  (Test-UbuntuCoveragePackages))
}
function Test-OverviewReady {
    return [bool]((Find-Graphify) -and (Find-ClangUml))
}
function Test-McpReady {
    return [bool]((Find-Uv) -and (Test-Path "$Root\tools\mcp\.venv\Scripts\python.exe"))
}

$status = {
    $fmt = { param($label, $ok, $hint) '  {0,-24} {1}' -f $label, $(if ($ok) { 'ready' } else { "incomplete ($hint)" }) }
    @(
        'Overview of this machine:'
        (& $fmt 'Windows build'          (Test-BuildReady)       'Visual Studio / vcpkg')
        (& $fmt 'Windows analysis tools' (Test-WinAnalysisReady) 'Clang / cppcheck / cdb')
        (& $fmt 'EDG front end'          (Test-EdgReady)         'optional')
        (& $fmt 'WSL & Linux tools'      (Test-WslReady)         'Ubuntu / GCC / Clazy / Valgrind')
        (& $fmt 'Overview tools'         (Test-OverviewReady)    'graphify / clang-uml')
        (& $fmt 'MCP server'             (Test-McpReady)         'uv / tools\mcp\.venv')
        ''
        'Indented choices are available after opening a setup area.'
    )
}

$menu = @(
    @{ Group = 'Core build'
       Title = 'Windows build environment'
       Done  = { Test-BuildReady }
       Preview = @('Visual Studio', 'Git + GitHub CLI', 'vcpkg + libraries', 'VCPKG_ROOT', 'Build ScanTailor OCR')
       Run   = { Invoke-SubSetup $targets.windows } }

    @{ Group = 'Code analysis'
       Title = 'Windows analysis tools'
       Done  = { Test-WinAnalysisReady }
       Preview = @('Clang, ASan, Fuzzer + .NET SDK', 'cppcheck', 'EDG setup', 'WSL setup', 'cdb debugger')
       PreviewExtra = '9) Run readiness'
       Run   = { Invoke-SubSetup $targets.analysis } }
    @{ Group = 'Code analysis'
       Title = 'EDG C++ front end (needs .NET SDK from step 2)'
       Done  = { Test-EdgReady }
       Preview = @('Requirements', 'Get EDG + SoftFloat', 'Build both', 'EDG_ROOT', 'Verify compiler')
       Run   = { Invoke-SubSetup $targets.edg } }
    @{ Group = 'Code analysis'
       Title = "WSL and Linux analysis tools"
       Done  = { Test-WslReady }
       Preview = @('Enable WSL', $WslDistro, 'Build, DEB and AppImage tools', 'Clazy + Valgrind', 'Clang + LLVM', 'Verify tools')
       Run   = { Invoke-SubSetup $targets.wsl } }

    @{ Group = 'Additional tools'
       Title = 'Overview diagrams'
       Done  = { Test-OverviewReady }
       Preview = @('uv', 'uv directories', 'graphify', 'Claude Code skill', 'clang-uml', 'Graphviz')
       PreviewExtra = '9) Tool versions'
       Run   = { Invoke-SubSetup $targets.overview } }
    @{ Group = 'Additional tools'
       Title = 'MCP server'
       Done  = { Test-McpReady }
       Preview = @('Check CLI', 'uv', 'uv directories', 'Server packages', 'Claude Code', 'Claude Desktop', 'Antigravity')
       PreviewExtra = '9) Server status'
       Run   = { Invoke-SubSetup $targets.mcp } }
)

$ok = Invoke-StepMenu 'ScanTailor OCR - Setup' $status $menu @()
if ($ok) { exit 0 } else { exit 1 }
