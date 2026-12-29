# Exercise the probe lifecycle without WSL or a TSan build.
$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ("tsan-" + [guid]::NewGuid())
try {
    New-Item -ItemType Directory "$root\wsl", "$root\support" | Out-Null
    Copy-Item "$PSScriptRoot\..\wsl\tsan.ps1" "$root\wsl"
    Set-Content "$root\support\wsl-common.ps1" ''
    Set-Content "$root\support\ctest-result.ps1" 'function Write-CTestResult {}'
    Set-Content "$root\support\common.ps1" @'
$Utf8 = [Text.Encoding]::UTF8
function Initialize-WslContext { @{Jobs=2; BuildBase='/tmp'} }
function Get-WslHeader {}
function Confirm-Run { return $true }
function New-Log { Set-Content $args[0] '' }
function Get-Stamp {}
function Add-LogLine {}
function Write-RunEnd {}
function ConvertTo-WslPath { return '/tmp' }
function Get-WslOutput {
    if ($args[0] -like '*--race') {
        if ($failProbe) { return @{Code=0; Lines='race missed'} }
        return @{Code=66; Lines=@('clockjoin check completed','SUMMARY: ThreadSanitizer: data race tsan_clockjoin_check.c:1')}
    }
    return @{Code=0; Lines=@()}
}
function Invoke-Streamed {
    if (Test-Path -LiteralPath $failureFile) { throw 'Stale failure at CTest start' }
    return 8
}
'@
    $failureFile = "$root\13-tsan-check-failure.txt"
    $failProbe = $true
    try {
        & "$root\wsl\tsan.ps1" -OutDir $root -SkipBuild -Yes *> $null
        throw 'Missed race accepted'
    } catch {
        if ($_.Exception.Message -ne 'ThreadSanitizer check failed: Deliberate race') { throw }
    }
    if ((Get-Content $failureFile) -ne 'race missed') { throw 'Missing probe diagnostics' }
    $failProbe = $false
    & "$root\wsl\tsan.ps1" -OutDir $root -SkipBuild -Yes *> $null
    if ($LASTEXITCODE -ne 8) { throw 'CTest status lost' }
} finally {
    if (Test-Path -LiteralPath $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
