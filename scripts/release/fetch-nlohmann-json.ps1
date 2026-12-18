<#
.SYNOPSIS
  Downloads and SHA-256-verifies the pinned nlohmann/json v3.12.0 single header and MIT license.

.DESCRIPTION
  Fetches the official nlohmann/json v3.12.0 single-include header (`json.hpp`) from GitHub
  Releases and `LICENSE.MIT` from the release commit, verifies both files against pinned
  SHA-256 checksums, and places them into <OutDir>\include\nlohmann\json.hpp and
  <OutDir>\LICENSE.MIT for CMake builds.
  Nothing downloaded here is committed to Git.

.PARAMETER OutDir
  Target directory for the unpacked nlohmann/json files. Default: <repo>\build\nlohmann_json.

.PARAMETER Force
  Re-download even if the cached files match their pinned hashes.
#>
param(
  [string]$OutDir = "",
  [switch]$Force
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0

$repoRoot = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $OutDir) {
  $OutDir = Join-Path $repoRoot "build\nlohmann_json"
}

$jsonVersion = "3.12.0"
$jsonCommit = "55f93686c01528224f448c19128836e7df245f72"
$artifacts = @(
  @{
    RelPath = "include\nlohmann\json.hpp"
    Name    = "json.hpp"
    Url     = "https://github.com/nlohmann/json/releases/download/v$jsonVersion/json.hpp"
    Sha256  = "AAF127C04CB31C406E5B04A63F1AE89369FCCDE6D8FA7CDDA1ED4F32DFC5DE63"
  },
  @{
    RelPath = "LICENSE.MIT"
    Name    = "LICENSE.MIT"
    Url     = "https://raw.githubusercontent.com/nlohmann/json/$jsonCommit/LICENSE.MIT"
    Sha256  = "46A65CFFD1EA955132D95A8DD921640714A8D6B537D2E4E482D31145AE95B603"
  }
)

if (-not $Force) {
  $verified = $true
  foreach ($item in $artifacts) {
    $file = Join-Path $OutDir $item.RelPath
    if (-not (Test-Path -LiteralPath $file -PathType Leaf) -or
        (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash -ne $item.Sha256) {
      $verified = $false
      break
    }
  }
  if ($verified) {
    Write-Host "nlohmann/json v$jsonVersion verified in $OutDir"
    return
  }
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

New-Item -ItemType Directory -Force -Path (Join-Path $OutDir "include\nlohmann") | Out-Null
# Each invocation owns its staging directory, even when two builds share OutDir.
$dlDir = (New-Item -ItemType Directory -Path $OutDir -Name (".download-" + [guid]::NewGuid().ToString("N"))).FullName

try {
  foreach ($item in $artifacts) {
    $dlPath = Join-Path $dlDir $item.Name
    Write-Host "Downloading $($item.Name)..."
    Invoke-DownloadWithRetry -Url $item.Url -DestPath $dlPath
    $actual = (Get-FileHash -LiteralPath $dlPath -Algorithm SHA256).Hash.ToUpperInvariant()
    if (-not $item.Sha256) {
      throw "Missing pinned SHA-256 for $($item.Name) (actual: $actual)"
    }
    if ($actual -ne $item.Sha256) {
      throw "SHA-256 mismatch for $($item.Name)! Expected $($item.Sha256), got $actual"
    }
    Write-Host "  SHA-256 OK: $actual"
  }

  # Publish only after both downloads have passed verification.
  foreach ($item in $artifacts) {
    Copy-Item -LiteralPath (Join-Path $dlDir $item.Name) -Destination (Join-Path $OutDir $item.RelPath) -Force
  }
  Write-Host "nlohmann/json v$jsonVersion unpacked successfully to $OutDir"
} finally {
  foreach ($item in $artifacts) {
    [System.IO.File]::Delete((Join-Path $dlDir $item.Name))
  }
  [System.IO.Directory]::Delete($dlDir)
}
