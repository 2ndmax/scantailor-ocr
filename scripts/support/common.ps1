<#
.SYNOPSIS
  Shared helpers for the scripts in setup\ and analysis\. Dot-sourced by them.

.DESCRIPTION
  Finds Visual Studio (through vswhere), its bundled CMake, Ninja and LLVM tools, and vcpkg
  (VCPKG_ROOT), and provides the logging helpers: every log starts with "# ..." header lines
  (commit, tool versions, command lines) and ends with the exit codes and the end time. Also the
  helpers the runs share: asking before a run, configuring and building a build directory.
  A missing Visual Studio leaves $Vs empty; the scripts that need it check that themselves.
#>

$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path "$PSScriptRoot\..\..").Path
$Utf8 = New-Object Text.UTF8Encoding $false

$vswhereDir = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"

# A window opened before step 4 of the setup set VCPKG_ROOT for the user account doesn't have it
# (a process gets its environment once, at its start), so it is taken from the account here.
if (-not $env:VCPKG_ROOT) {
    $env:VCPKG_ROOT = [Environment]::GetEnvironmentVariable('VCPKG_ROOT', 'User')
}

# Keep short choices together when a preview wraps onto another line.
function Write-MenuPreview([string[]]$Items, [int]$First = 1, [string]$Extra = '') {
    if (-not $Items) { return }
    $width = $Host.UI.RawUI.WindowSize.Width
    if ($width -le 0) { $width = 90 }
    $indent = '        '
    $line = $indent
    $choices = for ($i = 0; $i -lt $Items.Count; $i++) { '{0}) {1}' -f ($First + $i), $Items[$i] }
    foreach ($choice in (@($choices) + $Extra)) {
        if (-not $choice) { continue }
        if ($line.Length -gt $indent.Length -and $line.Length + 3 + $choice.Length -ge $width) {
            Write-Host $line -ForegroundColor DarkGray
            $line = $indent
        }
        if ($line.Length -gt $indent.Length) { $line += '   ' }
        $line += $choice
    }
    Write-Host $line -ForegroundColor DarkGray
}

# Sets $Vs to the newest Visual Studio (or Build Tools) with the C++ tools, and the folders of its
# CMake, Ninja and LLVM tools. Called again by the setup after installing Visual Studio.
function Find-VisualStudio {
    $script:Vs = $null
    if (Test-Path "$vswhereDir\vswhere.exe") {
        $script:Vs = & "$vswhereDir\vswhere.exe" -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    }
    if ($script:Vs) {
        $script:LlvmBin = "$script:Vs\VC\Tools\Llvm\x64\bin"
        $script:CMakeBin = "$script:Vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
        $script:NinjaBin = "$script:Vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"
        # vcvars64.bat calls vswhere itself and complains when it isn't on PATH.
        $env:PATH = "$script:CMakeBin;$script:NinjaBin;$vswhereDir;$env:PATH"
    }
}
Find-VisualStudio

# cppcheck.exe from PATH or its standard folder (where winget installs it), or $null.
function Find-Cppcheck {
    $command = Get-Command cppcheck -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    $standard = "$env:ProgramFiles\Cppcheck\cppcheck.exe"
    if (Test-Path $standard) { return $standard }
    return $null
}

# cdb.exe of the "Debugging Tools for Windows" of the Windows SDK (run 10), or $null.
function Find-Cdb {
    $cdb = "${env:ProgramFiles(x86)}\Windows Kits\10\Debuggers\x64\cdb.exe"
    if (Test-Path $cdb) { return $cdb }
    return $null
}

# Application Verifier (run 10): part of Windows 11, otherwise of the Windows SDK. $null if missing.
function Find-AppVerif {
    $appverif = "$env:SystemRoot\System32\appverif.exe"
    if (Test-Path $appverif) { return $appverif }
    return $null
}

# --- The tools of the overview runs (set up by setup\overview.ps1) ----------------------

# Where uv keeps its Pythons and tools: outside AppData. A program installed as an app package
# (the Claude desktop app, say) has its writes below AppData redirected into the package's own
# folder, and uv then can't find the Python it has just installed. Set for the user account by
# overview.ps1 and mcp.ps1; a window opened before that takes them from the
# account here.
$UvHome = "$env:USERPROFILE\.local\share\uv"
foreach ($name in 'UV_PYTHON_INSTALL_DIR', 'UV_TOOL_DIR') {
    if (-not [Environment]::GetEnvironmentVariable($name, 'Process')) {
        $value = [Environment]::GetEnvironmentVariable($name, 'User')
        if ($value) { [Environment]::SetEnvironmentVariable($name, $value, 'Process') }
    }
}

# The first of $Candidates that exists, else $Name from PATH, else $null. The folders a setup
# installs into come first: a window keeps the PATH it was opened with, so a tool installed since
# then is not on it.
function Find-Tool([string]$Name, [string[]]$Candidates) {
    foreach ($candidate in $Candidates) {
        if ($candidate -and (Test-Path -LiteralPath $candidate)) { return $candidate }
    }
    $command = Get-Command $Name -ErrorAction SilentlyContinue
    if ($command) { return $command.Source }
    return $null
}

# uv.exe in the user's uv bin folder (%USERPROFILE%\.local\bin), WinGet, or PATH, or $null.
function Find-Uv {
    $package = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\astral-sh.uv_*\uv.exe" -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty FullName
    return (Find-Tool 'uv' @("$(Get-UvToolBin)\uv.exe", "$env:LOCALAPPDATA\Microsoft\WinGet\Links\uv.exe", $package))
}

# The folder uv puts the commands of its tools in (default %USERPROFILE%\.local\bin).
function Get-UvToolBin {
    if ($env:UV_TOOL_BIN_DIR) { return $env:UV_TOOL_BIN_DIR }
    return "$env:USERPROFILE\.local\bin"
}

# graphify.exe of the uv tool graphifyy, or $null.
function Find-Graphify { return (Find-Tool 'graphify' @("$(Get-UvToolBin)\graphify.exe")) }

# clang-uml.exe in the folder its installer uses, or $null.
function Find-ClangUml { return (Find-Tool 'clang-uml' @("$env:ProgramFiles\clang-uml\bin\clang-uml.exe")) }

# dot.exe of Graphviz in the folder its installer uses, or $null.
function Find-Graphviz { return (Find-Tool 'dot' @("$env:ProgramFiles\Graphviz\bin\dot.exe")) }

# The Linux of the WSL analysis runs and the packages they need there.
$WslDistro = 'Ubuntu-26.04'
$UbuntuPackages = @(Get-Content "$Root\scripts\setup\support\ubuntu-packages.txt" |
    ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '^#' })
$UbuntuSetupPackages = $UbuntuPackages + @(Get-Content "$Root\scripts\setup\support\ubuntu-appimage-packages.txt" |
    ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '^#' })
$UbuntuAnalysisPackages = @(Get-Content "$Root\scripts\setup\support\ubuntu-analysis-packages.txt" |
    ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '^#' })
$UbuntuCoveragePackages = @(Get-Content "$Root\scripts\setup\support\ubuntu-coverage-packages.txt" |
    ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '^#' })

# WSL itself, as "wsl --install" installs it. Not the wsl.exe in System32: before WSL is
# installed that one is a stub, which may start the installation when called.
# REVIEW-NOTE (2026-10): WSL counts as installed only if this file exists -> where WSL comes only
# as a Store package (alias in WindowsApps) all scripts report "WSL missing" and step 1 of the
# WSL setup offers to install it again. Not fixed because it works on the development machine,
# the System32 stub must not be called to probe, and a second search location would be a guess.
$WslExe = "$env:ProgramFiles\WSL\wsl.exe"

function Test-Wsl { return (Test-Path $WslExe) }

# wsl.exe writes its own messages as UTF-16 unless WSL_UTF8 is set.
$env:WSL_UTF8 = '1'

# Runs WSL with $Arguments (one string, through cmd) and returns its exit code and output lines.
# Without WSL: exit code 1 and no lines.
function Get-WslOutput([string]$Arguments) {
    if (-not (Test-Wsl)) { return @{ Code = 1; Lines = @() } }
    $lines = @(cmd /c "`"$WslExe`" $Arguments 2>&1" | ForEach-Object { "$_".TrimEnd() } | Where-Object { $_ })
    return @{ Code = $LASTEXITCODE; Lines = $lines }
}

function Test-WslDistro {
    if (-not (Test-Wsl)) { return $false }
    return ((Get-WslOutput '--list --quiet').Lines -contains $WslDistro)
}

# A Windows path as WSL sees it, e.g. C:\Users\x -> /mnt/c/Users/x.
function ConvertTo-WslPath([string]$Path) {
    $full = [IO.Path]::GetFullPath($Path)
    return '/mnt/' + $full.Substring(0, 1).ToLowerInvariant() + ($full.Substring(2) -replace '\\', '/')
}

# The packages of $Packages (default: $UbuntuPackages) not installed in $WslDistro (all of them
# without it). --exec runs dpkg-query without a shell, which would otherwise expand ${Package}.
function Get-MissingUbuntuPackages([string[]]$Packages = $UbuntuPackages) {
    if (-not (Test-WslDistro)) { return $Packages }
    $result = Get-WslOutput ("-d $WslDistro -u root --exec dpkg-query -W " + '-f=${Package}:${Status}\n ' +
                             ($Packages -join ' '))
    $installed = @($result.Lines | Where-Object { $_ -match ':install ok installed$' } | ForEach-Object { ($_ -split ':')[0] })
    return @($Packages | Where-Object { $installed -notcontains $_ })
}

function Test-UbuntuPackages([string[]]$Packages = $UbuntuPackages) {
    return (-not @(Get-MissingUbuntuPackages $Packages).Count)
}

function Get-MissingUbuntuAnalysisPackages { return @(Get-MissingUbuntuPackages $UbuntuAnalysisPackages) }
function Test-UbuntuAnalysisPackages { return (Test-UbuntuPackages $UbuntuAnalysisPackages) }
function Get-MissingUbuntuCoveragePackages { return @(Get-MissingUbuntuPackages $UbuntuCoveragePackages) }
function Test-UbuntuCoveragePackages { return (Test-UbuntuPackages $UbuntuCoveragePackages) }

function Get-VcpkgRoot([string]$VcpkgRoot) {
    if (-not $VcpkgRoot) { $VcpkgRoot = $env:VCPKG_ROOT }
    if (-not $VcpkgRoot -or -not (Test-Path $VcpkgRoot)) {
        throw 'vcpkg not found: pass -VcpkgRoot or set VCPKG_ROOT.'
    }
    return (Resolve-Path $VcpkgRoot).Path
}

# Set by the scripts: $true when they run without questions (-Steps in the setup, -Yes in the
# analysis runs); $AssumeYes then answers every question with yes.
# $BatchAutoConfirm is set temporarily by Invoke-StepMenu during a confirmed interactive multi-step batch.
$Unattended = $false
$AssumeYes = $false
$BatchAutoConfirm = $false

# A yes/no question; Enter takes $Default. Unattended: $Default, or yes with $AssumeYes.
# In a confirmed interactive batch ($BatchAutoConfirm), standard prompts return $true unless
# -AlwaysAsk is passed (for critical warnings such as low disk space or running applications).
function Read-YesNo([string]$Question, [bool]$Default, [switch]$AlwaysAsk) {
    if ($Unattended) { return ($AssumeYes -or $Default) }
    if ($BatchAutoConfirm -and -not $AlwaysAsk) { return $true }
    $hint = if ($Default) { '[Y/n]' } else { '[y/N]' }
    while ($true) {
        $typed = (Read-Host "$Question $hint").Trim().ToLowerInvariant()
        if (-not $typed) { return $Default }
        if ($typed -in 'y', 'yes', 'j', 'ja') { return $true }
        if ($typed -in 'n', 'no', 'nein') { return $false }
    }
}

# Runs a command line through cmd and appends all its output to $Log. The window shows the
# progress instead, in one line updated in place: the step of ninja ("[12/345] File.cpp") or of
# cppcheck ("12/345 files checked"), else $Activity, with the warnings and errors so far and the
# time; errors are shown in full as well. Returns the exit code.
# Code page 65001 in the hidden child console (CreateNoWindow) makes compilers write UTF-8
# without changing the user's PowerShell console code page or font.
function Invoke-Streamed([string]$CommandLine, [string]$Log, [string]$Activity = 'Running',
                         [switch]$NoCounts, [int]$TotalTests = 0) {
    $tmpCmd = Join-Path ([IO.Path]::GetTempPath()) ('st-cmd-' + [guid]::NewGuid().ToString('N') + '.cmd')
    [IO.File]::WriteAllLines($tmpCmd, @('@echo off', 'chcp 65001 >nul', $CommandLine), $Utf8)
    $writer = New-Object IO.StreamWriter($Log, $true, $Utf8)
    $writer.AutoFlush = $true
    $width = 120
    try { $width = [math]::Max(40, $Host.UI.RawUI.WindowSize.Width) } catch {}
    $blank = "`r" + (' ' * ($width - 1)) + "`r"
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $shownAt = -1000
    $step = $Activity
    $warnings = 0
    $errors = 0
    $seenTests = 0
    $formatStatus = {
        if ($NoCounts) {
            return "{0} | {1:hh\:mm\:ss}" -f $step, $clock.Elapsed
        }
        return "{0} | {1} warnings, {2} errors | {3:hh\:mm\:ss}" -f $step, $warnings, $errors, $clock.Elapsed
    }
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
        $readTask = $proc.StandardOutput.ReadLineAsync()
        while ($true) {
            if ($readTask.Wait(250)) {
                $line = $readTask.Result
                if ($null -eq $line) { break }
                $writer.WriteLine($line)
                if ($line -match '^\[(\d+)/(\d+)\]\s+(.*)$' -or $line -match '^(\d+)/(\d+) files checked') {
                    # Matching a linking description below replaces PowerShell's automatic $Matches.
                    $done = [int]$Matches[1]
                    $total = [int]$Matches[2]
                    $rawDesc = if ($Matches[3]) { ($Matches[3] -split ';')[0].Trim() } else { '' }
                    $item = if ($rawDesc -match '^Linking \S+ \S+ (.+)$') { 'Linking ' + ($Matches[1] -replace '^.*[\\/]', '') }
                            elseif ($rawDesc) { ($rawDesc -split '\s+')[-1] -replace '^.*[\\/]', '' }
                            else { '' }
                    if ($total -gt 0) {
                        $step = ('[{0}/{1}] {2}% {3}' -f $done, $total, [math]::Floor(100.0 * $done / $total), ($item -replace '\.obj$', '')).TrimEnd()
                    }
                } elseif ($line -match '^\s*Start\s+(\d+):\s+(\S+)') {
                    $step = "$Activity - #$($Matches[1]) $($Matches[2])"
                } elseif ($line -match '^\s*(\d+)/(\d+)\s+Test\s+#\d+:\s+(\S+)') {
                    $step = "[$($Matches[1])/$($Matches[2])] $($Matches[3])"
                } elseif ($line -match 'Entering test case "([^"]+)"') {
                    $seenTests++
                    if ($TotalTests -gt 0) {
                        $pct = [math]::Min(100, [int](100 * $seenTests / $TotalTests))
                        $step = "$Activity [$seenTests/$TotalTests] ${pct}% $($Matches[1])"
                    } else {
                        $step = "$Activity - $($Matches[1])"
                    }
                } elseif ($line -match 'Entering test suite "([^"]+)"') {
                    if ($TotalTests -le 0) { $step = "$Activity - $($Matches[1])" }
                }
                # Case-sensitive check avoids false alarms on Leptonica/Tesseract negative test messages
                # like "5: Error opening data file ...".
                $isError = ($line -cmatch ': (fatal |catastrophic )?error( [A-Z]+\d+| #\d+)?:' -or
                            (-not $NoCounts -and $line -cmatch '^error: ') -or
                            $line -cmatch '^FAILED: ' -or
                            $line -cmatch '^CMake Error' -or $line -cmatch 'runtime error:' -or
                            $line -cmatch 'ERROR: (AddressSanitizer|libFuzzer)')
                if ($isError) {
                    if ($line -cnotmatch '^FAILED: ') { $errors++ }
                    Write-Host $blank -NoNewline
                    Write-Host $line -ForegroundColor Red
                    $shownAt = -1000
                } elseif ($line -cmatch ': warning( [A-Z]+\d+| #\d+)?:' -or $line -cmatch 'WARNING: ThreadSanitizer:') {
                    $warnings++
                }
                $readTask = $proc.StandardOutput.ReadLineAsync()
            }
            # Refresh status line at least every ~300ms (also ticks the clock during quiet periods).
            if ($clock.ElapsedMilliseconds - $shownAt -ge 300) {
                $status = & $formatStatus
                if ($status.Length -ge $width) { $status = $status.Substring(0, $width - 1) }
                Write-Host ("`r" + $status.PadRight($width - 1)) -NoNewline
                $shownAt = $clock.ElapsedMilliseconds
            }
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
    if ($Activity -eq 'Building' -and $rc -eq 0) {
        # Ninja need not print a final N/N line. Keep the actual last step in the log.
        $step = 'Build completed successfully. 100%'
    }
    $status = & $formatStatus
    if ($status.Length -ge $width) { $status = $status.Substring(0, $width - 1) }
    Write-Host ("`r" + $status.PadRight($width - 1))
    if ($rc -ne 0 -and -not $NoCounts -and $Activity -ne 'EDG') { Write-Host "Exit code $rc; the details are in $Log" -ForegroundColor Red }
    return $rc
}

# Runs a command line in the Visual Studio x64 developer environment, appending all output to $Log
# and showing the progress (see Invoke-Streamed).
function Invoke-VsLogged([string]$CommandLine, [string]$Log, [string]$Activity = 'Running') {
    return (Invoke-Streamed "call `"$Vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && $CommandLine" $Log $Activity)
}

# The value of an environment variable inside the developer environment (e.g. INCLUDE).
function Get-VsEnv([string]$Name) {
    if (-not $Vs -or -not (Test-Path -LiteralPath "$Vs\VC\Auxiliary\Build\vcvars64.bat")) { return '' }
    $line = cmd /c "`"$Vs\VC\Auxiliary\Build\vcvars64.bat`" >nul 2>nul && set $Name" |
        Where-Object { $_ -like "$Name=*" } | Select-Object -First 1
    if (-not $line) { return '' }
    return "$line".Substring($Name.Length + 1)
}

function Get-Stamp { Get-Date -Format 'yyyy-MM-dd HH:mm:ss' }

function Add-LogLine([string]$Log, [string]$Text) {
    [IO.File]::AppendAllText($Log, $Text + "`r`n", $Utf8)
}

# Creates the log with the standard header lines plus run-specific ones. By default ($KeepPrevious),
# the previous log is kept as <name>.previous.log in case that run failed (pass -KeepPrevious:$false to overwrite).
function New-Log([string]$Log, [string]$Title, [string[]]$Extra = @(), [switch]$KeepPrevious = $true) {
    # Through cmd, so a missing Git (possible before the setup) or a ZIP download of the
    # repository only leaves the lines empty. Not inside the strings below: Windows PowerShell
    # garbles the escaped quotes of a string nested in $() of another string.
    $commit = cmd /c "git -C `"$Root`" rev-parse HEAD 2>nul"
    $changes = (cmd /c "git -C `"$Root`" status --porcelain 2>nul") -join '; '
    $lines = @(
        "# Run $Title"
        "# Start: $(Get-Stamp)"
        "# Commit: $commit"
        "# Working tree: $changes"
    ) + $Extra + @('')
    New-Item -ItemType Directory -Force (Split-Path $Log) | Out-Null
    if ($KeepPrevious -and (Test-Path -LiteralPath $Log)) {
        Move-Item -LiteralPath $Log ([IO.Path]::ChangeExtension($Log, '.previous.log')) -Force
    }
    [IO.File]::WriteAllLines($Log, $lines, $Utf8)
}

function Get-ClVersion {
    $line = cmd /c "`"$Vs\VC\Auxiliary\Build\vcvars64.bat`" >nul && cl 2>&1" | Select-String 'Version' |
        Select-Object -First 1
    return "$line".Trim()
}

function Get-ToolVersions {
    return @(
        "# $((cmake --version | Select-Object -First 1))"
        "# ninja $(ninja --version)"
    )
}

# --- Shared by the runs in analysis\ and overview\ ----------------------------------------------

# Shows what a run does and asks before it starts. $BuildDir: the fresh build directory a run
# creates; when it is left from an earlier run, the run offers to delete it first. Returns $false
# when the run is not to start.
function Confirm-Run([string]$Title, [string[]]$Lines, [string]$Log, [string]$BuildDir = '') {
    Write-Host ''
    Write-Host $Title -ForegroundColor Cyan
    Write-Host ''
    foreach ($line in $Lines) { Write-Host $line }
    Write-Host "Log: $Log"
    Write-Host ''
    if ($BuildDir -and (Test-Path -LiteralPath $BuildDir)) {
        Write-Host "$BuildDir is left from an earlier run; this run needs a fresh one." -ForegroundColor Yellow
        # Only a CMake build directory is deleted here, never a folder given by mistake.
        if (-not (Test-Path -LiteralPath "$BuildDir\CMakeCache.txt")) {
            Write-Host 'It holds no CMake build, so it is not deleted here: remove it yourself, or pass -BuildDir.' -ForegroundColor Red
            return $false
        }
        # Without asking (-Yes) only a build directory of the runs is deleted: build-* in the project
        # folder, the names the runs use by default, also when -BuildDir names one. Never the normal
        # build, nor any other folder given by -BuildDir.
        $fullDir = [IO.Path]::GetFullPath($BuildDir).TrimEnd('\')
        $isRunDir = ((Split-Path $fullDir -Parent) -eq $Root) -and ((Split-Path $fullDir -Leaf) -like 'build-*')
        if ($Unattended -and -not $isRunDir) {
            Write-Host "With -Yes only a build-* folder in $Root is deleted: remove it yourself, or run without -Yes." -ForegroundColor Red
            return $false
        }
        if (-not (Read-YesNo 'Delete it and start the run?' $false)) { return $false }
        Remove-Item -LiteralPath $BuildDir -Recurse -Force
        Write-Host "Deleted $BuildDir."
        return $true
    }
    return (Read-YesNo 'Start the run?' $true)
}

# The last lines of a run: whether it finished, and where its results are.
function Write-RunEnd([int]$Rc, [string[]]$Results) {
    Write-Host ''
    if ($Rc -eq 0) { Write-Host 'The run is finished.' -ForegroundColor Green }
    else { Write-Host "The run is finished with exit code $Rc." -ForegroundColor Red }
    foreach ($result in $Results) { Write-Host "  $result" }
}

# The configure arguments shared by all builds (generator, toolchain, project options).
function Get-ConfigureArgs([string]$BuildDir, [string]$VcpkgRoot, [string]$BuildType = 'Release') {
    $toolchain = "$VcpkgRoot\scripts\buildsystems\vcpkg.cmake" -replace '\\', '/'
    return "-S `"$Root`" -B `"$BuildDir`" -G Ninja -DCMAKE_BUILD_TYPE=$BuildType " +
           "-DCMAKE_TOOLCHAIN_FILE=`"$toolchain`" -DVCPKG_TARGET_TRIPLET=x64-windows " +
           '-DBUILD_TESTS=ON -DBUILD_DEV_TOOLS=ON -DCMAKE_EXPORT_COMPILE_COMMANDS=ON'
}

# Reads at most the last $MaxBytes of $Path while another process writes to it (constant-time tail).
function Read-FileTail([string]$Path, [int]$MaxBytes = 4096) {
    if (-not $Path -or -not (Test-Path -LiteralPath $Path)) { return '' }
    try {
        $fs = [IO.File]::Open($Path, 'Open', 'Read', 'ReadWrite')
        try {
            if ($fs.Length -gt $MaxBytes) { [void]$fs.Seek(-$MaxBytes, [IO.SeekOrigin]::End) }
            return (New-Object IO.StreamReader($fs, $Utf8)).ReadToEnd()
        } finally {
            $fs.Dispose()
        }
    } catch {
        return ''
    }
}

# Runs a process with optional redirected I/O, timeout (in ms), and a live 1s status callback.
# $OnTick receives [TimeSpan]$elapsed and returns the single-line status text to display in place.
function Invoke-TimedProcess {
    param(
        [Parameter(Mandatory)][string]$FilePath,
        [string]$ArgumentList = '',
        [string]$WorkingDirectory = '',
        [string]$StdoutPath = '',
        [string]$StderrPath = '',
        [string]$StdinPath = '',
        [int]$TimeoutMs = 0,
        [scriptblock]$OnTick = $null,
        [int]$PollMs = 1000
    )
    $sp = @{
        FilePath    = $FilePath
        NoNewWindow = $true
        PassThru    = $true
    }
    if ($ArgumentList) { $sp.ArgumentList = $ArgumentList }
    if ($WorkingDirectory) { $sp.WorkingDirectory = $WorkingDirectory }
    if ($StdoutPath) { $sp.RedirectStandardOutput = $StdoutPath }
    if ($StderrPath) { $sp.RedirectStandardError = $StderrPath }
    if ($StdinPath) { $sp.RedirectStandardInput = $StdinPath }

    $p = Start-Process @sp
    $null = $p.Handle  # Without this, Windows PowerShell 5.1 doesn't report the exit code.
    $timedOut = $false
    $exitCode = -1
    try {
        if ($OnTick) {
            $clock = [Diagnostics.Stopwatch]::StartNew()
            $width = 120
            try { $width = [math]::Max(40, $Host.UI.RawUI.WindowSize.Width) } catch {}
            while (-not $p.WaitForExit($PollMs)) {
                if ($TimeoutMs -gt 0 -and $clock.ElapsedMilliseconds -ge $TimeoutMs) {
                    $timedOut = $true
                    & "$env:SystemRoot\System32\taskkill.exe" /PID $p.Id /T /F 2>&1 | Out-Null
                    $p.WaitForExit()
                    break
                }
                $text = & $OnTick $clock.Elapsed
                if ($text) {
                    if ($text.Length -ge $width) { $text = $text.Substring(0, $width - 1) }
                    Write-Host ("`r" + $text.PadRight($width - 1)) -NoNewline
                }
            }
            Write-Host ("`r" + (' ' * ($width - 1)) + "`r") -NoNewline
        } elseif ($TimeoutMs -gt 0) {
            if (-not $p.WaitForExit($TimeoutMs)) {
                $timedOut = $true
                & "$env:SystemRoot\System32\taskkill.exe" /PID $p.Id /T /F 2>&1 | Out-Null
                $p.WaitForExit()
            }
        } else {
            $p.WaitForExit()
        }
        $exitCode = $p.ExitCode
    } finally {
        if ($p) {
            try {
                if (-not $p.HasExited) {
                    & "$env:SystemRoot\System32\taskkill.exe" /PID $p.Id /T /F 2>&1 | Out-Null
                    $p.WaitForExit(5000) | Out-Null
                }
            } catch {}
            $p.Dispose()
        }
    }
    return [pscustomobject]@{
        ExitCode = $exitCode
        TimedOut = $timedOut
    }
}

# Configures and builds a fresh build directory; returns the exit code of the failing step or 0.
function Invoke-Build([string]$Log, [string]$BuildDir, [string]$Configure) {
    if (Test-Path $BuildDir) { throw "$BuildDir already exists; remove it for a full rebuild." }
    $cfg = "cmake $Configure"
    $build = "cmake --build `"$BuildDir`" -- -k 0"
    Add-LogLine $Log "# Configure: $cfg`r`n"
    $rc = Invoke-VsLogged $cfg $Log 'Configuring with CMake'
    Add-LogLine $Log "`r`n# Configure exit code: $rc"
    if ($rc -eq 0) {
        Add-LogLine $Log "# Build: $build`r`n"
        $rc = Invoke-VsLogged $build $Log 'Building'
        Add-LogLine $Log "`r`n# Build exit code: $rc (non-zero if any build step failed)"
    }
    return $rc
}
