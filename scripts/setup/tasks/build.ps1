<#
.SYNOPSIS
  Setup 04: Configure and build ScanTailor OCR (Release), plus optional OCR tessdata and tests.

.DESCRIPTION
  Configures and builds ScanTailor OCR in build\ using Ninja and vcpkg, then optionally downloads
  the pinned SHA-256-verified German and English OCR traineddata files and runs CTest.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\build.ps1

.PARAMETER VcpkgDir
  The vcpkg folder. Default: VCPKG_ROOT if set, else D:\vcpkg or C:\vcpkg.

.PARAMETER DownloadTessdata
  Download German and English OCR traineddata without asking.

.PARAMETER SkipTessdata
  Skip downloading OCR traineddata without asking.

.PARAMETER RunTests
  Run the CTest suite after building.

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Run without asking for confirmation (downloads missing tessdata unless -SkipTessdata is set).
#>
param(
    [string]$VcpkgDir = '',
    [switch]$DownloadTessdata,
    [switch]$SkipTessdata,
    [switch]$RunTests,
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$buildDir = "$Root\build"
$log = Join-Path $script:LogDir '04-build.log'
New-Log $log 'setup 04: Configure and build ScanTailor OCR' @("# Build directory: $buildDir") -KeepPrevious

$ok = $false
try {
    if (-not $Vs) {
        Write-Host 'Visual Studio is missing; run setup step 01 (vs) first.' -ForegroundColor Red
    } else {
        $dir = if ($VcpkgDir) { [IO.Path]::GetFullPath($VcpkgDir).TrimEnd('\') }
               elseif ($env:VCPKG_ROOT) { $env:VCPKG_ROOT }
               else { Join-Path (Get-DefaultBase) 'vcpkg' }
        if (-not $VcpkgDir -and -not $env:VCPKG_ROOT -and -not $Unattended) {
            $dir = Read-Folder 'Folder for vcpkg' $dir
        }
        if (-not (Test-Path "$dir\installed\x64-windows")) {
            Write-Host "The vcpkg packages are missing in $dir; run setup step 03 (vcpkg) first." -ForegroundColor Red
        } else {
            Add-LogLine $log "# vcpkg: $dir"
            $toolchain = "$dir\scripts\buildsystems\vcpkg.cmake"
            $configure = "cmake -S `"$Root`" -B `"$buildDir`" -G Ninja -DCMAKE_BUILD_TYPE=Release " +
                         "-DCMAKE_TOOLCHAIN_FILE=`"$toolchain`" -DVCPKG_TARGET_TRIPLET=x64-windows"
            if ((Invoke-Shown $configure $log -InVsEnv) -eq 0 -and
                (Invoke-Shown "cmake --build `"$buildDir`"" $log -InVsEnv) -eq 0) {
                Write-Host "Built: $buildDir\scantailor-ocr.exe"
                $ok = $true

                $tessdata = "$buildDir\tessdata"
                $tessdataCommit = 'e12c65a915945e4c28e237a9b52bc4a8f39a0cec'
                $tessdataHashes = @{
                    'deu' = '8407331d6aa0229dc927685c01a7938fc5a641d1a9524f74838cdac599f0d06e'
                    'eng' = '8280aed0782fe27257a68ea10fe7ef324ca0f8d85bd2fd145d1c2b560bcb66ba'
                }
                $languages = @('deu', 'eng') | Where-Object { -not (Test-Path "$tessdata\$_.traineddata") }
                $doTessdata = if (-not $languages -or $SkipTessdata) { $false }
                              elseif ($DownloadTessdata) { $true }
                              else { Read-YesNo 'Download the OCR languages German and English (about 24 MB)?' $true }
                if ($languages -and $doTessdata) {
                    New-Item -ItemType Directory -Force $tessdata | Out-Null
                    foreach ($language in $languages) {
                        $url = "https://github.com/tesseract-ocr/tessdata_best/raw/$tessdataCommit/$language.traineddata"
                        $dest = "$tessdata\$language.traineddata"
                        if (-not (Save-Download $url $dest $log)) { $ok = $false; break }
                        $actualHash = (Get-FileHash -Algorithm SHA256 $dest).Hash.ToLowerInvariant()
                        $expectedHash = $tessdataHashes[$language]
                        if ($actualHash -ne $expectedHash) {
                            Remove-Item -LiteralPath $dest -Force -ErrorAction SilentlyContinue
                            $msg = "Checksum mismatch for $language.traineddata (expected $expectedHash, got $actualHash)."
                            Add-LogLine $log "# ERROR: $msg"
                            Write-Host $msg -ForegroundColor Red
                            $ok = $false
                            break
                        }
                    }
                }
                if ($ok) {
                    $doTests = if ($RunTests) { $true }
                               elseif ($Unattended) { $false }
                               else { Read-YesNo 'Run the tests (a few minutes)?' $false }
                    if ($doTests) {
                        if ((Invoke-Shown "ctest --test-dir `"$buildDir`" --output-on-failure" $log -InVsEnv) -ne 0) {
                            $ok = $false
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
