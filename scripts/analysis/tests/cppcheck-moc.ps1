# Run with Windows PowerShell 5.1 or PowerShell 7 on a machine with cppcheck and the VS build tools.
$ErrorActionPreference = 'Stop'
$shell = (Get-Process -Id $PID).Path
$temp = Join-Path ([IO.Path]::GetTempPath()) ('scantailor-moc-' + [guid]::NewGuid().ToString('N'))
$oldVcpkg = $env:VCPKG_ROOT
$oldSupport = $env:SCANTAILOR_MOC_TEST_SUPPORT
try {
    $env:VCPKG_ROOT = "$temp\vcpkg"
    $qt = "$env:VCPKG_ROOT\installed\x64-windows\include\Qt6\QtCore"
    $analysis = "$temp\scripts\analysis"
    New-Item -ItemType Directory -Path $qt, "$temp\src", "$analysis\support", "$analysis\windows" | Out-Null
    $env:SCANTAILOR_MOC_TEST_SUPPORT = "$PSScriptRoot\..\support\common.ps1"
    Set-Content "$analysis\support\common.ps1" -Encoding ASCII -Value @'
. $env:SCANTAILOR_MOC_TEST_SUPPORT
$Root = $BuildDir
'@
    Copy-Item "$PSScriptRoot\..\windows\cppcheck.ps1" "$analysis\windows"

    $file = "$temp\src\probe.cpp"
    Set-Content -LiteralPath $file -Encoding ASCII -Value '#include "probe.moc"'
    Set-Content -LiteralPath "$temp\src\probe.moc" -Encoding ASCII -Value @'
#if !defined(Q_MOC_OUTPUT_REVISION)
#error missing revision
#elif Q_MOC_OUTPUT_REVISION != 123
#error incompatible revision
#endif
'@
    $entry = @{ directory = $temp; file = $file; command = "cl.exe -DQT_CORE_LIB -external:I`"$qt`" /c `"$file`"" }
    ConvertTo-Json -InputObject @($entry) | Set-Content "$temp\compile_commands.json" -Encoding UTF8

    # cppcheck can return zero even when preprocessing fails. Check the XML on both runs.
    foreach ($revision in 123, 124) {
        Set-Content "$qt\qtmetamacros.h" "#define Q_MOC_OUTPUT_REVISION $revision" -Encoding ASCII
        $out = "$temp\results-$revision"
        & $shell -NoProfile -ExecutionPolicy Bypass -File "$analysis\windows\cppcheck.ps1" -BuildDir $temp -OutDir $out -Only $file
        if ($LASTEXITCODE) { throw "cppcheck failed with exit code $LASTEXITCODE." }
        [xml]$xml = Get-Content -LiteralPath "$out\03-cppcheck.xml" -Raw
        $errors = $xml.SelectNodes('/results/errors/error')
        if ($revision -eq 123) {
            if ($errors.Count) { throw "Matching revision rejected: $($errors[0].msg)" }
        } elseif ($errors.Count -ne 1 -or $errors[0].msg -notmatch 'incompatible revision') {
            throw 'The mismatch between the Qt headers and the generated moc was not detected.'
        }
    }
} finally {
    $env:SCANTAILOR_MOC_TEST_SUPPORT = $oldSupport
    $env:VCPKG_ROOT = $oldVcpkg
    if ((Test-Path -LiteralPath $temp) -and (Resolve-Path -LiteralPath $temp).Path -eq $temp) {
        Remove-Item -LiteralPath $temp -Recurse -Force
    }
}
