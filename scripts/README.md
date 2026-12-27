# Scripts

Open PowerShell in the repository root. The menus work in Windows PowerShell 5.1 and
PowerShell 7. If script execution is restricted, start a menu with
`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\setup\setup.ps1`.

| Start command | Purpose | Logs and reports |
|---|---|---|
| `.\scripts\setup\setup.ps1` | Install or check build tools, analysis tools and integrations | `setup\logs\` |
| `.\scripts\analysis\run.ps1` | Run [Windows and WSL checks](analysis/README.md) and merge findings | `analysis\results\` |
| `.\scripts\overview\run.ps1` | Generate [code, class and build graphs](overview/README.md) | `overview\results\` and `graphify-out\` at the repository root |

The menus show the available choices indented below each entry. Numbers are local to
each menu. For example, setup 05 installs the overview tools, while analysis 05 builds
with C++20. Numbered logs use the number from the menu that launched the task.

## Setup

Start `scripts\setup\setup.ps1` for the central menu and status overview across all areas (or pass
`-Target windows|analysis|edg|wsl|overview|mcp` to jump directly). Each script can also be run on
its own.

| No. | Script under `setup\` | Purpose |
|---|---|---|
| 01 | `tasks\windows.ps1` | Visual Studio, Git, GitHub CLI, vcpkg, `VCPKG_ROOT` and the first build |
| 02 | `tasks\analysis.ps1` | Clang, ASan, libFuzzer, cppcheck and cdb, with links to EDG and WSL setup |
| 03 | `tasks\edg.ps1` | EDG C++ front end, SoftFloat and `EDG_ROOT` for analysis 04 |
| 04 | `tasks\wsl.ps1` | Ubuntu 26.04, GCC, Qt, DEB and AppImage build dependencies (step 3), Clazy, Valgrind and LLVM coverage tools for analysis 12–16 |
| 05 | `tasks\overview.ps1` | uv, graphify and clang-uml, with optional Graphviz and Claude Code integration |
| 06 | `tasks\mcp.ps1` | uv, the [MCP server](../tools/mcp/README.md) and client registration. Build the CLI first. |

Select a step inside a task or use `0` for its regular steps. Where shown, `9` displays
status separately. In PowerShell, pass an array to `-Steps` to select several steps.

```powershell
.\scripts\setup\setup.ps1 -Target overview
.\scripts\setup\setup.ps1 -Target wsl -Steps 3,4,5,6
```

## Standalone scripts

* `release\fetch-dtwain.ps1` and `release\fetch-nlohmann-json.ps1` prepare the Windows
  TWAIN dependencies in `build\dtwain` and `build\nlohmann_json`. The release workflow
  runs both before configuring CMake.
* `release\package-windows.ps1` packages a finished Windows build as a portable ZIP.
  See [BUILDING.md](../BUILDING.md) for the build and packaging commands.
* `analysis\windows\output-regression.ps1` compares TIFF hashes and output settings
  against a reference run. See [TESTING.md](../TESTING.md) for examples.
* `support\` contains helpers shared by the scripts.

## Running from scripts

Use `Get-Help .\scripts\analysis\run.ps1 -Detailed` to inspect the launcher parameters.
For analysis, `-Run` takes task names. For overview it also accepts numbers. Both launchers
take `-OutDir` for results. Graphify always writes the graph itself to `graphify-out\`.

With `-Yes`, selected runs proceed without the usual confirmation. Some analysis runs
replace their build directory. Check the [build folder rules](analysis/README.md#running-and-build-folders)
before automating them. Setup forwards `-Yes` with `-Target` and `-Steps`.
