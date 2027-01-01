# Exercise the interactive menu without installed analysis tools or real builds.
$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ("analysis-menu-" + [guid]::NewGuid())
$analysis = "$root\analysis"
try {
    New-Item -ItemType Directory "$analysis\windows", "$analysis\wsl", "$root\support" | Out-Null
    Copy-Item "$PSScriptRoot\..\run.ps1" $analysis
    Copy-Item "$PSScriptRoot\..\support" $analysis -Recurse
    Copy-Item "$PSScriptRoot\..\..\support\menu.ps1" "$root\support"
    Set-Content "$root\support\common.ps1" @"
function Write-MenuPreview {}
function Find-Cppcheck {}
function Find-AppVerif {}
function Test-UbuntuPackages { return `$true }
function Test-UbuntuAnalysisPackages { return `$true }
function Test-UbuntuCoveragePackages { return `$false }
function Read-YesNo { return (Read-Host) -eq 'y' }
function Read-Host {
    if (!`$answers.Count) { throw 'Unexpected question' }
    return `$answers.Dequeue()
}
`$answers = [Collections.Queue]@(Get-Content "`$PSScriptRoot\answers")
"@
    Set-Content "$analysis\wsl\gcc.ps1" 'exit 0'
    Set-Content "$analysis\wsl\assertions.ps1" 'exit 1'
    Set-Content "$analysis\wsl\tsan.ps1" 'exit 1'
    Set-Content "$analysis\windows\clang-tidy.ps1" 'param([switch]$Extended) Write-Host "tidy=$Extended"'
    Set-Content "$analysis\windows\fuzz.ps1" 'param($Only,$Minutes) Write-Host "fuzz=$Only/$Minutes"'
    Set-Content "$analysis\wsl\clazy.ps1" 'param($Checks) Write-Host "clazy=$Checks"'
    Set-Content "$analysis\wsl\valgrind.ps1" 'param([switch]$TrackOrigins) Write-Host "origins=$TrackOrigins"'
    function Invoke-TestMenu([string[]]$Answers) {
        Set-Content "$root\support\answers" $Answers
        $result = & (Get-Process -Id $PID).Path -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1"
        if ($LASTEXITCODE) { throw "Menu failed: $result" }
        return $result
    }
    $standard = 'clazy=level0,level1,no-non-pod-global-static,no-qstring-ref'
    $full = 'clazy=level0,level1,level2,no-non-pod-global-static,no-qstring-ref'
    $extended = "$full,no-qstring-allocations,no-function-args-by-value"
    $invalid = Invoke-TestMenu @('11,3-1', '11,12-999999999999', 'q')
    if (@($invalid -match '^Invalid selection').Count -ne 2 -or $invalid -match '^== ') {
        throw 'Invalid ranges must reject the entire selection'
    }
    $menuOnly = Invoke-TestMenu @('q')
    $menuLines = @($menuOnly | Where-Object { $_ -match '^  \d{2}  ' })
    if ($menuLines.Count -ne 16) { throw "Expected 16 menu entries, got $($menuLines.Count)" }
    $columns = @($menuLines | ForEach-Object { $_.IndexOf('[') } | Select-Object -Unique)
    if ($columns.Count -ne 1 -or $columns[0] -lt 0) { throw "Misaligned status brackets in menu: $($columns -join ', ')" }
    if ($menuLines[10] -notmatch '^  11  GCC ' -or $menuLines[11] -notmatch '^  12  GCC ') {
        throw "Expected GCC runs grouped at 11 and 12: $($menuLines[10]); $($menuLines[11])"
    }
    $output = Invoke-TestMenu @('13,2,8,14-15','2','1,2','5','17','2','2','y','q')
    foreach ($line in 'tidy=True','fuzz=fuzz_image_metadata fuzz_image_loader/17',$extended,'origins=True','Technical failures: tsan') {
        if ($output -notcontains $line) { throw "Missing $line" }
    }
    $output = Invoke-TestMenu @('L','','2','y','q')
    foreach ($line in $standard,'origins=True','Technical failures: assertions, tsan') {
        if ($output -notcontains $line) { throw "Missing $line in WSL group" }
    }
    $output = Invoke-TestMenu @('8,14','1','','','y','q')
    if ($output -notcontains 'fuzz=fuzz_image_metadata/10' -or $output -notcontains $standard) {
        throw 'Incorrect defaults'
    }
    if ((Invoke-TestMenu @('12,14','3','y','q')) -notcontains $full) { throw 'Incorrect full profile' }
    foreach ($answers in @(@('13,8','1','q','q'), @('13,14','1','n','q'), @('13,14','q','q'))) {
        if ((Invoke-TestMenu $answers) -match '^== ') { throw 'Started a cancelled batch' }
    }

    # Check that direct calls send the same profiles to the WSL build as the batch menu.
    Copy-Item "$PSScriptRoot\..\wsl\clazy.ps1" "$analysis\wsl" -Force
    Set-Content "$analysis\support\common.ps1" ''
    Set-Content "$analysis\support\wsl-common.ps1" @'
function Initialize-WslContext([switch]$RequireAnalysisTools) { @{BuildBase='/tmp'} }
function Get-WslHeader {}
function Confirm-Run { return $true }
function New-Log { Set-Content $args[0] '' }
function Invoke-WslBuild($ExtraEnv) { Write-Host $ExtraEnv; return 0 }
function Write-RunEnd {}
$Utf8 = [Text.Encoding]::UTF8
'@
    foreach ($case in @(
        @{ Options = @{}; Expected = $standard }
        @{ Options = @{ Extended = $true }; Expected = $extended }
        @{ Options = @{ Level2 = $true }; Expected = $full }
        @{ Options = @{ Checks = 'rule-of-three' }; Expected = 'clazy=rule-of-three' }
    )) {
        $options = $case.Options
        $output = & "$analysis\wsl\clazy.ps1" -OutDir $root -Yes @options 6>&1
        $expected = $case.Expected.Replace('clazy=', 'CLAZY_CHECKS=')
        if ($LASTEXITCODE -or !($output -match [regex]::Escape('"' + $expected + '"'))) {
            throw "Incorrect direct Clazy profile: $output"
        }
    }
} finally {
    if ((Resolve-Path -LiteralPath $root).Path -eq $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
