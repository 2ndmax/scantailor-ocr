# Boost and Qt can report a failed case, an abort, a summary and a process exit for
# the same incident. Keep these together until the program's final status is known.
function New-TestProgram($name, $line) {
  @{
    Name = $name; Line = $line; Cases = New-Object System.Collections.Generic.List[object]
    Outcome = ''; Detail = ''; ExitCode = ''; Summary = ''; Finished = $false
    Total = 0; Started = 0; Current = ''
  }
}

function Read-TestCaseLine($program, [string]$text, $number) {
  if ($text -match '^Running (\d+) test cases?\.\.\.') {
    $program.Total = [int]$Matches[1]
  } elseif ($text -match 'Entering test case "([^"]+)"') {
    $program.Started++
    $program.Current = $Matches[1]
  } elseif ($text -match 'Leaving test case "') {
    $program.Current = ''
  } elseif ($text -match '^(?<file>.+?)(?:\((?<line>\d+)\)|:(?<line>\d+)):\s*(?:fatal )?error: in "(?<case>[^"]+)":\s*(?<msg>.*)$') {
    $program.Cases.Add(@{ Name = $Matches.case; Message = $Matches.msg; File = $Matches.file
                          Line = [int]$Matches.line; LogLine = $number })
  } elseif ($text -match '^(?:FAIL!|QFATAL)\s*:\s*(?<case>\S+)\s*(?<msg>.*)$') {
    $program.Cases.Add(@{ Name = $Matches.case; Message = $Matches.msg; LogLine = $number })
  } elseif ($text -match '^Test is aborted\b' -and !$program.Outcome) {
    $program.Outcome = 'test-aborted'
  } elseif ($text -match '^\*\*\* [1-9]\d* failures? (?:is|are) detected|^Totals:.*\b[1-9]\d* failed\b') {
    $program.Summary = $text
  } elseif ($program.Cases.Count -and $text -match '^(?<file>.+?)(?:\((?<line>\d+)\)|:(?<line>\d+)): last checkpoint') {
    $case = $program.Cases[-1]
    if (!$case.Line) {
      $case.File = $Matches.file
      $case.Line = [int]$Matches.line
      $case.Message += ' (last checkpoint)'
    }
  } elseif ($program.Cases.Count -and $text -match '^\s*Loc: \[(?<file>.+)\((?<line>\d+)\)\]') {
    $program.Cases[-1].File = $Matches.file
    $program.Cases[-1].Line = [int]$Matches.line
  }
}

function Write-TestFindings($program, $run, $log) {
  $outcome = $program.Outcome
  if (!$program.Finished -and !$outcome) {
    $outcome = 'test-aborted'
    $program.Detail = 'log ended without a test result'
  }
  $details = @()
  if ($program.Detail) { $details += $program.Detail }
  if ($program.ExitCode) { $details += "exit code $($program.ExitCode)" }
  if ($program.Started -and $program.Total -and $outcome -in 'test-aborted','test-timeout') {
    $details += "$($program.Started) of $($program.Total) cases started"
  }
  $suffix = if ($details) { " ($($details -join ', '))" } else { '' }
  if (!$program.Cases.Count) {
    if (!$outcome -and !$program.Summary) { return }
    $program.Cases.Add(@{ LogLine = $program.Line; Name = $program.Current; Message = $program.Summary })
  }
  foreach ($case in $program.Cases) {
    $check = 'test-failure'
    # An abort or timeout applies to the last case, not earlier assertion failures.
    if ($outcome -and $case -eq $program.Cases[-1]) { $check = $outcome }
    $where = "${log}:$($case.LogLine)"
    $message = (@($program.Name, $case.Name, $case.Message) | Where-Object { $_ }) -join ' - '
    $file = if ($case.Line) { $case.File } else { $log }
    $line = if ($case.Line) { $case.Line } else { $case.LogLine }
    Add-Finding 'Test' $run $check $file $line "$message$suffix [$where]" $log -testId $where
  }
}

function Read-TestLog($run, $log) {
  $path = Join-Path $AnalysisDir $log
  if (!(Test-Path -LiteralPath $path)) { return }
  $program = $null
  $number = 0
  $ended = $false
  foreach ($text in [IO.File]::ReadLines($path, $Utf8)) {
    $number++
    if ($text -match '^# ===== (\S+)') {
      $name = $Matches[1]
      if ($program) { Write-TestFindings $program $run $log }
      $program = New-TestProgram $name $number
    } elseif ($text -match '^# End:') {
      $ended = $true
    } elseif ($text -match '^# NOT RUN: (\S+)') {
      if (!$program -or $program.Name -ne $Matches[1]) {
        $name = $Matches[1]
        if ($program) { Write-TestFindings $program $run $log }
        $program = New-TestProgram $name $number
        $program.Finished = $true
        $program.Outcome = 'test-not-run'
      } elseif ($program.Outcome -ne 'test-timeout') {
        $program.Outcome = 'test-aborted'
      }
      if (!$program.Detail) { $program.Detail = $text.Substring(2) }
    } elseif ($program) {
      if ($text -match '^# TIMEOUT') {
        $program.Outcome = 'test-timeout'
        $program.Detail = $text.Substring(2)
      } elseif ($text -match '^# Exit code:\s*(.*)$') {
        $code = $Matches[1].Trim()
        $program.Finished = $true
        # Memcheck uses 42 for memory reports even when the tests pass.
        if ($code -notmatch '^0+$' -and !($run -eq '15' -and $code -eq '42')) {
          $program.ExitCode = $code
          if (!$program.Outcome) {
            $program.Outcome = if ($code -match '^(-|c[0-9a-f]{7}$|\(none)') { 'test-aborted' } else { 'test-failure' }
          }
        }
      } else {
        Read-TestCaseLine $program $text $number
      }
    }
  }
  if ($program) { Write-TestFindings $program $run $log }
  if (!$ended -and (!$program -or $program.Finished)) {
    Write-TestFindings (New-TestProgram 'Test run' $number) $run $log
  }
}

# ctest -V interleaves program output, prefixing each line with the test number.
function Read-CTestLog($run, $log) {
  $path = Join-Path $AnalysisDir $log
  if (!(Test-Path -LiteralPath $path)) { return }
  $active = @{}
  $number = $reported = $failed = 0
  $summary = $ended = $false
  $suite = New-TestProgram 'CTest' 1
  foreach ($text in [IO.File]::ReadLines($path, $Utf8)) {
    $number++
    if ($text -match '^\s*Start\s+(\d+):\s+(.+)$') {
      $active[$Matches[1]] = New-TestProgram $Matches[2] $number
    } elseif ($text -match '^\s*(\d+):\s?(.*)$') {
      $id = $Matches[1]
      $body = $Matches[2]
      if (!$active[$id]) { $active[$id] = New-TestProgram "CTest #$id" $number }
      Read-TestCaseLine $active[$id] $body $number
    } elseif ($text -match '^\s*\d+/\d+\s+Test\s+#(\d+):\s+(.+?)\s+\.+\s*(.*)$') {
      $id = $Matches[1]
      $name = $Matches[2]
      $result = $Matches[3]
      $program = $active[$id]
      $active.Remove($id)
      if ($result -match '^(?:Passed|\*+Skipped|\*+Not Run \(Disabled\))') { continue }
      if (!$program) { $program = New-TestProgram $name $number }
      $program.Name = $name
      $program.Line = $number
      $program.Finished = $true
      $program.Detail = $result.TrimStart('*')
      if ($result -match 'Timeout') { $program.Outcome = 'test-timeout' }
      elseif ($result -match 'Not Run') { $program.Outcome = 'test-not-run' }
      elseif ($result -match 'Exception|aborted|SegFault') { $program.Outcome = 'test-aborted' }
      elseif (!$program.Outcome) { $program.Outcome = 'test-failure' }
      Write-TestFindings $program $run $log
      $reported++
    } elseif ($text -match '^\s*\d+% tests passed, (\d+) tests failed out of (\d+)') {
      $failed = [int]$Matches[1]
      $summary = [int]$Matches[2] -gt 0
      $suite.Summary = $text
      $suite.Line = $number
    } elseif ($text -match '^# CTest was not started') {
      $suite.Outcome = 'test-not-run'
      $suite.Detail = $text.Substring(2)
      $suite.Line = $number
    } elseif ($text -match '^# Tests exit code: (-?\d+)') {
      $suite.ExitCode = $Matches[1]
    } elseif ($text -match '^# End:') { $ended = $true }
  }
  foreach ($program in $active.Values) { Write-TestFindings $program $run $log }
  if ($suite.Outcome) {
    Write-TestFindings $suite $run $log
    return
  }
  if (!$summary -or !$ended) {
    if ($active.Count) { return }
    $suite.Outcome = 'test-aborted'
    $suite.Detail = 'incomplete CTest run'
  } elseif ($failed -gt $reported -or (!$reported -and $suite.ExitCode -and $suite.ExitCode -ne '0')) {
    $suite.Outcome = 'test-failure'
  } else { return }
  Write-TestFindings $suite $run $log
}
