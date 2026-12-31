<#
.SYNOPSIS
  Setup 05: Visual Studio analysis components (Clang compiler, ASan/Fuzzer, .NET 4.8.1 SDK).

.DESCRIPTION
  Adds the optional Visual Studio components needed by Windows analysis runs:
    - Microsoft.VisualStudio.Component.VC.Llvm.Clang  (clang-cl and sanitizer runtime, runs 06 & 07)
    - Microsoft.VisualStudio.Component.VC.ASAN        (stl_asan.lib & libFuzzer, runs 07 & 08)
    - Microsoft.Net.Component.4.8.1.SDK               (mscoree.lib for building EDG, run 04)

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\vs-analysis.ps1

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '05-vs-analysis.log'
New-Log $log 'setup 05: Visual Studio analysis components' -KeepPrevious

$clangComponent = 'Microsoft.VisualStudio.Component.VC.Llvm.Clang'
$asanComponent = 'Microsoft.VisualStudio.Component.VC.ASAN'
$netSdkComponent = 'Microsoft.Net.Component.4.8.1.SDK'

$ok = $false
try {
    $instance = Get-AnyVsInstance
    if (-not $instance) {
        Write-Host 'Visual Studio is missing: run setup step 01 (vs) first.' -ForegroundColor Red
    } else {
        $missing = @()
        if (-not (Test-ClangRuntime)) { $missing += $clangComponent }
        if (-not (Test-StlAsan)) { $missing += $asanComponent }
        if (-not (Test-NetSdk)) { $missing += $netSdkComponent }
        if (-not $missing.Count) {
            Write-Host 'The Visual Studio analysis components are already installed.'
            $ok = $true
        } elseif (Add-VsComponents $instance $missing $log) {
            Find-VisualStudio
            if ((Test-Sanitizers) -and (Test-NetSdk)) {
                $ok = $true
            } else {
                Write-Host 'The components are still missing; see the Visual Studio Installer.' -ForegroundColor Red
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
