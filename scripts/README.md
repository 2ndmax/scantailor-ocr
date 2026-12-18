# Scripts

PowerShell scripts for setting up a Windows machine, checking the code and packaging a release.
None of them is needed to build the program by hand as [BUILDING.md](../BUILDING.md) describes.
They run in Windows PowerShell 5.1 or PowerShell 7, from any folder:

    powershell -ExecutionPolicy Bypass -File scripts\<folder>\<script>.ps1

| Folder | What it holds |
|---|---|
| `setup\` | Sets up the machine, in numbered steps (see below). Logs go to `setup\logs\`. |
| `analysis\` | The analysis runs: compilers, analysis tools, sanitizers, fuzzing, Application Verifier. See [analysis/README.md](analysis/README.md). |
| `overview\run.ps1` | Menu for the overview runs: the code as a graph (graphify), class and sequence diagrams (clang-uml) and the targets of the build (`cmake --graphviz`). See [overview/README.md](overview/README.md). |
| `release\` | `package-windows.ps1` builds the portable Windows ZIP from a finished Release build (see [BUILDING.md](../BUILDING.md)). |
| `support\` | Helpers the scripts share (finding Visual Studio and vcpkg, the logs); not run on their own. |

In `scripts\release\`, `fetch-dtwain.ps1` and `fetch-nlohmann-json.ps1` download the
pinned DTWAIN library and nlohmann/json v3.12.0 header into `build\dtwain` and `build\nlohmann_json`
for Windows TWAIN scanner builds.

`analysis\windows\output-regression.ps1` compares rendered TIFFs and output settings
against a reference run. See [TESTING.md](../TESTING.md) for examples.

## Setup

Start `scripts\setup\setup.ps1` for the central menu and status overview across all areas (or pass
`-Target windows|analysis|edg|wsl|overview|mcp` to jump directly). Each script can also be run on
its own:

| Script | Sets up | Needed for |
|---|---|---|
| `setup.ps1` | central menu and status overview for all setup tasks below (`-Target windows\|analysis\|edg\|wsl\|overview\|mcp`) | everything |
| `tasks\windows.ps1` | Visual Studio, Git and the GitHub CLI, vcpkg and its packages, `VCPKG_ROOT`, the first build | the build |
| `tasks\analysis.ps1` | Windows analysis tools (Clang, ASan/Fuzzer, cppcheck, cdb); opens `tasks\edg.ps1` and `tasks\wsl.ps1` | the analysis runs |
| `tasks\edg.ps1` | the EDG C++ front end, with `EDG_ROOT` | analysis run 04 (`windows\edg.ps1`) |
| `tasks\wsl.ps1` | WSL with Ubuntu 24.04, GCC/Qt build packages, Clazy and Valgrind | WSL analysis runs (`wsl\*.ps1`) |
| `tasks\overview.ps1` | uv, graphify, clang-uml and optionally Graphviz, and optionally `/graphify` for Claude Code | the overview runs |
| `tasks\mcp.ps1` | uv, the MCP server in `tools\mcp` and its entry in Claude Code, Claude Desktop and Antigravity; needs the CLI from `tasks\windows.ps1` | the MCP server ([tools/mcp/README.md](../tools/mcp/README.md)) |

Each setup script shows its steps in a menu; each step can be run on its own, 0 runs all of them,
and a step skips what is already there.

## Common behavior

- **Help:** every script describes itself and its parameters at its top, also shown by
  `Get-Help scripts\<folder>\<script>.ps1 -Detailed`.
- **Asking first:** the scripts say what they will do and ask before they start. `-Yes` starts
  right away; for the setup scripts it goes with `-Steps <numbers>`, which runs steps without
  the menu.
- **Folders:** the packaging (`package-windows.ps1`), overview runs 02–03 and the Windows-build
  analysis runs (`01`, `05`–`07`, `09`, `10`, `12`) take `-VcpkgRoot` (default: the variable
  `VCPKG_ROOT`) and `-BuildDir` (default: `build` for the packaging, a `build-*` folder of its
  own for each run); analysis runs `02`–`04` also take `-BuildDir` (default: `build-analysis`).
  Analysis runs and all overview runs take `-OutDir` for their output
  (`merge-findings.ps1` takes `-AnalysisDir`; `package-windows.ps1` takes `-OutputDir`).
- **Right after a setup:** a setup and the runs can follow each other in the same window. A
  window keeps the environment it was opened with, so the scripts take what a setup added from
  the user account (`PATH`, `VCPKG_ROOT`, the folders of uv) and look for the tools in the
  folders their setup installs them to.
- **Logs:** every log starts with `# ...` header lines (commit, tool versions, full command lines)
  and ends with the exit codes.
