# Exercise the interactive menu without installed analysis tools or real builds.
$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ("analysis-menu-" + [guid]::NewGuid())
$analysis = "$root\analysis"
try {
    New-Item -ItemType Directory "$analysis\windows", "$analysis\wsl", "$root\support" | Out-Null
    Copy-Item "$PSScriptRoot\..\run.ps1" $analysis
    Copy-Item "$PSScriptRoot\..\support" $analysis -Recurse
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
    Set-Content "$analysis\wsl\clazy.ps1" 'param([switch]$Level2) Write-Host "clazy=$Level2"'
    Set-Content "$analysis\wsl\valgrind.ps1" 'param([switch]$TrackOrigins) Write-Host "origins=$TrackOrigins"'
    function Invoke-TestMenu([string[]]$Answers) {
        Set-Content "$root\support\answers" $Answers
        $result = & (Get-Process -Id $PID).Path -NoProfile -ExecutionPolicy Bypass -File "$analysis\run.ps1"
        if ($LASTEXITCODE) { throw "Menu failed: $result" }
        return $result
    }
    $output = Invoke-TestMenu @('13,2,9,14,15','2','1,2','5','17','2','2','y','q')
    foreach ($line in 'tidy=True','fuzz=fuzz_image_metadata fuzz_image_loader/17','clazy=True','origins=True','Technical failures: tsan') {
        if ($output -notcontains $line) { throw "Missing $line" }
    }
    $output = Invoke-TestMenu @('L','','2','y','q')
    foreach ($line in 'clazy=False','origins=True','Technical failures: tsan, assertions') {
        if ($output -notcontains $line) { throw "Missing $line in WSL group" }
    }
    $output = Invoke-TestMenu @('9,14','1','','','y','q')
    if ($output -notcontains 'fuzz=fuzz_image_metadata/10' -or $output -notcontains 'clazy=False') {
        throw 'Incorrect defaults'
    }
    foreach ($answers in @(@('13,9','1','q','q'), @('13,14','1','n','q'))) {
        if ((Invoke-TestMenu $answers) -match '^== ') { throw 'Started a cancelled batch' }
    }
} finally {
    if ((Resolve-Path -LiteralPath $root).Path -eq $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
