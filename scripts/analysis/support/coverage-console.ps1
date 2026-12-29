# llvm-cov prints three columns per metric. Older versions can omit branches.
function Write-CoverageProgress([string]$TotalLine, [hashtable]$RunResult) {
    if ($TotalLine.Trim() -notmatch '^TOTAL(?:\s+\d+\s+\d+\s+(?:\d+(?:\.\d+)?%|-)){3,4}$') {
        Write-Host 'Coverage summary unavailable. See 16-coverage.log.' -ForegroundColor Yellow
        return
    }

    $parts = $TotalLine.Trim() -split '\s+'
    Write-Host "Line coverage: $($parts[9])" -ForegroundColor Green

    $categories = 'Regions', 'Functions', 'Lines', 'Branches'
    $culture = [Globalization.CultureInfo]::InvariantCulture
    $RunResult.CoverageTable = @(
        'Code coverage'
        '{0,-12} {1,12} {2,12} {3,10}' -f 'Category', 'Total', 'Missed', 'Coverage'
        for ($i = 1; $i -lt $parts.Count; $i += 3) {
            $name = $categories[($i - 1) / 3]
            $total = ([long]$parts[$i]).ToString('N0', $culture)
            $missed = ([long]$parts[$i + 1]).ToString('N0', $culture)
            '{0,-12} {1,12} {2,12} {3,10}' -f $name, $total, $missed, $parts[$i + 2]
        }
    )
}
