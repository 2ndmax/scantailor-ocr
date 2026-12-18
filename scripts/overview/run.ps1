<#
.SYNOPSIS
  Start the overview menu or generate selected code and build diagrams.

.DESCRIPTION
  -Run accepts numbers, names or all. -Yes skips confirmation. -Update applies
  to graphify, -Diagram to clang-uml and -Graph to CMake. Build settings apply
  to 02 and 03.

    .\run.ps1
    .\run.ps1 -Run 01 -Update -Yes
    .\run.ps1 -Run clang-uml,cmake-graphviz -Graph Program -Yes
#>
param(
    [string[]]$Run,
    [switch]$Update,
    [string[]]$Diagram = @(),
    [string[]]$Graph = @(),
    [string]$OutDir = '',
    [string]$BuildDir = '',
    [string]$VcpkgRoot = '',
    [switch]$Yes
)
. "$PSScriptRoot\support\common.ps1"
if (-not $OutDir) { $OutDir = $ResultsDir }

$entries = @(
    @{ Base = '01-graphify'; Title = 'Graphify - code graph'; Options = @('Rebuild', 'Update changed files') }
    @{ Base = '02-clang-uml'; Title = 'clang-uml - class and sequence diagrams' }
    @{ Base = '03-cmake-graphviz'; Title = 'CMake - target dependencies' }
)
foreach ($entry in $entries) {
    $entry.Number, $entry.Id = $entry.Base -split '-', 2
}

function Select-OverviewRuns([string[]]$Choices) {
    $names = $Choices -split '[,\s]+' | Where-Object { $_ }
    if ($names -eq 'all') {
        if (@($names).Count -gt 1) { throw 'Use all on its own.' }
        return $entries
    }
    $seen = @{}
    foreach ($name in $names) {
        $item = $entries | Where-Object { $_.Id -eq $name -or $_.Number -eq $name.PadLeft(2, '0') }
        if (-not $item) { throw "Unknown overview run '$name'." }
        if (-not $seen[$item.Id]) { $seen[$item.Id] = $true; $item }
    }
}

function Invoke-OverviewRuns($Selection, [int]$Option = 1) {
    $rc = 0
    foreach ($entry in $Selection) {
        $params = @{ OutDir = $OutDir; Yes = $Yes }
        if ($entry.Id -eq 'graphify') {
            $params.Update = $Update -or $Option -eq 2
        } else {
            $params.BuildDir = $BuildDir
            $params.VcpkgRoot = $VcpkgRoot
            if ($entry.Id -eq 'clang-uml') {
                $params.Diagram = $Diagram
                if ($Option -gt 1) { $params.Diagram = $entry.Options[$Option - 1] }
            } else {
                $params.Graph = $Graph
                if ($Option -gt 1) { $params.Graph = $graphNames[$Option - 2] }
            }
        }
        Write-Host ''
        Write-Host "== $($entry.Number)  $($entry.Title)" -ForegroundColor Cyan
        try {
            & "$PSScriptRoot\tasks\$($entry.Id).ps1" @params | Out-Host
            if ($LASTEXITCODE -ne 0) { $rc = $LASTEXITCODE }
        } catch {
            Write-Host $_.Exception.Message -ForegroundColor Red
            $rc = 1
        }
    }
    return $rc
}

if ($PSBoundParameters.ContainsKey('Run')) {
    $selected = @(Select-OverviewRuns $Run)
    if (-not $selected.Count) { throw 'Choose an overview run or all.' }
    exit (Invoke-OverviewRuns $selected)
}

if ($Update -or $Diagram -or $Graph) { throw 'Use -Run with -Update, -Diagram or -Graph.' }

$umlBuild = if ($BuildDir) { $BuildDir } else { "$Root\build-overview" }
$graphNames = @((Get-OverviewGraphs).Keys)
$entries[2].Options = @('Generate every graph') + @($graphNames | ForEach-Object {
    if ($_ -eq 'All') { 'All (includes external libraries)' } else { $_ }
})
while ($true) {
    $clang = Find-ClangUml
    $entries[1].Options = @('All diagrams')
    if ($clang) { $entries[1].Options += @(Get-OverviewDiagrams $clang "$PSScriptRoot\clang-uml.yml") }
    $packages = if ($VcpkgRoot) { $VcpkgRoot } else { $env:VCPKG_ROOT }
    $canConfigure = $Vs -and $packages -and (Test-Path $packages)
    $cmakeBuild = $umlBuild
    if (-not $BuildDir -and -not (Test-Path "$umlBuild\CMakeCache.txt")) { $cmakeBuild = "$Root\build-graphviz" }
    $entries[0].Ready = (Find-Graphify) -and $env:UV_TOOL_DIR -and (Test-Path "$env:UV_TOOL_DIR\graphifyy\Scripts\python.exe")
    $entries[1].Ready = $clang -and ((Test-Path "$umlBuild\compile_commands.json") -or ($canConfigure -and -not (Test-Path $umlBuild)))
    $entries[2].Ready = $Vs -and ((Test-Path "$cmakeBuild\CMakeCache.txt") -or ($canConfigure -and -not (Test-Path $cmakeBuild)))

    Write-Host ''
    Write-Host 'ScanTailor OCR - Overview' -ForegroundColor Cyan
    Write-Host "Results folder: $OutDir"
    Write-Host "Code graph: $Root\graphify-out"
    Write-Host ''
    Write-Host '  Runs                                         Tools      Last run' -ForegroundColor DarkCyan
    foreach ($entry in $entries) {
        $log = Join-Path $OutDir "$($entry.Base).log"
        $last = if (Test-Path -LiteralPath $log) { (Get-Item -LiteralPath $log).LastWriteTime.ToString('yyyy-MM-dd HH:mm') } else { 'never' }
        $state = if ($entry.Ready) { 'ready' } else { 'missing' }
        $color = if ($entry.Ready) { 'Gray' } else { 'DarkYellow' }
        Write-Host ('  {0}  {1,-40} [{2,-7}]  {3}' -f $entry.Number, $entry.Title, $state, $last) -ForegroundColor $color
        Write-MenuPreview $entry.Options
    }
    Write-Host ''
    Write-Host '   A  Run all ready overviews with defaults'
    Write-Host '      Select one run for options or several for defaults.' -ForegroundColor DarkGray
    Write-Host '   Q  Quit'
    $choice = (Read-Host 'Choice (e.g. 01, 02,03, A, Q)').Trim()
    if ($choice -eq 'Q') { exit 0 }
    if ($choice -eq 'A') {
        $selected = @($entries | Where-Object { $_.Ready })
        if (-not $selected.Count) { Write-Host 'No tools ready. Run scripts\setup\setup.ps1 -Target overview.'; continue }
    } else {
        try { $selected = @(Select-OverviewRuns $choice) }
        catch { Write-Host $_.Exception.Message -ForegroundColor Yellow; continue }
    }
    if (-not $selected.Count) { continue }
    $option = 1
    if ($selected.Count -eq 1 -and $choice -ne 'A') {
        $item = $selected[0]
        Write-Host $item.Title -ForegroundColor Cyan
        Write-MenuPreview $item.Options
        $answer = (Read-Host 'Option (Enter = 1, Q = back)').Trim()
        if ($answer -eq 'Q') { continue }
        if ($answer -and (-not [int]::TryParse($answer, [ref]$option) -or $option -lt 1 -or $option -gt $item.Options.Count)) {
            Write-Host 'Invalid option.' -ForegroundColor Yellow
            continue
        }
    }
    [void](Invoke-OverviewRuns $selected $option)
}
