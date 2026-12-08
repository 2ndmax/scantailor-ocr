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

$repoRoot = (Resolve-Path "$PSScriptRoot\..").Path
if (-not $OutDir) {
  $OutDir = Join-Path $repoRoot "build\dtwain"
}

$dtwainVersion = "5.10.1"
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
  },
  @{
    Name = "twain_library-v$dtwainVersion.zip"
    Url = "https://github.com/dynarithmic/twain_library/archive/refs/tags/v$dtwainVersion.zip"
    Sha256 = "16B9958885064934A4D32D124376546048C32D906BCBAB9CD524665775093D0A"
  }
)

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

  # Extract C/C++ includes and LICENSE from v5.10.1 tag archive
  $zipTag = [System.IO.Compression.ZipFile]::OpenRead((Join-Path $dlDir "twain_library-v$dtwainVersion.zip"))
  try {
    $prefix = "twain_library-$dtwainVersion/c_cpp_includes/"
    $licenseEntryName = "twain_library-$dtwainVersion/LICENSE"
    foreach ($entry in $zipTag.Entries) {
      if ($entry.FullName.StartsWith($prefix) -and $entry.Name) {
        $dest = Join-Path $OutDir ("include\" + $entry.Name)
        [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
      } elseif ($entry.FullName -eq $licenseEntryName) {
        $dest = Join-Path $OutDir "LICENSE"
        [System.IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $dest, $true)
      }
    }
  } finally {
    $zipTag.Dispose()
  }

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
