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

function Test-ReviewWorkingTree([string[]]$Lines) {
    $headers = @($Lines -match '^# Working tree:')
    if ($headers.Count -ne 1) { return $false }
    if ($headers[0] -match '^# Working tree:\s*$') { return $true }
    if ($headers[0] -notmatch '^# Working tree: (.+)$') { return $false }

    # New-Log joins git status --porcelain records with "; ". Check both sides
    # of renames and copies. Ambiguous or escaped paths require manual review.
    foreach ($entry in ($Matches[1] -split '; ')) {
        if ($entry -cnotmatch '^(\?\?| [MTD]|[MTADRC][ MTD]) (.+)$') { return $false }
        $status = $Matches[1]
        $paths = @($Matches[2] -split ' -> ')
        $expected = if ($status -match '[RC]') { 2 } else { 1 }
        if ($paths.Count -ne $expected) { return $false }
        foreach ($path in $paths) {
            if ($path -match '^"([^"]+)"$') { $path = $Matches[1] }
            if (!$path -or $path -match '[";\\]|^/|(^|/)\.\.?(/|$)') { return $false }
            if ($path -match '^(src|cmake)(/|$)|^(\.clang-tidy|CMakeLists\.txt)$') { return $false }
        }
    }
    return $true
}

# Retain the catalog entry even when its evidence no longer supports automatic acceptance.
function Get-ReviewEvidence($Rule, $LogDir, $Repo, $Paths, $Cache) {
    $missing = @($Rule.Log | Where-Object { !$Cache.ContainsKey($_) -and !(Test-Path -LiteralPath (Join-Path $LogDir $_) -PathType Leaf) })
    if ($missing.Count) { return @{ Incomplete = "Missing logs: $($missing -join ', ')" } }
    $revisions = @()
    foreach ($name in $Rule.Log) {
        if (!$Cache.ContainsKey($name)) {
            $log = Join-Path $LogDir $name
            $lines = [IO.File]::ReadAllLines($log)
            if (!($lines -match '^# End:')) { return @{ Incomplete = "Unfinished log: $name" } }
            if (!(Test-ReviewWorkingTree $lines)) { return @{ Incomplete = "Source or build changes, or unverifiable working tree in $name" } }
            $commit = @($lines -match '^# Commit: [a-f0-9]{40}$')
            if ($commit.Count -ne 1) { return @{ Incomplete = "Missing or ambiguous commit in $name" } }
            $Cache[$name] = @{ Revision = $commit[0].Substring(10); Lines = $lines }
        }
        foreach ($required in $Rule.Requires) {
            if ($Cache[$name].Lines -cnotcontains $required) {
                return @{ Changed = "Configuration mismatch in $name. Expected $required" }
            }
        }
        $revisions += $Cache[$name].Revision
    }
    if (!(Get-Command git -ErrorAction SilentlyContinue) -or !(Test-ReviewRevision $Repo $Rule.Revision)) {
        return @{ Incomplete = "Git history unavailable for $($Rule.Revision)" }
    }
    $working = @(git -C $Repo diff --name-only $Rule.Revision -- @Paths 2>$null)
    if ($LASTEXITCODE) { return @{ Incomplete = 'Git working tree comparison failed' } }
    $logged = @()
    foreach ($revision in ($revisions | Sort-Object -Unique)) {
        if ($revision -eq $Rule.Revision) { continue }
        if (!(Test-ReviewRevision $Repo $revision)) { return @{ Incomplete = "Git history unavailable for $revision" } }
        $logged += @(git -C $Repo diff --name-only $Rule.Revision $revision -- @Paths 2>$null)
        if ($LASTEXITCODE) { return @{ Incomplete = "Git comparison failed for $revision" } }
    }
    return @{ Working = $working; Logged = $logged }
}

function Get-ReviewIndex([string]$Catalog, [string]$LogDir, [string]$Repo) {
    $index = @{ Exact = @{}; ByFile = @{} }
    if (!(Test-Path -LiteralPath $Catalog)) { return $index }
    $text = [IO.File]::ReadAllText($Catalog)
    $ids = @{}
    $evidence = @{}
    foreach ($block in [regex]::Matches($text, '(?ms)^~~~json\r?\n(.*?)^~~~\r?$')) {
        $rule = $block.Groups[1].Value | ConvertFrom-Json -ErrorAction Stop
        if ($rule.Id -cnotmatch '^[a-z0-9-]+$' -or $ids.ContainsKey($rule.Id) -or
            $rule.Status -cnotin 'False positive', 'Accepted' -or !$rule.Reason -or
            $rule.Date -notmatch '^\d{4}-\d\d-\d\d$' -or $rule.Revision -notmatch '^[a-f0-9]{40}$' -or
            !$rule.Tool -or !$rule.Check -or !$rule.Requires -or !$rule.Sites -or
            !$rule.Log -or $rule.Log -notmatch '^\d\d-[\w-]+\.log$') { throw "Invalid or duplicate review in $Catalog ($($rule.Id))" }
        $ids[$rule.Id] = $true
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
        $proof = Get-ReviewEvidence $rule $LogDir $Repo $paths $evidence
        foreach ($site in $sites) {
            if ($site.Name -notmatch '^(src/.+):\d+$' -or !$site.Value) { throw "Invalid site in $($rule.Id)" }
            $file = $Matches[1]
            $fileKey = "$($rule.Tool)|$($rule.Check)|$file"
            $key = "$fileKey|$($site.Name.Split(':')[-1])"
            if ($index.Exact.ContainsKey($key)) { throw "Overlapping reviews for $key" }
            $messages = @($site.Value | ForEach-Object { "$($rule.Prefix)$_" })
            $entry = @{ Rule = $rule; Messages = $messages; Site = $site.Name; Key = $key }
            if ($proof.Incomplete) {
                $entry.Kind = 'Incomplete'
                $entry.Reason = $proof.Incomplete
            } else {
                $changes = @($proof.Changed | Where-Object { $_ })
                foreach ($path in @($file) + $watch) {
                    if ($path -in $proof.Working) { $changes += "Working tree differs: $path" }
                    if ($path -in $proof.Logged) { $changes += "Analyzed revision differs: $path" }
                }
                if ($changes.Count) {
                    $entry.Kind = 'Changed'
                    $entry.Reason = $changes -join '. '
                }
            }
            $index.Exact[$key] = $entry
            if (!$index.ByFile.ContainsKey($fileKey)) { $index.ByFile[$fileKey] = @() }
            $index.ByFile[$fileKey] += $entry
        }
    }
    return $index
}

function Get-OccurrenceMismatch($Entry, $LogName, $Message, $CallerPath) {
    if ($Entry.Rule.Log -cnotcontains $LogName) { return "Unexpected log: $LogName" }
    if ($Entry.Messages -cnotcontains $Message) { return 'Diagnostic text changed' }
    if (($Entry.Rule.Callers -or $CallerPath) -and $CallerPath -cnotin $Entry.Rule.Callers) {
        return 'New or incomplete GCC caller path'
    }
}
