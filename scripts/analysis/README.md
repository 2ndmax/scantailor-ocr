# Analysis runs

Start the Windows menu from the repository root with `.\scripts\analysis\run.ps1`.
It shows each tool's readiness, the last log time and the options for individual runs.
Runs 12–17 start in PowerShell and build inside Ubuntu 26.04 on WSL.

* Choose a number or a list such as `02,09,14,15`.
* `W` runs ready Windows static checks (01–07), `L` runs ready WSL checks (12–17),
  `M` merges existing results and `Q` quits.
* For a list or a menu group, choose the clang-tidy and Clazy checks, fuzz targets
  and minutes per target, and Valgrind mode for the selected runs up front.
  Enter accepts the displayed default. Review the plan and confirm once to start
  all runs. Pressing `Q` during selection or declining the plan cancels the entire
  batch before the first run. See [Console output](#console-output) for progress and exit codes.
* For automation use script names without the extension with `-Run`. The `-Group` values
  are `windows-static`, `windows-runtime` (08–11), `windows`, `wsl` and `all`. A named
  group selects all its entries, including ones whose prerequisites are missing.
  Use `-Yes` to accept defaults without prompts.

```powershell
.\scripts\analysis\run.ps1 -Run msvc-analyze,clang-tidy -Merge -Yes
.\scripts\analysis\run.ps1 -Group wsl -Merge -Yes
.\scripts\analysis\run.ps1 -Merge -OutDir D:\analysis-results -Yes
```

Logs and reports go to `results\` unless you pass `-OutDir`. See the [scripts guide](../README.md)
for setup and the separate [output regression check](../../TESTING.md). The latter takes
a project and a fresh run directory and is independent of the menu.

## Overview

| Run | Script | What it does | Build folder | Output in `results\` |
|---|---|---|---|---|
| – | `run.ps1` | menu, groups and individual runs | – | – |
| 01 | `windows\msvc-analyze.ps1` | MSVC, C++17, `/W4 /analyze`, full build incl. tests and tools | `build-analysis` | `01-msvc-analyze.log`, `01-msvc-analyze-sarif\` |
| 02 | `windows\clang-tidy.ps1` | clang-tidy with `.clang-tidy` | uses `build-analysis` | `02-clang-tidy.log`, `02-clang-tidy-fixes\*.yaml` |
| 03 | `windows\cppcheck.ps1` | cppcheck: error, warning, performance, portability | uses `build-analysis` | `03-cppcheck.xml`, `03-cppcheck.log` |
| 04 | `windows\edg.ps1` | the EDG C++ front end (`scripts\setup\tasks\edg.ps1`) | uses `build-analysis` | `04-edg.log` |
| 05 | `windows\msvc-cxx20.ps1` | MSVC, `/W4`, **C++20** instead of C++17 | `build-cxx20` | `05-msvc-cxx20.log` |
| 06 | `windows\msvc-zc-preprocessor.ps1` | MSVC, `/W4`, **`/Zc:preprocessor`** | `build-zc-preprocessor` | `06-msvc-zc-preprocessor.log` |
| 07 | `windows\clang-cl.ps1` | **clang-cl** instead of cl.exe, `/W4` | `build-clang-cl` | `07-clang-cl.log` |
| 08 | `windows\sanitizers.ps1` | clang-cl with **UBSan + ASan**; runs tests and dev tools | `build-ubsan` | `08-ubsan-build.log`, `08-ubsan-tests.log`, `08-ubsan-tools.log` |
| 09 | `windows\fuzz.ps1` | MSVC with **libFuzzer + ASan**; runs the fuzz targets of `src/fuzz` | `build-fuzz` | `09-fuzz.log`, `09-fuzz-build.log`, `09-fuzz\<target>\` |
| 10 | `windows\appverifier.ps1` | the tests under **Application Verifier** (administrator) | `build-appverif` | `10-appverif-tests.log`, `10-appverif\<program>.xml` |
| 11 | `windows\mcp.ps1` | Python MCP server checks | – | `11-mcp.log` |
| 12 | `wsl\gcc.ps1` | **GCC** in WSL: strict warnings, optional `-fanalyzer`, **UBSan + ASan** + `_GLIBCXX_ASSERTIONS`; runs tests | `~/scantailor-ocr-build/gcc-*` | `12-gcc-warnings.log`, `12-gcc-analyzer.log`, `12-gcc-sanitizers-build.log`, `12-gcc-tests.log` |
| 13 | `wsl\tsan.ps1` | **ThreadSanitizer (TSan)** in WSL: data races & deadlocks across all tests | `~/scantailor-ocr-build/gcc-tsan` | `13-tsan-build.log`, `13-tsan-tests.log` |
| 14 | `wsl\clazy.ps1` | **Clazy** in WSL: [Qt 6 check profiles](#14--clazy) | `~/scantailor-ocr-build/clazy` | `14-clazy.log` |
| 15 | `wsl\valgrind.ps1` | **Valgrind Memcheck** in WSL: uninitialized reads & memory leaks on headless tests | `~/scantailor-ocr-build/gcc-valgrind` | `15-valgrind-build.log`, `15-valgrind-tests.log`, `15-valgrind\*.xml` |
| 16 | `wsl\coverage.ps1` | Clang/LLVM coverage in WSL | `~/scantailor-ocr-build/clang-coverage` | `16-coverage-build.log`, `16-coverage-tests.log`, `16-coverage.log`, `16-coverage-html\index.html` |
| 17 | `wsl\assertions.ps1` | GCC, optimized build with C/C++ assertions, all tests | `~/scantailor-ocr-build/gcc-assertions` | `17-assertions-build.log`, `17-assertions-tests.log` |
| M | `support\merge-findings.ps1` (via `run.ps1`) | merges the findings of all runs | – | `findings.csv`, `findings.md` |

Order: 02, 03 and 04 need the build folder of 01. 05 to 17 are independent of each other
and of 01. Use `M` after the checks to merge available results.

## Requirements

For Windows C++ runs (01–10), use `.\scripts\setup\setup.ps1 -Target windows`
for Visual Studio, its C++ tools and vcpkg, then `-Target analysis` for additional
tools. The launcher checks readiness. The merge script only reads existing results.

| Run | Needs in addition | Set up by `analysis.ps1` |
|---|---|---|
| 03 | cppcheck (on `PATH`, in `C:\Program Files\Cppcheck`, or `-Cppcheck <exe>`) | step 2, with winget |
| 04 | EDG and the Visual Studio component ".NET Framework 4.8.1 SDK" | step 1; step 3 starts `tasks\edg.ps1` ([below](#setting-up-edg-for-run-04)) |
| 07 | the Visual Studio component "C++ Clang Compiler for Windows" | step 1 |
| 08 | the Visual Studio components "C++ Clang Compiler for Windows" and "C++ AddressSanitizer" (it brings `stl_asan.lib`, which the MSVC standard library links under ASan) | step 1 |
| 09 | the Visual Studio component "C++ AddressSanitizer" (it brings libFuzzer and ASan of MSVC); no Clang compiler | step 1 |
| 10 | Application Verifier (comes with Windows 11), the debugger `cdb.exe` of the "Debugging Tools for Windows", administrator rights | step 5 opens the setup of the Windows SDK, where "Debugging Tools for Windows" is ticked by hand (the Visual Studio Installer cannot add it) |
| 11 | CLI executable and the Python environment in `tools\mcp\.venv` | `setup.ps1 -Target mcp` |
| 12–13 | Ubuntu 26.04, GCC and build dependencies | step 4 opens WSL setup |
| 14–15 | Clazy and Valgrind | WSL setup step 4 |
| 16 | Clang, compiler-rt, llvm-profdata and llvm-cov | WSL setup step 5 |
| 17 | Ubuntu 26.04, GCC and build dependencies | WSL setup step 3 |

## Running and build folders

### Console output

The status line shows the current step, elapsed time and, for builds, diagnostic counts.
Ninja can finish without printing the last counter. The display rounds percentages down
and keeps linking steps visible. A successful build ends with an explicit completion
message. The log retains the counters Ninja actually printed.

After one or more runs, the summary lists each script's status, elapsed time and exit code,
including the optional merge. Read the separate lines for technical failures, known diagnostics
and failed tests. For example, a test failure in TSan remains visible after a successful Clazy
run. A completed run can still have warnings or findings. Check the logs for details.

The exit code of `run.ps1` combines all selected runs.

* `0` means all scripts completed successfully, including EDG with only the verified Qt diagnostic.
* `1` with `completed with findings` means CTest flagged test programs or Valgrind returned 42
  for findings. A sanitizer can cause a nonzero program exit even when every assertion passes.
  The CTest count refers to test programs, not individual assertions or sanitizer reports.
  If a script also fails technically or is aborted, the result says `technical failure or abort`
  and the summary names the affected runs.
* `2` means fuzz reported open findings and no run returned a failure that takes precedence.

For a new batch, start `run.ps1` again after updating the scripts so the menu and the runs use
the same version.

### Build folders

Windows builds normally use their own `build-*` directories. For runs that request
a fresh build, `-Yes` only permits removal of an existing CMake build directory named
`build-*` directly under the repository root. WSL builds use subdirectories of
`~/scantailor-ocr-build` in Linux. Rebuilding can replace these directories.

The launcher forwards `-SkipBuild` to 08, 10, 12, 13, 15, 16 and 17. To reuse a fuzz
build, pass `-SkipBuild` directly to `windows\fuzz.ps1`. Run 09 otherwise builds
incrementally and uses embedded MSVC debug information for RelWithDebInfo. If the
toolchain changes (for example after a Visual Studio or vcpkg update) and the
cached configuration becomes incompatible, reconfigure `build-fuzz` (or use a
fresh `-BuildDir`).

Keep build folders on a short path: with MSVC, the generated Qt files exceed the Windows
limit of 260 characters in deep folders (errors C1083, C1258). Runs 12–17 build in the Linux file
system of WSL instead, which is much faster there than a folder on the Windows drives.

## The runs

### 01 – MSVC code analysis

A full MSVC build (C++17, `/W4`) with the compiler's static code analysis
(`ENABLE_CODE_ANALYSIS=ON`, `/analyze`), including the tests and the dev tools. The analysis
results are also written as SARIF files, one per source file. Its build folder
`build-analysis` is used by 02, 03 and 04.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\msvc-analyze.ps1

### 02 – clang-tidy

clang-tidy with the repository's `.clang-tidy` over all sources in `src\` without the tests and
generated files. Besides the log, the diagnostics are written as YAML per source file (only for
files that have any).

When started without `-Extended`, `-ExtraChecks` or `-Yes`, the script asks whether to run only
the standard checks of `.clang-tidy` or the extended set, which adds 14 curated bug-pattern and
clarity checks on top of `.clang-tidy` in the same pass. `-Extended` selects the extended set
directly, `-ExtraChecks` appends arbitrary check patterns (comma-separated or as an array), and
`-Yes` runs the standard set without asking unless `-Extended` or `-ExtraChecks` is given.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\clang-tidy.ps1
    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\clang-tidy.ps1 -Extended

### 03 – cppcheck

cppcheck over the same files as 02, with the severities error, warning, performance and
portability. The vcpkg include paths are removed, so cppcheck doesn't analyze Boost and Qt; it
knows their APIs from `--library=qt,boost`. The findings are in `03-cppcheck.xml`; the log only
holds the progress output. `-Only <file>` checks a single source file as a trial, without a log.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\cppcheck.ps1

### 04 – EDG C++ front end

[EDG](https://edgcpp.org) is a third C++ front end besides MSVC and Clang (it was used, for
example, by Visual Studio's IntelliSense). It parses and checks every file of 02 like a
compiler, without generating code. It has to be set up once, see below; then:

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\edg.ps1

The include paths and macros are those of `build-analysis`. The project's MSVC switches are
emulated (`/std:c++17`, `/permissive-`, `/Zc:__cplusplus`, the version of `cl.exe`): the headers
of the MSVC standard library and of Windows use Microsoft extensions such as `__int64`, and EDG's
strict standard mode (`--strict`) can't be combined with the emulation. `-Files <regex>` checks
only some files, `-Suppress <numbers>` hides diagnostics, `-Remarks` adds EDG's remarks.

What to expect in the output:

- **#161 "unrecognized #pragma"** at every `Q_OBJECT`: Qt's macro contains
  `__pragma(warning(...))`, and EDG doesn't know MSVC's `warning` pragma. Harmless and hidden
  by default (`-Suppress` defaults to 161; `-Suppress @()` shows it).
- **#2422 in `QtCore\qrunnable.h`** (`constexpr QRunnable() noexcept = default` in a class with
  virtual functions): EDG rejects this in C++17, MSVC accepts it. It is a finding in Qt; it makes
  the files that include the header fail (Ninja exit code 2), but EDG checks them to the end.
  Run 04 keeps the Ninja code in the log and returns success only for this known failure
  when the entire selection was checked. It verifies the source list, the failed jobs and
  their per-file diagnostics. Missing jobs, other errors or incomplete output still fail.
- Qt, vcpkg, the standard library and the Windows SDK are system headers (`--sys_include`):
  EDG reports fewer warnings there, but not none. Warnings in templates that the project
  instantiates still appear, e.g. in Boost (#1444 deprecated `std::allocator` members, #940
  missing return statement).

#### Setting up EDG for run 04

Needed once, and again for a newer EDG:

    powershell -ExecutionPolicy Bypass -File scripts\setup\tasks\edg.ps1

It checks the requirements (among them Python 3.6 or later; the one vcpkg downloads is enough),
clones EDG and [Berkeley SoftFloat 3](https://github.com/ucb-bar/berkeley-softfloat-3), which
EDG needs on Windows for its floating-point arithmetic, builds both, sets `EDG_ROOT` for your
user account and checks the result. The steps are described at
the top of the script. Without `EDG_ROOT`, `windows\edg.ps1` takes `-EdgDir <folder>`.

### 05 – MSVC with C++20

A full MSVC build with `/W4` and C++20 instead of C++17, without `/analyze`, so its warnings can
be compared with the C4xxx warnings of 01. As the project sets `CMAKE_CXX_STANDARD 17` as a
normal variable, C++20 is switched on through `support\std-cxx20.cmake`.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\msvc-cxx20.ps1

### 06 – MSVC with the conforming preprocessor

Like 05, but C++17 with the standard-conforming preprocessor `/Zc:preprocessor`.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\msvc-zc-preprocessor.ps1

### 07 – clang-cl

A full build with clang-cl instead of `cl.exe`, at the same warning level (`/W4`, which is
`-Wall -Wextra` in clang-cl). clang-cl uses the MSVC ABI, so the vcpkg libraries are used
unchanged.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\clang-cl.ps1

### 08 – Sanitizers

A clang-cl build with UndefinedBehaviorSanitizer and AddressSanitizer, which then runs
`foundation_tests`, `math_tests`, `imageproc_tests`, `core_tests` and `qt_tests`
(`dewarping_tests` and the `cli_*` tests are not run) and, with `-Images <folder>`, lets
`binarization_compare` and `color_detect` process real scans (the other dev tools are not run).
The comments at the top of the script explain its unusual setup and a known limitation: ASan
reports an error inside Qt at the startup of programs loading `Qt6Widgets.dll`.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\sanitizers.ps1 -Images D:\scans

Because of that startup error, a test program that printed nothing and failed with one of its
signs is started again, at most three times; the reports of the discarded starts stay in the
log. A crash or a timeout is never retried, as it may be a finding. A test program whose output
still holds no test summary is marked `# NOT RUN:` in the log, and the merge step names it in
`findings.md`.

Two kinds of reports are known to be harmless; the code is not changed for them:

- ASan `bad-free` in Qt's `qarraydata.cpp`: the startup error described above.
  `Qt6Widgets.dll` allocated the memory before ASan hooked the allocator.
- UBSan `insufficient-object-size` ("member call on address ... with insufficient space for an
  object of type `QNonConstOverload<...>`") at `qOverload<...>(&Class::signal)` calls, e.g. in
  `filters/output/ui/OptionsWidget.cpp`, `filters/page_layout/ui/OptionsWidget.cpp`,
  `TiffCompressionPanel.cpp` and `qt_tests/tst_core_qt.cpp`. `QOverload` (`qoverload.h`)
  derives from the two empty bases `QConstOverload` and `QNonConstOverload`; in the MSVC ABI
  the second empty base sits at offset 1 of the 1-byte object, so UBSan's size check for that
  base fails (the reported address is odd). Its `operator()` only returns the member-function
  pointer it is given and never reads `*this`, so nothing invalid is accessed.

### 09 – Fuzzing

Builds the fuzz targets of `src/fuzz` (`-DBUILD_FUZZERS=ON`: all of the project's code with
AddressSanitizer and the coverage instrumentation of libFuzzer, without the program and the
tests) and runs the chosen ones. A fuzz target feeds generated input to one part of the
program and keeps the inputs that reach new code:

| Target | Reads | Seeds in `src/fuzz/corpus` |
|---|---|---|
| `fuzz_image_metadata` | page sizes and resolutions of TIFF, JPEG, PNG, JPEG 2000 | `images` |
| `fuzz_image_loader` | the pixels of those images, also as thumbnails | `images` |
| `fuzz_project_reader` | project files, without the filter settings | `project`, `project.dict` |
| `fuzz_filter_params` | the per-page settings of the filters | `filter_params`, `filter_params.dict` |
| `fuzz_image_processing` | small pages built from the input, processed by binarization, despeckling, Deskew, Split Pages, Select Content, automatic dewarping, the color processing of the Output step and its automatic color mode | `processing` (generated: 96 x 72 pixel pages with lines of text, also curved) |
| `fuzz_profile_reader` | profile files with the default parameters of new pages | `profile`, `profile.dict` |
| `fuzz_page_output` | a whole page through the Output step (`OutputGenerator`), with the settings and zones of a project file | `page_output`, `page_output.dict` |
| `fuzz_project_geometry` | the page geometry that the settings of a project file give, from Fix Orientation to the output resolution, without an image | `geometry`, `geometry.dict` |
| `fuzz_pdf_export` | the PDF export of a page: small images of every kind, stored with each compression and with a text layer | `pdf_export` (generated: one file per kind of image and compression) |
| `fuzz_project_edit_applier` | `--apply` JSON edit files applied to a project session, with JSON roundtrip checks | `edit_applier`, `edit_applier.dict` |
| `fuzz_imageproc_diff` | differential `imageproc` checks (`seedFillGray` vs slow, padded strides, binary vs gray) | `imageproc_diff` |
| `fuzz_text_and_relink` | OCR text outputs (XML/ALTO escaping), `ProjectRelinker`, and `SmartFilenameOrdering` | `text_and_relink` |
| `fuzz_imageproc_extra` | `SubtractBackground`, `Posterizer`, and `ImageCombination` | `imageproc_extra` |
| `fuzz_image_encoders` | `PdfImageEncoder` (G4, JBIG2, JPEG, JP2, Flate), TIFF roundtrip, and `GrayscaleHistogram` | `image_encoders` |
| `fuzz_cli_and_specs` | CLI format lists, `PageSpec` validation/resolution, and `TessdataDownloader` SHA-1 | `cli_and_specs`, `cli_and_specs.dict` |
| `fuzz_preview_renderer` | `PreviewRenderer` step overlays, step-name parsing, and contact sheets (incl. `ImageSizeLimit` checks) | `preview_renderer` |

Besides crashes, some targets count broken promises of the code as findings, e.g. output of the
wrong size or a PDF whose cross-reference table misses its objects. The top of each target's
source file in `src/fuzz` describes its input and what it checks.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\fuzz.ps1

Without parameters, the script asks which targets to run (each with the size of its corpus and
its open findings) and for how long each (5, 10, 30 or 60 minutes, or another time; Enter takes
10), shows the total time and asks before it starts; Q in either question ends the script.
`-Only` and `-Minutes` skip the respective question, `-Yes` both (then all targets, 10 minutes
each):

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\fuzz.ps1 -Only fuzz_image_loader -Minutes 5 -SkipBuild

The next run reuses inputs from the previous corpus. Compare `ft` (libFuzzer features)
and the number of new findings in the summaries to decide which targets to run longer.

Per target, `results\09-fuzz\<target>\` holds `corpus\` (the inputs found so far; the next run
continues from them), `findings\` (the inputs that made the target fail: `crash-*`, `oom-*`,
`timeout-*`) and `fuzz.log` (the output of the last run). `09-fuzz.log` has a summary per
target. The script replays saved findings so that the merge step can include the
reports. A timeout or memory limit can depend on the machine. Check a finding before
removing its input. To reproduce one from the repository root, replace the example
filename with the actual saved name.

    build-fuzz\fuzz_image_loader.exe -rss_limit_mb=2048 scripts\analysis\results\09-fuzz\fuzz_image_loader\findings\oom-...

Limits: an input that takes longer than 20 seconds or more memory than `-RssLimitMb` (default
2048 MB) counts as a finding. The image targets skip pages over 16 megapixels: a few bytes can
claim an image up to the size limit of the program, whose decoding takes gigabytes; such sizes
are covered by the tests of the size limit. Qt and the vcpkg libraries are DLLs and not
instrumented: the fuzzer sees no coverage inside them and ASan checks no accesses there.

### 10 – Application Verifier

A full MSVC build (RelWithDebInfo, in `build-appverif`), then `foundation_tests`, `math_tests`,
`imageproc_tests`, `core_tests` and `qt_tests` (`dewarping_tests` and `cli_*` are not run)
run under the debugger `cdb` with the "Basics" checks of Application Verifier: full page heap,
handles, locks and SRW locks, memory, TLS, exceptions, thread pool, and leaks when a DLL is
unloaded. Unlike the sanitizers of run 08, they also check the DLLs not built here (Qt,
Tesseract, Leptonica, libtiff ...), and they find misused handles and locks, which ASan does
not. Application Verifier and ASan exclude each other, hence the normal MSVC build.

Application Verifier keeps its settings per program name in the registry, so the run needs a
PowerShell **run as administrator**. The script deletes the settings of every program it ran,
also when it stops with an error; after an interrupted run, `-Reset` deletes them without running
anything. The tests take much longer than without the checks (full page heap).

    powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\appverifier.ps1 -Images D:\scans

A verifier stop is written to the log with its stack (`# VERIFIER BREAK`), and the program goes
on; any other stop of the debugger (a crash, an unhandled exception) is written with its stack
(`# DEBUGGER STOP`) and ends the program. The binary logs of Application Verifier are exported
to `results\10-appverif\<program>.xml`. `-Images` also runs `binarization_compare` and
`color_detect` on real scans (`10-appverif-tools.log`; the other dev tools are not run).
`-LowResource` adds fault injection for the tests of the command line tool in `core_tests`
(`10-appverif-lowres.log`): 2 % of the heap allocations and file operations fail at random, so
failed tests are expected there and differ between runs; the findings are the verifier stops and
crashes. The stacks of Windows' own DLLs come from Microsoft's symbol server (cached in
`build-appverif\symbols`), unless `_NT_SYMBOL_PATH` is set. A program that timed out or ended
with an exit code other than 0 is named by the merge step under "Timed out or failed" in `findings.md`,
as it may hold a finding without a verifier stop. The `# End:` line is written once, when the
whole run has finished; without it, the merge step shows the log as not finished.

### 11 – MCP server

Checks the Python server with Ruff, mypy when installed and pytest against the CLI.
With pytest-cov installed the log also includes missing lines. Use
`.\scripts\analysis\windows\mcp.ps1 -Cli D:\build\scantailor-ocr-cli.exe` to select
a particular executable. See the [server guide](../../tools/mcp/README.md).

### 12 – GCC in WSL

By default, builds the project twice with GCC in WSL (Ubuntu 26.04), from the sources in this repository:

- with strict warnings: `ENABLE_CODE_ANALYSIS=ON` (`-Wall -Wextra -Wshadow=local -Wconversion`) and
  the warnings only GCC has (`-Wnull-dereference`, `-Wduplicated-cond`,
  `-Wduplicated-branches`, `-Wlogical-op`);
- with UndefinedBehaviorSanitizer, AddressSanitizer and `-D_GLIBCXX_ASSERTIONS`, which makes the
  GCC standard library check indexes and iterators; then all tests run with `ctest -V`.

What it adds to the other runs: a second compiler with its own warnings, a second standard
library (libstdc++ instead of the one of MSVC), and UBSan with all its checks, which MSVC lacks
and which clang-cl has only in part on Windows. It checks the Linux code paths, not the code
under `#ifdef _WIN32`. A failed check of the standard library stops its test program; ASan
then reports the abort with a stack trace.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\wsl\gcc.ps1

Add `-WithAnalyzer` directly to `wsl\gcc.ps1` for a separate, single-job `-fanalyzer`
build without tests in `gcc-analyzer`. It writes `12-gcc-analyzer.log`.

The builds go to `~/scantailor-ocr-build/gcc-warnings` and `gcc-sanitizers` in WSL and are
deleted first when left from an earlier run; `-SkipBuild` reuses the second one and only runs
the tests. The script limits parallel compilation according to the memory available to WSL.
Set up with `scripts\setup\tasks\wsl.ps1` (WSL, Ubuntu, the packages of
`scripts\setup\support\ubuntu-packages.txt`). If Windows itself runs in a virtual machine, its
host must allow nested virtualization for WSL 2.

### 13 – ThreadSanitizer

Runs the GCC ThreadSanitizer build through CTest to find data races and lock-order
problems. Inspect `13-tsan-tests.log` for the thread stacks.

The TSan report count and the CTest result measure different things. One test can produce
many reports. Runs 12, 13, 16 and 17 show the CTest total, passed, failed and skipped counts
and the native exit code. The runner classifies code 8 as failed tests only when CTest also
reported how many tests failed. Without that summary, check the log for an execution error.

Ubuntu 26.04's GCC runtime misses the `pthread_clockjoin_np` calls used by Qt.
Reusing a thread ID can then abort TSan in `ThreadRegistry`. Run 13 builds
`wsl/support/tsan_clockjoin_shim.c` without instrumentation and sets `LD_PRELOAD`
only for the checks, CTest and their child processes. The helper uses intercepted
join functions and delegates to a native interceptor when available. Translating
monotonic deadlines to wall time means a clock adjustment can change a timeout.

Even with `-SkipBuild`, the script rebuilds the helper and an instrumented probe.
It checks repeated joins, then uses a relaxed atomic flag to let the worker
write first without synchronizing the conflicting accesses. It requires a data race report and
exit code 66. The expected report stays out of the analysis results. A failed
check stops the run before CTest and writes `13-tsan-check-failure.txt` in the
results directory. Once all self-checks pass, the script removes this file
before starting CTest, even if the tests later report failures.

When GCC's runtime includes the [upstream fix](https://github.com/llvm/llvm-project/commit/60cd43d2cecff2b9ca9bf6c45bccadb878f545d7),
repeat both checks and the full suite without the preload. Once verified, remove
the helper and its build step, keeping the runtime checks.

### 14 – Clazy

Choose a profile before starting a single run or a batch. For unattended runs,
pass the switches below directly to `wsl\clazy.ps1` with `-Yes`.

| Menu | Switch | Checks |
|---|---|---|
| 1 Standard | none | Levels 0 and 1. This is also the default for `run.ps1 -Run clazy -Yes`. |
| 2 Extended | `-Extended` | Levels 0–2 except `qstring-allocations` and `function-args-by-value`. |
| 3 Full | `-Level2` | Levels 0–2 including both high-volume checks. |

All three profiles exclude `non-pod-global-static` (Boost.Test registration)
and `qstring-ref` (the suggested API was removed in Qt 6). Use `-Checks` to
replace the entire list. Compare runs with the same `CLAZY_CHECKS` header.

### 15 – Valgrind Memcheck

Checks memory accesses and leaks. Run `wsl\valgrind.ps1` with `-TrackOrigins` to
trace uninitialized values or `-IncludeQtTests` to include the offscreen Qt tests.
Only the Memcheck runs set `QT_ENABLE_REGEXP_JIT=0`. Qt then uses interpreted
regular expressions because the JIT produced invalid reads under Valgrind
in the PDF export and path tests. This run does not exercise the JIT itself.
Memcheck reports definite, indirect and possible leaks in the XML files under
`15-valgrind\`. All three kinds count toward exit code 42. The merge script
lists test programs with nonzero exit codes under "Timed out or failed" in
`findings.md`, even when the command failed before writing XML.

The first technical failure takes precedence over exit code 42 across parallel
suites and test programs. The console names missing XML reports and reports
without a `FINISHED` marker. In either case the script returns 1 if the process
reported only success or findings. Counts from incomplete runs are partial.

The first counter identifies the current test program. For Boost, `Cases` counts finished
test cases. The latest start or finish appears alongside it. Parallel runs also show
completed suites. For example, `Suites 42/76 | Cases 318/594` means 42 suites have ended
and 318 cases have finished across all workers. The percentage measures completed cases.
Individual cases can take very different amounts of time. A new test name leaves both counters
visible. For Qt, `Functions started` counts entries into test functions listed by
`-functions`, excluding setup and cleanup. An unknown total appears as `?`. The per-program
findings and exit code follow the progress line.

### 16 – LLVM coverage

Collects profiles from CTest and combines them with `llvm-profdata`. Open
`16-coverage-html\index.html` for annotated sources or read `16-coverage.log` for
the text report. During a batch the console shows just the line coverage percentage
and the HTML path. The final summary shows totals, missed counts and coverage for
regions, functions, lines and, when available, branches. Running `wsl\coverage.ps1`
directly prints the table at the end of that run. The merged Markdown report includes
a coverage summary.

### 17 – Assertions

Run `.\scripts\analysis\run.ps1 -Run assertions -Yes` to rebuild `gcc-assertions` from
scratch and run all CTest tests with the [Linux CI assertion settings](../../TESTING.md#testing-with-assertions).
Use `-SkipBuild` only to repeat tests on the existing binaries. Source changes require a rebuild.
The test log contains the full CTest output. Merging extracts failed assertions with their source locations.

### M – Merging the results

Started via `M` in the menu or `-Merge` on `run.ps1` (implemented in `support\merge-findings.ps1`).
Reads the output of the runs (all that exist) and writes the distinct findings to
`findings.csv` (all of them) and `findings.md` (review decisions followed by open findings
by tool, file and line). The [review catalog](reviewed-findings.md) records false positives
and accepted findings. Filter the CSV by `Status` to see which entries need review.

All open rows keep `Status=Review`. The Markdown summary breaks down open
findings in `src/` by the same four values as the CSV column `ReviewKind`.

| ReviewKind | What to check |
|---|---|
| New | No unique catalog match. Inspect the finding, including any ambiguous matches or file renames. |
| Changed | A decision exists at this location. Check the named source or dependency, the diagnostic, caller path, reporting log or configuration against that decision. |
| Moved | The same diagnostic may have moved to another line in this file. Compare the old and new locations before updating the catalog. |
| Incomplete | A required log, clean revision or Git history is missing or could not be verified. Restore the evidence or rerun the affected analysis. |

For example, a run with only MSVC 01 can leave a decision requiring 01, 05
and 06 incomplete. `ReviewReason` lists all missing logs. The file tables
show the reason for reopening and the earlier decision. In the CSV, use
`PreviousReviewId`, `PreviousDecision`, `PreviousSite` and `PreviousReason`
for that history. The original `ReviewId`, `ReviewedOn` and `Reason` fields
remain reserved for decisions that still apply.

A move requires a single matching catalog site and a single destination
with the same tool, check and file. Every occurrence must match the recorded
messages, logs and caller restrictions. The original line must be absent
from the findings for that check. A possible move never closes a finding.
If the catalog is unavailable, the merger has no history and shows open
findings as New.

For GCC `-Wnull-dereference`, the Markdown report and the CSV `Callers` column
show inlined locations from the immediate caller outwards. A `>` separates
frames and a `|` separates distinct paths in the CSV. For a decision scoped
to callers, a new, incomplete or missing path reopens the entire row.
Changes to any recorded caller file also reopen it.

A finding is one combination of tool, check, file and line; repeats are
merged (a diagnostic in a header appears once per source file that includes it) and the runs
that reported them are listed. Frequent, mostly harmless checks
(unreferenced parameters, `size_t` conversions, GCC's `-Wconversion` and `-Wfloat-conversion`)
are only counted in `findings.md`. `-OutDir` reads the
output from another folder than `results\`. Needs neither Visual Studio nor any of the tools.

    powershell -ExecutionPolicy Bypass -File scripts\analysis\run.ps1 -Merge

## Notes

`/permissive-`, `/Zc:__cplusplus` and `/utf-8` are set by the Qt 6 targets in every MSVC and
clang-cl build.
