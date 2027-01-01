# Validate the entire selection before returning any steps. Setup also accepts step IDs.
function Expand-MenuSelection([string]$Selection, [int]$Count, [switch]$AllowIds) {
    $items = @()
    foreach ($token in ($Selection -split '[,\s]+')) {
        if (-not $token) { continue }
        if ($AllowIds -and $token -match '^[a-z]') {
            $items += $token
            continue
        }
        $first = $last = 0
        if ($token -notmatch '^([0-9]+)(?:-([0-9]+))?$' -or
            -not [int]::TryParse($Matches[1], [ref]$first) -or
            ($Matches[2] -and -not [int]::TryParse($Matches[2], [ref]$last)) -or
            $first -lt 1 -or $first -gt $Count -or
            ($Matches[2] -and ($last -lt $first -or $last -gt $Count))) {
            Write-Host "Invalid selection '$token'. Choose numbers from 1 to $Count or ascending ranges." -ForegroundColor Yellow
            return
        }
        if ($last) { $items += $first..$last } else { $items += $first }
    }
    return $items
}
