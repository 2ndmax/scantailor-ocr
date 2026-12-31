# Run in an x64 MSVC developer shell with clang-cl on PATH, as a separate PowerShell process.
param([string]$VcpkgRoot = $env:VCPKG_ROOT)
$ErrorActionPreference = 'Stop'
$dir = New-Item -ItemType Directory -Path (Join-Path ([IO.Path]::GetTempPath()) ("empty-base-" + [guid]::NewGuid()))
Push-Location $dir.FullName
try {
    $runtime = & clang-cl /clang:-print-resource-dir
    if ($LASTEXITCODE) { throw 'Cannot find the clang runtime' }
    $env:PATH = "$runtime\lib\windows;$env:PATH"
    $env:UBSAN_OPTIONS = 'report_error_type=1:halt_on_error=0'
    $env:ASAN_OPTIONS = 'detect_leaks=0'
    foreach ($type in 'QNonConstOverload<>', 'NonConstOverload<>') {
        $flags = @()
        if ($type -eq 'QNonConstOverload<>') { $flags = @('/DUSE_QT', "/I$VcpkgRoot\installed\x64-windows\include\Qt6") }
        & clang-cl /nologo '-fsanitize=address,undefined' '-fsanitize-recover=address' /EHsc /Zi /O2 /Ob1 /DNDEBUG /std:c++17 /MD @flags "$PSScriptRoot\qt-empty-base.cpp"
        if ($LASTEXITCODE) { throw "Compilation failed for $type" }
        $output = & .\qt-empty-base.exe 2>&1 | Out-String
        $errors = @($output -split '\r?\n' -match 'runtime error:')
        if ($LASTEXITCODE -or $errors.Count -ne 1 -or
            !$errors[0].Contains("with insufficient space for an object of type '$type'") -or
            !$output.Contains('SUMMARY: UndefinedBehaviorSanitizer: insufficient-object-size')) {
            throw "Recheck the qt-empty-base decision for $type. Exit $LASTEXITCODE. $output"
        }
        Write-Host $errors[0]
    }
} finally {
    Pop-Location
    Remove-Item -LiteralPath $dir.FullName -Recurse -Force
}
