# A review applies to one exact diagnostic at a verified source revision.
function Get-ReviewMessage([string]$Tool, [string]$Message) {
    if ($Tool -ceq 'UBSan') {
        return $Message -creplace '^member call on address 0x[0-9a-fA-F]+ with ', 'member call on address <address> with '
    }
    return $Message
}

function Test-ReviewRevision($Repo, $Revision) {
    git -C $Repo rev-parse --quiet --verify "$Revision^{commit}" *> $null
    return $LASTEXITCODE -eq 0
}

function Get-ReviewIndex([string]$Catalog, [string]$LogDir, [string]$Repo) {
    $index = @{}
    if (!(Test-Path -LiteralPath $Catalog)) { return $index }
    if (!(Get-Command git -ErrorAction SilentlyContinue)) { return $index }
    $text = [IO.File]::ReadAllText($Catalog)
    $ids = @{}
    $evidence = @{}
    :rules foreach ($block in [regex]::Matches($text, '(?ms)^~~~json\r?\n(.*?)^~~~\r?$')) {
        $rule = $block.Groups[1].Value | ConvertFrom-Json -ErrorAction Stop
        if ($rule.Id -cnotmatch '^[a-z0-9-]+$' -or $ids.ContainsKey($rule.Id) -or
            $rule.Status -cnotin 'False positive', 'Accepted' -or !$rule.Reason -or
            $rule.Date -notmatch '^\d{4}-\d\d-\d\d$' -or $rule.Revision -notmatch '^[a-f0-9]{40}$' -or
            !$rule.Tool -or !$rule.Check -or !$rule.Requires -or !$rule.Sites -or
            !$rule.Log -or $rule.Log -notmatch '^\d\d-[\w-]+\.log$') { throw "Invalid or duplicate review in $Catalog ($($rule.Id))" }
        $ids[$rule.Id] = $true
        # A labeled continue can leak earlier pipeline output from a foreach
        # assignment into the function result. Return only the review index.
        $revisions = [System.Collections.Generic.List[string]]::new()
        foreach ($name in $rule.Log) {
            if (!$evidence.ContainsKey($name)) {
                $log = Join-Path $LogDir $name
                if (!(Test-Path -LiteralPath $log)) { continue rules }
                $lines = [IO.File]::ReadAllLines($log)
                if (!($lines -match '^# End:') -or !($lines -match '^# Working tree:\s*$')) { continue rules }
                $commit = @($lines -match '^# Commit: [a-f0-9]{40}$')
                if ($commit.Count -ne 1) { continue rules }
                $evidence[$name] = @{ Revision = $commit[0].Substring(10); Lines = $lines }
            }
            foreach ($required in $rule.Requires) {
                if ($evidence[$name].Lines -cnotcontains $required) { continue rules }
            }
            $revisions.Add($evidence[$name].Revision)
        }
        # Compare both the analyzed revision and today's files. Missing history
        # (e.g. a shallow checkout) must never turn a new finding into a known one.
        $sites = @($rule.Sites.PSObject.Properties)
        $paths = @($sites | ForEach-Object { $_.Name -replace ':\d+$','' } | Sort-Object -Unique)
        $watch = @($rule.Watch | Where-Object { $_ })
        if ($rule.Callers) {
            if ($rule.Tool -ne 'GCC' -or $rule.Check -ne '-Wnull-dereference' -or $sites.Count -ne 1) {
                throw "Caller paths require a single GCC null warning site in $($rule.Id)"
            }
            foreach ($chain in $rule.Callers) {
                foreach ($frame in ($chain -split ' > ')) {
                    if ($frame -cnotmatch '^(src/[^:]+):\d+:\d+$') { throw "Invalid caller in $($rule.Id)" }
                    $watch += $Matches[1]
                }
            }
        }
        $paths += @($watch | Sort-Object -Unique)
        if (!$paths.Count -or ($paths -notlike 'src/*').Count) { throw "Invalid source paths for $($rule.Id)" }
        if (!(Test-ReviewRevision $Repo $rule.Revision)) { continue }
        $changed = @(git -C $Repo diff --name-only $rule.Revision -- @paths 2>$null)
        if ($LASTEXITCODE) { continue }
        foreach ($revision in ($revisions | Sort-Object -Unique)) {
            if ($revision -eq $rule.Revision) { continue }
            if (!(Test-ReviewRevision $Repo $revision)) { continue rules }
            $changed += @(git -C $Repo diff --name-only $rule.Revision $revision -- @paths 2>$null)
            if ($LASTEXITCODE) { continue rules }
        }
        if (@($changed | Where-Object { $_ -in $watch }).Count) { continue }
        foreach ($site in $sites) {
            if ($site.Name -notmatch '^(src/.+):\d+$' -or !$site.Value) { throw "Invalid site in $($rule.Id)" }
            if ($changed -contains $Matches[1]) { continue }
            $key = "$($rule.Tool)|$($rule.Check)|$($site.Name)"
            if ($index.ContainsKey($key)) { throw "Overlapping reviews for $key" }
            $messages = @($site.Value | ForEach-Object { "$($rule.Prefix)$_" })
            $index[$key] = @{ Rule = $rule; Messages = $messages }
        }
    }
    return $index
}
