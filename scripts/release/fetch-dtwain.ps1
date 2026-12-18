<#
.SYNOPSIS
  Downloads and SHA-256-verifies the pinned DTWAIN v5.10.1 binaries and headers.

.DESCRIPTION
  Fetches the official DTWAIN v5.10.1 release assets (x64, x86, text resources)
  and C/C++ headers + LICENSE from GitHub, verifies every archive against pinned
  SHA-256 checksums, and unpacks them into <OutDir> for CMake builds.
  Nothing downloaded here is committed to Git.

.PARAMETER OutDir
  Target directory for the unpacked DTWAIN files. Default: <repo>\build\dtwain.

.PARAMETER Force
  Re-download and re-extract even if the stamped files already exist.
#>
param(
  [string]$OutDir = "",
  [switch]$Force
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0

$repoRoot = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $OutDir) {
  $OutDir = Join-Path $repoRoot "build\dtwain"
}

$dtwainVersion = "5.10.1"
$dtwainCommit = "4ed32bdd7b5c1d1cb450ecb089d32722198c00a7"
$stampFile = Join-Path $OutDir ".dtwain-v$dtwainVersion.stamp"

$requiredFiles = @(
  "include\dtwain.h",
  "LICENSE",
  "x64\no_vcruntime\dtwain64u.lib",
  "x64\no_vcruntime\dtwain64u.dll",
  "x86\no_vcruntime\dtwain32u.lib",
  "x86\no_vcruntime\dtwain32u.dll",
  "resources\twainresourcestrings_english.txt",
  "resources\twainresourcestrings_german.txt"
)

if (-not $Force -and (Test-Path $stampFile)) {
  $allPresent = $true
  foreach ($rel in $requiredFiles) {
    if (-not (Test-Path (Join-Path $OutDir $rel))) {
      $allPresent = $false
      break
    }
  }
  if ($allPresent) {
    Write-Host "DTWAIN v$dtwainVersion already present in $OutDir"
    exit 0
  }
}

$artifacts = @(
  @{
    Name = "DTWAIN-Release-x64.zip"
    Url = "https://github.com/dynarithmic/twain_library/releases/download/v$dtwainVersion/DTWAIN-Release-x64.zip"
    Sha256 = "671FC4752760F2A834043D86FD1FEDE5F3DEF6FBB55FA6B2174D211C38647737"
  },
  @{
    Name = "DTWAIN-Release-x86.zip"
    Url = "https://github.com/dynarithmic/twain_library/releases/download/v$dtwainVersion/DTWAIN-Release-x86.zip"
    Sha256 = "B90103AC6E3B10A28504A828F13B0854C0A254FB0D786977F159D91DDD58732D"
  },
  @{
    Name = "text_resources.zip"
    Url = "https://github.com/dynarithmic/twain_library/releases/download/v$dtwainVersion/text_resources.zip"
    Sha256 = "BCB769CCF50A97CCE4A86E86540D0212F9343FB7AC3C4321021686DCD15F72DE"
  }
)

$sourceZipName = "twain_library-$dtwainCommit.zip"
$sourceZipUrl = "https://github.com/dynarithmic/twain_library/archive/$dtwainCommit.zip"
# GitHub's dynamic source-archive ZIP container is not guaranteed byte-identical over time,
# so we pin the commit SHA and verify the SHA-256 of every extracted header and LICENSE file.
$expectedSourceHashes = @{
  "include\capconst.h"                 = "6D77EEC048F12FEBE1269A4AE02E36E89996B1F4887585312834398D6B00A484"
  "include\dtwain.h"                   = "0759C434089190D2B4A173470AFDF6D6316796E4CEE77680CBE7515C3E37A705"
  "include\dtwain_filetypes.h"         = "4484CA0A0FD2563C331D6AA32E2AF48D1E595115B752A4CCCF8EEE7F1AF10FD8"
  "include\dtwain_library_selector.h"  = "40D0CAD3A35EFEDFC3CCEE35FD4CEFFF62AF7BE99ABB61608798222F841C05D1"
  "include\dtwain_standard_defs.h"     = "5FFB7FA47AC8B254B7BD97F9311C8F65CCB08C05214C6ADEA2C3D1C106EDE563"
  "include\dtwain_version.h"           = "4C281B174AD8377A73C79926D2690EDCB3EE1B44456B33AD7E0D169A2699468A"
  "include\dtwainc.h"                  = "8C8E915A803714C289EAFE8F53DE9DCB9175C4A5B36A03AFE1F17664F40BB5AB"
  "include\dtwaindefs.h"               = "DB6980C30299974C8C852659A2DA6FE9F508CA8EB23C878CF1883EE034A3F3F4"
  "include\dtwainx.h"                  = "F71DDC2E9DE5BD960BB199130C8FF835860D0B4B74D68A8E0FD88CBF9E2CF7EC"
  "include\dtwpdft.h"                  = "4A718EAFD949F9CA05C6B290E542067ACAE161629083FBAF539836D225122849"
  "include\dtwstrfn.h"                 = "5D9F970116D084E7437621AD481B1CEE93AD67BB3494053B1E6809353F4398F8"
  "include\dtwtype.h"                  = "EF9B196F5231FFE14D1CD3CD8A4997EFCE53FD40A460D8A1B20A8EB51D38415D"
  "include\twain.h"                    = "9346A031D9B6D07A39C9C6F083CA3C1F886AEEEED58B0567906302BF6F1B39A3"
  "include\winconst.h"                 = "47C33D55BEA22D2AF93D72DC913479E618A6378D9CAC66AED4636D79305642CE"
  "LICENSE"                            = "C71D239DF91726FC519C6EB72D318EC65820627232B2F796219E87DCF35D0AB4"
}

function Invoke-DownloadWithRetry([string]$Url, [string]$DestPath) {
  $prevProgress = $ProgressPreference
  $ProgressPreference = "SilentlyContinue"
  try {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12 -bor [Net.ServicePointManager]::SecurityProtocol
  } catch {
  }
  try {
    $maxAttempts = 3
    for ($attempt = 1; $attempt -le $maxAttempts; $attempt++) {
      try {
        Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile $DestPath
        return
      } catch {
        if ($attempt -ge $maxAttempts) {
          throw "Failed to download $Url after $maxAttempts attempts: $_"
        }
        Write-Warning "Download attempt $attempt failed for ${Url}: $_. Retrying in 5s..."
        Start-Sleep -Seconds 5
      }
    }
  } finally {
    $ProgressPreference = $prevProgress
  }
}

$dlDir = Join-Path $OutDir "_dl"
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
New-Item -ItemType Directory -Force -Path $dlDir | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $OutDir "include") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $OutDir "x64\no_vcruntime") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $OutDir "x86\no_vcruntime") | Out-Null
New-Item -ItemType Directory -Force -Path (Join-Path $OutDir "resources") | Out-Null

Add-Type -AssemblyName System.IO.Compression.FileSystem

try {
  foreach ($item in $artifacts) {
    $zipPath = Join-Path $dlDir $item.Name
    Write-Host "Downloading $($item.Name)..."
    Invoke-DownloadWithRetry -Url $item.Url -DestPath $zipPath
    $actual = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash.ToUpperInvariant()
    if ($actual -ne $item.Sha256) {
      throw "SHA-256 mismatch for $($item.Name)! Expected $($item.Sha256), got $actual"
    }
    Write-Host "  SHA-256 OK: $actual"
  }

  $sourceZipPath = Join-Path $dlDir $sourceZipName
  Write-Host "Downloading $sourceZipName..."
  Invoke-DownloadWithRetry -Url $sourceZipUrl -DestPath $sourceZipPath

  # Extract x64 no_vcruntime binaries
  $zip64 = [System.IO.Compression.ZipFile]::OpenRead((Join-Path $dlDir "DTWAIN-Release-x64.zip"))
  try {
    foreach ($entry in $zip64.Entries) {
      if ($entry.FullName -like "no_vcruntime/*" -and $entry.Name) {
        $dest = Join-Path $OutDir ("x64\no_vcruntime\" + $entry.Name)
        [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
      }
    }
  } finally {
    $zip64.Dispose()
  }

  # Extract x86 no_vcruntime binaries
  $zip32 = [System.IO.Compression.ZipFile]::OpenRead((Join-Path $dlDir "DTWAIN-Release-x86.zip"))
  try {
    foreach ($entry in $zip32.Entries) {
      if ($entry.FullName -like "no_vcruntime/*" -and $entry.Name) {
        $dest = Join-Path $OutDir ("x86\no_vcruntime\" + $entry.Name)
        [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
      }
    }
  } finally {
    $zip32.Dispose()
  }

  # Extract text resource strings
  $zipRes = [System.IO.Compression.ZipFile]::OpenRead((Join-Path $dlDir "text_resources.zip"))
  try {
    foreach ($entry in $zipRes.Entries) {
      if ($entry.Name -like "twainresourcestrings_*.txt") {
        $dest = Join-Path $OutDir ("resources\" + $entry.Name)
        [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
      }
    }
  } finally {
    $zipRes.Dispose()
  }

  # Extract C/C++ includes and LICENSE from commit-pinned source archive
  $zipTag = [System.IO.Compression.ZipFile]::OpenRead($sourceZipPath)
  try {
    $prefix = "twain_library-$dtwainCommit/c_cpp_includes/"
    $licenseEntryName = "twain_library-$dtwainCommit/LICENSE"
    foreach ($entry in $zipTag.Entries) {
      if ($entry.FullName.StartsWith($prefix) -and $entry.Name) {
        $rel = "include\" + $entry.Name
        if ($expectedSourceHashes.ContainsKey($rel)) {
          $dest = Join-Path $OutDir $rel
          [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
        }
      } elseif ($entry.FullName -eq $licenseEntryName) {
        $dest = Join-Path $OutDir "LICENSE"
        [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
      }
    }
  } finally {
    $zipTag.Dispose()
  }

  foreach ($rel in ($expectedSourceHashes.Keys | Sort-Object)) {
    $full = Join-Path $OutDir $rel
    if (-not (Test-Path $full)) {
      throw "Extraction incomplete: missing $full"
    }
    $actual = (Get-FileHash -Path $full -Algorithm SHA256).Hash.ToUpperInvariant()
    $expected = $expectedSourceHashes[$rel]
    if ($actual -ne $expected) {
      throw "SHA-256 mismatch for extracted $rel! Expected $expected, got $actual"
    }
  }
  Write-Host "  Verified $($expectedSourceHashes.Count) extracted header/license files (SHA-256 OK)"

  foreach ($rel in $requiredFiles) {
    $full = Join-Path $OutDir $rel
    if (-not (Test-Path $full)) {
      throw "Extraction incomplete: missing $full"
    }
  }

  Set-Content -Path $stampFile -Value "DTWAIN v$dtwainVersion verified $(Get-Date -Format o)" -Encoding UTF8
  Write-Host "DTWAIN v$dtwainVersion unpacked successfully to $OutDir"
} finally {
  if (Test-Path $dlDir) {
    Remove-Item -Recurse -Force $dlDir -ErrorAction SilentlyContinue
  }
}
