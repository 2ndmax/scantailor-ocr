# Prefer the current menu number. Older results stay readable without moving user files.
function Resolve-AnalysisResult([string]$Directory, [string]$Name) {
    $path = Join-Path $Directory $Name
    if (Test-Path -LiteralPath $path) { return $path }

    $previous = switch -Regex ($Name) {
        '^08-ubsan'    { '09' }
        '^09-fuzz'     { '10' }
        '^10-appverif' { '12' }
        '^11-mcp'      { '17' }
        '^12-gcc'      { '08' }
    }
    if ($previous) {
        $legacy = Join-Path $Directory ($previous + $Name.Substring(2))
        if (Test-Path -LiteralPath $legacy) { return $legacy }
    }
    return $path
}
