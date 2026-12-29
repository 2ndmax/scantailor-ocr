# Replay llvm-cov output without WSL or a coverage build.
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot\..\support\coverage-console.ps1"
$total = 'TOTAL   63951 13815 78.40%  7803 1081 86.15%  80655 14056 82.57%  35279 12130 65.62%'
$result = @{}
$interim = @(Write-CoverageProgress $total $result 6>&1)
if ($interim.Count -ne 1 -or "$($interim[0])" -ne 'Line coverage: 82.57%') { throw "Unexpected progress: $interim" }
foreach ($row in '^Category\s+Total\s+Missed\s+Coverage$','^Regions\s+63,951\s+13,815\s+78.40%$',
        '^Functions\s+7,803\s+1,081\s+86.15%$', '^Lines\s+80,655\s+14,056\s+82.57%$',
        '^Branches\s+35,279\s+12,130\s+65.62%$') {
    if (!($result.CoverageTable -match $row)) { throw "Missing $row" }
}
$result = @{}
Write-CoverageProgress ($total -replace '  35279.*','') $result 6>$null
if (!($result.CoverageTable -match '^Lines') -or ($result.CoverageTable -match '^Branches')) { throw 'Optional branches' }
foreach ($bad in '', 'TOTAL 1 0', ($total -replace '82.57%', 'unknown')) {
    $result = @{}
    $output = Write-CoverageProgress $bad $result 6>&1
    if ($result.CoverageTable -or "$output" -notmatch '16-coverage.log') { throw 'Unrecognized format' }
}
