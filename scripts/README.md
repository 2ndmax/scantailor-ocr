# Scripts

Open PowerShell in the repository root. The menus work in Windows PowerShell 5.1 and
PowerShell 7. If script execution is restricted, start a menu with
`powershell -NoProfile -ExecutionPolicy Bypass -File scripts\setup\setup.ps1`.

| Start command | Purpose | Logs and reports |
|---|---|---|
| `.\scripts\setup\setup.ps1` | Install or check build tools, analysis tools and integrations | `setup\logs\` |
| `.\scripts\analysis\run.ps1` | Run [Windows and WSL checks](analysis/README.md) and merge findings | `analysis\results\` |
| `.\scripts\overview\run.ps1` | Generate [code, class and build graphs](overview/README.md) | `overview\results\` and `graphify-out\` at the repository root |

The menus show available options indented below each entry. Numbers are local to
each menu. For example, setup `05` installs the Visual Studio analysis components, while
analysis `05` builds with `/Zc:preprocessor`. Numbered logs use the number from the menu
that launched the task.

## Setup

Start `scripts\setup\setup.ps1` for the single-level setup menu covering all 20 steps (`01`–`20`)
grouped by area, with `[done]` / `[missing]` / `[check]` status and last log timestamps. Every
step under `scripts\setup\tasks\` can also be run on its own.

| Group (`-Group` / menu key) | Steps | Purpose |
|---|---|---|
| `windows` (`W`) | `01 vs`, `02 git`, `03 vcpkg`, `04 build` | Visual Studio, Git & `gh`, vcpkg & `VCPKG_ROOT`, and the Release build (+ optional tessdata/tests) |
| `analysis` (`A`) | `05 vs-analysis`, `06 cppcheck`, `08 cdb` | Clang, ASan, libFuzzer, `.NET 4.8.1 SDK`, cppcheck, and `cdb` debugger |
| `edg` | `07 edg` | Optional EDG C++ front end, SoftFloat, `EDG_ROOT` and C++20 verification for analysis `04` |
| `wsl` (`L`) | `09 wsl`, `10 ubuntu`, `11 wsl-build`, `12 wsl-analysis`, `13 wsl-coverage`, `14 wsl-check` | WSL, Ubuntu 26.04, GCC/Qt/DEB/AppImage packages (`11`), Clazy & Valgrind (`12`), Clang & LLVM coverage (`13`), and verification (`14`) for analysis `11`–`16` |
| `overview` (`O`) | `15 uv`, `16 graphify`, `17 clang-uml`, `18 graphviz` | `uv` (>= 0.13.9) and `UV_*_DIR`, graphify (+ optional Claude Code skill), clang-uml, and optional Graphviz |
| `mcp` (`M`) | `15 uv`, `19 mcp-server`, `20 mcp-clients` | `uv`, [MCP server](../tools/mcp/README.md) (`uv sync` + CLI check), and AI client registration |

Press `S` in the menu (or pass `-Status`) for detailed tool versions, analysis run readiness,
WSL packages, and MCP client entries. For multiple steps, choose options up front and confirm
once.

```powershell
.\scripts\setup\setup.ps1 -Status
.\scripts\setup\setup.ps1 -Group overview
.\scripts\setup\setup.ps1 -Run wsl-build,wsl-analysis,wsl-coverage,wsl-check -Yes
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

Use `Get-Help .\scripts\setup\setup.ps1 -Detailed` or `Get-Help .\scripts\analysis\run.ps1 -Detailed`
to inspect launcher parameters. For analysis, `-Run` takes task names; for setup and overview it
accepts both names and numbers. Analysis and overview take `-OutDir` for results (`setup.ps1` takes
`-LogDir`). Graphify always writes the graph itself to `graphify-out\`.

With `-Yes`, selected runs proceed without the usual confirmation. Some analysis runs
replace their build directory. Check the [build folder rules](analysis/README.md#running-and-build-folders)
before automating them. `setup.ps1` also accepts `-Latest` to select the newest releases for steps
that otherwise install tested versions (`edg`, `graphify`, `clang-uml`, `graphviz`).
