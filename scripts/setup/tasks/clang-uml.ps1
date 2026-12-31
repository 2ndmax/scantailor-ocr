<#
.SYNOPSIS
  Setup 17: clang-uml diagram generator (for overview run 02).

.DESCRIPTION
  Downloads the Windows installer for clang-uml from GitHub (tested version 0.6.3 or -Latest),
  verifies its SHA-256 checksum, and runs the silent installer into C:\Program Files\clang-uml.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\clang-uml.ps1

.PARAMETER Latest
  Install the newest clang-uml release instead of the tested version.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation.
#>
param(
    [switch]$Latest,
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '17-clang-uml.log'
New-Log $log 'setup 17: clang-uml' -KeepPrevious

function Get-NewestClangUml {
    try {
        $release = Invoke-RestMethod -UseBasicParsing "https://api.github.com/repos/$ClangUmlRepo/releases/latest"
    } catch {
        Write-Host "The newest release of clang-uml is not known: $($_.Exception.Message)" -ForegroundColor Red
        return $null
    }
    $asset = @($release.assets | Where-Object { $_.name -like 'clang-uml-*-win64.exe' }) | Select-Object -First 1
    if (-not $asset) { Write-Host "Release $($release.tag_name) of clang-uml has no Windows installer." -ForegroundColor Red; return $null }
    $sha256 = if ("$($asset.digest)" -match '^sha256:([0-9a-f]{64})$') { $Matches[1].ToLowerInvariant() } else { '' }
    return @{ Version = "$($release.tag_name)"; Url = $asset.browser_download_url; Sha256 = $sha256 }
}

$ok = $false
try {
    $installed = Get-ToolVersion (Find-ClangUml)
    $newest = Read-VersionChoice 'clang-uml' $ClangUmlVersion -Latest:$Latest
    $release = if ($newest) { Get-NewestClangUml } else {
        @{ Version = $ClangUmlVersion; Sha256 = $ClangUmlSha256
           Url = "https://github.com/$ClangUmlRepo/releases/download/$ClangUmlVersion/clang-uml-$ClangUmlVersion-win64.exe" }
    }
    if ($release) {
        if ($installed -eq $release.Version) {
            Write-Host "clang-uml $installed is there: $(Find-ClangUml)"
            $ok = $true
        } else {
            if ($installed) { Write-Host "clang-uml $installed is there." }
            if (-not $release.Sha256) {
                Write-Host "GitHub gives no checksum for clang-uml $($release.Version); it is not installed." -ForegroundColor Red
            } else {
                Write-Host "Installs clang-uml $($release.Version) with its installer into $env:ProgramFiles\clang-uml."
                Write-Host 'Windows asks for administrator rights.'
                if (Read-YesNo 'Install now?' $false) {
                    $downloadDir = "$env:TEMP\scantailor-ocr-setup"
                    New-Item -ItemType Directory -Force $downloadDir | Out-Null
                    $installer = "$downloadDir\$(Split-Path $release.Url -Leaf)"
                    if (Save-Download $release.Url $installer $log) {
                        try {
                            $hash = (Get-FileHash -Algorithm SHA256 $installer).Hash.ToLowerInvariant()
                            $expected = $release.Sha256.ToLowerInvariant()
                            Add-LogLine $log "# SHA-256: $hash (expected $expected)"
                            if ($hash -ne $expected) {
                                Write-Host "The download has the wrong checksum ($hash); it is deleted." -ForegroundColor Red
                            } else {
                                # /S: NSIS silent switch; the installer runs without its dialogs.
                                Add-LogLine $log "# $(Get-Stamp) `"$installer`" /S"
                                $process = Start-Process -FilePath $installer -ArgumentList '/S' -Verb RunAs -Wait -PassThru
                                Add-LogLine $log "# Exit code: $($process.ExitCode)"
                                $found = Find-ClangUml
                                $version = Get-ToolVersion $found
                                if ($version -ne $release.Version) {
                                    Write-Host "clang-uml $($release.Version) is not in $env:ProgramFiles\clang-uml (found: '$version')." -ForegroundColor Red
                                } else {
                                    Write-Host "clang-uml $version`: $found"
                                    $ok = $true
                                }
                            }
                        } finally {
                            Remove-Item -LiteralPath $installer -ErrorAction SilentlyContinue
                        }
                    }
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
