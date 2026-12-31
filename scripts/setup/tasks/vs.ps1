<#
.SYNOPSIS
  Setup 01: Visual Studio with C++ tools, CMake tools and Windows SDK.

.DESCRIPTION
  Checks for the required Visual Studio components (VC++ x86/x64 tools, CMake tools, Windows SDK).
  Adds missing components via the Visual Studio Installer when Visual Studio is already installed,
  or installs Visual Studio Community / Build Tools via winget when it is missing.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\vs.ps1

.PARAMETER Edition
  Visual Studio edition to install when none is present: 'community' or 'buildtools'.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER AcceptAgreements
  Pass --accept-source-agreements and --accept-package-agreements to winget.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [ValidateSet('', 'community', 'buildtools')]
    [string]$Edition = '',
    [string]$LogDir = '',
    [switch]$AcceptAgreements,
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '01-vs.log'
New-Log $log 'setup 01: Visual Studio' -KeepPrevious

$vsEditions = @(
    @{ Key = 'community'
       Name = 'Visual Studio Community 2026 (with the editor, about 10 GB)'
       Id = 'Microsoft.VisualStudio.Community'
       Workload = 'Microsoft.VisualStudio.Workload.NativeDesktop'
       SizeGb = 10
       Folder = "$env:ProgramFiles\Microsoft Visual Studio\18\Community" }
    @{ Key = 'buildtools'
       Name = 'Build Tools for Visual Studio 2026 (no editor, about 4 GB)'
       Id = 'Microsoft.VisualStudio.BuildTools'
       Workload = 'Microsoft.VisualStudio.Workload.VCTools'
       SizeGb = 4
       Folder = 'the standard folder of the Visual Studio Installer' }
)

$ok = $false
try {
    $missing = @(Get-MissingVsComponents)
    if (-not $missing.Count) {
        Write-Host "Visual Studio with the C++ tools: $Vs"
        $ok = $true
    } else {
        $instance = Get-AnyVsInstance
        if ($instance) {
            $ok = Add-VsComponents $instance $missing $log
        } else {
            $chosen = if ($Edition) {
                $vsEditions | Where-Object { $_.Key -eq $Edition } | Select-Object -First 1
            } else {
                $vsEditions[(Read-Choice 'Which edition of Visual Studio?' ($vsEditions | ForEach-Object { $_.Name }))]
            }
            Write-Host "Installs $($chosen.Name) into $($chosen.Folder), with the C++ tools, the CMake tools"
            Write-Host 'and the Windows 11 SDK. This means accepting the license terms of Microsoft, which winget'
            Write-Host 'and the installer show. Windows asks for administrator rights; the download is several'
            Write-Host "gigabytes and takes 20 to 60 minutes. It needs about $($chosen.SizeGb) GB on drive C:, wherever"
            Write-Host 'vcpkg goes.'
            if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
                Write-Host 'winget (App Installer) is not available. Install Visual Studio from' -ForegroundColor Yellow
                Write-Host 'https://visualstudio.microsoft.com/vs/community/ as described in BUILDING.md.' -ForegroundColor Yellow
            } elseif ((Confirm-FreeSpace $env:ProgramFiles $chosen.SizeGb $log) -and (Read-YesNo 'Install now?' $false)) {
                $adds = (@($chosen.Workload) + $VsRequiredComponents | ForEach-Object { "--add $_" }) -join ' '
                $override = "--wait --passive --norestart $adds"
                $rc = Invoke-Winget -Subcommand 'install' -Id $chosen.Id -ExtraArgs @('--override', $override) `
                    -Log $log -AcceptAgreements:$AcceptAgreements
                $ok = ($rc -eq 0)
            }
        }
        if ($ok) {
            Find-VisualStudio
            $missing = @(Get-MissingVsComponents)
            if ($missing.Count) {
                $msg = "Still missing: $($missing -join ', ')"
                Add-LogLine $log "# $msg"
                Write-Host $msg -ForegroundColor Red
                $ok = $false
            } else {
                Write-Host "Visual Studio with the C++ tools: $Vs"
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
