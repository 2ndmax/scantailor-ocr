# Testing guide (ScanTailor OCR)

## Running the tests

The tests are built by default (`BUILD_TESTS=ON`, see [BUILDING.md](BUILDING.md)). In the build
folder:

```bash
ctest --output-on-failure
```

Or run each test program on its own:

```bash
./core_tests --log_level=message
./foundation_tests --log_level=message
./math_tests --log_level=message
./imageproc_tests --log_level=message
./dewarping_tests --log_level=message
./qt_tests
```

`ctest` also runs the `cli_*` tests: they start the command line tool `scantailor-ocr-cli`. Most
check only its exit code, for `--version`, `--help`, starting without a Qt platform plugin
(`cli_no_platform_plugin`, with `QT_QPA_PLATFORM=nonexistent` and empty `QT_PLUGIN_PATH`), wrong
command lines and invalid option combinations (for creating a project with an existing project,
`--apply`, `--pages`, `--save-as`, `--no-save`, `--first-step`, `--insert-image`/`--remove-pages`,
`--relink`, `--render-preview`, etc.), and missing-project errors (exit code 2).
`cli_folder_export_formats_without_last_step` (`src/cli/cli_folder_export_test.cpp`) runs the
tool on a folder with a drawn page and reads its report: an export option without `--last-step`
has to lead the run to the export, a rule that lives in `main.cpp`. On Windows,
`cli_ctrl_break_cancels` (`src/cli/cli_ctrl_break_test.cpp`) starts the tool on a drawn page and
sends Ctrl+Break to verify that it cancels cleanly and saves the project. What the tool does is
tested in `core_tests` (`TestCommandLineRun`), among it that a project created from a folder
matches the one the app creates from it.

`ctest` also runs `core_base_link_check` and `step_include_check`. `core_base_link_check` checks
that `core_base`, `zones` and the steps' processing libraries link without `core` and without Qt
Widgets. `step_include_check` checks without building that a step includes only
headers of steps it links, directly or through other steps, and fails with the file and the
include otherwise. All steps share the include root `src/core/filters`, so neither the compiler
nor the linker would notice a step that includes a step before it in the chain (see
[BUILDING.md](BUILDING.md#libraries)). The allowed steps come from the steps'
`target_link_libraries`; the script is `cmake/CheckStepIncludes.cmake`. With
`-DBUILD_DEV_TOOLS=ON`, `ctest` also runs `binarization_viewer_tests`. It checks that the viewer
preserves existing data when the index is read-only and shows only current methods for cached pages.

The MCP server in `tools/mcp` has tests of its own, which `ctest` doesn't run. They start the
built command line tool, `build/scantailor-ocr-cli` or the file `SCANTAILOR_OCR_CLI` names, and
fail if there is none. The CI runs them on Linux and Windows against the command line tool built
in the same run. They need [uv](https://docs.astral.sh/uv/), which fetches Python and the
packages itself:

```bash
cd tools/mcp
uv run --locked pytest
uv run --locked ruff format --check .
uv run --locked ruff check .
```

On Windows, `qt_tests` writes nothing to the console; its results go to files with
`qt_tests -o results.txt,txt`. Each test class writes a file of its own, with its name appended,
e.g. `results_TestCoreQt.txt`. Test functions named on the command line run only in the class
that has them. Without a screen, as in the CI, set `QT_QPA_PLATFORM=offscreen` only together
with `QT_PLUGIN_PATH` pointing to the Qt plugins of vcpkg (`installed\x64-windows\Qt6\plugins`):
without the offscreen plugin, `qt_tests` hangs without a message.

## Testing with assertions

Linux CI runs CTest twice. The regular Release job also runs the MCP tests.
The second job uses `RelWithDebInfo` with `ENABLE_ASSERTIONS=ON` so that optimized
application code and tests both execute C and C++ `assert` checks. A failed
assertion stops that test program and fails the job. Other test programs can still run.

To reproduce the second job, use [WSL analysis run 17](scripts/analysis/README.md#17--assertions)
or run these commands from the repository root on Linux.

```bash
cmake -S . -B build-assertions -DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_ASSERTIONS=ON
cmake --build build-assertions --parallel
ctest --test-dir build-assertions --output-on-failure
```

## The test programs

The Boost.Test suites live as `Test*.cpp` files grouped by topic in each library's `tests`
folder (for example in `src/core/tests/`), and the Qt Test suites live as `tst_*_qt.cpp`
files in `src/qt_tests/`.

| Program | Sources | Tests |
|---|---|---|
| `core_tests` | `src/core/tests` | the filters, image reading and writing, project files, the export in all formats, the command line run (Boost.Test) |
| `foundation_tests` | `src/foundation/tests` | constants, geometry helpers, number formatting |
| `math_tests` | `src/math/tests` | automatic differentiation, functions, matrices, splines |
| `imageproc_tests` | `src/imageproc/tests` | binary images, binarization, morphology, scaling, transforms |
| `dewarping_tests` | `src/dewarping/tests` | the dewarping with invalid curves and grids, the tracing of text lines on drawn pages |
| `qt_tests` | `src/qt_tests` | widgets and steps of the user interface without opening windows, the end-to-end test, and the app against the command line tool (Qt Test) |

### End-to-end test (TestEndToEndQt)

Runs the whole processing chain without the user interface, the way the application does,
and checks properties of the result rather than pixels, so it holds across compilers and
systems. No image files are stored in the repository: the scans are drawn in the test.

- **Pages**: a text page turned by 1.5° with a dark border, a two-page spread with a dark
  gutter, and a page with a colored picture above black text.
- **Flow**: `ProjectPages::createNew` and `StageSequence::startNewProject` with the standard
  default parameters, so the profile and program settings of the computer play no role. First
  all images up to *Split Pages* (only then is it known which images hold two pages), then
  all pages up to *Output*, with `StageSequence::createTask` as in batch processing.
- **testAllSteps**: the spread is split at its gutter into 2 pages (4 in all), the skew angle
  is found within 0.2°, the content box matches the text block within 10 %, every page is
  output with the resolution of the default parameters, black-and-white output uses CCITT G4,
  every output page has 10 to 25 % dark pixels (neither empty nor with the dark border of the
  scan), and saving, loading and saving the project again gives the same file. It also
  checks the color mode detection (text page black and white, picture page mixed).
- **testColorOutputCompression**: a color page is written with the TIFF compression set in the
  project (JPEG) and exported to PDF as JPEG (`/Filter /DCTDecode`).
- **testMissingImage** and **testMissingImageAfterEarlierRun**: an image that cannot be loaded stops
  output with `LOAD_FAILED` (also after an earlier run, so stale output files are not left behind).
- **testOutputTooLarge** and **testSplitTooLarge**: an excessive output DPI reports
  `OUTPUT_TOO_LARGE` (naming `ImageSizeLimit::MAX_SIDE`) rather than failing unexpectedly,
  deterministically across thread counts (1 vs 4 threads) on a two-page spread.
- **testCancelWithoutThumbnails**: cancels `processAll` mid-output without thumbnails, keeps pages
  finished so far, and finishes the remaining pages when run again.
- **testPdfExport**: `StageSequence::pdfExportPages` and `ExportOptions::fromProject` build
  the PDF of the test project (no OCR). Checked: complete file (every entry of the
  cross-reference table points at its object), 4 pages in project order, page size from pixels
  and resolution, black-and-white compression as set in the project (JBIG2 by default,
  CCITT G4), a missing output file makes the export fail without touching an existing PDF, and
  changing a page in *Output* marks only that page with `isOutdated()` while keeping its
  existing output file.
- **testMixedSplitOutputMrcPdfAndAutoDewarping**: processes a mixed page with split output and auto
  dewarping and exports it to an MRC PDF (`/ImageMask true`).

It takes a few seconds. Text recognition is not checked, as the CI runners have no language
files.

Known limit: *Select Content* takes a smooth area without edges (such as a plain color
gradient) for background, so the picture on the test page is made of tiles.

### App against command line tool (TestMainWindowBatchCliQt)

Processes the same project once in the window of the app and once as the command line tool, and
compares the output. The two process pages in different ways: the app runs batch processing at
*Margins* and then at *Output*, one task per page up to that step; the tool runs
`StageSequence::processAll` in three passes over all pages, without thumbnails.

- **Pages**: the three drawn scans of the end-to-end test, in two folders, each with its own
  output folder and project file. One project for both wouldn't do: the second run would skip
  the pages already up to date.
- **Flow**: `MainWindow` opens the first project file and runs batch processing at *Margins*,
  then at *Output*; `CommandLineRun::run` processes the second one, without export.
- **Check**: the same 4 output files, byte for byte. The app runs with one processing thread,
  the tool with four, so this also checks that pages processed side by side give the same
  output.
- It waits for what the window shows (the list of steps enabled again), not for fixed times,
  and fails with a message if a dialog opens. It takes a few seconds.

## Writing tests

- When a bug fix needs a regression test, and what happens with a bug found by fuzzing: see
  [Tests in AGENTS.md](AGENTS.md#tests).
- Tests must not depend on the machine: no user settings, no files outside the test's own
  temporary folder, no image files in the repository (draw the pages in the test, as the
  end-to-end test does). A page the orientation detection decides on is drawn by
  `Tests::makeTextPage` in `src/core/tests/TestHelpers.h`: lines of bars with ascenders, as text
  can't be drawn without fonts.

## Developer tools

Built only with `-DBUILD_DEV_TOOLS=ON` (see [BUILDING.md](BUILDING.md)); the sources are in
`src/tools`. They are measuring aids, not tests: they never fail a test, they write results
for a person to judge. An invalid option or an image that can't be saved gives an exit code
other than 0. The top of each tool's `main.cpp` describes its options and output.

### binarization_compare

Compares Otsu, Sauvola, Wolf and EdgeDiv side by side in `index.html`. With `--colors`, it compares
text segmentation, posterization and K-Means color reduction on the same Otsu text mask.

The tool reuses a page when its file size, modification time and comparison settings match.
A changed executable also triggers recomputation. The viewer includes previously processed
pages in the same mode and hides methods that are no longer available. Image files from retired methods
remain on disk.

```bash
binarization_compare [--colors] <output folder> <image file or folder>...
```

### color_detect

Runs the color mode detection on a folder of scans and writes the verdicts with their evidence
to a CSV file, plus contact sheets. Raw scans of two-page spreads are cut in half first, unless
`--nosplit` is given.

```bash
color_detect <input folder> <output folder> [--nosplit] [--zones] [--mincolor=3] [--minpicture=10] [--only=<name part>] [--inset=<percent>]
```

### split_compare

Runs both methods of finding the split line of two-page spreads (Edges and Spine line) on a
folder of scans and writes one image per scan with the lines each method found, plus a summary
on stdout. With `--project`, only the files of the project, each with its rotation.

```bash
split_compare <input folder> <output folder> [--rotate=<0|90|180|270>] [--only=<name part>] [--project=<project file>]
```

### oblique_compare

Measures the automatic oblique (shear) detection on synthetic pages with a known angle: the
program's method (`deskew::Task::findObliqueAngle`, after `findDeskewAngle` as in the deskew step)
against the candidates in `Methods.h` (any straight text edge, stroke direction, both combined).
Each page is measured a second time moved by a fraction of a pixel, which shows how stable the
angle is. With `--images=<folder>` it measures real scans instead, as they are and with known
shears added, and shows each straightened by every method side by side.

```bash
oblique_compare <output folder> [--pages=<n>] [--seed=<n>] [--jobs=<n>]
oblique_compare <output folder> --images=<folder> [--jobs=<n>]
```

- `--pages`: number of pages of the fixed sample (default 243). Text amount, layout, alignment
  (justified, ragged right, centered) and resolution (150/300/600 dpi) go round in turn, every
  combination once in 81 pages. Random, the angles on no grid: rotation (±5°); shear 0° on one
  page in eight, 0° with a keystone (perspective, 1–6 %) on one, 0.1° to 1° on two, 1° to 4° on
  four; disturbance (none, noise, blur); Arial or Times New Roman; italics (none, some phrases, the
  whole page); running heads and page numbers; indented paragraphs; list items.
- `--seed`: start value of the pseudo-random sequence (default 20261026); the same seed always
  gives the same pages.
- `--jobs`: pages measured at the same time (default half of the cores, at most 6). A 600 dpi
  page needs several hundred megabytes.

The output folder (any folder outside the repository, e.g. `D:\oblique`) gets `report.html` (key
figures per group of pages, conclusions and images of the pages with the largest remaining shear
in `images/`), `results.csv` (one row per page and method) and `summary.txt`. With `--images` it
gets `real_scans.html`, `real_scans.txt` and `real_scans.csv` instead, with the images also in
`images/`.

### dewarp_compare

Measures the automatic dewarping methods of the output step (Auto and Trapezoid) on drawn pages
with a known distortion: six layouts (justified, ragged right, paragraphs, poem, short blocks)
with nine distortions (none, tilt, shear, converging lines, converging edges, both, curved, lines
running together at the spine, and those with converging lines).

```bash
dewarp_compare <output folder> [--seeds=<n>] [--jobs=<n>] [--only=<part of a case name>]
dewarp_compare <output folder> --images=<folder>
```

- `--seeds`: pages per case, each with other random line lengths and positions (default 10).
- `--jobs`: pages measured at the same time (default half of the cores, at most 6).
- `--only`: only the cases whose name contains this, e.g. `ragged-right` or `_trapezoid`.

The summary (stdout and `summary.txt`) has one row per case and method: the pages without a
model, and two errors in pixels before and after dewarping. "lines" is how far a point of a text
line is from the level of its line, "columns" how far it is from where an even horizontal scale
puts it. The last column counts the pages a model made worse. The worst page of each row is
written as an image with the model drawn on it. The measures and their limits are described at
the top of `src/tools/dewarp_compare/main.cpp`.

With `--images=<folder>` the distortion of a page is unknown, so the tool measures the traced text
lines of every image of the folder (pages as the output step gets them, e.g. output images written
without dewarping). Per page, stdout and `real-pages.txt` tell how far the left end, the right
end and the worst point of a line are off the straight middle part of the line (pixels at 200
dpi, median of the lines): on the page as it is, and after Auto, Trapezoid and "curved", the
curved path of Auto taken also with a page Auto holds for flat. A second row has the time for
tracing, for each model and for dewarping the image at 600 dpi. For each method the tool also
writes the page with the model drawn on it, the dewarped page, and the steps of the tracing that
show where the model comes from: the traced lines, the edges and the model among the lines. A
folder of 35 large scans takes about ten minutes.

### despeckle_compare

Measures the despeckling (`Despeckle.cpp`) and compares it before and after a change. Run a
command once with the old build and once with the new one, then compare.

```bash
despeckle_compare bench <output folder> [--images]
despeckle_compare run <input folder> <output folder> [--dpi=200]
despeckle_compare diff <before folder> <after folder> <output folder>
despeckle_compare content <input folder> [--dpi=200]
```

- `bench`: 40 generated pages with known truth: German text in Times New Roman and Arial, 6 to
  14 pt, at 200, 300, 400 and 600 dpi, with dots above letters, punctuation, dot leaders and
  superscripts; noise of six kinds (salt, dust, fibers, border, specks next to letters,
  show-through), every pixel labeled. The text is antialiased and thresholded with noise like a
  scan. Each page is despeckled at the three levels; the summary gives, per level and
  resolution, the noise removed by kind and the text lost by class. A glyph part (a letter body,
  a dot) is lost when more than half of its pixels are. `bench.csv` has one row per page and level.
  With `--images` also the result at NORMAL in color (black text kept, blue text lost, red noise
  kept, gray noise removed), crops around lost text per level, and the pages themselves in
  `pages/`. The fonts come from the machine: compare runs on the same machine only.
- `run`: binarizes real scans (Otsu) and despeckles them at the three levels; `diff` compares two
  such runs: `<name>_<level>_diff.png` (red = removed only after the change, green = kept only
  after it) and `_spots.png` with enlarged crops around the changes, plus pixel counts. Take the
  real resolution for `--dpi`, not the one stored in the file.
- `content`: prints the content box found on each scan. The content detection despeckles too
  (NORMAL at 150 dpi), so a change of the despeckling may move it. Run it on the `pages/` of
  `bench --images` (one folder per resolution) to see it on noisy pages.

For a change of the despeckling: the text losses in `bench` must not rise, the `diff` images of
real scans must show no lost text, and the content boxes must not get worse.

## Code analysis and fuzzing

Besides the tests, the scripts in `scripts\analysis` check the code on Windows with several
compilers, analysis tools, sanitizers and Application Verifier, and merge their findings into one
table; [scripts/analysis/README.md](scripts/analysis/README.md) describes each run.

Fuzzing (run 09) builds the fuzz targets of `src/fuzz` with `-DBUILD_FUZZERS=ON` in a build
folder of its own (`build-fuzz`; the option leaves out the program, the tests and the dev
tools) and runs them for a chosen time, e.g. one target for one minute:

```powershell
powershell -ExecutionPolicy Bypass -File scripts\analysis\windows\fuzz.ps1 -Only fuzz_page_output -Minutes 1
```

Inputs that make a target fail go to `scripts\analysis\results\09-fuzz\<target>\findings`.
Fuzzing is not part of the CI: it needs minutes to hours per target.

## Output regression on Windows

Run a trusted project with all inputs next to the project file (directory ".")
and output directory "out". Choose a new run directory outside the source folder.
The script copies the project and its inputs, leaving old outputs and caches behind.

    powershell -ExecutionPolicy Bypass -File scripts/analysis/windows/output-regression.ps1 -Project C:\scans\book.ScanTailor -Run C:\runs\baseline

The default is the Release CLI in build with four threads. Override with -Cli
and -Threads. Keep the saved project (including output dimensions and DPI),
info.json, report.json and images.csv for comparisons. metrics.json records
elapsed time, sampled peak working set and the executable hash. Repeat on an
idle machine for timing comparisons. Keep these local artifacts out of Git.

For a quick check, choose a fresh run directory and pass a full reference run.
Page numbers are one-based and project-specific. Omit -Pages for a full check.

    powershell -ExecutionPolicy Bypass -File scripts/analysis/windows/output-regression.ps1 -Project C:\scans\book.ScanTailor -Run C:\runs\quick -Pages 1,2,4,31,41 -Reference C:\runs\baseline

The check matches each selected page to its reference output filename and compares
the TIFF SHA-256 and the page's output settings from --project-info.
