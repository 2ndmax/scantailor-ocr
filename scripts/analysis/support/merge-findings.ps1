<#
.SYNOPSIS
  Merges the raw output of the analysis runs into one table of distinct findings.

.DESCRIPTION
  Internal helper invoked by scripts\analysis\run.ps1 (menu choice M or -Merge).
  Reads the logs written by the analysis runs (01-16) and collects every warning or runtime
  report with its location. Test failures are kept distinct by case and log. For other findings
  the key is one combination of tool, check, file and line; repeats
  (a header reported once per including file, the same warning in the runs 01 and 05) are
  merged, and the runs that reported it are listed. The paths of run 11 (WSL, /mnt/c/...) count
  as the same files as the Windows paths of the other runs.

  Writes two files into the results folder:
    findings.csv  all findings, one per row (semicolon separated, UTF-8 with BOM for Excel)
    findings.md   a summary per tool and check, then the findings grouped by file and line.
                  Checks listed in -BulkChecks are only counted there, not listed.

  Not read: the failed setup attempts of run 07 (07-*-failed.log, 07-*-aborted.log).
  Does not need Visual Studio or any of the tools.

  First shows which logs are there and which are missing (a missing run is skipped), then asks
  before it merges.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1 -Merge

.PARAMETER Yes
  Merge without asking.
#>
param(
  [string] $AnalysisDir,
  # Frequent, mostly harmless checks: counted in findings.md, listed only in findings.csv.
  [string[]] $BulkChecks = @(
    'C4100', '-Wunused-parameter',                  # unreferenced parameter
    'C4267',                                        # size_t to a smaller type
    '-Wconversion', '-Wfloat-conversion'            # a conversion that may change the value
  ),
  [switch] $Yes
)

# Only for the questions and $Root; Visual Studio is not needed here.
. "$PSScriptRoot\..\..\support\common.ps1"
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
if (-not $AnalysisDir) { $AnalysisDir = Join-Path (Split-Path $PSScriptRoot -Parent) 'results' }
if (-not (Test-Path $AnalysisDir)) { throw "$AnalysisDir not found: run the analysis runs first." }
$AnalysisDir = (Resolve-Path $AnalysisDir).Path

# The files read below, per run. "# End:" in a log means its run finished.
$inputs = @(
  @{ Run = '01'; What = 'MSVC /W4 /analyze'; File = '01-msvc-analyze.log' }
  @{ Run = '02'; What = 'clang-tidy'; File = '02-clang-tidy.log' }
  @{ Run = '03'; What = 'cppcheck'; File = '03-cppcheck.xml' }
  @{ Run = '04'; What = 'EDG'; File = '04-edg.log' }
  @{ Run = '05'; What = 'MSVC /Zc:preprocessor'; File = '05-msvc-zc-preprocessor.log' }
  @{ Run = '06'; What = 'clang-cl'; File = '06-clang-cl.log' }
  @{ Run = '07'; What = 'sanitizers: build'; File = '07-ubsan-build.log' }
  @{ Run = '07'; What = 'sanitizers: tests'; File = '07-ubsan-tests.log' }
  @{ Run = '07'; What = 'sanitizers: dev tools (only with -Images)'; File = '07-ubsan-tools.log' }
  @{ Run = '08'; What = 'fuzzing'; File = '08-fuzz.log' }
  @{ Run = '09'; What = 'Application Verifier: build'; File = '09-appverif-build.log' }
  @{ Run = '09'; What = 'Application Verifier: tests'; File = '09-appverif-tests.log' }
  @{ Run = '09'; What = 'Application Verifier: dev tools (only with -Images)'; File = '09-appverif-tools.log' }
  @{ Run = '09'; What = 'Application Verifier: faults (only with -LowResource)'; File = '09-appverif-lowres.log' }
  @{ Run = '10'; What = 'Python MCP server (ruff + pytest)'; File = '10-mcp.log' }
  @{ Run = '11'; What = 'GCC: warnings'; File = '11-gcc-warnings.log' }
  @{ Run = '11'; What = 'GCC: static analyzer (-fanalyzer)'; File = '11-gcc-analyzer.log' }
  @{ Run = '11'; What = 'GCC: sanitizers build'; File = '11-gcc-sanitizers-build.log' }
  @{ Run = '11'; What = 'GCC: tests with the sanitizers'; File = '11-gcc-tests.log' }
  @{ Run = '12'; What = 'GCC: optimized build with assertions'; File = '12-assertions-build.log' }
  @{ Run = '12'; What = 'GCC: tests with assertions'; File = '12-assertions-tests.log' }
  @{ Run = '13'; What = 'TSan (WSL): build'; File = '13-tsan-build.log' }
  @{ Run = '13'; What = 'TSan (WSL): tests'; File = '13-tsan-tests.log' }
  @{ Run = '14'; What = 'Clazy (WSL): Qt static analyzer'; File = '14-clazy.log' }
  @{ Run = '15'; What = 'Valgrind (WSL): build'; File = '15-valgrind-build.log' }
  @{ Run = '15'; What = 'Valgrind (WSL): tests'; File = '15-valgrind-tests.log' }
  @{ Run = '16'; What = 'Clang/LLVM coverage: tests'; File = '16-coverage-tests.log' }
  @{ Run = '16'; What = 'Clang/LLVM code coverage'; File = '16-coverage.log' }
)

Write-Host ''
Write-Host 'Analysis: merge the findings' -ForegroundColor Cyan
Write-Host ''
Write-Host 'Reads the logs of all analysis runs and merges their warnings and runtime reports'
Write-Host 'into one table: the same finding reported by several runs or for several including files'
Write-Host 'counts once. Writes findings.csv (all findings, for Excel) and findings.md (a summary, then'
Write-Host 'the findings by file and line).'
Write-Host "Folder: $AnalysisDir"
Write-Host ''
# The programs of a verifier or Valgrind log that timed out or ended with an exit code other than 0, e.g.
# "core_tests.exe (timeout)". Such a program may have printed its test summary before it hung or
# failed, so "# NOT RUN:" doesn't catch it, and it leaves no verifier stop either.
# Failed tests are expected in the log of -LowResource, so there only a timeout counts.
function Get-AbnormalEnds([string] $path) {
  $exitCodeCounts = (Split-Path -Leaf $path) -ne '09-appverif-lowres.log'
  $exe = '?'
  foreach ($l in Get-Content -LiteralPath $path) {
    if ($l -match '^# ===== (?<exe>\S+)') { $exe = $Matches.exe }
    elseif ($l -match '^# TIMEOUT') { "$exe (timeout)" }
    elseif ($exitCodeCounts -and $l -match '^# Exit code: (?<code>[0-9a-fA-F]+)\s*$' -and $Matches.code -notmatch '^0+$') {
      "$exe (exit code $($Matches.code))"
    }
  }
}

$found = 0
foreach ($in in $inputs) {
  $path = Join-Path $AnalysisDir $in.File
  if (-not (Test-Path -LiteralPath $path)) {
    $state = 'missing, skipped'
    $color = 'Yellow'
  } else {
    $found++
    $state = 'there, ' + (Get-Item -LiteralPath $path).LastWriteTime.ToString('yyyy-MM-dd HH:mm')
    $color = 'Gray'
    if ($in.File -like '*.log' -and -not (Select-String -LiteralPath $path -Pattern '^# End:' -Quiet)) {
      $state += ', not finished (no "# End:" line)'
      $color = 'Yellow'
    }
    $notRun = @(Select-String -LiteralPath $path -Pattern '^# NOT RUN:').Count
    if ($notRun) {
      $state += ", $notRun test program(s) not run"
      $color = 'Yellow'
    }
    if ($in.Run -eq '09' -or $in.File -eq '15-valgrind-tests.log') {
      $abnormal = @(Get-AbnormalEnds $path).Count
      if ($abnormal) {
        $state += ", $abnormal program(s) timed out or failed"
        $color = 'Yellow'
      }
    }
  }
  Write-Host ('  {0}  {1,-42} {2}' -f $in.Run, $in.What, $state) -ForegroundColor $color
}
Write-Host ''
if (-not $found) { Write-Host 'None of the logs is there: run the analysis runs first.' -ForegroundColor Red; exit 1 }
if (-not (Read-YesNo 'Merge the findings now?' $true)) { Write-Host 'Not started.'; exit 1 }
Write-Host ''

. "$PSScriptRoot\reviewed-findings.ps1"
$reviews = Get-ReviewIndex "$PSScriptRoot\..\reviewed-findings.md" $AnalysisDir $Root
$findings = @{}  # key -> finding
$order = New-Object System.Collections.Generic.List[string]

# Makes a path relative to the repository, with forward slashes. Paths outside it
# (vcpkg, Windows SDK, the Linux system headers of run 11) are kept and marked as external.
# A WSL path of a Windows drive (/mnt/c/...) is taken as that drive's path (C:\...).
function Get-RelPath([string] $path) {
  $p = $path.Trim()
  if ($p.StartsWith('/')) {
    $parts = New-Object System.Collections.Generic.List[string]
    foreach ($seg in ($p -split '/')) {
      if (-not $seg -or $seg -eq '.') { continue }
      if ($seg -eq '..') {
        if ($parts.Count -gt 0) { $parts.RemoveAt($parts.Count - 1) }
      } else {
        $parts.Add($seg)
      }
    }
    $p = '/' + ($parts -join '/')
  }
  if ($p -match '^/mnt/(?<drive>[a-z])/(?<rest>.*)$') { $p = "$($Matches.drive):\$($Matches.rest)" }
  $p = $p -replace '/', '\'
  if ($p -match '^[A-Za-z]:\\') { $p = [IO.Path]::GetFullPath($p) }  # resolves "..\" in generated files
  if ($p.StartsWith($Root + '\', [StringComparison]::OrdinalIgnoreCase)) {
    return $p.Substring($Root.Length + 1) -replace '\\', '/'
  }
  return "(extern) " + ($p -replace '\\', '/')
}

function Add-Finding($tool, $run, $check, $file, $line, $msg, $logName, [string]$callerPath = '', [string]$testId = '') {
  $rel = if ($testId -and $file -eq $logName) { $logName } else { Get-RelPath $file }
  $key = "$tool|$check|$($rel.ToLowerInvariant())|$line"
  # Different cases can fail at the same assertion or at the same unknown location.
  if ($testId) { $key += "|$testId" }
  if (-not $findings.ContainsKey($key)) {
    $findings[$key] = [pscustomobject]@{
      Tool = $tool; Runs = New-Object System.Collections.Generic.SortedSet[string]
      Check = $check; File = $rel; Line = [int]$line; Message = $msg.Trim(); Count = 0; Review = $null
      Callers = @(); Candidates = @(); Mismatch = $null
    }
    $order.Add($key)
  }
  $f = $findings[$key]
  [void]$f.Runs.Add($run)
  # Every occurrence must match, even if a different diagnostic has the same merge key.
  if ($callerPath -and $callerPath -cnotin $f.Callers) { $f.Callers += $callerPath }
  $entry = $reviews.Exact[$key]
  $message = Get-ReviewMessage $tool $msg.Trim()
  if ($entry) {
    $mismatch = Get-OccurrenceMismatch $entry $logName $message $callerPath
    if ($mismatch -and !$f.Mismatch) {
      $f.Mismatch = $mismatch
      $f.Message = $msg.Trim()
    }
    if (!$entry.Kind -and !$f.Mismatch) { $f.Review = $entry.Rule } else { $f.Review = $null }
  } elseif ($reviews.ByFile.ContainsKey("$tool|$check|$rel")) {
    if (!$f.Count) { $f.Candidates = $reviews.ByFile["$tool|$check|$rel"] }
    $f.Candidates = @($f.Candidates | Where-Object { !(Get-OccurrenceMismatch $_ $logName $message $callerPath) })
  }
  $f.Count++
}

# A missing log was shown above and is skipped.
function Read-Lines([string] $name) {
  $path = Join-Path $AnalysisDir $name
  if (-not (Test-Path $path)) { return @() }
  Write-Host "Reading $name"
  return [IO.File]::ReadAllLines($path, $Utf8)
}

# MSVC: file(line): warning C4xxx: text   and   file(line) : warning C6xxx: text
# Code analysis also has five-digit codes (C26xxx, C28xxx).
$reMsvc = '^(?<file>[A-Za-z]:\\[^(]+)\((?<line>\d+)(,\d+)?\)\s?:\s+warning (?<code>C\d{4,5}):\s*(?<msg>.*)$'
foreach ($run in @(@('01', '01-msvc-analyze.log'),
                   @('05', '05-msvc-zc-preprocessor.log'), @('09', '09-appverif-build.log'))) {
  foreach ($l in Read-Lines $run[1]) {
    if ($l -match $reMsvc) {
      Add-Finding 'MSVC' $run[0] $Matches.code $Matches.file $Matches.line $Matches.msg $run[1]
    }
  }
}

# Clang: file:line:col: warning: text [check]   or (clang-cl)   file(line,col): warning: text [-Wx]
$reClang = '^(?<file>[A-Za-z]:\\.+?)(?::(?<line>\d+):\d+|\((?<line>\d+),\d+\)):\s+(?:warning|error):\s+(?<msg>.*?)\s+\[(?<check>[^\]]+)\]\s*$'
foreach ($run in @(@('clang-tidy', '02', '02-clang-tidy.log'), @('clang-cl', '06', '06-clang-cl.log'),
                   @('clang-cl', '07', '07-ubsan-build.log'))) {
  foreach ($l in Read-Lines $run[2]) {
    if ($l -match $reClang) {
      $check = ($Matches.check -split ',')[0]
      Add-Finding $run[0] $run[1] $check $Matches.file $Matches.line $Matches.msg $run[2]
    }
  }
}

# GCC (runs 11, 12, 13, 15 in WSL): /mnt/c/...:line:col: warning: text [-Wx]   or   [-Wx=]
$reGcc = '^(?<file>/.+?):(?<line>\d+):\d+:\s+warning:\s+(?<msg>.*?)\s+\[(?<check>-W[^\]=]+)=?\]\s*$'
foreach ($src in @(@('11', '11-gcc-warnings.log'), @('11', '11-gcc-sanitizers-build.log'),
                   @('12', '12-assertions-build.log'), @('13', '13-tsan-build.log'), @('15', '15-valgrind-build.log'))) {
  $frames = @()
  $complete = $false
  foreach ($l in Read-Lines $src[1]) {
    if ($l -match '^\s+inlined from ') {
      if ($complete) { $frames = @() }
      if ($l -notmatch ' at (?<file>/.+?):(?<pos>\d+:\d+)(?<end>[,:])\s*$') {
        $frames += 'Incomplete trace'
        $complete = $false
        continue
      }
      $frames += "$(Get-RelPath $Matches.file):$($Matches.pos)"
      $complete = $Matches.end -eq ':'
      continue
    }
    if ($l -match $reGcc) {
      $chain = ''
      if ($Matches.check -eq '-Wnull-dereference') {
        if ($complete) { $chain = $frames -join ' > ' }
        elseif ($frames.Count) { $chain = 'Incomplete trace' }
        elseif ($Matches.file.EndsWith('.h')) { $chain = 'No inline trace' }
      }
      Add-Finding 'GCC' $src[0] $Matches.check $Matches.file $Matches.line $Matches.msg $src[1] $chain
    }
    $frames = @()
    $complete = $false
  }
}
foreach ($l in Read-Lines '12-assertions-tests.log') {
  # ctest -V prefixes glibc's assertion diagnostic with the test number and executable.
  if ($l -match '^\s*\d+: .+?: (?<file>/.+?):(?<line>\d+): .*?: (?<msg>Assertion .+ failed\.)$') {
    Add-Finding 'GCC' '12' 'assert' $Matches.file $Matches.line $Matches.msg
  }
}
foreach ($l in Read-Lines '11-gcc-analyzer.log') {
  if ($l -match $reGcc) { Add-Finding 'GCC-analyzer' '11' $Matches.check $Matches.file $Matches.line $Matches.msg }
}

# Clazy (run 14, in WSL): /mnt/c/...:line:col: warning: text [-Wclazy-...]
foreach ($l in Read-Lines '14-clazy.log') {
  if ($l -match $reGcc) {
    $toolName = if ($Matches.check -like '-Wclazy-*') { 'clazy' } else { 'clang-wsl' }
    Add-Finding $toolName '14' $Matches.check $Matches.file $Matches.line $Matches.msg '14-clazy.log'
  }
}

# cppcheck: the first <location> of an error is its primary location.
$xmlPath = Join-Path $AnalysisDir '03-cppcheck.xml'
if (Test-Path $xmlPath) {
  Write-Host 'Reading 03-cppcheck.xml'
  [xml]$xml = [IO.File]::ReadAllText($xmlPath, $Utf8)
  foreach ($e in $xml.results.errors.error) {
    $loc = @($e.location)[0]
    if ($loc) { Add-Finding 'cppcheck' '03' $e.id $loc.file $loc.line $e.msg '03-cppcheck.log' }
    else { Add-Finding 'cppcheck' '03' $e.id '(no file)' 0 $e.msg }
  }
}

# EDG: "file", line n: warning #177-D: text   (one line each, through --no_wrap_diagnostics)
$reEdg = '^"(?<file>[^"]+)", line (?<line>\d+): (?:catastrophic error|error|warning|remark) #(?<check>[\w-]+): (?<msg>.*)$'
foreach ($l in Read-Lines '04-edg.log') {
  if ($l -match $reEdg) {
    Add-Finding 'EDG' '04' "#$($Matches.check)" $Matches.file $Matches.line $Matches.msg '04-edg.log'
  }
}

# Sanitizers and fuzzing: UBSan reports its location directly (inside a library header, the first
# stack frame in the project's own code is taken instead); for ASan and libFuzzer (crash,
# out-of-memory, timeout) the first stack frame in the project's own code is taken (or the first
# frame at all, if there is none). Function names may contain spaces ("`anonymous namespace'::f").
# The paths are Windows paths, or Linux paths in run 11.
$reUbsan = '^(?<file>(?:[A-Za-z]:\\|/).+?):(?<line>\d+):\d+: runtime error: (?<msg>.*)$'
$reFrame = '^\s+#\d+ 0x[0-9a-f]+ in .+? (?<file>(?:[A-Za-z]:\\|/).+?):(?<line>\d+)'
$reLibFuzzer = 'ERROR: libFuzzer: (?<msg>(?<type>out-of-memory|timeout|deadly signal|fuzz target exited|[\w-]+).*)$'
# The first stack frame of the report starting at line $from, see above. $frameRe: the form of a
# frame line, with the groups file and line.
function Find-Frame([string[]] $lines, [int] $from, [string] $frameRe = $reFrame) {
  $file = '(no stack frame)'; $line = 0
  for ($j = $from + 1; $j -lt $lines.Count -and $j -le $from + 70; $j++) {
    if ($lines[$j] -match $frameRe) {
      if ($file -eq '(no stack frame)') { $file = $Matches.file; $line = $Matches.line }
      if ((Get-RelPath $Matches.file) -like 'src/*') { return @($Matches.file, $Matches.line) }
    } elseif (($lines[$j] -match '^\s*$' -and $file -ne '(no stack frame)') -or $lines[$j] -match '^# ') { break }
  }
  return @($file, $line)
}
foreach ($src in @(@('11', '11-gcc-tests.log'), @('07', '07-ubsan-tests.log'), @('07', '07-ubsan-tools.log'),
                   @('08', '08-fuzz.log'), @('13', '13-tsan-tests.log'))) {
  $run = $src[0]
  # ctest -V (run 11) puts "<test number>: " in front of every line of a test's output.
  $lines = @(Read-Lines $src[1] | ForEach-Object { $_ -replace '^\d+: ', '' })
  # 08-fuzz.log: the input of a report, from the "# Finding: <target> <file>" line before it.
  $fuzzInput = ''
  # The type of a report (shift-base, allocation-size-too-big ...) is in its SUMMARY line.
  function Get-SummaryType([int] $from, [string] $fallback) {
    for ($j = $from; $j -lt $lines.Count -and $j -le $from + 80; $j++) {
      if ($lines[$j] -match '^SUMMARY: \w+Sanitizer: (?<type>[\w-]+)') { return $Matches.type }
    }
    return $fallback
  }
  for ($i = 0; $i -lt $lines.Count; $i++) {
    $l = $lines[$i]
    if ($l -match '^# Finding: \S+ (?<path>.*)$') {
      $fuzzInput = " (input: $(Split-Path $Matches.path -Leaf))"
    } elseif ($l -match $reUbsan) {
      $file = $Matches.file; $line = $Matches.line; $msg = $Matches.msg
      # In a header of a library (Qt's qrect.h), the cause is the caller in the project's code.
      if ((Get-RelPath $file) -notlike 'src/*') {
        $frameFile, $frameLine = Find-Frame $lines $i
        if ((Get-RelPath $frameFile) -like 'src/*') {
          $msg += " (in $(Split-Path ($file -replace '/', '\') -Leaf):$line)"
          $file = $frameFile; $line = $frameLine
        }
      }
      Add-Finding 'UBSan' $run (Get-SummaryType $i 'runtime error') $file $line $msg $src[1]
    } elseif ($l -match 'ERROR: AddressSanitizer: (?<msg>.*)$') {
      $msg = ($Matches.msg -replace '0x[0-9a-f]+', '0x...') + $fuzzInput
      $check = Get-SummaryType $i 'AddressSanitizer'
      $file, $line = Find-Frame $lines $i
      Add-Finding 'ASan' $run $check $file $line $msg
    } elseif ($l -match '^(?:Direct|Indirect) leak of (?<msg>.*)$') {
      $msg = $Matches[0]
      $check = if ($l -match '^Direct') { 'direct-leak' } else { 'indirect-leak' }
      $file, $line = Find-Frame $lines $i
      Add-Finding 'LSan' $run $check $file $line $msg
    } elseif ($l -match $reLibFuzzer) {
      $msg = $Matches.msg + $fuzzInput
      $check = $Matches.type
      $file, $line = Find-Frame $lines $i
      Add-Finding 'libFuzzer' $run $check $file $line $msg
    } elseif ($l -match 'WARNING: ThreadSanitizer:\s*(?<msg>(?<type>[^(]+?)(?:\s+\(.*\))?)\s*$') {
      $msg = $Matches.msg.Trim()
      $check = ($Matches.type.Trim() -replace '\s+', '-')
      $file, $line = Find-Frame $lines $i '^\s+#\d+\s+.+?\s+(?<file>(?:[A-Za-z]:\\|/).+?):(?<line>\d+)'
      Add-Finding 'TSan' $run $check $file $line $msg
    }
  }
}

# Valgrind Memcheck (run 15, in WSL): XML reports under 15-valgrind\*.xml.
$vgDir = Join-Path $AnalysisDir '15-valgrind'
if (Test-Path -LiteralPath $vgDir) {
  foreach ($xmlFile in Get-ChildItem -LiteralPath $vgDir -Filter '*.xml' -File) {
    Write-Host "Reading 15-valgrind\$($xmlFile.Name)"
    try {
      [xml]$vgXml = [IO.File]::ReadAllText($xmlFile.FullName, $Utf8)
    } catch {
      Write-Host "  Could not parse $($xmlFile.Name): $_" -ForegroundColor Yellow
      continue
    }
    foreach ($err in @($vgXml.valgrindoutput.error)) {
      if (-not $err) { continue }
      $kind = "$($err.kind)"
      $msg = if ($err.xwhat -and $err.xwhat.text) { "$($err.xwhat.text)" } else { "$($err.what)" }
      $file = '(no stack frame)'; $line = 0
      $frames = @($err.stack | Select-Object -First 1 | ForEach-Object { $_.frame })
      foreach ($fr in $frames) {
        if (-not $fr -or -not $fr.file) { continue }
        $candidate = if ($fr.dir) { "$($fr.dir)/$($fr.file)" } else { "$($fr.file)" }
        $candLine = if ($fr.line) { [int]$fr.line } else { 0 }
        if ($file -eq '(no stack frame)') { $file = $candidate; $line = $candLine }
        if ((Get-RelPath $candidate) -like 'src/*') { $file = $candidate; $line = $candLine; break }
      }
      Add-Finding 'Valgrind' '15' $kind $file $line $msg
    }
  }
}

# Application Verifier (run 09), from the output of cdb. A verifier stop prints
#   VERIFIER STOP 0000000000000303: pid 0x1A2C: NULL handle passed as parameter. ...
# and then the script's "# VERIFIER BREAK" with the stack of "kn"; any other stop of the debugger
# (a crash) is "# DEBUGGER STOP", the event (".lastevent") and the stack. A frame line with a source
# location ends in "[D:\path\file.cpp @ 123]". The first frame in the project's own code is taken.
$reCdbFrame = '\[(?<file>[A-Za-z]:\\[^\]]+?) @ (?<line>\d+)\]\s*$'
foreach ($name in '09-appverif-tests.log', '09-appverif-tools.log', '09-appverif-lowres.log') {
  $lines = @(Read-Lines $name)
  $stop = $null  # stop code and text of the last "VERIFIER STOP" line
  for ($i = 0; $i -lt $lines.Count; $i++) {
    $l = $lines[$i]
    if ($l -match '^VERIFIER STOP (?<code>[0-9A-Fa-f]+): pid 0x[0-9A-Fa-f]+: (?<msg>.*)$') {
      $stop = @(('0x{0:X}' -f [Convert]::ToInt64($Matches.code, 16)), $Matches.msg)
    } elseif ($l -match '^# VERIFIER BREAK$') {
      # A breakpoint without a verifier stop before it is an int 3 in the code.
      $check, $msg = if ($stop) { "stop $($stop[0])", $stop[1] } else { 'breakpoint', 'breakpoint without a verifier stop' }
      $file, $line = Find-Frame $lines $i $reCdbFrame
      Add-Finding 'AppVerifier' '09' $check $file $line $msg
      $stop = $null
    } elseif ($l -match '^# DEBUGGER STOP$') {
      $event = '(no event)'
      for ($j = $i + 1; $j -lt $lines.Count -and $j -le $i + 5; $j++) {
        if ($lines[$j] -match '^Last event: [0-9a-f.]+: (?<event>.*)$') { $event = $Matches.event -replace '0x[0-9a-fA-F]+', '0x...'; break }
      }
      $file, $line = Find-Frame $lines $i $reCdbFrame
      Add-Finding 'AppVerifier' '09' 'crash' $file $line $event
    }
  }
}

. "$PSScriptRoot\test-findings.ps1"
foreach ($inputLog in $inputs) {
  if ($inputLog.File -notlike '*-tests.log') { continue }
  if ($inputLog.Run -in '11','12','13','16') { Read-CTestLog $inputLog.Run $inputLog.File }
  else { Read-TestLog $inputLog.Run $inputLog.File }
}

# Python MCP server (run 10): ruff lint warnings, format mismatches, mypy errors, failed pytest cases.
$pytestFailures = 0
$pytestStarted = $false
$pytestLine = 0
foreach ($l in Read-Lines '10-mcp.log') {
  $pytestLine++
  if ($l -match '^(?<file>(?:src|tests)[\\/][^:]+?\.py):(?<line>\d+):\d+:\s+(?<check>[A-Z]+\d+)\s+(?<msg>.+)$') {
    Add-Finding 'ruff' '10' $Matches.check "tools/mcp/$($Matches.file -replace '\\', '/')" ([int]$Matches.line) $Matches.msg
  } elseif ($l -match '^Would reformat:\s+(?<file>.+?\.py)\s*$') {
    Add-Finding 'ruff' '10' 'format' "tools/mcp/$($Matches.file -replace '\\', '/')" 0 'file would be reformatted'
  } elseif ($l -match '^(?:FAILED|ERROR)\s+(?<test>tests[\\/].+?)(?:\s+-\s+(?<msg>.*))?$') {
    $file = ($Matches.test -split '::')[0]
    $msg = if ($Matches.msg) { "$($Matches.test) - $($Matches.msg)" } else { $Matches.test }
    Add-Finding 'pytest' '10' 'test-failure' "$Root/tools/mcp/$($file -replace '\\', '/')" 0 $msg '10-mcp.log' -testId $Matches.test
    $pytestFailures++
  } elseif ($l -match '^# Step: .*pytest.*--tb=short') {
    $pytestStarted = $true
  } elseif ($l -match '^# pytest exit code: (-?\d+)') {
    $pytestStarted = $false
    $code = $Matches[1]
    if ($code -ne '0' -and (!$pytestFailures -or $code -ne '1')) {
      $check = if ($code -eq '1') { 'test-failure' } else { 'test-aborted' }
      Add-Finding 'pytest' '10' $check '10-mcp.log' $pytestLine "pytest exit code $code" '10-mcp.log' -testId 'pytest'
    }
  }
}
if ($pytestStarted) {
  Add-Finding 'pytest' '10' 'test-aborted' '10-mcp.log' $pytestLine 'pytest log ended without an exit code' '10-mcp.log' -testId 'pytest'
}

# Count possible destinations before suggesting a move. Never apply a decision by proximity.
$destinations = @{}
foreach ($f in $findings.Values) {
  foreach ($candidate in $f.Candidates) { $destinations[$candidate.Key]++ }
}
$all = foreach ($k in $order) {
  $f = $findings[$k]
  $previous = $kind = $why = $null
  if (!$f.Review) {
    $previous = $reviews.Exact[$k]
    if ($previous) {
      $kind = if ($previous.Kind) { $previous.Kind } else { 'Changed' }
      $why = (@($previous.Reason, $f.Mismatch) | Where-Object { $_ }) -join '. '
    } elseif ($f.Candidates.Count -eq 1 -and $destinations[$f.Candidates[0].Key] -eq 1 -and
              !$findings.ContainsKey($f.Candidates[0].Key)) {
      $previous = $f.Candidates[0]
      $kind = 'Moved'
      $why = "Possible match at $($previous.Site). $($previous.Reason)".Trim()
    } else {
      $kind = 'New'
    }
  }
  [pscustomobject]@{
    Tool = $f.Tool; Runs = ($f.Runs -join ','); Check = $f.Check; File = $f.File
    Line = $f.Line; Count = $f.Count; Message = $f.Message
    Callers = $f.Callers -join ' | '
    Bulk = ($BulkChecks -contains $f.Check)
    Status = if ($f.Review) { $f.Review.Status } else { 'Review' }
    ReviewId = $f.Review.Id; ReviewedOn = $f.Review.Date; Reason = $f.Review.Reason
    ReviewKind = $kind; ReviewReason = $why
    PreviousReviewId = $previous.Rule.Id; PreviousDecision = $previous.Rule.Status
    PreviousSite = $previous.Site; PreviousReason = $previous.Rule.Reason
  }
}
$all = @($all | Sort-Object File, Line, Tool, Check)

# --- findings.csv
$csvPath = Join-Path $AnalysisDir 'findings.csv'
$all | Select-Object Tool, Runs, Check, File, Line, Count, Bulk, Message, Status, ReviewId, ReviewedOn, Reason, Callers,
    ReviewKind, ReviewReason, PreviousReviewId, PreviousDecision, PreviousSite, PreviousReason |
  ConvertTo-Csv -Delimiter ';' -NoTypeInformation |
  ForEach-Object -Begin { $sb = New-Object Text.StringBuilder } -Process { [void]$sb.AppendLine($_) } -End {
    [IO.File]::WriteAllText($csvPath, $sb.ToString(), (New-Object Text.UTF8Encoding $true)) }

# --- findings.md
function Esc([string] $s) { return ($s -replace '\|', '\|' -replace '\r?\n', ' ') }
$md = New-Object Text.StringBuilder
$commit = ((cmd /c "git -C `"$Root`" rev-parse --short HEAD 2>nul") -join '').Trim()
[void]$md.AppendLine('# Findings of the analysis runs (merged)')
[void]$md.AppendLine()
[void]$md.AppendLine("Generated by ``scripts/analysis/run.ps1 -Merge`` on $(Get-Date -Format 'yyyy-MM-dd HH:mm') (repository at ``$commit``) from ``$AnalysisDir``.")
[void]$md.AppendLine('Findings are grouped by tool, check, file and line. Test failures are listed separately for each case. "Runs" lists the runs that reported it, "n" how often it')
[void]$md.AppendLine('appeared in total (headers count once per including file). All findings are in `findings.csv`.')
[void]$md.AppendLine()
$own = @($all | Where-Object { $_.File -like 'src/*' })
$ext = @($all | Where-Object { $_.File -notlike 'src/*' })
$testFailures = @($all | Where-Object { $_.Tool -in 'Test','pytest' -and $_.Check -like 'test-*' })
if ($testFailures.Count) {
  [void]$md.AppendLine('## Failed or incomplete tests')
  [void]$md.AppendLine()
  [void]$md.AppendLine('Aborted, timed out or unstarted tests leave gaps in coverage. Locations refer to the log when no source location is available.')
  [void]$md.AppendLine()
  [void]$md.AppendLine('| Run | Check | Location | Details |')
  [void]$md.AppendLine('|---|---|---|---|')
  foreach ($f in $testFailures) {
    [void]$md.AppendLine("| $($f.Runs) | $($f.Check) | $(Esc $f.File):$($f.Line) | $(Esc $f.Message) |")
  }
  [void]$md.AppendLine()
}
[void]$md.AppendLine("Findings in ``src/``: **$($own.Count)**, of which $(@($own | Where-Object Bulk).Count) in bulk checks. Outside ``src/``: $($ext.Count).")
[void]$md.AppendLine()
$open = @($own | Where-Object Status -eq 'Review')
$known = @($own | Where-Object Status -ne 'Review')
[void]$md.AppendLine("| Requiring review | Known false positives | Accepted |")
[void]$md.AppendLine('|---:|---:|---:|')
[void]$md.AppendLine("| $($open.Count) | $(@($known | Where-Object Status -eq 'False positive').Count) | $(@($known | Where-Object Status -eq 'Accepted').Count) |")
[void]$md.AppendLine()
if ($open.Count) {
  [void]$md.AppendLine('| New | Changed | Moved (possible) | Incomplete |')
  [void]$md.AppendLine('|---:|---:|---:|---:|')
  $counts = foreach ($kind in 'New','Changed','Moved','Incomplete') { @($open | Where-Object ReviewKind -eq $kind).Count }
  [void]$md.AppendLine("| $($counts -join ' | ') |")
  [void]$md.AppendLine()
}
if ($known.Count) {
  [void]$md.AppendLine('## Reviewed findings in src/')
  [void]$md.AppendLine()
  [void]$md.AppendLine('| Decision | Review ID | Date | Findings | Reason |')
  [void]$md.AppendLine('|---|---|---|---:|---|')
  foreach ($group in ($known | Group-Object ReviewId | Sort-Object Name)) {
    $first = $group.Group[0]
    [void]$md.AppendLine("| $($first.Status) | $($first.ReviewId) | $($first.ReviewedOn) | $($group.Count) | $(Esc $first.Reason) |")
  }
  [void]$md.AppendLine()
}
# Test logs already have individual findings above. Keep the older warnings for other logs,
# including Application Verifier's deliberate low-resource failures.
$notRunLines = @(foreach ($in in ($inputs | Where-Object { $_.File -notlike '*-tests.log' })) {
    $path = Join-Path $AnalysisDir $in.File
    if (Test-Path -LiteralPath $path) {
      Select-String -LiteralPath $path -Pattern '^# NOT RUN: (\S+)' | ForEach-Object { "Run $($in.Run): ``$($_.Matches[0].Groups[1].Value)``" }
    }
  })
if ($notRunLines.Count) {
  [void]$md.AppendLine("**Missing test summary**: $($notRunLines -join ', ').")
  [void]$md.AppendLine()
}
# A stopped run leaves no "# End:" line, and the programs it never started are named nowhere else.
$notFinishedLines = @(foreach ($in in ($inputs | Where-Object { $_.File -like '*.log' })) {
    $path = Join-Path $AnalysisDir $in.File
    if ((Test-Path -LiteralPath $path) -and -not (Select-String -LiteralPath $path -Pattern '^# End:' -Quiet)) {
      "Run $($in.Run): ``$($in.File)``"
    }
  })
if ($notFinishedLines.Count) {
  [void]$md.AppendLine("**Not finished** (no ``# End:`` line, so the run was stopped and its findings are incomplete): $($notFinishedLines -join ', ').")
  [void]$md.AppendLine()
}
$abnormalLines = @(foreach ($in in ($inputs | Where-Object { $_.Run -eq '09' -and $_.File -notlike '*-tests.log' })) {
    $path = Join-Path $AnalysisDir $in.File
    if (Test-Path -LiteralPath $path) { Get-AbnormalEnds $path | ForEach-Object { "Run $($in.Run): ``$_``" } }
  })
if ($abnormalLines.Count) {
  [void]$md.AppendLine("**Timed out or failed** (check the log for details): $($abnormalLines -join ', ').")
  [void]$md.AppendLine()
}
$covLogPath = Join-Path $AnalysisDir '16-coverage.log'
if (Test-Path -LiteralPath $covLogPath) {
  $covTotal = Select-String -LiteralPath $covLogPath -Pattern '^TOTAL\s+' | Select-Object -Last 1
  if ($covTotal) {
    $parts = $covTotal.Line.Trim() -split '\s+'
    if ($parts.Count -ge 10) {
      # llvm-cov report columns: TOTAL Regions Missed Cover Functions Missed Executed Lines Missed Cover [Branches Missed Cover]
      $summary = "Lines **$($parts[9])** ($($parts[7]) total, $($parts[8]) missed), Functions **$($parts[6])**, Regions **$($parts[3])**."
      if ($parts.Count -ge 13) { $summary = $summary.TrimEnd('.') + ", Branches **$($parts[12])**." }
      [void]$md.AppendLine("**Code coverage (Run 16, ``16-coverage.log``):** $summary HTML: ``16-coverage-html/index.html``.")
      [void]$md.AppendLine()
    }
  }
}
$traced = @($all | Where-Object Callers)
if ($traced.Count) {
  [void]$md.AppendLine('## GCC null warnings with inlined callers')
  [void]$md.AppendLine()
  [void]$md.AppendLine('Paths follow GCC order, from the immediate caller outwards. Each location includes line and column.')
  [void]$md.AppendLine()
  foreach ($f in $traced) {
    [void]$md.AppendLine("### $($f.File):$($f.Line) ($($f.Status))")
    [void]$md.AppendLine()
    foreach ($chain in ($f.Callers -split ' \| ')) {
      [void]$md.AppendLine("- ``$chain``")
    }
    [void]$md.AppendLine()
  }
}
[void]$md.AppendLine('## Requiring review by tool and check')
[void]$md.AppendLine()
[void]$md.AppendLine('| Tool | Check | Findings | Bulk |')
[void]$md.AppendLine('|---|---|---:|---|')
foreach ($g in ($open | Group-Object Tool, Check | Sort-Object @{e = { $_.Group[0].Tool } }, @{e = 'Count'; Descending = $true })) {
  $b = if ($g.Group[0].Bulk) { 'yes' } else { '' }
  [void]$md.AppendLine("| $($g.Group[0].Tool) | $(Esc $g.Group[0].Check) | $($g.Count) | $b |")
}
[void]$md.AppendLine()
[void]$md.AppendLine('## Requiring review by file (without bulk checks)')
[void]$md.AppendLine()
[void]$md.AppendLine('Several tools at the same line: the rows follow each other.')
foreach ($g in ($open | Where-Object { -not $_.Bulk } | Group-Object File | Sort-Object Name)) {
  [void]$md.AppendLine()
  [void]$md.AppendLine("### $($g.Name)")
  [void]$md.AppendLine()
  [void]$md.AppendLine('| Line | Tool | Runs | Check | n | Message | Review | Previous decision |')
  [void]$md.AppendLine('|---:|---|---|---|---:|---|---|---|')
  foreach ($f in $g.Group) {
    $detail = $f.ReviewKind
    $prior = ''
    if ($f.PreviousReviewId) {
      $detail += " - $($f.ReviewReason)"
      $prior = "$($f.PreviousDecision) ($($f.PreviousReviewId)) - $($f.PreviousReason)"
    }
    [void]$md.AppendLine("| $($f.Line) | $($f.Tool) | $($f.Runs) | $(Esc $f.Check) | $($f.Count) | $(Esc $f.Message) | $(Esc $detail) | $(Esc $prior) |")
  }
}
if ($ext.Count) {
  [void]$md.AppendLine()
  [void]$md.AppendLine('## Outside src/')
  [void]$md.AppendLine()
  [void]$md.AppendLine('| File | Line | Tool | Runs | Check | n | Message |')
  [void]$md.AppendLine('|---|---:|---|---|---|---:|---|')
  foreach ($f in $ext) {
    [void]$md.AppendLine("| $(Esc $f.File) | $($f.Line) | $($f.Tool) | $($f.Runs) | $(Esc $f.Check) | $($f.Count) | $(Esc $f.Message) |")
  }
}
$mdPath = Join-Path $AnalysisDir 'findings.md'
[IO.File]::WriteAllText($mdPath, $md.ToString(), $Utf8)

Write-Host ''
Write-Host 'The merge is finished.' -ForegroundColor Green
if ($testFailures.Count) { Write-Host "Failed or incomplete test findings: $($testFailures.Count)" -ForegroundColor Yellow }
Write-Host "Findings: $($all.Count) ($($own.Count) in src/, $(@($own | Where-Object { -not $_.Bulk }).Count) without bulk checks)"
Write-Host "Requiring review in src/: $($open.Count), reviewed: $($known.Count)"
Write-Host "Written: $csvPath"
Write-Host "Written: $mdPath"
