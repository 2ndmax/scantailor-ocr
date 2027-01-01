# Exercise the flat setup menu and CLI without installed tools or real installs.
$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ("setup-menu-" + [guid]::NewGuid())
$setup = "$root\setup"
$logDir = "$root\logs"
try {
    New-Item -ItemType Directory "$setup\tasks", "$setup\support", "$root\support", $logDir | Out-Null
    Copy-Item "$PSScriptRoot\..\setup.ps1" $setup
    Copy-Item "$PSScriptRoot\..\support\install-options.ps1" "$setup\support"

    Copy-Item "$PSScriptRoot\..\..\support\menu.ps1" "$root\support"
    Set-Content "$root\support\common.ps1" @"
`$Root = '$root'
`$WslDistro = 'Ubuntu-26.04'
`$UbuntuSetupPackages = @('g++')
function Write-MenuPreview {}
function Find-VisualStudio {}
function Find-Cppcheck { return `$null }
function Find-Cdb { return `$null }
function Find-Graphify { return `$null }
function Find-ClangUml { return `$null }
function Find-Graphviz { return `$null }
function Test-Wsl { return `$true }
function Test-WslDistro { return `$true }
function Test-UbuntuPackages { return `$false }
function Test-UbuntuAnalysisPackages { return `$false }
function Test-UbuntuCoveragePackages { return `$false }
function Read-YesNo { return (Read-Host) -eq 'y' }
function Read-Host {
    if (!`$answers.Count) { throw 'Unexpected question' }
    return `$answers.Dequeue()
}
`$answers = [Collections.Queue]@(Get-Content "`$PSScriptRoot\answers" -ErrorAction SilentlyContinue)
"@

    Set-Content "$setup\support\setup-common.ps1" @'
$LogDir = "$PSScriptRoot\..\logs"
$UvMinVersion = '0.13.9'
$GraphifyVersion = '0.9.112'
$ClangUmlVersion = '0.6.3'
$GraphvizVersion = '16.1.1'
$McpServerDir = "$Root\tools\mcp"
function Get-AnyVsInstance {}
function Read-Folder { return Read-Host }
function Read-Choice { return [int](Read-Host) - 1 }
function Get-DefaultBase { return 'C:\' }
function Get-MissingVsComponents { return @() }
function Get-MissingGitTools { return @() }
function Test-Sanitizers { return $true }
function Test-NetSdk { return $true }
function Get-Cpfe { return $null }
function Test-UvReady { return $false }
function Find-McpCli { return $null }
function Test-McpCli { return 'not found' }
function Test-AnyMcpClientConfigured { return $false }
function Update-Path {}
'@

    Set-Content "$setup\support\status.ps1" 'Write-Host "STATUS_OK"; exit 0'
    foreach ($name in 'vs','git','vcpkg','build','vs-analysis','cppcheck','edg','cdb','wsl','ubuntu','wsl-check','uv','graphify','clang-uml','graphviz','mcp-server','mcp-clients') {
        Set-Content "$setup\tasks\$name.ps1" @"
param([string]`$Edition,[string]`$VcpkgDir,[switch]`$Latest,[switch]`$Yes,[switch]`$AcceptAgreements,[switch]`$DownloadTessdata,[switch]`$SkipTessdata,[switch]`$RunTests,[switch]`$ClaudeSkill,[switch]`$SkipClaudeSkill,[string[]]`$Clients=@(),[string]`$LogDir='')
Write-Host "options=$name/`$Edition/`$VcpkgDir"
Write-Host "ran=$name latest=`$Latest yes=`$Yes winget=`$AcceptAgreements tess=`$DownloadTessdata/`$SkipTessdata tests=`$RunTests skill=`$ClaudeSkill/`$SkipClaudeSkill clients=`$(`$Clients -join ',')"
exit 0
"@
    }
    Set-Content "$setup\tasks\wsl-packages.ps1" @'
param([string]$Set,[switch]$Yes,[string]$LogDir='')
Write-Host "ran=wsl-packages set=$Set yes=$Yes"
if ($Set -eq 'analysis') { exit 1 }
exit 0
'@

    function Invoke-SetupTest([string[]]$Answers, [string[]]$ExtraArgs = @()) {
        if ($Answers) { Set-Content "$root\support\answers" $Answers }
        else { Remove-Item "$root\support\answers" -ErrorAction SilentlyContinue }
        $result = & (Get-Process -Id $PID).Path -NoProfile -ExecutionPolicy Bypass -File "$setup\setup.ps1" -LogDir $logDir @ExtraArgs
        return @{ Code = $LASTEXITCODE; Lines = @($result) }
    }

    # 1. Flat menu renders 20 aligned rows.
    $res = Invoke-SetupTest @('q')
    if ($res.Code -ne 0) { throw "Menu quit failed: $($res.Lines -join "`n")" }
    $menuLines = @($res.Lines | Where-Object { $_ -match '^  \d{2}  ' })
    if ($menuLines.Count -ne 20) { throw "Expected 20 menu entries, got $($menuLines.Count)" }
    $columns = @($menuLines | ForEach-Object { $_.IndexOf('[') } | Select-Object -Unique)
    if ($columns.Count -ne 1 -or $columns[0] -lt 0) {
        throw "Misaligned status brackets in setup menu: $($columns -join ', ')"
    }

    # 2. -Status runs status.ps1 directly.
    $res = Invoke-SetupTest @() @('-Status')
    if ($res.Code -ne 0 -or $res.Lines -notcontains 'STATUS_OK') { throw 'Failed -Status' }

    # 3. -Run accepts both IDs and numbers, forwards -Latest and -Yes.
    $res = Invoke-SetupTest @() @('-Run', 'uv,17', '-Latest', '-Yes')
    if ($res.Code -ne 0) { throw "Failed -Run: $($res.Lines -join "`n")" }
    if (-not ($res.Lines | Where-Object { $_ -like 'ran=uv *yes=True*' })) { throw 'Missing uv run' }
    if (-not ($res.Lines | Where-Object { $_ -like 'ran=clang-uml latest=True yes=True*' })) { throw 'Missing clang-uml -Latest' }

    # 4. -Group stops cleanly on failing step (wsl-analysis returns 1, so wsl-coverage must not run).
    $res = Invoke-SetupTest @() @('-Group', 'wsl', '-Yes')
    if ($res.Code -ne 1) { throw "Expected exit code 1 for failing group, got $($res.Code)" }
    if (-not ($res.Lines | Where-Object { $_ -like 'ran=wsl-packages set=build yes=True' })) { throw 'Missing wsl-build' }
    if (-not ($res.Lines | Where-Object { $_ -like 'ran=wsl-packages set=analysis yes=True' })) { throw 'Missing wsl-analysis' }
    if ($res.Lines | Where-Object { $_ -like 'ran=wsl-packages set=coverage*' }) { throw 'Should have stopped after failing step' }

    # 5. Interactive batch collects options up front (graphify + graphviz + mcp-clients) and sets AcceptAgreements.
    $res = Invoke-SetupTest @('16,18,20', '2', 'y', '1', '1,3', 'y', 'q')
    if ($res.Code -ne 0) { throw "Batch failed: $($res.Lines -join "`n")" }
    if (-not ($res.Lines | Where-Object { $_ -like 'ran=graphify latest=True yes=True *skill=True/False*' })) {
        throw "Wrong graphify batch options: $($res.Lines -join "`n")"
    }
    if (-not ($res.Lines | Where-Object { $_ -like 'ran=graphviz latest=False yes=True winget=True*' })) {
        throw "Wrong graphviz batch options: $($res.Lines -join "`n")"
    }
    if (-not ($res.Lines | Where-Object { $_ -like 'ran=mcp-clients *yes=True *clients=claude-code,antigravity' })) {
        throw "Wrong mcp-clients batch options: $($res.Lines -join "`n")"
    }

    # 6. Cancelling a batch starts nothing.
    foreach ($answers in @(@('16,17', 'q', 'q'), @('16,17', '1', 'n', '1', 'n', 'q'))) {
        $res = Invoke-SetupTest $answers
        if ($res.Lines -match '^== ') { throw 'Started a cancelled setup batch' }
    }

    $res = Invoke-SetupTest @('2,3', 'C:\custom', 'y', 'q')
    if ($res.Lines -notcontains 'options=vcpkg//C:\custom') { throw 'Missing vcpkg folder' }

    foreach ($selection in '1,2,3,4', '1-3,4') {
        $res = Invoke-SetupTest @($selection, '2', 'C:\deps', 'n', 'y', 'y', 'q')
        foreach ($expected in 'options=vs/buildtools/', 'options=vcpkg//C:\deps', 'options=build//C:\deps') {
            if ($res.Lines -notcontains $expected) { throw "Missing $expected for $selection" }
        }
        if (-not ($res.Lines -like 'ran=build *tess=False/True tests=True*')) { throw 'Wrong build options' }
    }

    # 7. Group key 'S' prints status in interactive menu.
    $res = Invoke-SetupTest @('S', 'q')
    if ($res.Code -ne 0 -or $res.Lines -notcontains 'STATUS_OK') { throw 'Interactive S failed' }

    # Exercise the real build task with a fake toolchain and record prompt order.
    Copy-Item "$PSScriptRoot\..\tasks\build.ps1" "$setup\tasks" -Force
    New-Item -ItemType Directory "$root\deps\installed\x64-windows" | Out-Null
    Add-Content "$setup\support\setup-common.ps1" @'
$Vs = 'mock'
function New-Log {}
function Add-LogLine {}
function Get-Stamp {}
function Read-YesNo { Write-Host 'prompt'; return (Read-Host) -eq 'y' }
function Invoke-Shown { Write-Host "command=$($args[0])"; return 0 }
'@
    Set-Content "$root\support\answers" @('n', 'y')
    $result = & (Get-Process -Id $PID).Path -NoProfile -ExecutionPolicy Bypass -File "$setup\tasks\build.ps1" -VcpkgDir "$root\deps"
    $events = @($result -match '^(prompt|command=)')
    if (($events -join '|') -notlike 'prompt|prompt|command=cmake *|command=cmake --build *|command=ctest *') {
        throw "Unexpected build order: $events"
    }

} finally {
    if ((Resolve-Path -LiteralPath $root).Path -eq $root) { Remove-Item -LiteralPath $root -Recurse -Force }
}
