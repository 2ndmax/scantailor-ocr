<#
.SYNOPSIS
  Setup 07: EDG C++ front end and Berkeley SoftFloat 3 (optional, for analysis run 04).

.DESCRIPTION
  Checks requirements (Visual Studio C++ tools, .NET Framework 4.8.1 SDK, Python 3, Git),
  clones or updates EDG (github.com/edgcpp/compiler) and pinned Berkeley SoftFloat 3,
  builds both, sets EDG_ROOT for your user account, and verifies cpfe.exe in strict C++20 mode.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\edg.ps1

.PARAMETER EdgDir
  The EDG checkout. Default: asked, suggesting EDG_ROOT, else D:\edgcpp or C:\edgcpp.

.PARAMETER SoftFloatDir
  The SoftFloat checkout. Default: asked, suggesting softfloat next to EDG.

.PARAMETER Latest
  Use the newest EDG (main branch) instead of the tested commit (35b7c477).

.PARAMETER Python
  python.exe for the EDG build. Default: vcpkg's downloaded Python, else python on PATH.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string]$EdgDir = '',
    [string]$SoftFloatDir = '',
    [switch]$Latest,
    [string]$Python = '',
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '07-edg.log'

# The versions this setup was made and tested with (2026-10-27).
$edgUrl = 'https://github.com/edgcpp/compiler.git'
$edgCommit = '35b7c4776c1693c51df00adef14033e056da4c31'
$edgBranch = 'main'
$softFloatUrl = 'https://github.com/ucb-bar/berkeley-softfloat-3.git'
# The commit EDG pins in dev_tools\docker\softfloat\SOFTFLOAT_COMMIT.
$softFloatCommit = 'a0c6494cdc11865811dec815d5c0049fba9d82a8'

function Read-CheckoutFolder([string]$Question, [string]$Default) {
    while ($true) {
        $folder = Read-Folder $Question $Default
        if ($folder.Length -gt 3) { return $folder }
        if ($Unattended) { throw "The checkout needs a folder of its own, not the drive itself: $folder" }
        Write-Host 'The checkout needs a folder of its own, not the drive itself.' -ForegroundColor Yellow
    }
}

# python.exe (3.x) or $null. The Microsoft Store placeholder "python.exe" doesn't run, so each
# candidate is tried.
function Find-Python {
    $candidates = @()
    if ($Python) { $candidates += $Python }
    if ($env:VCPKG_ROOT) {
        $candidates += Get-ChildItem "$env:VCPKG_ROOT\downloads\tools\python\*\python.exe" -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending | ForEach-Object FullName
    }
    $candidates += 'python'
    foreach ($candidate in $candidates) {
        $version = cmd /c "`"$candidate`" --version 2>&1"
        if ($LASTEXITCODE -eq 0 -and "$version" -match '^Python 3') { return (Get-Command $candidate).Source }
    }
    return $null
}

function Find-Mscoree {
    return (Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\NETFXSDK\*\Lib\um\x64\mscoree.lib" -ErrorAction SilentlyContinue |
        Select-Object -First 1)
}

function Get-GitState([string]$Dir) {
    $state = cmd /c "git -C `"$Dir`" log -1 --format=%H 2>nul"
    $changes = @(cmd /c "git -C `"$Dir`" status --porcelain 2>nul")
    if ($changes.Count) { $state += "; working tree: $($changes -join '; ')" }
    return $state
}

New-Log $log 'setup 07: EDG C++ front end and SoftFloat' -KeepPrevious

$ok = $false
try {
    # 1. Requirements
    $reqOk = $true
    if ($Vs) { Write-Host "Visual Studio: $Vs" }
    else { Write-Host 'Visual Studio with the C++ tools is missing: run setup step 01 (vs).' -ForegroundColor Red; $reqOk = $false }
    $mscoree = Find-Mscoree
    if ($mscoree) { Write-Host ".NET Framework SDK: $($mscoree.FullName)" }
    else {
        Write-Host 'The .NET Framework 4.8.1 SDK is missing: run setup step 05 (vs-analysis).' -ForegroundColor Red
        $reqOk = $false
    }
    $py = Find-Python
    if ($py) { Write-Host "Python: $py" }
    else {
        Write-Host 'No Python 3 found. vcpkg brings one along (step 03); else install Python 3 or pass -Python.' -ForegroundColor Red
        $reqOk = $false
    }
    if (Get-Command git -ErrorAction SilentlyContinue) { Write-Host "Git: $((Get-Command git).Source)" }
    else {
        Write-Host 'Git is missing: run setup step 02 (git).' -ForegroundColor Red
        $reqOk = $false
    }

    if ($reqOk) {
        # 2. Folders & version
        $edgPath = if ($EdgDir) { [IO.Path]::GetFullPath($EdgDir).TrimEnd('\') }
                   elseif ($env:EDG_ROOT) { [IO.Path]::GetFullPath($env:EDG_ROOT).TrimEnd('\') }
                   else { Join-Path (Get-DefaultBase) 'edgcpp' }
        if (-not $EdgDir) {
            if ($env:EDG_ROOT -and -not $Unattended) {
                Write-Host 'The suggestion is the folder in EDG_ROOT, which is set already.'
            }
            $edgPath = Read-CheckoutFolder 'Folder for EDG (about 4 GB with its build)' $edgPath
        } elseif ($edgPath.Length -le 2) {
            throw "EDG needs a folder of its own, not the drive itself: $edgPath\"
        }

        $sfPath = if ($SoftFloatDir) { [IO.Path]::GetFullPath($SoftFloatDir).TrimEnd('\') }
                  else { Join-Path (Split-Path $edgPath) 'softfloat' }
        if (-not $SoftFloatDir) {
            while ($true) {
                $sfPath = Read-CheckoutFolder 'Folder for SoftFloat' $sfPath
                if ($sfPath -ne $edgPath) { break }
                if ($Unattended) { throw "SoftFloat needs a folder other than EDG's: $sfPath" }
                Write-Host "SoftFloat needs a folder other than EDG's." -ForegroundColor Yellow
                $sfPath = Join-Path (Split-Path $edgPath) 'softfloat'
            }
        }
        Add-LogLine $log "# EDG: $edgPath"
        Add-LogLine $log "# SoftFloat: $sfPath"

        $newest = if ($Latest) { $true }
                  elseif ($Unattended) { $false }
                  else {
                      (Read-Choice 'Which version of EDG?' @(
                          "the version this setup was tested with ($($edgCommit.Substring(0, 8)))"
                          "the newest one (branch $edgBranch; not tested with this setup)")) -eq 1
                  }

        # 3. Sources
        $srcOk = $true
        if (-not (Test-Path $edgPath)) {
            if ((Invoke-Shown "git clone --filter=blob:none $edgUrl `"$edgPath`"" $log) -ne 0) { $srcOk = $false }
            elseif (-not $newest -and (Invoke-Shown "git -C `"$edgPath`" checkout -q $edgCommit" $log) -ne 0) { $srcOk = $false }
        } elseif ($newest) {
            $update = "git -C `"$edgPath`" checkout -q $edgBranch && git -C `"$edgPath`" pull -q --ff-only"
            if ((Invoke-Shown $update $log) -ne 0) { $srcOk = $false }
        } else {
            $head = cmd /c "git -C `"$edgPath`" rev-parse HEAD 2>nul"
            if ($head -ne $edgCommit -and (Read-YesNo "$edgPath is at $head. Switch it to the tested version?" $true)) {
                if ((Invoke-Shown "git -C `"$edgPath`" checkout -q $edgCommit" $log) -ne 0) { $srcOk = $false }
            }
        }
        if ($srcOk -and -not (Test-Path $sfPath)) {
            if ((Invoke-Shown "git clone $softFloatUrl `"$sfPath`"" $log) -ne 0 -or
                (Invoke-Shown "git -C `"$sfPath`" checkout -q $softFloatCommit" $log) -ne 0) {
                $srcOk = $false
            }
        }

        if ($srcOk) {
            Add-LogLine $log "# EDG: $(Get-GitState $edgPath)"
            Add-LogLine $log "# SoftFloat: $(Get-GitState $sfPath)"
            Write-Host "EDG:       $edgPath at $(Get-GitState $edgPath)"
            Write-Host "SoftFloat: $sfPath at $(Get-GitState $sfPath)"

            # 4. Build SoftFloat & EDG
            $edgBuildDir = "$edgPath\build\msvc-release"
            $sfBuildDir = "$sfPath\build-msvc"
            $cpfe = "$edgBuildDir\bin\cpfe.exe"
            # --fresh: the build directory may still name an older place of this script folder.
            $sfConfigure = "cmake --fresh -S `"$PSScriptRoot\..\support\edg-softfloat`" -B `"$sfBuildDir`" -G Ninja " +
                           "-DCMAKE_BUILD_TYPE=Release -DSOFTFLOAT_DIR=`"$($sfPath -replace '\\', '/')`""
            if ((Invoke-Shown $sfConfigure $log -InVsEnv) -eq 0 -and
                (Invoke-Shown "cmake --build `"$sfBuildDir`"" $log -InVsEnv) -eq 0) {
                # Read by EDG's cmake\softfloat.cmake when it configures.
                $env:EDG_SOFTFLOAT_INCLUDE_PATH = "$sfPath\source\include"
                $env:EDG_SOFTFLOAT_LIB_PATH = "$sfBuildDir\softfloat.lib"
                $env:PATH = "$(Split-Path $py);$env:PATH"
                Add-LogLine $log "# Python: $py"
                Add-LogLine $log "# EDG_SOFTFLOAT_INCLUDE_PATH=$env:EDG_SOFTFLOAT_INCLUDE_PATH"
                Add-LogLine $log "# EDG_SOFTFLOAT_LIB_PATH=$env:EDG_SOFTFLOAT_LIB_PATH"
                if ((Invoke-Shown "cd /d `"$edgPath`" && cmake --preset windows-msvc-release" $log -InVsEnv) -eq 0 -and
                    (Invoke-Shown "ninja -C `"$edgBuildDir`"" $log -InVsEnv) -eq 0) {
                    Write-Host "Built: $cpfe"

                    # 5. Set EDG_ROOT
                    [Environment]::SetEnvironmentVariable('EDG_ROOT', $edgPath, 'User')
                    $env:EDG_ROOT = $edgPath
                    Add-LogLine $log "# $(Get-Stamp) EDG_ROOT=$edgPath (user environment)"
                    Write-Host "EDG_ROOT = $edgPath for your user account; windows opened from now on see it."

                    # 6. Verify cpfe.exe in strict C++20 mode
                    $checkDir = Join-Path $script:LogDir '07-edg-check'
                    New-Item -ItemType Directory -Force $checkDir | Out-Null
                    $check = "$checkDir\check.cpp"
                    [IO.File]::WriteAllText($check, (@(
                        'template <typename T> consteval T twice(T v) { return v + v; }'
                        'static_assert(twice(21) == 42);'
                        'int main() { if constexpr (sizeof(int) >= 2) return 0; else return 1; }'
                    ) -join "`r`n") + "`r`n", $Utf8)
                    if ((Invoke-Shown "`"$cpfe`" --no_code_gen --c++20 --strict `"$check`"" $log) -eq 0) {
                        Write-Host "EDG works: $cpfe"
                        $ok = $true
                    }
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
