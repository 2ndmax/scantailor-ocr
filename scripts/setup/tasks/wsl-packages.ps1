<#
.SYNOPSIS
  Setup 11-13: Install Ubuntu packages in WSL (build, analysis, or coverage sets).

.DESCRIPTION
  Installs one of the Ubuntu package sets into Ubuntu-26.04 via apt-get (as root, non-interactive):
    -Set build     (11): GCC, CMake, Ninja, Qt 6, libraries, DEB and AppImage tools (with apt upgrade)
    -Set analysis  (12): Clazy and Valgrind (for runs 14 and 15)
    -Set coverage  (13): Clang, compiler-rt and LLVM (for run 16)

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\wsl-packages.ps1 -Set build

.PARAMETER Set
  Package set to install: build, analysis, or coverage.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [Parameter(Mandatory)]
    [ValidateSet('build', 'analysis', 'coverage')]
    [string]$Set,
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes

$config = switch ($Set) {
    'build' {
        @{ Num = '11'; LogName = '11-wsl-build.log'; Title = 'Ubuntu build, test and packaging packages'
           Packages = $UbuntuSetupPackages; Upgrade = $true
           AlreadyMsg = 'The build packages are there.'
           PromptDesc = "Updates $WslDistro and installs the build packages with apt-get, as root (about 1.5 GB):" }
    }
    'analysis' {
        @{ Num = '12'; LogName = '12-wsl-analysis.log'; Title = 'Ubuntu analysis tools (clazy, valgrind)'
           Packages = $UbuntuAnalysisPackages; Upgrade = $false
           AlreadyMsg = 'The analysis tools (clazy, valgrind) are there.'
           PromptDesc = "Installs the extra Linux analysis tools in $WslDistro with apt-get, as root:" }
    }
    'coverage' {
        @{ Num = '13'; LogName = '13-wsl-coverage.log'; Title = 'Ubuntu coverage tools (clang, llvm)'
           Packages = $UbuntuCoveragePackages; Upgrade = $false
           AlreadyMsg = 'The coverage tools (clang, libclang-rt-dev, llvm) are there.'
           PromptDesc = "Installs Clang, compiler-rt and LLVM (llvm-profdata, llvm-cov) in $WslDistro with apt-get, as root:" }
    }
}

$log = Join-Path $script:LogDir $config.LogName
New-Log $log "setup $($config.Num): $($config.Title)" -KeepPrevious

$ok = $false
try {
    if (-not (Test-WslDistro)) {
        Write-Host "$WslDistro is missing: run setup step 10 (ubuntu) first." -ForegroundColor Red
    } elseif (Test-UbuntuPackages $config.Packages) {
        Write-Host $config.AlreadyMsg
        $ok = $true
    } else {
        Write-Host $config.PromptDesc
        Write-Host "  $($config.Packages -join ' ')"
        if (Read-YesNo 'Install now?' $false) {
            $ok = Invoke-AptInstall $config.Packages $log -Upgrade:($config.Upgrade)
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
