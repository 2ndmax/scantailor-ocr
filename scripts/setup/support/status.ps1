<#
.SYNOPSIS
  Detailed readiness and tool version overview for ScanTailor OCR on Windows.

.DESCRIPTION
  Invoked by scripts\setup\setup.ps1 (menu choice S or -Status). Reports readiness of the
  analysis runs, installed tool versions and paths, WSL package sets, overview tools, and
  MCP server / client entries.

    powershell -ExecutionPolicy Bypass -File scripts\setup\setup.ps1 -Status
#>
param(
    [string]$Cli = ''
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\setup-common.ps1"

Write-Host ''
Write-Host 'ScanTailor OCR - Tool Versions & Readiness' -ForegroundColor Cyan

# --- Analysis runs readiness ------------------------------------------------------------------
$vsNote = 'Visual Studio with C++ tools (01 vs)'
$msvc = if ($Vs) { 'ready' } else { "missing: $vsNote" }
$tidy = if (-not $Vs) { "missing: $vsNote" }
        elseif (Test-Path "$LlvmBin\clang-tidy.exe") { 'ready' }
        else { 'missing: clang-tidy in Visual Studio (update Visual Studio)' }
$cppcheck = if (Find-Cppcheck) { 'ready' } else { 'missing: cppcheck (06 cppcheck)' }
$edgMissing = @()
if (-not (Test-NetSdk)) { $edgMissing += '.NET Framework 4.8.1 SDK (05 vs-analysis)' }
if (-not (Get-Cpfe)) { $edgMissing += 'EDG (07 edg)' }
$edg = if ($edgMissing) { "missing: $($edgMissing -join ', ')" } else { 'ready' }
$clang = if (Test-ClangCl) { 'ready' } else { 'missing: C++ Clang Compiler for Windows (05 vs-analysis)' }
$sanitizers = if (Test-Sanitizers) { 'ready' }
              elseif (-not (Test-ClangRuntime)) { $clang }
              else { 'missing: C++ AddressSanitizer (05 vs-analysis)' }
$fuzzing = if (-not $Vs) { "missing: $vsNote" }
           elseif (Test-MsvcFuzzer) { 'ready' }
           else { 'missing: C++ AddressSanitizer (05 vs-analysis)' }
$verifier = if (-not (Find-AppVerif)) { 'missing: Application Verifier (Windows SDK)' }
            elseif (Find-Cdb) { 'ready' }
            else { 'missing: cdb (08 cdb)' }
$wslBuild = if (Test-UbuntuPackages) { 'ready' }
            elseif (Test-WslDistro) { "missing: build packages in $WslDistro (11 wsl-build)" }
            elseif (Test-Wsl) { "missing: $WslDistro in WSL (10 ubuntu)" }
            else { 'missing: WSL (09 wsl)' }
$wslTools = if ((Test-UbuntuPackages) -and (Test-UbuntuAnalysisPackages)) { 'ready' }
            elseif (-not (Test-UbuntuPackages)) { $wslBuild }
            else { "missing: clazy/valgrind in $WslDistro (12 wsl-analysis)" }
$wslCov = if ((Test-UbuntuPackages) -and (Test-UbuntuCoveragePackages)) { 'ready' }
          elseif (-not (Test-UbuntuPackages)) { $wslBuild }
          else { "missing: clang/llvm in $WslDistro (13 wsl-coverage)" }
$hasVcpkg = [bool]($env:VCPKG_ROOT -and (Test-Path $env:VCPKG_ROOT))
$vcpkg = if ($hasVcpkg) { 'ready' } else { 'missing: VCPKG_ROOT (03 vcpkg)' }

Write-Host ''
Write-Host 'Analysis runs and what they need:' -ForegroundColor DarkCyan
Write-Host "  MSVC (analyze, /Zc)         $msvc"
Write-Host "  clang-tidy                  $tidy"
Write-Host "  cppcheck                    $cppcheck"
Write-Host "  EDG                         $edg"
Write-Host "  clang-cl                    $clang"
Write-Host "  sanitizers (Windows)        $sanitizers"
Write-Host "  fuzzing (Windows)           $fuzzing"
Write-Host "  Application Verifier        $verifier"
Write-Host "  GCC, assertions & TSan      $wslBuild"
Write-Host "  Clazy & Valgrind (WSL)      $wslTools"
Write-Host "  Code coverage (WSL)         $wslCov"
Write-Host "  vcpkg (Windows builds)      $vcpkg"

# --- Windows build & analysis tools -----------------------------------------------------------
Write-Host ''
Write-Host 'Windows build & analysis tools:' -ForegroundColor DarkCyan
$tools = @(
    @{ Name = 'Visual Studio'; Path = $Vs
       Version = { & "$vswhereDir\vswhere.exe" -path $Vs -property catalog_productDisplayVersion } }
    @{ Name = 'MSVC toolset'
       Path = $(if ($Vs) { Get-ChildItem "$Vs\VC\Tools\MSVC" -Directory -ErrorAction SilentlyContinue |
                          Sort-Object { [version]$_.Name } | Select-Object -Last 1 -ExpandProperty FullName })
       Version = { Split-Path $path -Leaf } }
    @{ Name = 'Git'; Path = $(if (Get-Command git -ErrorAction SilentlyContinue) { (Get-Command git).Source })
       Version = { Get-ToolVersion $path } }
    @{ Name = 'GitHub CLI (gh)'; Path = $(if (Get-Command gh -ErrorAction SilentlyContinue) { (Get-Command gh).Source })
       Version = { Get-ToolVersion $path } }
    @{ Name = 'LLVM (clang-cl, tidy)'; Path = $(if (Test-ClangCl) { $LlvmBin })
       Version = { (Get-Item "$path\clang-cl.exe").VersionInfo.ProductVersion } }
    @{ Name = 'cppcheck'; Path = (Find-Cppcheck)
       Version = { (Get-Item $path).VersionInfo.ProductVersion } }
    @{ Name = 'EDG'; Path = $(if (Get-Cpfe) { $env:EDG_ROOT }) }
    @{ Name = 'cdb'; Path = (Find-Cdb)
       Version = { (Get-Item $path).VersionInfo.ProductVersion } }
    @{ Name = 'Application Verifier'; Path = (Find-AppVerif)
       Version = { (Get-Item $path).VersionInfo.ProductVersion } }
    @{ Name = 'vcpkg'; Path = $(if ($hasVcpkg) { $env:VCPKG_ROOT }) }
)
foreach ($t in $tools) {
    $path = $t.Path
    $version = if ($path -and $t.Version) { "$(& $t.Version)".Trim() } else { '' }
    if (-not $path) { $path = '-' }
    Write-Host ('  {0,-24} {1,-16} {2}' -f $t.Name, $version, $path)
}

# --- WSL & Linux packages ---------------------------------------------------------------------
Write-Host ''
Write-Host "WSL & Linux tools ($WslDistro):" -ForegroundColor DarkCyan
if (Test-Wsl) {
    Write-Host "  WSL                      installed ($((Get-WslOutput '--version').Lines | Select-Object -First 1))"
} else {
    Write-Host '  WSL                      missing (09 wsl)'
}
if (Test-WslDistro) {
    Write-Host ("  {0,-24} installed" -f $WslDistro)
} else {
    Write-Host ("  {0,-24} missing (10 ubuntu)" -f $WslDistro)
}
$missingBuild = @(Get-MissingUbuntuPackages $UbuntuSetupPackages)
if (-not $missingBuild.Count) {
    Write-Host '  Build packages           installed'
} else {
    Write-Host "  Build packages           $($missingBuild.Count) of $($UbuntuSetupPackages.Count) missing (11 wsl-build)"
}
$missingTools = @(Get-MissingUbuntuAnalysisPackages)
if (-not $missingTools.Count) {
    Write-Host '  Analysis tools           installed (clazy, valgrind)'
} else {
    Write-Host "  Analysis tools           missing: $($missingTools -join ', ') (12 wsl-analysis)"
}
$missingCov = @(Get-MissingUbuntuCoveragePackages)
if (-not $missingCov.Count) {
    Write-Host '  Coverage tools           installed (clang, libclang-rt-dev, llvm)'
} else {
    Write-Host "  Coverage tools           missing: $($missingCov -join ', ') (13 wsl-coverage)"
}

# --- Python / uv & Overview tools -------------------------------------------------------------
Write-Host ''
Write-Host 'Python / uv & overview tools (tested version in parentheses):' -ForegroundColor DarkCyan
$overviewTools = @(
    @{ Name = 'uv'; Path = (Find-Uv); Tested = ">= $UvMinVersion" }
    @{ Name = 'graphify'; Path = (Find-Graphify); Tested = $GraphifyVersion }
    @{ Name = 'clang-uml'; Path = (Find-ClangUml); Tested = $ClangUmlVersion }
    @{ Name = 'Graphviz'; Path = (Find-Graphviz); Tested = $GraphvizVersion; Arguments = '-V 2>&1' }
)
foreach ($t in $overviewTools) {
    $version = if (-not $t.Path) { '-' }
               elseif ($t.Arguments) { Get-ToolVersion $t.Path $t.Arguments }
               else { Get-ToolVersion $t.Path }
    $tested = if ($t.Tested) { "($($t.Tested))" } else { '' }
    $path = if ($t.Path) { $t.Path } else { '-' }
    Write-Host ('  {0,-12} {1,-10} {2,-12} {3}' -f $t.Name, $version, $tested, $path)
}
Write-Host "  UV_PYTHON_INSTALL_DIR = $([Environment]::GetEnvironmentVariable('UV_PYTHON_INSTALL_DIR', 'User'))"
Write-Host "  UV_TOOL_DIR           = $([Environment]::GetEnvironmentVariable('UV_TOOL_DIR', 'User'))"
$skill = if (Test-Path $ClaudeGraphifySkill) { $ClaudeGraphifySkill } else { 'not set up (16 graphify)' }
Write-Host "  /graphify for Claude Code: $skill"

# --- MCP server & AI clients ------------------------------------------------------------------
Write-Host ''
Write-Host 'MCP server & AI clients:' -ForegroundColor DarkCyan
$cliExe = Find-McpCli $Cli
$problem = Test-McpCli $cliExe
$cliState = if ($problem) { $problem } else { 'ok' }
Write-Host "  scantailor-ocr-cli       $cliState  $cliExe"
$serverState = if (Test-Path "$McpServerDir\.venv") { "installed in $McpServerDir\.venv" } else { 'not installed (19 mcp-server)' }
Write-Host "  Server                   $serverState"
$claude = Find-ClaudeCommand
if (-not $claude -and -not (Test-ClaudeApp)) {
    Write-Host '  Claude Code              not installed'
} else {
    $ccEntries = @(Get-ClaudeCodeEntries)
    if (-not $ccEntries.Count) { Write-Host "  Claude Code              none ($(Get-ClaudeCodeConfig))" }
    foreach ($e in $ccEntries) {
        $scope = if ($e.Scope -eq 'user') { 'all projects' } else { $e.Folder }
        Write-Host "  Claude Code              $scope, folders: $((Get-EntryRoots $e.Entry) -join '; ')"
    }
}
foreach ($client in @(@{ Name = 'Claude Desktop'; File = (Get-DesktopConfig) },
                      @{ Name = 'Antigravity';    File = (Get-AntigravityConfig) })) {
    if (-not $client.File) { Write-Host ('  {0,-24} not installed' -f $client.Name); continue }
    $entry = Get-McpEntry $client.File @('mcpServers', $McpServerName)
    if ($entry) { Write-Host ('  {0,-24} folders: {1}  ({2})' -f $client.Name, ((Get-EntryRoots $entry) -join '; '), $client.File) }
    else { Write-Host ('  {0,-24} none ({1})' -f $client.Name, $client.File) }
}
exit 0
