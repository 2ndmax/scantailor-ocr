<#
.SYNOPSIS
  Setup 03: vcpkg, required C++ libraries (vcpkg-packages.txt), and VCPKG_ROOT.

.DESCRIPTION
  Gets vcpkg (git clone, or ZIP download without Git), bootstraps it, installs the x64-windows
  packages listed in scripts\setup\support\vcpkg-packages.txt, and sets VCPKG_ROOT for your
  user account. Existing installations and packages are reused.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\vcpkg.ps1

.PARAMETER VcpkgDir
  The vcpkg folder. Default: VCPKG_ROOT if set, else D:\vcpkg if drive D: exists, else C:\vcpkg.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [string]$VcpkgDir = '',
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '03-vcpkg.log'
$vcpkgSizeGb = 35

$defaultDir = if ($VcpkgDir) { [IO.Path]::GetFullPath($VcpkgDir).TrimEnd('\') }
              elseif ($env:VCPKG_ROOT) { $env:VCPKG_ROOT }
              else { Join-Path (Get-DefaultBase) 'vcpkg' }
if ($VcpkgDir -and $defaultDir.Length -le 2) {
    throw "vcpkg needs a folder of its own, not the drive itself: $defaultDir\"
}
New-Log $log 'setup 03: vcpkg, libraries and VCPKG_ROOT' @("# Suggested vcpkg: $defaultDir") -KeepPrevious

# REVIEW-NOTE (2026-10): the vcpkg ZIP/clone (master) is downloaded over HTTPS without a pinned
# commit or checksum -> a changed upstream file is installed unchecked. Not fixed because this sets
# up the developer's own machine from Microsoft's vcpkg repository (pinning would quickly go stale);
# the bundled OCR language files (tessdata_best) in build.ps1 are pinned and SHA-256-verified as in release.yml.
function Get-VcpkgCheckout([string]$TargetDir) {
    if (Test-Path "$TargetDir\bootstrap-vcpkg.bat") { return $true }
    if ((Test-Path $TargetDir) -and (Get-ChildItem $TargetDir -Force | Select-Object -First 1)) {
        Write-Host "$TargetDir exists, but holds no vcpkg. Choose an empty or new folder." -ForegroundColor Red
        return $false
    }
    if (Get-Command git -ErrorAction SilentlyContinue) {
        return ((Invoke-Shown "git clone https://github.com/microsoft/vcpkg.git `"$TargetDir`"" $log) -eq 0)
    }
    # Without Git: the ZIP of the repository, unpacked into a folder of its own next to the vcpkg
    # folder and moved from there. Next to it, so the move stays on the same drive; a folder of its
    # own, so that no folder of the user is touched (one named vcpkg-master may hold a vcpkg
    # unpacked by hand).
    $zip = "$env:TEMP\vcpkg-master.zip"
    $parent = Split-Path $TargetDir
    if (-not (Save-Download 'https://github.com/microsoft/vcpkg/archive/refs/heads/master.zip' $zip $log)) { return $false }
    if (-not (Test-Path -LiteralPath $parent)) { New-Item -ItemType Directory -Force -Path $parent | Out-Null }
    $staging = Join-Path $parent ('vcpkg-unpack-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path $staging | Out-Null
    Write-Host "Unpacking to $staging"
    if (Get-Command tar.exe -ErrorAction SilentlyContinue) {
        # tar.exe (bsdtar, Windows 10 1803 and later) reads ZIP files and is far faster than Expand-Archive in PowerShell 5.1.
        & tar.exe -xf $zip -C $staging
        if ($LASTEXITCODE -ne 0) {
            Write-Host "Unpacking failed (tar exit code $LASTEXITCODE)." -ForegroundColor Red
            Remove-Item -LiteralPath $staging -Recurse -Force
            return $false
        }
    } else {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        [System.IO.Compression.ZipFile]::ExtractToDirectory($zip, $staging)
    }
    if (Test-Path -LiteralPath $TargetDir) { Remove-Item -LiteralPath $TargetDir }
    Move-Item -LiteralPath (Join-Path $staging 'vcpkg-master') -Destination $TargetDir
    Remove-Item -LiteralPath $staging
    Remove-Item -LiteralPath $zip
    return $true
}

$ok = $false
try {
    if (-not $Vs) {
        Write-Host 'Visual Studio is missing; run setup step 01 (vs) first.' -ForegroundColor Red
    } else {
        $dir = $defaultDir
        if (-not $VcpkgDir) {
            if ($env:VCPKG_ROOT -and -not $Unattended) {
                Write-Host 'The suggestion is the folder in VCPKG_ROOT, which is set already.'
            }
            while ($true) {
                $dir = Read-Folder 'Folder for vcpkg' $dir
                if ($dir.Length -gt 3) { break }
                if ($Unattended) { throw "vcpkg needs a folder of its own, not the drive itself: $dir" }
                Write-Host "vcpkg needs a folder of its own, not the drive itself, for example $(Join-Path $dir 'vcpkg')." -ForegroundColor Yellow
            }
        }
        Add-LogLine $log "# $(Get-Stamp) vcpkg: $dir"
        $spaceOk = (Test-Path "$dir\installed\x64-windows\share\qtbase") -or (Confirm-FreeSpace $dir $vcpkgSizeGb $log)
        if ($spaceOk -and (Get-VcpkgCheckout $dir)) {
            $bootstrapped = (Test-Path "$dir\vcpkg.exe") -or
                            ((Invoke-Shown "cd /d `"$dir`" && bootstrap-vcpkg.bat -disableMetrics" $log) -eq 0)
            if ($bootstrapped) {
                $packages = @(Get-Content "$PSScriptRoot\..\support\vcpkg-packages.txt" |
                    ForEach-Object { $_.Trim() } | Where-Object { $_ -and $_ -notmatch '^#' })
                Write-Host "Installs $($packages.Count) packages (list: scripts\setup\support\vcpkg-packages.txt). The first time,"
                Write-Host "vcpkg compiles Qt and everything else from source: an hour or more and at least $vcpkgSizeGb GB."
                Write-Host 'Packages that are already installed are skipped.'
                if (Read-YesNo 'Install the packages now?' $true) {
                    $quoted = ($packages | ForEach-Object { "`"$_`"" }) -join ' '
                    if ((Invoke-Shown "`"$dir\vcpkg.exe`" install --triplet x64-windows --recurse $quoted" $log) -eq 0) {
                        # Set VCPKG_ROOT for the user account (like setx, without its length limit).
                        [Environment]::SetEnvironmentVariable('VCPKG_ROOT', $dir, 'User')
                        $env:VCPKG_ROOT = $dir
                        Add-LogLine $log "# $(Get-Stamp) VCPKG_ROOT=$dir (user environment)"
                        Write-Host "VCPKG_ROOT = $dir for your user account; windows opened from now on see it."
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
