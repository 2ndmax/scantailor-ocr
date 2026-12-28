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
        Set-Content "$root\08-ubsan-tests.log" $Log
        & "$analysis\support\merge-findings.ps1" -AnalysisDir $root -Yes *> $null
        $rows = @(Import-Csv "$root\findings.csv" -Delimiter ';')
        if ($rows.Count -ne 2 -or $rows[0].Count -ne "$Count" -or $rows[0].Status -ne $Expected -or
            $rows[1].Status -ne 'Review' -or $rows[0].Message -ne $ExpectedMessage) { throw "Expected $Expected and Review" }
        $report = Get-Content "$root\findings.md" -Raw
        if (($Expected -ne 'Review') -ne $report.Contains('Probe reason')) { throw 'Wrong review summary' }
    }
    $rule = [ordered]@{
        Id = 'probe'; Status = 'False positive'; Date = '2026-12-28'; Reason = 'Probe reason'
        Revision = $rev; Tool = 'UBSan'; Check = 'insufficient-object-size'; Log = '08-ubsan-tests.log'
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
    Check-Report ($lines -replace 'Compiler: test','Compiler: changed') 'Review'
    Check-Report ($lines -replace 'library test','library changed') 'Review'
    Check-Report ($lines -replace '0xabc with','0xabc changed with') 'Review' ($msg.Replace('0x123','0xabc changed'))
    Check-Report ($lines -replace 'Working tree: ','Working tree: M src/probe.cpp') 'Review'
    Check-Report ($lines -notmatch '^# End:') 'Review'
    Check-Report ($lines -replace $rev,('0' * 40)) 'Review'
    Set-Content "$root\src\extra.h" '// changed'
    Check-Report $lines 'Review'
    Set-Content "$root\src\extra.h" '// original'
    Set-Content $file 'int main() {return 1;}'
    Check-Report $lines 'Review'
    git -C $root -c user.name=Test -c user.email=test@example.invalid commit -qam changed
    $changed = git -C $root rev-parse HEAD
    Set-Content $file 'int main() {}'
    Check-Report ($lines -replace $rev,$changed) 'Review'
    Check-Report $lines 'Accepted'
    $rule.Log = @('08-ubsan-tests.log', '08-ubsan-tools.log')
    Write-Rule
    Set-Content "$root\08-ubsan-tools.log" $lines
    Check-Report $lines 'Accepted' -Count 4
    Set-Content "$root\08-ubsan-tools.log" ($lines -replace 'Compiler: test','Compiler: changed')
    Check-Report $lines 'Review' -Count 4
} finally {
    if ((Resolve-Path -LiteralPath $root).Path -eq $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
