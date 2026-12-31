<#
.SYNOPSIS
  Shared helpers for the setup scripts in scripts\setup\. Dot-sourced after ..\..\support\common.ps1.

.DESCRIPTION
  Provides prompts, path/space checks, Visual Studio installer helpers, winget and uv installers,
  WSL/Ubuntu apt helpers, tool/component readiness probes, and MCP client detection used by
  scripts\setup\setup.ps1, scripts\setup\support\status.ps1, and scripts\setup\tasks\*.ps1.
#>

$LogDir = "$(Split-Path $PSScriptRoot)\logs"

# Pinned tool versions and shared constants.
$UvMinVersion = '0.13.9'
$GraphifyVersion = '0.9.112'
$GraphifyPython = '3.13'
$ClangUmlVersion = '0.6.3'
$ClangUmlSha256 = '9e4f3881ac1b003bf587a56e433e440e7e60a28712129ead2af83e41ec2e2886'
$ClangUmlRepo = 'bkryza/clang-uml'
$GraphvizVersion = '16.1.1'
$GraphvizId = 'Graphviz.Graphviz'
$ClaudeGraphifySkill = "$env:USERPROFILE\.claude\skills\graphify\SKILL.md"

$McpServerName = 'scantailor-ocr'
$McpServerProgram = 'scantailor-ocr-mcp'
$McpServerDir = "$Root\tools\mcp"
$McpConfigHelper = "$PSScriptRoot\mcp-config.py"

$VsRequiredComponents = @(
    'Microsoft.VisualStudio.Component.VC.Tools.x86.x64'
    'Microsoft.VisualStudio.Component.VC.CMake.Project'
    'Microsoft.VisualStudio.Component.Windows11SDK.26100'
)

$GitTools = @(
    @{ Name = 'Git'; Command = 'git'; Id = 'Git.Git'; Folder = "$env:ProgramFiles\Git" }
    @{ Name = 'GitHub CLI (gh)'; Command = 'gh'; Id = 'GitHub.cli'; Folder = "$env:ProgramFiles\GitHub CLI" }
)

# A suggestion for a folder on drive D: if that drive is a ready hard disk, else on C:. A DVD,
# a USB stick or a network drive D: is not suggested: unattended, the suggestion is taken as it is.
function Get-DefaultBase {
    $d = New-Object System.IO.DriveInfo('D')
    if ($d.IsReady -and ($d.DriveType -eq [System.IO.DriveType]::Fixed)) { return 'D:\' }
    return 'C:\'
}

# Asks for a folder; Enter takes $Default. The folder must not contain spaces or non-ASCII
# characters, as some of the build tools (vcpkg's ports among them) fail on such paths.
function Read-Folder([string]$Question, [string]$Default) {
    if (-not $Unattended) {
        Write-Host 'Press Enter to use the suggestion in brackets, or type another folder'
        Write-Host '(without spaces or non-English characters).'
    }
    while ($true) {
        $answer = $Default
        if (-not $Unattended) {
            $typed = Read-Host "$Question [$Default]"
            if ($typed.Trim()) { $answer = $typed.Trim().Trim('"') }
        }
        try {
            $answer = [IO.Path]::GetFullPath($answer)
        } catch {
            if ($Unattended) { throw "Invalid folder path '$answer': $($_.Exception.Message)" }
            Write-Host "Invalid folder path: $($_.Exception.Message)" -ForegroundColor Yellow
            continue
        }
        if ($answer -match '\s' -or $answer -match '[^\x21-\x7E]') {
            if ($Unattended) { throw "The folder must not contain spaces or non-English characters: $answer" }
            Write-Host 'The folder must not contain spaces or non-English characters.' -ForegroundColor Yellow
            continue
        }
        # A drive root keeps its backslash: "D:" alone would mean the current folder on D:.
        if ($answer.Length -gt 3) { $answer = $answer.TrimEnd('\') }
        return $answer
    }
}

# A choice between numbered options; Enter takes the first. Unattended: the first.
function Read-Choice([string]$Question, [string[]]$Options) {
    if ($Unattended) { return 0 }
    Write-Host $Question
    for ($i = 0; $i -lt $Options.Count; $i++) { Write-Host ("  {0}  {1}" -f ($i + 1), $Options[$i]) }
    while ($true) {
        $typed = (Read-Host 'Choice [1]').Trim()
        if (-not $typed) { return 0 }
        $n = 0
        if ([int]::TryParse($typed, [ref]$n) -and $n -ge 1 -and $n -le $Options.Count) { return $n - 1 }
    }
}

# Asks which version to install: the tested one, or the newest. Unattended or with -Latest: -Latest decides.
function Read-VersionChoice([string]$Tool, [string]$Tested, [switch]$Latest) {
    if ($Latest) { return $true }
    if ($Unattended) { return $false }
    return ((Read-Choice "Which version of $Tool?" @(
        "the version this setup was tested with ($Tested)"
        'the newest one (not tested with this setup)')) -eq 1)
}

# Warns when the drive of $Path has less than $NeededGb free. Returns $false when the user stops.
function Confirm-FreeSpace([string]$Path, [int]$NeededGb, [string]$Log = '') {
    $drive = [IO.Path]::GetPathRoot([IO.Path]::GetFullPath($Path))
    $info = New-Object IO.DriveInfo $drive
    # A missing drive is reported by the step itself, when it fails to write there.
    if (-not $info.IsReady) { return $true }
    $freeGb = [math]::Floor($info.AvailableFreeSpace / 1GB)
    if ($Log) { Add-LogLine $Log "# $(Get-Stamp) Free on $drive`: $freeGb GB, needed: about $NeededGb GB" }
    if ($freeGb -ge $NeededGb) { return $true }
    Write-Host "Only $freeGb GB are free on $drive; this needs about $NeededGb GB." -ForegroundColor Yellow
    return (Read-YesNo 'Continue anyway?' $false -AlwaysAsk)
}

# --- Visual Studio & analysis component probes ------------------------------------------------

# The installation folder of the newest Visual Studio, with or without the C++ tools, or $null.
function Get-AnyVsInstance {
    if (-not (Test-Path "$vswhereDir\vswhere.exe")) { return $null }
    return (& "$vswhereDir\vswhere.exe" -latest -products * -property installationPath)
}

# The C++ components that the newest installed Visual Studio lacks (all of them without one).
function Get-MissingVsComponents {
    $missing = @()
    foreach ($id in $VsRequiredComponents) {
        if ($id -like '*Windows11SDK*') {
            # Any Windows 10/11 SDK will do; it is found by its headers, whatever its version.
            if (Test-Path "${env:ProgramFiles(x86)}\Windows Kits\10\Include\*\um\windows.h") { continue }
        } elseif ($Vs -and (& "$vswhereDir\vswhere.exe" -latest -products * -requires $id -property installationPath)) {
            continue
        }
        $missing += $id
    }
    return $missing
}

function Get-MissingGitTools {
    return @($GitTools | Where-Object { -not (Get-Command $_.Command -ErrorAction SilentlyContinue) })
}

function Test-ClangCl { return [bool]($Vs -and (Test-Path "$LlvmBin\clang-cl.exe")) }
function Test-ClangRuntime {
    return [bool]((Test-ClangCl) -and
        (Test-Path "$LlvmBin\..\lib\clang\*\lib\windows\clang_rt.asan_dynamic-x86_64.lib"))
}
# The MSVC standard library links stl_asan.lib when built with ASan; it comes with the
# component "C++ AddressSanitizer", not with the Clang compiler.
function Test-StlAsan { return [bool]($Vs -and (Test-Path "$Vs\VC\Tools\MSVC\*\lib\x64\stl_asan.lib")) }
# libFuzzer of MSVC (run 08), from the same component.
function Test-MsvcFuzzer {
    return [bool]($Vs -and (Test-Path "$Vs\VC\Tools\MSVC\*\lib\x64\clang_rt.fuzzer_MD-x86_64.lib"))
}
function Test-Sanitizers { return ((Test-ClangRuntime) -and (Test-StlAsan)) }
function Test-NetSdk {
    return [bool](Test-Path "${env:ProgramFiles(x86)}\Windows Kits\NETFXSDK\*\Lib\um\x64\mscoree.lib")
}
function Get-Cpfe {
    if (-not $env:EDG_ROOT) { $env:EDG_ROOT = [Environment]::GetEnvironmentVariable('EDG_ROOT', 'User') }
    if (-not $env:EDG_ROOT) { return $null }
    $cpfe = "$env:EDG_ROOT\build\msvc-release\bin\cpfe.exe"
    if (Test-Path -LiteralPath $cpfe -ErrorAction SilentlyContinue) { return $cpfe }
    return $null
}

# Adds components to an installed Visual Studio with its installer. Returns $true on success.
function Add-VsComponents([string]$Instance, [string[]]$Components, [string]$Log) {
    Write-Host "Adds to the Visual Studio in $Instance`:"
    $Components | ForEach-Object { Write-Host "  $_" }
    Write-Host 'Close Visual Studio first. Windows asks for administrator rights.'
    if (-not (Read-YesNo 'Add them now?' $false)) { return $false }
    $installer = "$vswhereDir\setup.exe"
    $arguments = @('modify', '--installPath', "`"$Instance`"", '--passive', '--norestart') +
                 ($Components | ForEach-Object { '--add', $_ })
    Add-LogLine $Log "# $(Get-Stamp) `"$installer`" $($arguments -join ' ')"
    $process = Start-Process -FilePath $installer -ArgumentList $arguments -Verb RunAs -Wait -PassThru
    Add-LogLine $Log "# Exit code: $($process.ExitCode)"
    # 3010: done, a restart of Windows is needed to finish.
    if ($process.ExitCode -eq 3010) { Write-Host 'Done; restart Windows when convenient.' -ForegroundColor Yellow }
    return ($process.ExitCode -in 0, 3010)
}

# --- Downloads & visible command runner -------------------------------------------------------

# Downloads a file; curl.exe (Windows 10 1803 and later) is much faster than Invoke-WebRequest in Windows PowerShell 5.1.
function Save-Download([string]$Url, [string]$OutFile, [string]$Log = '') {
    Write-Host "Downloading $Url"
    if ($Log) { Add-LogLine $Log "# $(Get-Stamp) Download $Url" }
    if (Get-Command curl.exe -ErrorAction SilentlyContinue) {
        # --progress-bar: one bar with the percentage instead of curl's table of numbers.
        & curl.exe --location --fail --retry 3 --progress-bar --output $OutFile $Url
        $ok = ($LASTEXITCODE -eq 0)
    } else {
        # The progress bar slows Invoke-WebRequest down by orders of magnitude.
        $oldProgress = $ProgressPreference
        $ProgressPreference = 'SilentlyContinue'
        try {
            Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $OutFile
            $ok = $true
        } catch {
            Write-Host $_.Exception.Message -ForegroundColor Red
            $ok = $false
        } finally {
            $ProgressPreference = $oldProgress
        }
    }
    if (-not $ok) {
        # A partial file would look like a finished download on the next run.
        if (Test-Path -LiteralPath $OutFile) { Remove-Item -LiteralPath $OutFile }
        Write-Host "Download failed: $Url" -ForegroundColor Red
    }
    return $ok
}

function Write-Step([string]$Text) {
    Write-Host ''
    Write-Host "== $Text" -ForegroundColor Cyan
}

# Runs a command line through cmd (in the Visual Studio developer environment with -InVsEnv) and
# shows its output while it runs; the output also goes to $Log. Returns the exit code.
# CreateNoWindow gives cmd its own hidden console, so chcp 65001 (needed for UTF-8 tool output)
# does not change the user's PowerShell console code page or font.
function Invoke-Shown([string]$CommandLine, [string]$Log, [switch]$InVsEnv) {
    if ($InVsEnv -and -not $Vs) {
        throw 'No Visual Studio installation with the C++ tools found.'
    }
    Add-LogLine $Log "`r`n# $(Get-Stamp) Command: $CommandLine"
    Write-Host "> $CommandLine" -ForegroundColor DarkGray
    $full = if ($InVsEnv) { "call `"$Vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && $CommandLine" } else { $CommandLine }
    $tmpCmd = Join-Path ([IO.Path]::GetTempPath()) ('st-cmd-' + [guid]::NewGuid().ToString('N') + '.cmd')
    [IO.File]::WriteAllLines($tmpCmd, @('@echo off', 'chcp 65001 >nul', $full), $Utf8)
    $writer = New-Object IO.StreamWriter($Log, $true, $Utf8)
    $writer.AutoFlush = $true
    $proc = $null
    try {
        $psi = New-Object Diagnostics.ProcessStartInfo
        $psi.FileName = 'cmd.exe'
        $psi.Arguments = "/c `"`"$tmpCmd`" 2>&1`""
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $true
        $psi.RedirectStandardOutput = $true
        $psi.StandardOutputEncoding = $Utf8
        $proc = [Diagnostics.Process]::Start($psi)
        while ($null -ne ($line = $proc.StandardOutput.ReadLine())) {
            Write-Host $line
            $writer.WriteLine($line)
        }
        $proc.WaitForExit()
        $rc = $proc.ExitCode
    } finally {
        if ($proc) {
            try {
                if (-not $proc.HasExited) {
                    & "$env:SystemRoot\System32\taskkill.exe" /PID $proc.Id /T /F 2>&1 | Out-Null
                    $proc.WaitForExit(5000) | Out-Null
                }
            } catch {}
            $proc.Dispose()
        }
        $writer.Close()
        Remove-Item -LiteralPath $tmpCmd -ErrorAction SilentlyContinue
    }
    Add-LogLine $Log "# Exit code: $rc"
    return $rc
}

# The version number a tool prints ("graphify 0.9.112", "uv 0.13.9"), or ''. Graphviz's dot
# prints it for -V, and to stderr ("dot - graphviz version 16.1.1 (...)").
function Get-ToolVersion([string]$Exe, [string]$Arguments = '--version 2>nul') {
    if (-not $Exe) { return '' }
    $line = cmd /c "`"$Exe`" $Arguments" | Select-Object -First 1
    if ("$line" -match '(\d+\.\d+\.\d+)') { return $Matches[1] }
    return ''
}

# --- WSL helpers ------------------------------------------------------------------------------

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

function Invoke-AptInstall([string[]]$Packages, [string]$Log, [switch]$Upgrade) {
    # --exec runs apt-get without a shell in between; DEBIAN_FRONTEND keeps it from asking.
    # -q and the Dpkg options switch off progress bars; <nul keeps WSL from allocating a PTY.
    $apt = "`"$WslExe`" -d $WslDistro -u root --exec env DEBIAN_FRONTEND=noninteractive apt-get -q " +
           '-o Dpkg::Progress-Fancy=0 -o Dpkg::Use-Pty=0'
    if ((Invoke-Shown "$apt update <nul" $Log) -ne 0) { return $false }
    if ($Upgrade -and (Invoke-Shown "$apt upgrade -y <nul" $Log) -ne 0) { return $false }
    if ((Invoke-Shown "$apt install -y $($Packages -join ' ') <nul" $Log) -ne 0) { return $false }
    $missing = @(Get-MissingUbuntuPackages $Packages)
    if ($missing.Count) {
        Write-Host "Packages are still missing: $($missing -join ' ')" -ForegroundColor Red
        return $false
    }
    return $true
}

# --- winget & uv ------------------------------------------------------------------------------

# Set when the user confirmed winget package licenses up front in a batch, or via -AcceptAgreements.
$AcceptWingetAgreements = $false

# Runs winget directly in the console (so agreements and prompts can be answered) and logs the call.
function Invoke-Winget {
    param(
        [string]$Subcommand = 'install',
        [Parameter(Mandatory)][string]$Id,
        [string[]]$ExtraArgs = @(),
        [Parameter(Mandatory)][string]$Log,
        [switch]$AcceptAgreements
    )
    if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
        throw 'winget (App Installer) is not available.'
    }
    $agreementArgs = @()
    if ($AcceptAgreements -or $script:AcceptWingetAgreements) {
        if ($ExtraArgs -notcontains '--accept-source-agreements') { $agreementArgs += '--accept-source-agreements' }
        if ($ExtraArgs -notcontains '--accept-package-agreements') { $agreementArgs += '--accept-package-agreements' }
    }
    $wingetArgs = @($Subcommand, '--id', $Id, '--exact', '--source', 'winget') + $agreementArgs + $ExtraArgs
    Add-LogLine $Log "# $(Get-Stamp) winget $($wingetArgs -join ' ')"
    # Run directly in the console, so the questions of winget can be answered.
    # Out-Host keeps winget stdout out of the function's return pipeline.
    & winget @wingetArgs | Out-Host
    $rc = $LASTEXITCODE
    Add-LogLine $Log "# Exit code: $rc"
    return $rc
}

# Ensures $Folder is in the user's PATH environment variable (persisted) and current process PATH.
function Add-UserPath([string]$Folder, [string]$Log = '') {
    $norm = $Folder.TrimEnd('\')
    $userPath = [Environment]::GetEnvironmentVariable('Path', 'User')
    $entries = @($userPath -split ';' | Where-Object { $_ })
    if (($entries | ForEach-Object { $_.TrimEnd('\') }) -notcontains $norm) {
        $newUserPath = (@($entries) + $Folder) -join ';'
        [Environment]::SetEnvironmentVariable('Path', $newUserPath, 'User')
        if ($Log) { Add-LogLine $Log "# $(Get-Stamp) Added to user PATH: $Folder" }
    }
    Update-Path
}

# Version, URL and SHA-256 checksum of the latest Windows x64 uv release on GitHub, or $null.
function Get-NewestUvRelease {
    $repo = 'astral-sh/uv'
    $assetName = 'uv-x86_64-pc-windows-msvc.zip'
    try {
        $release = Invoke-RestMethod -UseBasicParsing -Headers @{ 'User-Agent' = 'scantailor-ocr-setup' } `
            "https://api.github.com/repos/$repo/releases/latest"
    } catch {
        Write-Host "The newest release of uv is not known: $($_.Exception.Message)" -ForegroundColor Red
        return $null
    }
    $asset = @($release.assets | Where-Object { $_.name -eq $assetName }) | Select-Object -First 1
    if (-not $asset) {
        Write-Host "Release $($release.tag_name) of uv has no $assetName asset." -ForegroundColor Red
        return $null
    }
    $sha256 = if ("$($asset.digest)" -match '^sha256:([0-9a-f]{64})$') { $Matches[1].ToLowerInvariant() } else { '' }
    if (-not $sha256) {
        $sumAsset = @($release.assets | Where-Object { $_.name -eq "$assetName.sha256" }) | Select-Object -First 1
        if ($sumAsset) {
            try {
                $sumText = Invoke-RestMethod -UseBasicParsing -Headers @{ 'User-Agent' = 'scantailor-ocr-setup' } $sumAsset.browser_download_url
                if ("$sumText" -match '([0-9a-fA-F]{64})') { $sha256 = $Matches[1].ToLowerInvariant() }
            } catch {}
        }
    }
    return @{ Version = "$($release.tag_name)".TrimStart('v'); Url = $asset.browser_download_url; Sha256 = $sha256 }
}

# Downloads and verifies the latest official uv release ZIP from GitHub into $(Get-UvToolBin).
# Works identically in both standard and administrator shells without relying on winget.
function Install-UvRelease([string]$Log) {
    $release = Get-NewestUvRelease
    if (-not $release) { return $false }
    if (-not $release.Sha256) {
        Write-Host "GitHub gives no SHA-256 checksum for uv $($release.Version); it is not installed." -ForegroundColor Red
        return $false
    }
    $binDir = Get-UvToolBin
    $downloadDir = "$env:TEMP\scantailor-ocr-setup"
    New-Item -ItemType Directory -Force $downloadDir | Out-Null
    $zip = "$downloadDir\$(Split-Path $release.Url -Leaf)"
    $staging = Join-Path $downloadDir ('uv-unpack-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    if (-not (Save-Download $release.Url $zip $Log)) { return $false }
    try {
        $hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLowerInvariant()
        $expected = $release.Sha256.ToLowerInvariant()
        Add-LogLine $Log "# SHA-256: $hash (expected $expected)"
        if ($hash -ne $expected) {
            Write-Host "The uv download has the wrong checksum ($hash); it is deleted." -ForegroundColor Red
            return $false
        }
        New-Item -ItemType Directory -Force $staging | Out-Null
        if (Get-Command tar.exe -ErrorAction SilentlyContinue) {
            & tar.exe -xf $zip -C $staging
            if ($LASTEXITCODE -ne 0) {
                Write-Host "Unpacking uv failed (tar exit code $LASTEXITCODE)." -ForegroundColor Red
                return $false
            }
        } else {
            Add-Type -AssemblyName System.IO.Compression.FileSystem
            [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $staging)
        }
        $exes = @(Get-ChildItem -LiteralPath $staging -Recurse -Filter '*.exe' -File)
        if (-not ($exes | Where-Object { $_.Name -eq 'uv.exe' })) {
            Write-Host 'The uv archive did not contain uv.exe.' -ForegroundColor Red
            return $false
        }
        New-Item -ItemType Directory -Force $binDir | Out-Null
        foreach ($exe in $exes) {
            Copy-Item -LiteralPath $exe.FullName -Destination (Join-Path $binDir $exe.Name) -Force
        }
        Add-LogLine $Log "# $(Get-Stamp) Installed uv $($release.Version) into $binDir"
        Add-UserPath $binDir $Log
        return $true
    } finally {
        Remove-Item -LiteralPath $zip -Force -ErrorAction SilentlyContinue
        Remove-Item -LiteralPath $staging -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# Installs (or with -Force, updates) uv from the official GitHub release into $(Get-UvToolBin).
# $Purpose says what uv is needed for, shown before installing. Returns $true when uv is there afterwards.
function Install-Uv([string]$Purpose, [string]$Log, [switch]$Force) {
    $uv = Find-Uv
    if (-not $uv -or $Force) {
        $binDir = Get-UvToolBin
        $action = if ($Force) { 'Updates' } else { 'Installs' }
        $prompt = if ($Force) { 'Update now?' } else { 'Install now?' }
        Write-Host "$action uv from the official GitHub release (astral-sh/uv, SHA-256 verified) into $binDir. $Purpose"
        if (-not (Read-YesNo $prompt ([bool]$Force))) { return $false }
        if (-not (Install-UvRelease $Log)) { return $false }
        $uv = Find-Uv
        if (-not $uv) { Write-Host "uv was unpacked to $binDir, but uv.exe was not found." -ForegroundColor Red; return $false }
    }
    Write-Host "uv: $uv ($(Get-ToolVersion $uv))"
    return $true
}

function Test-UvDirs {
    return [bool]([Environment]::GetEnvironmentVariable('UV_PYTHON_INSTALL_DIR', 'User') -and
                  [Environment]::GetEnvironmentVariable('UV_TOOL_DIR', 'User'))
}

function Test-UvReady {
    $uv = Find-Uv
    if (-not $uv) { return $false }
    $ver = Get-ToolVersion $uv
    if (-not $ver -or ([version]$ver -lt [version]$UvMinVersion)) { return $false }
    return (Test-UvDirs)
}

# The folder uv keeps its Pythons ($Kind 'python') or tools ('tool') in now, or ''.
function Get-UvDirInUse([string]$Uv, [string]$Kind) {
    return "$(cmd /c "`"$Uv`" $Kind dir 2>nul" | Select-Object -First 1)".Trim()
}

# Sets UV_PYTHON_INSTALL_DIR and UV_TOOL_DIR for the user account (see $UvHome in common.ps1),
# unless they are set already. $IfDeclined is shown when the user answers no: what then does not
# work, and how to set them later. Returns $true when both are set afterwards.
function Set-UvDirs([string]$IfDeclined, [string]$Log) {
    $uv = Find-Uv
    if (-not $uv) { Write-Host 'uv is missing; install it first.' -ForegroundColor Red; return $false }
    $dirs = @(@{ Name = 'UV_PYTHON_INSTALL_DIR'; Kind = 'python'; Value = "$UvHome\python" },
              @{ Name = 'UV_TOOL_DIR'; Kind = 'tool'; Value = "$UvHome\tools" })
    # Folders set before, by this setup or by the user, are kept.
    $missing = @($dirs | Where-Object { -not [Environment]::GetEnvironmentVariable($_.Name, 'User') })
    foreach ($item in $dirs) {
        if ($missing -notcontains $item) {
            Write-Host "$($item.Name) = $([Environment]::GetEnvironmentVariable($item.Name, 'User')) (set before, kept)"
        }
    }
    if (-not $missing.Count) { return $true }

    Write-Host 'uv is to keep its Pythons and tools outside AppData: a program installed as an app package,'
    Write-Host 'such as the Claude desktop app, has its writes there redirected, and uv then cannot find the'
    Write-Host 'Python it has just installed. Sets for your user account:'
    foreach ($item in $missing) { Write-Host "  $($item.Name) = $($item.Value)" }
    # What uv has in the folders it uses now, it no longer sees once they are moved.
    $inUse = @(foreach ($item in $missing) {
            $dir = Get-UvDirInUse $uv $item.Kind
            if ($dir -and (Test-Path -LiteralPath $dir) -and
                (Get-ChildItem -LiteralPath $dir -Force -ErrorAction SilentlyContinue | Select-Object -First 1)) { $dir }
        })
    foreach ($dir in $inUse) {
        Write-Host "uv has Pythons or tools in $dir; after this, uv no longer sees them." -ForegroundColor Yellow
    }
    if (-not (Read-YesNo 'Set them now?' ($inUse.Count -eq 0) -AlwaysAsk:($inUse.Count -gt 0))) {
        Write-Host "Not set. $IfDeclined" -ForegroundColor Yellow
        return $false
    }
    foreach ($item in $missing) {
        [Environment]::SetEnvironmentVariable($item.Name, $item.Value, 'User')
        [Environment]::SetEnvironmentVariable($item.Name, $item.Value, 'Process')
        Add-LogLine $Log "# $(Get-Stamp) $($item.Name)=$($item.Value) (user environment)"
    }
    Write-Host 'Set for your user account; windows opened from now on see them.'
    return $true
}

# --- MCP CLI & client config helpers ----------------------------------------------------------

# The CLI: $Cli, SCANTAILOR_OCR_CLI (window or user account), the build of this repository, PATH.
function Find-McpCli([string]$Cli = '') {
    if ($Cli) { return [IO.Path]::GetFullPath($Cli) }
    $fromEnv = @($env:SCANTAILOR_OCR_CLI, [Environment]::GetEnvironmentVariable('SCANTAILOR_OCR_CLI', 'User'))
    return (Find-Tool 'scantailor-ocr-cli' ($fromEnv + @("$Root\build\scantailor-ocr-cli.exe")))
}

# '' when the CLI answers --profile-list with schema version 1 (what the server checks at its
# start), else why not.
function Test-McpCli([string]$Exe) {
    if (-not $Exe -or -not (Test-Path -LiteralPath $Exe -PathType Leaf)) { return 'not found' }
    $output = cmd /c "`"$Exe`" --profile-list 2>nul"
    if ($LASTEXITCODE -ne 0) { return "--profile-list ended with exit code $LASTEXITCODE (too old?)" }
    try { $json = ($output -join "`n") | ConvertFrom-Json } catch { return '--profile-list printed no JSON (too old?)' }
    if ($json.schemaVersion -ne 1) { return "--profile-list has schema version '$($json.schemaVersion)', not 1" }
    return ''
}

# Runs mcp-config.py through uv; returns its output lines. Throws when it fails.
function Invoke-McpConfig([string[]]$Arguments, [switch]$ReadOnly) {
    $uv = Find-Uv
    if (-not $uv) { throw 'uv is missing; run setup step 15 (uv) first.' }
    $uvArgs = @('run', '--no-project', '--quiet')
    if ($ReadOnly) { $uvArgs += '--no-python-downloads' }
    $uvArgs += @('python', $McpConfigHelper) + $Arguments
    $hasPrevUtf8 = Test-Path Env:PYTHONUTF8
    $prevUtf8 = $env:PYTHONUTF8
    try {
        $env:PYTHONUTF8 = '1'
        $output = & $uv @uvArgs
    } finally {
        if ($hasPrevUtf8) { $env:PYTHONUTF8 = $prevUtf8 } else { Remove-Item Env:PYTHONUTF8 -ErrorAction SilentlyContinue }
    }
    if ($LASTEXITCODE -ne 0) { throw "mcp-config.py ended with exit code $LASTEXITCODE." }
    return $output
}

# The entry at $Keys in a client's config file, or $null. Never changes the file. Without uv or
# Python nothing can be read, which counts as no entry.
function Get-McpEntry([string]$File, [string[]]$Keys) {
    if (-not $File -or -not (Test-Path -LiteralPath $File) -or -not (Find-Uv)) { return $null }
    try {
        $json = (Invoke-McpConfig (@('get', $File) + $Keys) -ReadOnly) -join "`n"
        return ($json | ConvertFrom-Json)
    } catch {
        return $null
    }
}

# The folders after --allow-root in an entry's arguments.
function Get-EntryRoots([object]$Entry) {
    if (-not $Entry) { return @() }
    $arguments = @($Entry.args)
    return @(for ($i = 0; $i -lt $arguments.Count - 1; $i++) {
            if ($arguments[$i] -eq '--allow-root') { $arguments[$i + 1] }
        })
}

function Find-ClaudeCommand {
    return (Find-Tool 'claude' @("$env:USERPROFILE\.local\bin\claude.exe"))
}

# The Claude desktop app: as an app package (Microsoft Store, MSIX) or from the older installer.
function Test-ClaudeApp {
    return ([bool](Get-ChildItem "$env:LOCALAPPDATA\Packages\Claude_*" -Directory -ErrorAction SilentlyContinue) -or
            (Test-Path "$env:LOCALAPPDATA\AnthropicClaude") -or
            [bool](Get-ChildItem "$env:LOCALAPPDATA\Claude-Data\claude_*" -Directory -ErrorAction SilentlyContinue))
}

# Claude Code's settings file; CLAUDE_CONFIG_DIR moves it.
function Get-ClaudeCodeConfig {
    if ($env:CLAUDE_CONFIG_DIR) { return "$env:CLAUDE_CONFIG_DIR\.claude.json" }
    return "$env:USERPROFILE\.claude.json"
}

# Claude Code keys a folder by its path with forward slashes ("D:/books").
function Get-ClaudeProjectKey([string]$Folder) {
    return ($Folder -replace '\\', '/')
}

# The entries in Claude Code: for all projects ('user') and for the folders ('local').
# Searched by mcp-config.py: Windows PowerShell's ConvertFrom-Json fails on the whole file when
# any key in it is empty, and the file holds every folder Claude Code was ever opened in.
function Get-ClaudeCodeEntries {
    $file = Get-ClaudeCodeConfig
    if (-not (Test-Path -LiteralPath $file) -or -not (Find-Uv)) { return @() }
    try {
        $list = (Invoke-McpConfig @('find', $file, $McpServerName) -ReadOnly) -join "`n" | ConvertFrom-Json
    } catch {
        return @()
    }
    return @(@($list) | Where-Object { $_ } | ForEach-Object {
            @{ Scope = $_.scope; Folder = $_.folder; Entry = $_.entry } })
}

# claude_desktop_config.json of the Claude desktop app, or ''.
function Get-DesktopConfig {
    $name = 'claude_desktop_config.json'
    $candidates = @(Get-ChildItem "$env:LOCALAPPDATA\Claude-Data\claude_*\$name" -ErrorAction SilentlyContinue) +
                  @(Get-ChildItem "$env:LOCALAPPDATA\Packages\Claude_*\LocalCache\Roaming\Claude\$name" -ErrorAction SilentlyContinue) +
                  @(Get-Item "$env:APPDATA\Claude\$name" -ErrorAction SilentlyContinue)
    $existing = @($candidates | Where-Object { $_ }) | Select-Object -First 1
    if ($existing) { return $existing.FullName }
    $dataDir = Get-ChildItem "$env:LOCALAPPDATA\Claude-Data\claude_*" -Directory -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($dataDir) { return "$($dataDir.FullName)\$name" }
    if (Test-ClaudeApp) { return "$env:APPDATA\Claude\$name" }
    return ''
}

function Test-Antigravity {
    return ((Test-Path "$env:USERPROFILE\.gemini") -or (Test-Path "$env:LOCALAPPDATA\Programs\Antigravity"))
}

# mcp_config.json of Antigravity, or '' when it is not installed. Its documentation names
# .gemini\config; older versions read .gemini\antigravity, which is taken when only it exists.
function Get-AntigravityConfig {
    if (-not (Test-Antigravity)) { return '' }
    $current = "$env:USERPROFILE\.gemini\config\mcp_config.json"
    $older = "$env:USERPROFILE\.gemini\antigravity\mcp_config.json"
    if (-not (Test-Path -LiteralPath $current) -and (Test-Path -LiteralPath $older)) { return $older }
    return $current
}

function Test-AnyMcpClientConfigured {
    if (@(Get-ClaudeCodeEntries).Count) { return $true }
    $desktop = Get-DesktopConfig
    if ($desktop -and (Get-McpEntry $desktop @('mcpServers', $McpServerName))) { return $true }
    $ag = Get-AntigravityConfig
    if ($ag -and (Get-McpEntry $ag @('mcpServers', $McpServerName))) { return $true }
    return $false
}

# Adds the PATH entries from the registry that this window does not have yet. A window keeps the
# PATH it was opened with, so a tool installed since then (Git by vs/git setup, say)
# would count as missing. The window's own entries stay, e.g. those of a Developer PowerShell.
function Update-Path {
    $have = @($env:Path -split ';' | Where-Object { $_ } | ForEach-Object { $_.TrimEnd('\') })
    $new = @(foreach ($scope in 'Machine', 'User') {
            [Environment]::GetEnvironmentVariable('Path', $scope) -split ';' | Where-Object { $_ }
        }) | Where-Object { $have -notcontains $_.TrimEnd('\') } | Select-Object -Unique
    if ($new) { $env:Path = (@($env:Path.TrimEnd(';')) + $new) -join ';' }
}
Update-Path
