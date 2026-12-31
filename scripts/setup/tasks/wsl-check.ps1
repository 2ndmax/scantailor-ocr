<#
.SYNOPSIS
  Setup 14: Verify GCC (C++20 UBSan/ASan & TSan), Clazy, Valgrind and Clang/LLVM in WSL.

.DESCRIPTION
  Compiles and runs two small C++20 test programs in Ubuntu-26.04 under WSL to verify GCC with
  UBSan + ASan and GCC with ThreadSanitizer (under setarch x86_64 -R), and prints versions of
  optional Clazy, Valgrind, Clang and llvm-cov if installed.

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\wsl-check.ps1

.PARAMETER LogDir
  Where the log goes. Default: scripts\setup\logs.

.PARAMETER Yes
  Accepted for uniform runner invocation (this check is non-destructive and needs no prompts).
#>
param(
    [string]$LogDir = '',
    [switch]$Yes
)
. "$PSScriptRoot\..\..\support\common.ps1"
. "$PSScriptRoot\..\support\setup-common.ps1"
if ($LogDir) { $script:LogDir = $LogDir }
$Unattended = [bool]$Yes
$AssumeYes = [bool]$Yes
$log = Join-Path $script:LogDir '14-wsl-check.log'
$checkDir = Join-Path $script:LogDir '14-wsl-check'
New-Log $log 'setup 14: Verify WSL GCC and Linux analysis tools' -KeepPrevious

$ok = $false
try {
    if (-not (Test-UbuntuPackages $UbuntuSetupPackages)) {
        Write-Host 'The build packages are missing: run setup step 11 (wsl-build) first.' -ForegroundColor Red
    } else {
        Write-Host ((Get-WslOutput "-d $WslDistro --exec g++ --version").Lines | Select-Object -First 1)
        New-Item -ItemType Directory -Force $checkDir | Out-Null
        # Run without arguments, argc is 1: the addition overflows, which UBSan must report.
        [IO.File]::WriteAllText("$checkDir\check.cpp", (@(
            '#include <climits>'
            'int main(int argc, char**) {'
            '  int x = INT_MAX;'
            '  x += argc;'
            '  return x < 0 ? 1 : 0;'
            '}'
        ) -join "`n") + "`n", $Utf8)
        $inCheckDir = "`"$WslExe`" -d $WslDistro --cd `"$checkDir`" --exec"
        $build = "$inCheckDir g++ -std=c++20 -g -fsanitize=address,undefined -fno-sanitize-recover=all check.cpp -o check"
        if ((Invoke-Shown $build $log) -eq 0) {
            Add-LogLine $log "# $(Get-Stamp) $inCheckDir ./check"
            $result = Get-WslOutput "-d $WslDistro --cd `"$checkDir`" --exec ./check"
            $result.Lines | ForEach-Object { Add-LogLine $log $_ }
            Add-LogLine $log "# Exit code: $($result.Code)"
            if (($result.Code -eq 0) -or -not ($result.Lines -match 'runtime error: signed integer overflow')) {
                $result.Lines | ForEach-Object { Write-Host $_ }
                Write-Host 'UBSan did not report the overflow.' -ForegroundColor Red
            } else {
                Write-Host 'GCC with UBSan and ASan works.'
                # Match the per-process ASLR setting used by the TSan analysis run.
                [IO.File]::WriteAllText("$checkDir\check_tsan.cpp", "int main() { return 0; }`n", $Utf8)
                if ((Invoke-Shown "$inCheckDir g++ -std=c++20 -g -fsanitize=thread check_tsan.cpp -o check_tsan" $log) -eq 0) {
                    Add-LogLine $log "# $(Get-Stamp) $inCheckDir setarch x86_64 -R ./check_tsan"
                    $tsanRes = Get-WslOutput "-d $WslDistro --cd `"$checkDir`" --exec setarch x86_64 -R ./check_tsan"
                    $tsanRes.Lines | ForEach-Object { Add-LogLine $log $_ }
                    Add-LogLine $log "# Exit code: $($tsanRes.Code)"
                    if ($tsanRes.Code -ne 0) {
                        $tsanRes.Lines | ForEach-Object { Write-Host $_ }
                        Write-Host 'TSan test binary failed to run.' -ForegroundColor Red
                    } else {
                        Write-Host 'GCC with ThreadSanitizer works.'
                        if (Test-UbuntuAnalysisPackages) {
                            $clazyVer = (Get-WslOutput "-d $WslDistro --exec clazy --version").Lines | Select-Object -First 1
                            $vgVer = (Get-WslOutput "-d $WslDistro --exec valgrind --version").Lines | Select-Object -First 1
                            Write-Host "Clazy:    $clazyVer"
                            Write-Host "Valgrind: $vgVer"
                        } else {
                            Write-Host 'Optional analysis tools (clazy, valgrind) not installed yet (step 12 wsl-analysis).' -ForegroundColor Yellow
                        }
                        if (Test-UbuntuCoveragePackages) {
                            $clangVer = (Get-WslOutput "-d $WslDistro --exec clang++ --version").Lines | Select-Object -First 1
                            $covVer = (Get-WslOutput "-d $WslDistro --exec llvm-cov --version").Lines | Select-Object -First 1
                            Write-Host "Clang:    $clangVer"
                            Write-Host "llvm-cov: $covVer"
                        } else {
                            Write-Host 'Optional coverage tools (clang, libclang-rt-dev, llvm) not installed yet (step 13 wsl-coverage).' -ForegroundColor Yellow
                        }
                        $ok = $true
                    }
                }
            }
        }
    }
} finally {
    Add-LogLine $log "# End: $(Get-Stamp)"
}
if ($ok) { exit 0 } else { exit 1 }
