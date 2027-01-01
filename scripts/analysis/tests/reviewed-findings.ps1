# Run with Windows PowerShell 5.1 or PowerShell 7. The fixture has its own Git history.
$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ("review-" + [guid]::NewGuid())
$analysis = "$root\scripts\analysis"
try {
    New-Item -ItemType Directory "$root\src", "$root\scripts\support", $analysis | Out-Null
    Copy-Item "$PSScriptRoot\..\support" $analysis -Recurse
    Set-Content "$root\scripts\support\common.ps1" @('$Root = (Resolve-Path "$PSScriptRoot\..\..").Path', '$Utf8 = New-Object Text.UTF8Encoding($false)', 'function Read-YesNo { return $true }')
    $file = "$root\src\probe.cpp"
    Set-Content $file 'int main() {}'
    Set-Content "$root\src\extra.h" '// original'
    git -C $root init -q
    git -C $root add src/probe.cpp src/extra.h
    git -C $root -c user.name=Test -c user.email=test@example.invalid commit -qm fixture
    $rev = git -C $root rev-parse HEAD
    if ($LASTEXITCODE) { throw 'Fixture commit failed' }
    $msg = "member call on address 0x123 with insufficient space for an object of type 'QNonConstOverload<>'"
    $diagnostic = "${file}:1:2: runtime error: $msg"
    $summary = 'SUMMARY: UndefinedBehaviorSanitizer: insufficient-object-size'
    $lines = @("# Commit: $rev", '# Working tree: ', '# Compiler: test', 'Config: Using QtTest library test',
               $diagnostic, $summary, $diagnostic.Replace('0x123','0xabc'), $summary,
               $diagnostic.Replace(':1:2:',':2:2:'), $summary, '# End: done')
    function Check-Report($Log, $Expected, $ExpectedMessage = $msg, $Count = 2) {
        Set-Content "$root\07-ubsan-tests.log" $Log
        & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
        $all = @(Import-Csv "$root\findings.csv" -Delimiter ';')
        $rows = @($all | Where-Object Tool -eq 'UBSan')
        $expectedAborts = if ($Log -match '^# End:') { 0 } else { 1 }
        if ($all.Count -ne 2 + $expectedAborts -or
            @($all | Where-Object Check -eq 'test-aborted').Count -ne $expectedAborts) {
            throw 'Unexpected incomplete-run findings'
        }
        if ($rows.Count -ne 2 -or $rows[0].Count -ne "$Count" -or $rows[0].Status -ne $Expected -or
            $rows[1].Status -ne 'Review' -or $rows[0].Message -ne $ExpectedMessage) { throw "Expected $Expected and Review" }
        $report = Get-Content "$root\findings.md" -Raw
        if ($rows[1].ReviewKind -ne 'New' -or $rows[1].PreviousReviewId) { throw 'Repeated message at another site is new' }
        if ($Expected -ne 'Review' -and ($rows[0].ReviewKind -or $rows[0].PreviousReviewId -or
            !$report.Contains('Probe reason'))) { throw 'Wrong review summary' }
    }
    function Check-History($Kind, $Reason) {
        $row = Import-Csv "$root\findings.csv" -Delimiter ';' | Where-Object Tool -eq 'UBSan' | Select-Object -First 1
        $report = Get-Content "$root\findings.md" -Raw
        if ($row.Status -ne 'Review' -or $row.ReviewId -or $row.Reason -or $row.ReviewKind -ne $Kind -or
            $row.ReviewReason -notlike "*$Reason*" -or $row.PreviousReviewId -ne 'probe' -or
            $row.PreviousDecision -ne 'Accepted' -or $row.PreviousReason -ne 'Probe reason' -or
            $row.PreviousSite -ne 'src/probe.cpp:1' -or !$report.Contains($Kind) -or
            !$report.Contains('Probe reason') -or !$report.Contains($Reason)) { throw "Expected $Kind ($Reason)" }
    }
    $rule = [ordered]@{
        Id = 'probe'; Status = 'False positive'; Date = '2026-12-28'; Reason = 'Probe reason'
        Revision = $rev; Tool = 'UBSan'; Check = 'insufficient-object-size'; Log = '07-ubsan-tests.log'
        Requires = @('# Compiler: test', 'Config: Using QtTest library test')
        Watch = @('src/extra.h')
        Sites = @{'src/probe.cpp:1' = $msg.Replace('0x123','<address>')}
    }
    function Write-Rule {
        Set-Content "$analysis\reviewed-findings.md" @('~~~json', ($rule | ConvertTo-Json), '~~~')
    }
    Write-Rule
    Check-Report $lines 'False positive'
    $rule.Status = 'Accepted'
    Write-Rule
    Check-Report $lines 'Accepted'

    # A unique shifted message is only a hint. Multiple destinations are ambiguous.
    Set-Content "$root\07-ubsan-tests.log" ($lines -replace ':1:2:', ':2:2:')
    & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
    Check-History 'Moved' 'src/probe.cpp:1'
    Set-Content "$root\07-ubsan-tests.log" ($lines -replace ':1:2:', ':3:2:')
    & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
    if (Import-Csv "$root\findings.csv" -Delimiter ';' | Where-Object ReviewKind -ne 'New') { throw 'Ambiguous move' }

    # Missing logs must reopen only the decision that requires them.
    $partial = $rule | ConvertTo-Json | ConvertFrom-Json
    $partial.Id = 'two-logs'
    $partial.Log = @('07-ubsan-tests.log', '07-ubsan-tools.log', '07-extra.log')
    $partial.Sites = @{'src/probe.cpp:2' = $rule.Sites['src/probe.cpp:1']}
    Add-Content "$analysis\reviewed-findings.md" @('~~~json', ($partial | ConvertTo-Json), '~~~')
    Set-Content "$root\07-ubsan-tests.log" $lines
    & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
    $rows = @(Import-Csv "$root\findings.csv" -Delimiter ';')
    if ($rows[0].Status -ne 'Accepted' -or $rows[1].ReviewKind -ne 'Incomplete' -or
        $rows[1].ReviewReason -notlike '*07-ubsan-tools.log*07-extra.log*') { throw 'Wrong missing-log decision' }
    # Two prior sites with the same diagnostic are insufficient for a move suggestion.
    $partial.Log = $rule.Log
    Write-Rule
    Add-Content "$analysis\reviewed-findings.md" @('~~~json', ($partial | ConvertTo-Json), '~~~')
    Set-Content "$root\07-ubsan-tests.log" ($lines -replace ':[12]:2:', ':3:2:')
    & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
    $ambiguous = @(Import-Csv "$root\findings.csv" -Delimiter ';')
    if ($ambiguous.Count -ne 1 -or $ambiguous[0].ReviewKind -ne 'New' -or
        $ambiguous[0].PreviousReviewId) { throw 'Ambiguous prior site' }
    Write-Rule
    Check-Report ($lines -replace 'Compiler: test','Compiler: changed') 'Review'
    Check-History 'Changed' 'Compiler: test'
    Check-Report ($lines -replace 'library test','library changed') 'Review'
    Check-Report ($lines -replace '0xabc with','0xabc changed with') 'Review' ($msg.Replace('0x123','0xabc changed'))
    Check-History 'Changed' 'Diagnostic'
    Check-Report ($lines -replace 'Working tree: ','Working tree: M src/probe.cpp') 'Review'
    foreach ($changes in @(' M scripts/run.ps1; ?? scripts/new.ps1; M  README.md',
                           'R  docs/old.md -> website/new.md', ' M "docs/a file.md"')) {
        Check-Report ($lines -replace 'Working tree: ', "Working tree: $changes") 'Accepted'
    }
    foreach ($changes in @(' M scripts/run.ps1; ?? src/new.cpp', 'R  src/old.cpp -> docs/old.cpp',
                           'R  docs/new.cpp -> src/new.cpp', ' M "src/a file.cpp"', ' D .clang-tidy',
                           'M  CMakeLists.txt', '?? cmake/', ' M cmake/options.cmake', 'invalid', 'R  docs/old.md')) {
        Check-Report ($lines -replace 'Working tree: ', "Working tree: $changes") 'Review'
    }
    Check-Report ($lines -notmatch '^# Working tree:') 'Review'
    Check-Report ($lines + '# Working tree:  M src/probe.cpp') 'Review'
    Check-Report ($lines -notmatch '^# End:') 'Review'
    Check-History 'Incomplete' '07-ubsan-tests.log'
    Check-Report ($lines -replace $rev,('0' * 40)) 'Review'
    Check-History 'Incomplete' 'Git'
    Set-Content "$root\src\extra.h" '// changed'
    Check-Report $lines 'Review'
    Check-History 'Changed' 'src/extra.h'
    # A changed dialog UI must not invalidate an independent decision in the same log.
    $independent = $rule | ConvertTo-Json | ConvertFrom-Json
    $independent.Id = 'independent'
    $independent.Watch = @()
    $independent.Sites = @{'src/probe.cpp:2' = $rule.Sites['src/probe.cpp:1']}
    Add-Content "$analysis\reviewed-findings.md" @('~~~json', ($independent | ConvertTo-Json), '~~~')
    & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
    $rows = @(Import-Csv "$root\findings.csv" -Delimiter ';')
    if ($rows.Count -ne 2 -or $rows[0].Status -ne 'Review' -or
        $rows[1].Status -ne 'Accepted' -or $rows[1].ReviewId -ne 'independent') {
        throw 'Watch change crossed decision boundaries'
    }
    Write-Rule
    Set-Content "$root\src\extra.h" '// original'
    Set-Content $file 'int main() {return 1;}'
    Check-Report $lines 'Review'
    git -C $root -c user.name=Test -c user.email=test@example.invalid commit -qam changed
    $changed = git -C $root rev-parse HEAD
    Set-Content $file 'int main() {}'
    Check-Report ($lines -replace $rev,$changed) 'Review'
    Check-History 'Changed' 'src/probe.cpp'
    Check-Report $lines 'Accepted'
    $rule.Log = @('07-ubsan-tests.log', '07-ubsan-tools.log')
    Write-Rule
    Set-Content "$root\07-ubsan-tools.log" $lines
    Check-Report $lines 'Accepted' -Count 4
    Set-Content "$root\07-ubsan-tools.log" ($lines -replace 'Compiler: test','Compiler: changed')
    Check-Report $lines 'Review' -Count 4

    # A GCC header warning is reviewed only for the recorded chain of inlined callers.
    $wsl = ($root.Replace('\','/') -replace '^([A-Za-z]):/', '/mnt/$1/')
    $rule.Tool = 'GCC'
    $rule.Check = '-Wnull-dereference'
    $rule.Log = '11-gcc-warnings.log'
    $rule.Requires = @('# Compiler: test')
    $rule.Remove('Watch')
    $rule.Sites = @{'src/extra.h:1' = 'potential null pointer dereference'}
    $rule.Callers = @('src/probe.cpp:4:2 > src/probe.cpp:7:8')
    Write-Rule
    $frame = "    inlined from 'read' at $wsl/src/probe.cpp:4:2,"
    $caller = "    inlined from 'run' at $wsl/src/probe.cpp:7:8:"
    $warning = "${wsl}/src/extra.h:1:3: warning: potential null pointer dereference [-Wnull-dereference]"
    function Check-Callers([string[]]$Body, $Expected) {
        Set-Content "$root\11-gcc-warnings.log" (@("# Commit: $rev", '# Working tree: ', '# Compiler: test') +
            $Body + '# End: done')
        & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
        $rows = @(Import-Csv "$root\findings.csv" -Delimiter ';' | Where-Object Tool -eq GCC)
        if ($rows.Count -ne 1 -or $rows[0].Status -ne $Expected) { throw "GCC expected $Expected" }
        return $rows[0].Callers
    }
    $trace = @($frame, $caller, $warning)
    if ((Check-Callers $trace 'Accepted') -ne $rule.Callers[0]) { throw 'Caller path missing in CSV' }
    if (!(Select-String -Quiet -SimpleMatch 'src/probe.cpp:7:8' "$root\findings.md")) { throw 'Caller missing in Markdown' }
    $mixed = Check-Callers ($trace + @($frame.Replace(':4:', ':5:'), $caller, $warning)) 'Review'
    if ($mixed -notmatch 'probe.cpp:5:2') { throw 'New path hidden by earlier occurrence' }
    $gcc = Import-Csv "$root\findings.csv" -Delimiter ';' | Where-Object Tool -eq GCC
    if ($gcc.ReviewKind -ne 'Changed' -or $gcc.ReviewReason -notlike '*caller*') { throw 'Missing caller explanation' }
    $null = Check-Callers ($trace + $warning) 'Review'
    $null = Check-Callers @($frame, $warning) 'Review'
    $null = Check-Callers (@('    inlined from unknown location,') + $trace) 'Review'
    $null = Check-Callers @($frame, $caller, 'unrelated output', $warning) 'Review'
    Set-Content $file '// caller changed'
    $null = Check-Callers $trace 'Review'
} finally {
    if ((Resolve-Path -LiteralPath $root).Path -eq $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
