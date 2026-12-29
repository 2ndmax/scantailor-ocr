# Ninja groups output by job. Accept a nonzero exit only when every selected
# source finished and each failed job has exactly the expected Qt diagnostic.
function Get-EdgResult([string]$Log, [int]$ExitCode, [string[]]$Sources) {
    $jobs = @{}
    for ($i = 0; $i -lt $Sources.Count; ++$i) {
        # A source can be built into more than one target.
        $path = $Sources[$i].Replace('/', '\')
        $jobs[$path] = 1 + $jobs[$path]
    }
    $complete = $ExitCode -eq 2
    $failedJobs = @{}
    $seen = 0
    $known = 0
    $other = 0
    $source = ''
    $pending = ''
    foreach ($line in [IO.File]::ReadLines($Log)) {
        if ($line -match '^\[(\d+)/(\d+)\] EDG (.+)$') {
            $seen++
            $source = $Matches[3].Trim().Replace('/', '\')
            if ($pending -or [int]$Matches[1] -ne $seen -or [int]$Matches[2] -ne $Sources.Count -or
                !$jobs.ContainsKey($source)) { $complete = $false }
            if (--$jobs[$source] -eq 0) { $jobs.Remove($source) }
        } elseif ($line -match '^FAILED:') {
            if ($pending -or $line -notmatch '^FAILED: \[code=2\] e(\d+)\s*$') {
                $complete = $false
            } else {
                $index = [int]$Matches[1] - 1
                if ($index -lt 0 -or $index -ge $Sources.Count -or $failedJobs[$index] -or
                    $Sources[$index].Replace('/', '\') -ne $source) { $complete = $false }
                $failedJobs[$index] = $true
            }
            $pending = 'diagnostic'
        } elseif ($line -match '^".*[\\/]QtCore[\\/]qrunnable\.h", line \d+: error #2422: defaulted default constructor cannot be constexpr because the corresponding implicitly declared default constructor would not be constexpr\s*$') {
            if ($pending -ne 'diagnostic') { $complete = $false }
            $pending = 'summary'
            $known++
        } elseif ($line -match '^1 error detected in the compilation of "(.+)"\.\s*$') {
            if ($pending -ne 'summary' -or $Matches[1].Replace('/', '\') -ne $source) { $complete = $false }
            $pending = ''
        } elseif ($line -match ': (?:fatal |catastrophic )?error\b|^error\b') {
            $other++
        } elseif ($line -match '^ninja:' -and $line -notmatch '^ninja: (Entering directory|build stopped: cannot make progress due to previous errors\.)') {
            $complete = $false
        }
    }
    [pscustomobject]@{
        Known = $known
        Unexpected = $other
        KnownOnly = $complete -and !$pending -and !$jobs.Count -and $known -gt 0 -and !$other
    }
}
