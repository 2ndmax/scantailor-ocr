<#
.SYNOPSIS
  Run 03: cppcheck over all sources in src/ except the tests.

.DESCRIPTION
  Uses the compile database of run 01 (01-msvc-analyze.ps1), filtered like run 02. The include
  paths of the vcpkg dependencies are removed: cppcheck would otherwise analyse all of Boost and
  Qt. Their APIs are described to cppcheck by --library=qt,boost instead.
  Severities: error (always on), warning, performance, portability. No style, no
  unusedFunction (many false alarms with Qt slots), no --inconclusive.

  The results are in <OutDir>\03-cppcheck.xml; the log only holds the progress output.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\cppcheck.ps1

.PARAMETER OutDir
  Where the log and the XML go. Default: results in this folder.

.PARAMETER BuildDir
  The build directory of run 01. Default: build-analysis in the repository.

.PARAMETER Cppcheck
  The cppcheck executable. Default: cppcheck on PATH, else C:\Program Files\Cppcheck.

.PARAMETER Only
  Check just this one source file (a trial run, no log).

.PARAMETER Yes
  Start without asking.
#>
param(
    [string]$OutDir = '',
    [string]$BuildDir = '',
    [string]$Cppcheck = '',
    [string]$Only = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\support\common.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }
if (-not $BuildDir) { $BuildDir = "$Root\build-analysis" }
if (-not $Cppcheck) { $Cppcheck = Find-Cppcheck }
if (-not $Cppcheck) {
    throw 'cppcheck not found: scripts\setup\setup.ps1 -Run cppcheck installs it, or pass -Cppcheck <exe>.'
}
$dbDir = "$BuildDir\cppcheck-db"
$cache = "$BuildDir\cppcheck-build"
$log = "$OutDir\03-cppcheck.log"
$xml = "$OutDir\03-cppcheck.xml"
Assert-Run01 $BuildDir

# A trial run with -Only is quick and asks nothing.
if (-not $Only -and -not (Confirm-Run 'Analysis: cppcheck' @(
    'cppcheck checks every source file in src\ (without the tests) for errors, warnings and'
    'performance and portability problems. It uses the build directory of run 01.'
    "Build directory of run 01: $BuildDir"
) $log)) { Write-Host 'Not started.'; exit 1 }

$vcpkgRoot = Get-VcpkgRoot ''
$vcpkgEsc = ([regex]::Escape($vcpkgRoot)) -replace '\\\\', '[\\/]'
$vcpkgInclude = '\s(-I|/I|-external:I|/external:I)\s*(?:"' + $vcpkgEsc + '[^"]*"|' + $vcpkgEsc + '\S*)'
$sel = Get-FilteredCompileDb $BuildDir @('\s/analyze\S*', $vcpkgInclude)
if ($Only) {
    $onlyPath = if ([IO.Path]::IsPathRooted($Only)) { $Only } elseif (Test-Path -LiteralPath $Only) { [IO.Path]::GetFullPath($Only) } else { [IO.Path]::GetFullPath((Join-Path $Root $Only)) }
    $o = $onlyPath -replace '\\', '/'
    $sel = @($sel | Where-Object { ($_.file -replace '\\', '/').Equals($o, [StringComparison]::OrdinalIgnoreCase) })
    if (-not $sel.Count) {
        throw "No matching translation unit for -Only '$Only' in $BuildDir\compile_commands.json."
    }
}
# Filtering Qt headers also removes the revision checked by included .moc files.
# Read it from Qt, not the generated file, so a stale moc still triggers an error.
$qtEntries = @($sel | Where-Object { $_.command -match '\s[-/]DQT_CORE_LIB\b' })
if ($qtEntries.Count) {
    $header = Join-Path $vcpkgRoot 'installed\x64-windows\include\Qt6\QtCore\qtmetamacros.h'
    $revision = Select-String -LiteralPath $header -Pattern '^\s*#\s*define\s+Q_MOC_OUTPUT_REVISION\s+(\d+)\b'
    if (-not $revision) { throw "Q_MOC_OUTPUT_REVISION not found in $header." }
    $value = $revision.Matches[0].Groups[1].Value
    foreach ($entry in $qtEntries) {
        $entry.command += " -DQ_MOC_OUTPUT_REVISION=$value"
    }
}
Save-CompileDb $sel $dbDir
New-Item -ItemType Directory -Force $cache, $OutDir | Out-Null

$cargs = @(
    "--project=$dbDir\compile_commands.json"
    '--enable=warning,performance,portability'
    '--check-level=exhaustive'
    '--library=qt'
    '--library=boost'
    '--platform=win64'
    '--inline-suppr'
    "--cppcheck-build-dir=$cache"
    '-j', "$([Environment]::ProcessorCount)"
    '--xml'
    "--output-file=$xml"
)
if ($Only) {
    & $Cppcheck @cargs
    exit $LASTEXITCODE
}

New-Log $log '03: cppcheck, severities error + warning, performance, portability' @(
    "# Files: $($sel.Count) translation units under src\ (without tests and generated files)"
    "# Results (machine-readable): $xml; this log only holds the progress output"
    "# $(& $Cppcheck --version)"
    "# Command: `"$Cppcheck`" $($cargs -join ' ')"
)
$quoted = ($cargs | ForEach-Object { if ($_ -match ' ') { "`"$_`"" } else { $_ } }) -join ' '
$rc = Invoke-Streamed "`"$Cppcheck`" $quoted" $log 'cppcheck'
Add-LogLine $log "`r`n# cppcheck exit code: $rc"
Add-LogLine $log "# End: $(Get-Stamp)"
Write-RunEnd $rc @("Results: $xml", "Log: $log")
exit $rc
