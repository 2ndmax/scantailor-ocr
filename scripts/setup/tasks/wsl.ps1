<#
.SYNOPSIS
  Setup WSL: Ubuntu 26.04, build packages (GCC, Qt 6, libraries) and Linux analysis tools
  (Clazy, Valgrind) for the WSL analysis runs.

.DESCRIPTION
  Shows the steps in a menu; each can be run on its own, 0 runs all of them in order:
    1. WSL: installs the Windows Subsystem for Linux itself, without a Linux ("wsl --install
       --no-distribution"). Needs administrator rights, virtualization switched on in the
       BIOS/UEFI, and a restart of Windows afterwards.
    2. Ubuntu 26.04: installs the Linux into a folder you choose ("wsl --install --distribution
       Ubuntu-26.04 --location <folder> --no-launch") and creates the default non-root Linux user
       (default: dev, configurable via -WslUser) in /etc/wsl.conf without the interactive Ubuntu
       first-run prompt. If Windows itself runs in a virtual machine, its host must allow nested
       virtualization.
    3. Build, test and packaging tools from support\ubuntu-packages.txt and
       support\ubuntu-appimage-packages.txt. apt-get runs as root, so no password is asked.
    4. Analysis tools: Clazy and Valgrind, as listed in support\ubuntu-analysis-packages.txt
       (needed for the Clazy and Valgrind runs).
    5. Coverage tools: Clang, compiler-rt and LLVM (llvm-profdata, llvm-cov), as listed in
       support\ubuntu-coverage-packages.txt (needed for the WSL code coverage run).
    6. Check: verifies GCC with UBSan/ASan, GCC with TSan, Clazy, Valgrind and Clang/LLVM.
  The output also goes to logs\04-setup-wsl.log.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\wsl.ps1

.PARAMETER Steps
  Run these steps without the menu (0 = all), taking the default answer of every question.

.PARAMETER DistroDir
  The folder of Ubuntu. Default: asked, suggesting D:\WSL\Ubuntu-26.04 if drive D: exists, else
  C:\WSL\Ubuntu-26.04.

.PARAMETER WslUser
  Default Linux user name created in Ubuntu during step 2 (non-root, added to sudo). Default: dev.

.PARAMETER Yes
  With -Steps: answer every question with yes (install).
#>
param(
    [int[]]$Steps = @(),
    [string]$DistroDir = '',
    [string]$WslUser = 'dev',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($WslUser -eq 'root' -or $WslUser -notmatch '^[a-z_][a-z0-9_-]{0,31}$') {
    throw "Invalid -WslUser '$WslUser': must be a non-root Linux user name (lowercase letters, digits, _ or -)."
}
$Unattended = $Steps.Count -gt 0
$AssumeYes = [bool]$Yes
$log = "$LogDir\04-setup-wsl.log"
$checkDir = "$LogDir\04-setup-wsl-check"

Write-Intro "ScanTailor OCR - set up WSL ($WslDistro) and Linux analysis tools" @(
    'This script installs the Windows Subsystem for Linux (WSL), Ubuntu in it, the build'
    'and packaging tools for ScanTailor OCR, and the Linux analysis tools (Clazy, Valgrind,'
    'Clang and LLVM). Nothing is installed without asking.'
    ''
    'Step 1 needs administrator rights and a restart of Windows. Step 2 asks for the folder of'
    'Ubuntu (about 6 GB with the packages of steps 3 and 4).'
)
$DistroDir = if ($DistroDir) { [IO.Path]::GetFullPath($DistroDir).TrimEnd('\') }
             else { Join-Path (Get-DefaultBase) "WSL\$WslDistro" }
New-Log $log 'setup 4: WSL, Ubuntu, build packages and analysis tools' -KeepPrevious

# Set by step 1 after installing WSL: the Linux can only be installed after a restart of Windows.
$RestartNeeded = $false

# WSL needs the virtualization of the processor. While a hypervisor runs (Hyper-V, or WSL
# already), Windows reports it as switched off, so that counts as switched on.
function Test-Virtualization {
    if ((Get-CimInstance Win32_ComputerSystem).HypervisorPresent) { return $true }
    return [bool](Get-CimInstance Win32_Processor | Select-Object -First 1).VirtualizationFirmwareEnabled
}

# Windows inside a virtual machine: WSL 2 then needs nested virtualization, which only the host
# can allow. Seen from inside, it can't be told whether the host does, so this is only a warning.
function Write-VirtualMachineNote {
    $system = Get-CimInstance Win32_ComputerSystem
    if ("$($system.Manufacturer) $($system.Model)" -notmatch 'Virtual Machine|VMware|VirtualBox|KVM|QEMU') { return }
    Write-Host 'Windows runs in a virtual machine. WSL 2 then needs nested virtualization, which the' -ForegroundColor Yellow
    Write-Host 'host must allow, else Ubuntu fails with HCS_E_HYPERV_NOT_INSTALLED. With Hyper-V, on' -ForegroundColor Yellow
    Write-Host 'the host, in PowerShell as administrator:' -ForegroundColor Yellow
    Write-Host '  1. Get-VM must be known there. If it is not, enable the module (a restart may follow):' -ForegroundColor Yellow
    Write-Host '       Enable-WindowsOptionalFeature -Online -FeatureName Microsoft-Hyper-V-Management-PowerShell' -ForegroundColor Yellow
    Write-Host '  2. Shut this virtual machine down.' -ForegroundColor Yellow
    Write-Host "  3. Set-VMProcessor -VMName 'MyVM' -ExposeVirtualizationExtensions `$true" -ForegroundColor Yellow
    Write-Host "     ('MyVM' is the name that Get-VM lists for this virtual machine.)" -ForegroundColor Yellow
    Write-Host '  4. Start the virtual machine again.' -ForegroundColor Yellow
}

function Invoke-AptInstall([string[]]$Packages, [switch]$Upgrade) {
    # --exec runs apt-get without a shell in between; DEBIAN_FRONTEND keeps it from asking.
    # -q and the Dpkg options switch off progress bars; <nul keeps WSL from allocating a PTY.
    $apt = "`"$WslExe`" -d $WslDistro -u root --exec env DEBIAN_FRONTEND=noninteractive apt-get -q " +
           '-o Dpkg::Progress-Fancy=0 -o Dpkg::Use-Pty=0'
    if ((Invoke-Shown "$apt update <nul" $log) -ne 0) { return $false }
    if ($Upgrade -and (Invoke-Shown "$apt upgrade -y <nul" $log) -ne 0) { return $false }
    if ((Invoke-Shown "$apt install -y $($Packages -join ' ') <nul" $log) -ne 0) { return $false }
    $missing = @(Get-MissingUbuntuPackages $Packages)
    if ($missing.Count) {
        Write-Host "Packages are still missing: $($missing -join ' ')" -ForegroundColor Red
        return $false
    }
    return $true
}

$stepWsl = {
    if (Test-Wsl) {
        Write-Host "WSL is there: $((Get-WslOutput '--version').Lines | Select-Object -First 1)"
        return $true
    }
    if (-not (Test-Virtualization)) {
        Write-Host 'The virtualization of the processor is switched off. Switch it on in the BIOS/UEFI' -ForegroundColor Red
        Write-Host '(often called "Intel VT-x", "Intel Virtualization Technology" or "SVM Mode"), then' -ForegroundColor Red
        Write-Host 'run this step again.' -ForegroundColor Red
        return $false
    }
    Write-VirtualMachineNote
    Write-Host 'Installs WSL with "wsl --install --no-distribution", without a Linux (step 2).'
    Write-Host 'Windows asks for administrator rights; restart Windows afterwards.'
    if (-not (Read-YesNo 'Install now?' $false)) { return $false }
    Add-LogLine $log "# $(Get-Stamp) wsl.exe --install --no-distribution (as administrator)"
    $process = Start-Process -FilePath 'wsl.exe' -ArgumentList '--install', '--no-distribution' -Verb RunAs -Wait -PassThru
    Add-LogLine $log "# Exit code: $($process.ExitCode)"
    if ($process.ExitCode -notin 0, 3010) {
        Write-Host "The installation ended with exit code $($process.ExitCode)." -ForegroundColor Red
        return $false
    }
    $script:RestartNeeded = $true
    Write-Host 'WSL is installed. Restart Windows, then run this script again for step 2.' -ForegroundColor Yellow
    return $true
}

$script:PreparedDistroDir = ''

$stepDistro = {
    if (Test-WslDistro) { Write-Host "$WslDistro is there."; return $true }
    if ($RestartNeeded) {
        Write-Host 'Restart Windows first, then run this script again for step 2.' -ForegroundColor Yellow
        return $false
    }
    if (-not (Test-Wsl)) { Write-Host 'WSL is missing: step 1.' -ForegroundColor Red; return $false }
    $folder = if ($BatchAutoConfirm -and $script:PreparedDistroDir) { $script:PreparedDistroDir }
              else { Read-Folder "Folder for $WslDistro" $DistroDir }
    $script:PreparedDistroDir = ''
    if ((Test-Path $folder) -and (Get-ChildItem -LiteralPath $folder -Force | Select-Object -First 1)) {
        Write-Host "$folder is not empty; choose an empty or new folder." -ForegroundColor Red
        return $false
    }
    $script:DistroDir = $folder
    Write-VirtualMachineNote
    Write-Host "Installs $WslDistro into $folder (a download of about 400 MB) and creates the default"
    Write-Host "Linux user '$WslUser' (non-root, without an interactive password prompt)."
    if (-not (Read-YesNo 'Install now?' $false)) { return $false }
    New-Item -ItemType Directory -Force $folder | Out-Null
    $install = "`"$WslExe`" --install --distribution $WslDistro --location `"$folder`" --no-launch"
    if ((Invoke-Shown $install $log) -ne 0 -or -not (Test-WslDistro)) {
        Write-Host "$WslDistro is not installed; see the messages above." -ForegroundColor Red
        return $false
    }
    # Create the default non-root user and configure /etc/wsl.conf via root so Ubuntu's
    # interactive OOBE prompt is bypassed and step 2 works unattended.
    $userSetup = "set -e; (id -u '$WslUser' >/dev/null 2>&1 || useradd -m -s /bin/bash -G sudo '$WslUser'); " +
                 "touch /etc/wsl.conf; " +
                 "if grep -q '^\[user\]' /etc/wsl.conf; then " +
                 "sed -i '/^\[user\]/,/^\[/{s/^default=.*/default=$WslUser/}' /etc/wsl.conf; " +
                 "grep -q '^default=$WslUser$' /etc/wsl.conf || sed -i '/^\[user\]/a default=$WslUser' /etc/wsl.conf; " +
                 "else printf '\n[user]\ndefault=$WslUser\n' >> /etc/wsl.conf; fi"
    if ((Invoke-Shown "`"$WslExe`" -d $WslDistro -u root --exec /bin/sh -c `"$userSetup`"" $log) -ne 0) {
        Write-Host "Failed to configure default Linux user '$WslUser'." -ForegroundColor Red
        return $false
    }
    if ((Invoke-Shown "`"$WslExe`" --terminate $WslDistro" $log) -ne 0) {
        Write-Host "Failed to restart $WslDistro after user configuration." -ForegroundColor Red
        return $false
    }
    $who = (Get-WslOutput "-d $WslDistro --exec whoami").Lines | Select-Object -First 1
    Add-LogLine $log "# Default WSL user: $who"
    if ($who -ne $WslUser) {
        Write-Host "Expected default WSL user '$WslUser', got '$who'." -ForegroundColor Red
        return $false
    }
    Write-Host "$WslDistro is installed (default user: $WslUser)."
    return $true
}

$stepBuildPackages = {
    if (-not (Test-WslDistro)) { Write-Host "$WslDistro is missing: step 2." -ForegroundColor Red; return $false }
    if (Test-UbuntuPackages $UbuntuSetupPackages) { Write-Host 'The build packages are there.'; return $true }
    Write-Host "Updates $WslDistro and installs the build packages with apt-get, as root (about 1.5 GB):"
    Write-Host "  $($UbuntuSetupPackages -join ' ')"
    if (-not (Read-YesNo 'Install now?' $false)) { return $false }
    return (Invoke-AptInstall $UbuntuSetupPackages -Upgrade)
}

$stepAnalysisPackages = {
    if (-not (Test-WslDistro)) { Write-Host "$WslDistro is missing: step 2." -ForegroundColor Red; return $false }
    if (Test-UbuntuAnalysisPackages) { Write-Host 'The analysis tools (clazy, valgrind) are there.'; return $true }
    Write-Host "Installs the extra Linux analysis tools in $WslDistro with apt-get, as root:"
    Write-Host "  $($UbuntuAnalysisPackages -join ' ')"
    if (-not (Read-YesNo 'Install now?' $false)) { return $false }
    return (Invoke-AptInstall $UbuntuAnalysisPackages)
}

$stepCoveragePackages = {
    if (-not (Test-WslDistro)) { Write-Host "$WslDistro is missing: step 2." -ForegroundColor Red; return $false }
    if (Test-UbuntuCoveragePackages) { Write-Host 'The coverage tools (clang, libclang-rt-dev, llvm) are there.'; return $true }
    Write-Host "Installs Clang, compiler-rt and LLVM (llvm-profdata, llvm-cov) in $WslDistro with apt-get, as root:"
    Write-Host "  $($UbuntuCoveragePackages -join ' ')"
    if (-not (Read-YesNo 'Install now?' $false)) { return $false }
    return (Invoke-AptInstall $UbuntuCoveragePackages)
}

$stepCheck = {
    if (-not (Test-UbuntuPackages $UbuntuSetupPackages)) { Write-Host 'The build packages are missing: step 3.' -ForegroundColor Red; return $false }
    Write-Host ((Get-WslOutput "-d $WslDistro --exec g++ --version").Lines | Select-Object -First 1)
    New-Item -ItemType Directory -Force $checkDir | Out-Null
    # Run without arguments, argc is 1: the addition overflows, which UBSan must report.
    [IO.File]::WriteAllText("$checkDir\check.cpp", (@(
        '#include <climits>'
        'int main(int argc, char**) {'
        '  int x = INT_MAX;'
        '  x += argc;'
        '  return x < 0 ? 1 : 0;'
        '}'
    ) -join "`n") + "`n", $Utf8)
    $inCheckDir = "`"$WslExe`" -d $WslDistro --cd `"$checkDir`" --exec"
    $build = "$inCheckDir g++ -std=c++17 -g -fsanitize=address,undefined -fno-sanitize-recover=all check.cpp -o check"
    if ((Invoke-Shown $build $log) -ne 0) { return $false }
    Add-LogLine $log "# $(Get-Stamp) $inCheckDir ./check"
    $result = Get-WslOutput "-d $WslDistro --cd `"$checkDir`" --exec ./check"
    $result.Lines | ForEach-Object { Add-LogLine $log $_ }
    Add-LogLine $log "# Exit code: $($result.Code)"
    if (($result.Code -eq 0) -or -not ($result.Lines -match 'runtime error: signed integer overflow')) {
        $result.Lines | ForEach-Object { Write-Host $_ }
        Write-Host 'UBSan did not report the overflow.' -ForegroundColor Red
        return $false
    }
    Write-Host 'GCC with UBSan and ASan works.'

    # Match the per-process ASLR setting used by the TSan analysis run.
    [IO.File]::WriteAllText("$checkDir\check_tsan.cpp", "int main() { return 0; }`n", $Utf8)
    if ((Invoke-Shown "$inCheckDir g++ -std=c++17 -g -fsanitize=thread check_tsan.cpp -o check_tsan" $log) -ne 0) { return $false }
    Add-LogLine $log "# $(Get-Stamp) $inCheckDir setarch x86_64 -R ./check_tsan"
    $tsanRes = Get-WslOutput "-d $WslDistro --cd `"$checkDir`" --exec setarch x86_64 -R ./check_tsan"
    $tsanRes.Lines | ForEach-Object { Add-LogLine $log $_ }
    Add-LogLine $log "# Exit code: $($tsanRes.Code)"
    if ($tsanRes.Code -ne 0) {
        $tsanRes.Lines | ForEach-Object { Write-Host $_ }
        Write-Host 'TSan test binary failed to run.' -ForegroundColor Red
        return $false
    }
    Write-Host 'GCC with ThreadSanitizer works.'

    if (Test-UbuntuAnalysisPackages) {
        $clazyVer = (Get-WslOutput "-d $WslDistro --exec clazy --version").Lines | Select-Object -First 1
        $vgVer = (Get-WslOutput "-d $WslDistro --exec valgrind --version").Lines | Select-Object -First 1
        Write-Host "Clazy:    $clazyVer"
        Write-Host "Valgrind: $vgVer"
    } else {
        Write-Host 'Optional analysis tools (clazy, valgrind) not installed yet (step 4).' -ForegroundColor Yellow
    }

    if (Test-UbuntuCoveragePackages) {
        $clangVer = (Get-WslOutput "-d $WslDistro --exec clang++ --version").Lines | Select-Object -First 1
        $covVer = (Get-WslOutput "-d $WslDistro --exec llvm-cov --version").Lines | Select-Object -First 1
        Write-Host "Clang:    $clangVer"
        Write-Host "llvm-cov: $covVer"
    } else {
        Write-Host 'Optional coverage tools (clang, libclang-rt-dev, llvm) not installed yet (step 5).' -ForegroundColor Yellow
    }
    return $true
}

$prepareWsl = {
    return @{
        Actions = @('Install WSL with "wsl --install --no-distribution"')
        Notes   = @('Windows asks for administrator rights; a Windows restart is required before step 2.')
    }
}
$prepareDistro = {
    $folder = Read-Folder "Folder for $WslDistro" $DistroDir
    if ((Test-Path $folder) -and (Get-ChildItem -LiteralPath $folder -Force | Select-Object -First 1)) {
        Write-Host "$folder is not empty; choose an empty or new folder." -ForegroundColor Red
        return $false
    }
    $script:PreparedDistroDir = $folder
    return @{
        Actions = @("Install $WslDistro into $folder (~400 MB) with default Linux user '$WslUser'")
    }
}
$prepareBuildPackages = {
    return @{ Actions = @("Run apt-get upgrade and install $($UbuntuSetupPackages.Count) build/packaging packages in $WslDistro (~1.5 GB)") }
}
$prepareAnalysisPackages = {
    return @{ Actions = @("Install $($UbuntuAnalysisPackages -join ', ') in $WslDistro via apt-get") }
}
$prepareCoveragePackages = {
    return @{ Actions = @("Install $($UbuntuCoveragePackages -join ', ') in $WslDistro via apt-get") }
}

$menu = @(
    @{ Group = 'WSL & Ubuntu'
       Title = 'WSL itself (administrator rights, then a restart of Windows)'
       Done = { Test-Wsl }; Prepare = $prepareWsl; Run = $stepWsl }
    @{ Group = 'WSL & Ubuntu'
       Title = "$WslDistro, into a folder of your choice"
       Done = { Test-WslDistro }; Prepare = $prepareDistro; Run = $stepDistro }
    @{ Group = 'Packages in Ubuntu'
       Title = 'Build packages: GCC, CMake, Ninja, Qt 6, libraries, DEB and AppImage tools'
       Done = { Test-UbuntuPackages $UbuntuSetupPackages }; Prepare = $prepareBuildPackages; Run = $stepBuildPackages }
    @{ Group = 'Packages in Ubuntu'
       Title = 'Analysis tools: Clazy and Valgrind (runs: clazy, valgrind)'
       Done = { Test-UbuntuAnalysisPackages }; Prepare = $prepareAnalysisPackages; Run = $stepAnalysisPackages }
    @{ Group = 'Packages in Ubuntu'
       Title = 'Coverage tools: Clang, compiler-rt and LLVM (runs: coverage)'
       Done = { Test-UbuntuCoveragePackages }; Prepare = $prepareCoveragePackages; Run = $stepCoveragePackages }
    @{ Group = 'Verification'
       Title = 'Check GCC (UBSan/ASan, TSan), Clazy, Valgrind and Clang/LLVM'
       Run = $stepCheck }
)
$status = {
    "Log: $log"
    ''
    if (Test-Wsl) { "  WSL              installed ($((Get-WslOutput '--version').Lines | Select-Object -First 1))" }
    else { '  WSL              missing (step 1)' }
    if (Test-WslDistro) { "  $($WslDistro.PadRight(15))  installed" } else { "  $($WslDistro.PadRight(15))  missing (step 2)" }
    $missingBuild = @(Get-MissingUbuntuPackages $UbuntuSetupPackages)
    if (-not $missingBuild.Count) { '  Build packages   installed' }
    else { "  Build packages   $($missingBuild.Count) of $($UbuntuSetupPackages.Count) missing (step 3)" }
    $missingTools = @(Get-MissingUbuntuAnalysisPackages)
    if (-not $missingTools.Count) { '  Analysis tools   installed (clazy, valgrind)' }
    else { "  Analysis tools   missing: $($missingTools -join ', ') (step 4)" }
    $missingCov = @(Get-MissingUbuntuCoveragePackages)
    if (-not $missingCov.Count) { '  Coverage tools   installed (clang, libclang-rt-dev, llvm)' }
    else { "  Coverage tools   missing: $($missingCov -join ', ') (step 5)" }
}
$ok = Invoke-StepMenu "ScanTailor OCR - set up WSL ($WslDistro) and Linux analysis tools" $status $menu $Steps
Add-LogLine $log "# End: $(Get-Stamp)"
if ($ok) { exit 0 } else { exit 1 }
