<#
.SYNOPSIS
  Shared helpers for the WSL analysis runs in scripts\analysis\wsl\. Dot-sourced after
  ..\support\common.ps1.
#>

function Initialize-WslContext([switch]$RequireAnalysisTools, [switch]$RequireCoverageTools) {
    if (-not (Test-UbuntuPackages)) {
        throw "WSL build packages are not set up: scripts\setup\setup.ps1 -Group wsl installs WSL, $WslDistro and the build packages."
    }
    if ($RequireAnalysisTools -and -not (Test-UbuntuAnalysisPackages)) {
        $missing = (Get-MissingUbuntuAnalysisPackages) -join ', '
        throw "WSL analysis tools missing ($missing): run scripts\setup\setup.ps1 -Run wsl-analysis."
    }
    if ($RequireCoverageTools -and -not (Test-UbuntuCoveragePackages)) {
        $missing = (Get-MissingUbuntuCoveragePackages) -join ', '
        throw "WSL coverage tools missing ($missing): run scripts\setup\setup.ps1 -Run wsl-coverage."
    }

    $wslHome = (Get-WslOutput "-d $WslDistro --exec printenv HOME").Lines | Select-Object -First 1
    # The build directories are deleted with rm -rf before each build: only below a plain home folder.
    if ($wslHome -notmatch '^(/home/[A-Za-z0-9._-]+|/root)$') {
        throw "No home folder found in $WslDistro (got '$wslHome')."
    }
    $cores = [int]((Get-WslOutput "-d $WslDistro --exec nproc").Lines | Select-Object -First 1)
    $memKb = [long](((Get-WslOutput "-d $WslDistro --exec grep MemTotal /proc/meminfo").Lines | Select-Object -First 1) -replace '\D', '')
    $jobs = [math]::Max(1, [math]::Min($cores, [int][math]::Floor($memKb / 1.5MB)))
    $source = ConvertTo-WslPath $Root

    return [pscustomobject]@{
        Home      = $wslHome
        BuildBase = "$wslHome/scantailor-ocr-build"
        Source    = $source
        Cores     = $cores
        MemGb     = [math]::Round($memKb / 1MB, 1)
        Jobs      = $jobs
        WslCmd    = "`"$WslExe`" -d $WslDistro --exec"
    }
}

function Get-WslHeader($Ctx, [string]$CompilerCmd = 'g++ --version') {
    return @(
        "# Compiler: $((Get-WslOutput "-d $WslDistro --exec $CompilerCmd").Lines | Select-Object -First 1)"
        "# $((Get-WslOutput "-d $WslDistro --exec cmake --version").Lines | Select-Object -First 1)"
        "# ninja $((Get-WslOutput "-d $WslDistro --exec ninja --version").Lines | Select-Object -First 1)"
        "# Linux: $WslDistro in WSL; sources: $($Ctx.Source)"
        "# Compile jobs: $($Ctx.Jobs) ($($Ctx.Cores) cores, $($Ctx.MemGb) GB memory in WSL)"
    )
}

# Configures and builds a fresh build directory in WSL; returns the exit code of the failing step or 0.
function Invoke-WslBuild {
    param(
        [Parameter(Mandatory)]$Ctx,
        [Parameter(Mandatory)][string]$Log,
        [Parameter(Mandatory)][string]$BuildDir,
        [string]$CxxFlags = '',
        [string]$ExtraCmake = '',
        [string]$LdFlags = '',
        [string]$ExtraEnv = '',
        [string]$BuildTargets = '',
        [switch]$DisableAslr,
        [int]$MaxJobs = 0
    )
    [void](Get-WslOutput "-d $WslDistro --exec rm -rf `"$BuildDir`"")
    $envParts = @()
    if ($CxxFlags) { $envParts += "`"CFLAGS=$CxxFlags`" `"CXXFLAGS=$CxxFlags`"" }
    if ($LdFlags)  { $envParts += "`"LDFLAGS=$LdFlags`"" }
    if ($ExtraEnv) { $envParts += $ExtraEnv }
    $envPrefix = if ($envParts.Count) { 'env ' + ($envParts -join ' ') + ' ' } else { '' }
    $buildEnvPrefix = if ($ExtraEnv) { "env $ExtraEnv " } else { '' }
    $aslrPrefix = if ($DisableAslr) { 'setarch x86_64 -R ' } else { '' }
    $effectiveJobs = if ($MaxJobs -gt 0) { [math]::Min($Ctx.Jobs, $MaxJobs) } else { $Ctx.Jobs }

    $cfg = "$($Ctx.WslCmd) ${aslrPrefix}${envPrefix}cmake -S `"$($Ctx.Source)`" -B `"$BuildDir`" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo " +
           "-DBUILD_TESTS=ON -DBUILD_DEV_TOOLS=ON $ExtraCmake"
    $targetArg = if ($BuildTargets) { "--target $BuildTargets " } else { '' }
    $build = "$($Ctx.WslCmd) ${aslrPrefix}${buildEnvPrefix}cmake --build `"$BuildDir`" ${targetArg}-- -k 0 -j $effectiveJobs"

    Add-LogLine $Log "# Configure: $cfg`r`n"
    $rc = Invoke-Streamed $cfg $Log 'Configuring with CMake'
    Add-LogLine $Log "`r`n# Configure exit code: $rc"
    if ($rc -eq 0) {
        Add-LogLine $Log "# Build: $build`r`n"
        $rc = Invoke-Streamed $build $Log 'Building'
        Add-LogLine $Log "`r`n# Build exit code: $rc (non-zero if any build step failed)"
    }
    Add-LogLine $Log "# End: $(Get-Stamp)"
    return $rc
}
