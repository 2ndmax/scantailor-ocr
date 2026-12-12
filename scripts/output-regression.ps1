# Run a flat project in a new directory, without copying cached outputs.
param(
    [Parameter(Mandatory)][string]$Project,
    [Parameter(Mandatory)][string]$Run,
    [string]$Cli,
    [int]$Threads = 4
)
$ErrorActionPreference = 'Stop'
$source = Get-Item -LiteralPath $Project
if (!$Cli) { $Cli = "$PSScriptRoot\..\build\scantailor-ocr-cli.exe" }
$exe = (Get-Item -LiteralPath $Cli).FullName
[xml]$xml = [IO.File]::ReadAllText($source.FullName)
$root = $xml.project
if ($root.outputDirectory -cne 'out' -or @($root.directories.directory).Count -ne 1 -or $root.directories.directory.path -ne '.') {
    throw 'Expected one input directory (.) and relative output directory (out).'
}
$dir = (New-Item -ItemType Directory -Path $Run).FullName
$copy = Join-Path $dir $source.Name
Copy-Item -LiteralPath $source.FullName -Destination $copy
foreach ($file in $root.files.file) {
    $name = $file.name
    if ([IO.Path]::GetFileName($name) -cne $name -or $name -in '.', '..') { throw "Invalid input name $name" }
    Copy-Item -LiteralPath (Join-Path $source.DirectoryName $name) -Destination $dir
}
New-Item -ItemType Directory -Path "$dir\out" | Out-Null
$arguments = "--threads $Threads --report-file ""$dir\report.json"" ""$copy"""
$timer = [Diagnostics.Stopwatch]::StartNew()
$start = New-Object Diagnostics.ProcessStartInfo($exe, $arguments)
$start.UseShellExecute = $false
$start.CreateNoWindow = $true
$process = [Diagnostics.Process]::Start($start)
$peak = 0L
while (!$process.WaitForExit(200)) {
    $process.Refresh()
    if (!$process.HasExited) { $peak = [Math]::Max($peak, $process.PeakWorkingSet64) }
}
$timer.Stop()
if ($process.ExitCode -ne 0) { throw "CLI exited with $($process.ExitCode), see $dir\report.json" }
$info = Start-Process -FilePath $exe -ArgumentList "--project-info ""$copy""" -WindowStyle Hidden -Wait -PassThru -RedirectStandardOutput "$dir\info.json" -RedirectStandardError "$dir\info-errors.log"
if ($info.ExitCode -ne 0 -or !(Get-Item "$dir\info.json").Length) { throw "Project info failed, see $dir\info-errors.log" }
$images = @(Get-ChildItem -LiteralPath "$dir\out" -File -Filter '*.tif' | Sort-Object Name)
if ($images.Count -ne @($root.pages.page).Count) { throw "Unexpected output count $($images.Count)" }
$images | ForEach-Object {
    [pscustomobject]@{ Name = $_.Name; Bytes = $_.Length; SHA256 = (Get-FileHash -LiteralPath $_.FullName).Hash }
} | Export-Csv "$dir\images.csv" -NoTypeInformation -Encoding UTF8
[pscustomobject]@{
    Seconds = $timer.Elapsed.TotalSeconds
    PeakWorkingSetBytes = $peak
    Threads = $Threads
    Pages = $images.Count
    CliHash = (Get-FileHash -LiteralPath $exe).Hash
} | ConvertTo-Json | Tee-Object -FilePath "$dir\metrics.json"
