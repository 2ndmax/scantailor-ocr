# Boost.Test generates global statics and QString::midRef was removed in Qt 6.
$clazyExclusions = 'no-non-pod-global-static,no-qstring-ref'
$clazyProfiles = @(
    @{ Label = 'Standard (levels 0 + 1)'; Checks = "level0,level1,$clazyExclusions" }
    @{ Label = 'Extended (adds level 2 except qstring-allocations and function-args-by-value)'
       Checks = "level0,level1,level2,$clazyExclusions,no-qstring-allocations,no-function-args-by-value" }
    @{ Label = 'Full (all three levels)'; Checks = "level0,level1,level2,$clazyExclusions" }
)

function Read-ClazyProfile {
    Write-Host 'Which Clazy checks?'
    for ($i = 0; $i -lt $clazyProfiles.Count; ++$i) {
        Write-Host "  $($i + 1)  $($clazyProfiles[$i].Label)"
    }
    Write-Host '  Q  Cancel'
    do { $choice = (Read-Host 'Choice [1]').Trim() } until ($choice -in '', '1', '2', '3', 'q')
    if ($choice -eq 'q') { return }
    if (!$choice) { $choice = '1' }
    return $clazyProfiles[[int]$choice - 1]
}
