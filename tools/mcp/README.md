# ScanTailor OCR MCP server

This [Model Context Protocol](https://modelcontextprotocol.io) server exposes
12 tools over stdio. Clients such as Claude Code, Claude Desktop and Antigravity can
inspect, edit, process and export projects through `scantailor-ocr-cli`.
The server reads project XML to check paths. The CLI handles image processing,
project edits and saves. See [the CLI reference](../../manual/docs/reference/command-line.md)
for the underlying operations.

## Prerequisites

- A built or installed `scantailor-ocr-cli` from this repository's state, one
  that understands `--profile-list` and `--project-info`.
- [uv](https://docs.astral.sh/uv/) and Python 3.11 or newer. uv can install the
  interpreter. [pyproject.toml](pyproject.toml) defines the dependencies and
  [uv.lock](uv.lock) pins the resolved versions.

On Windows, run `.\scripts\setup\setup.ps1 -Group mcp` from the repository root
(or press `M` in `setup.ps1`). Step `15 uv` sets up uv and its folders, step `19 mcp-server`
checks the CLI and installs the server, and step `20 mcp-clients` registers the clients you
choose. Pass `-Status` (or press `S` in the menu) to show the current status. For manual
registration use the examples below with absolute paths appropriate to your machine.

## Finding the CLI

The server looks for the CLI in this order:

1. The environment variable `SCANTAILOR_OCR_CLI`, if set and pointing at an
   existing file.
2. `PATH` (`scantailor-ocr-cli` or `scantailor-ocr-cli.exe`).

There is no single standard install location, so that step is skipped. If the
variable points at a missing file, the server logs a warning and falls back to
`PATH`.

At startup the server checks the CLI by running `--profile-list` and validating
its JSON. If the CLI is missing, it starts anyway and every tool reports an
error. If the CLI is present but too old (it does not support `--profile-list`
with schema version 1), every tool reports "too old" instead.

## Starting the server

```
uv run --locked --directory <repo>/tools/mcp scantailor-ocr-mcp [options]
```

Options (from `--help`):

- `--allow-root FOLDER` -- an allowed folder; may be given more than once.
- `--max-runs N` -- maximum concurrent runs; default 1.
- `--log-level {DEBUG,INFO,WARNING,ERROR}` -- default `INFO`.

### Allowed folders

* One or more `--allow-root` arguments define the complete list of allowed folders.
  Client roots cannot extend it. If you omit the arguments, the server asks the
  client for MCP roots. Without either source, tools that need paths refuse them.
* Include the scan, project, output and export locations you intend to use. Local
  paths are resolved through symbolic links. The server rejects disallowed Windows
  UNC and device paths before resolution.
* [roots.py](src/scantailor_ocr_mcp/roots.py) checks directories and filenames in
  the project XML and, when applicable, the stored output directory. This check
  rejects files larger than 50 MiB. `project_relink` can repair old paths that
  no longer exist under an allowed root. Replacement destinations must be allowed.

The server requests a CLI report in a temporary directory and removes that directory
after reading the report.

All server logging goes to standard error. Standard output carries only the MCP
protocol.

## Registering in Claude Code

```
claude mcp add --env SCANTAILOR_OCR_CLI=/path/to/scantailor-ocr-cli --transport stdio scantailor-ocr -- uv run --locked --directory /path/to/repo/tools/mcp scantailor-ocr-mcp --allow-root /path/to/books
```

Claude Code's own options come before the server name; `--` separates them from
the command that starts the server, which gets everything after it untouched.
`--env` takes several `KEY=value` pairs, so another option such as
`--transport stdio` stands between it and the name, which would otherwise be
read as one more pair. `claude mcp add --help` shows the options of your
version.

On Windows, with absolute paths:

```
claude mcp add --env SCANTAILOR_OCR_CLI=C:\path\to\scantailor-ocr-cli.exe --transport stdio scantailor-ocr -- uv run --locked --directory C:\path\to\repo\tools\mcp scantailor-ocr-mcp --allow-root C:\path\to\books
```

## Registering in Claude Desktop

Edit `claude_desktop_config.json` (open it from the app: Settings, Developer,
Edit Config, which creates it if missing):

- macOS: `~/Library/Application Support/Claude/claude_desktop_config.json`
- Windows, depending on the version of the app (the menu entry opens the right one):
  - `%LOCALAPPDATA%\Claude-Data\claude_<package>\claude_desktop_config.json`
    (newer versions from the Microsoft Store)
  - `%LOCALAPPDATA%\Packages\Claude_<package>\LocalCache\Roaming\Claude\claude_desktop_config.json`
    (older versions from the Microsoft Store)
  - `%APPDATA%\Claude\claude_desktop_config.json` (the older installer)

```json
{
  "mcpServers": {
    "scantailor-ocr": {
      "command": "C:\\path\\to\\uv.exe",
      "args": [
        "run",
        "--locked",
        "--directory",
        "C:\\path\\to\\repo\\tools\\mcp",
        "scantailor-ocr-mcp",
        "--allow-root",
        "C:\\path\\to\\bookfolder"
      ],
      "env": {
        "SCANTAILOR_OCR_CLI": "C:\\path\\to\\scantailor-ocr-cli.exe"
      }
    }
  }
}
```

Use absolute paths for both `uv` and the CLI: desktop apps usually do not see
the shell's `PATH` (`where uv` on Windows, `which uv` elsewhere, shows the path
of `uv`). The config is read only when Claude Desktop starts, so restart the app
after editing.

## Registering in Antigravity and other MCP clients

Other stdio MCP clients use the same `"mcpServers"` JSON block shown above.
In Antigravity, add the `"scantailor-ocr"` entry to
`%USERPROFILE%\.gemini\config\mcp_config.json` (or
`%USERPROFILE%\.gemini\antigravity\mcp_config.json` on older installations where
only that file exists), then reload MCP servers with `/mcp` or restart the
client. On Windows, `scripts\setup\setup.ps1 -Run mcp-clients` (`scripts\setup\tasks\mcp-clients.ps1`)
writes this entry automatically.

## The tools

**`profile_list`** (no input). Returns the profile a run without `--profile`
uses and the profiles a run can use (`Default`, `Minimal`, plus file profiles),
with their source (`built-in` or `file`). Read only, creates nothing.

**`project_info`** (`project`: a `.ScanTailor` file; optional `pages`: page
selector string such as `"1,3-5"` or `"IMG_0012.jpg:L"`, or list of 1-based
indices/filenames). Returns project metadata, defaults, `images`
(`fixOrientation`, `pageSplit`), and `pages` (`deskew`, `selectContent`,
`margins`, `output`). Read only, creates nothing. Refused with `state: refused`
when the project cannot be read.

**`project_diff`** (`before_project`, `after_project`: `.ScanTailor` files).
Compares two projects semantically via `--project-info` (ignoring volatile path
and index noise) and returns `hasChanges`, `project`, `defaults`,
`pagesAdded`/`pagesRemoved`/`pagesChanged`, and
`imagesAdded`/`imagesRemoved`/`imagesChanged`. Read only, creates nothing.

**`export_status`** (`project`; optional `pages`, `export_folder`,
`export_name`, `export_formats`). Inspects the read-only export status of a
`.ScanTailor` project via `--export-status` without processing, exporting,
creating folders, writing probe files, or copying OCR language files. Reports
per-page status (`up-to-date`, `missing`, `outdated`, `unverifiable`), summary
counts, quality warnings, target paths, overwrite conflicts, project/image
collisions, OCR prerequisites, and export readiness under `status`.

**`export_only`** (`project`; optional `pages`, `export_folder`, `export_name`,
`export_formats`, `allow_outdated` default `false`, `overwrite` default `false`,
`threads`). Exports existing output files via `--export-only` as a background
job without running the processing pipeline, modifying or saving the project,
creating output TIFFs, or updating caches. Returns `job_id` immediately (poll
with `run_status`; cancel with `run_cancel`). Refuses missing or unreadable pages
unconditionally. Refuses outdated or unverifiable pages unless
`allow_outdated=true`, and refuses existing targets unless `overwrite=true`
(independent of `allow_outdated`). If OCR is required and installed languages
are spread across multiple folders, they may be copied into the user tessdata
folder.

**`run_start`** (`folder` or `project`, plus options). Starts a run and returns
a `job_id` immediately; poll with `run_status`. Either `folder` (create a new
project) or `project` (an existing `.ScanTailor`), never both.

- *Creation options (`folder` only):* `profile` (name from `profile_list` or a
  `.stp` file in an allowed folder), `dpi`, `project_file`,
  `output_folder` (also allowed with `project` when `save_project=false`).
- *DPI override (`folder` and `project`):* `dpi_fix` (`<n>` or `<HxV>`,
  mutually exclusive with `dpi`).
- *Detection options (`folder` and `project`):* `orientation_detect` (`"pages"`
  or `"book"`, requires `first_step` `"fix-orientation"` or omitted) detects
  page orientation before the first step (`"pages"` rotates only certain pages;
  `"book"` also rotates uncertain pages like their neighbors or the majority,
  and the report carries `rotationDetection` per page where `"undecided"` needs
  a manual check); `color_mode_detect` (bool, requires `first_step` before
  `"output"` and `last_step` `"margins"` or later) detects each page's color
  mode after the Margins step. When `color_mode_detect=True`, optional tuning
  flags refine detection: `color_detect_min_color` (`0.0..1.0`),
  `color_detect_use_picture_zones` (bool), and `color_detect_min_picture`
  (`0.01..0.95`); passing any `color_detect_*` option without
  `color_mode_detect=True` is refused.
- *Execution & subset options:* `first_step` (`fix-orientation`, `split-pages`,
  `deskew`, `select-content`, `margins`, `output`), `last_step` (same plus
  `export`; default `output`), `pages` (string or list of indices/filenames),
  `save_project` (default `true`; `false` passes `--no-save` for a
  trial run without saving the project), `save_as` (`project` only; saves to a new
  `.ScanTailor` path in an allowed folder while leaving the source project
  untouched; cannot be combined with `save_project=false`), `threads`.
- *Pre-processing edits (`--apply`):* `project_settings`, `defaults` (start
  values for `folder` runs or default updates for existing projects; profile on
  disk stays unchanged), `image_edits`, `edits`. Use `run_start` with
  `project=...` to apply edits to an existing project (formerly
  `project_apply_edits`, now removed).
- *Deviation triage overrides:* `deskew_deviation`, `content_deviation`,
  `margins_deviation` as `"coef,threshold"` strings (e.g. `"1.5,1.0"`).
- *Export options:* `export_folder`, `export_name`, `export_formats` (list from
  `pdf`, `txt`, `hocr`, `alto`). They require `last_step="export"` or omitted
  `last_step` (in which case the CLI selects `export`), and cannot be combined
  with `save_project=false`. `export_formats` cannot be combined with
  `project_settings.exportFormats`. `project_settings.exportFormats` alone
  updates the project's stored export formats without forcing export.

For a trial run on an existing project, use `save_project=false` with
`last_step="margins"` or supply a separate `output_folder` for `last_step="output"`.
Export requires saving. Pick a folder inside an allowed root.

A second run of a project that is still running, or more runs than `--max-runs`,
is refused with `isError`.

**`run_status`** (`job_id`). Returns the state:

| state | exit code | meaning |
|---|---|---|
| `running` | (none) | in progress; carries `step`, `done`, `total`, `passes_started`, `cancel_requested` |
| `succeeded` | 0 | finished |
| `pages_failed` | 3 | some pages failed |
| `export_failed` | 4 | export failed |
| `cancelled` | 5 | canceled |
| `refused` | 1 or 2 (or 6) | CLI refused the run; carries `message` |
| `crashed` | other | the CLI ended unexpectedly, or without its report; carries `message` |

The states for exit codes 0, 3, 4 and 5 carry the full report under `report`.

**`run_cancel`** (`job_id`). Cancels a running job like Ctrl+C; the project and
the report are saved. Returns immediately; the final result is available through
`run_status`. A finished job is not an error.

**`project_modify_pages`** (`project`, at least one of `insert_images`,
`remove_pages`; optional `insert_before`, `insert_after`, `dpi_fix`,
`save_as`, `save_project` default `true`, `last_step`, `pages`, `threads`).
Inserts new image files into and/or removes pages/images from an existing
`.ScanTailor` project and reprocesses. Returns `job_id` immediately (poll with
`run_status`). `insert_images` takes a list of image paths inside an allowed
folder; `insert_before` and `insert_after` (1-based image index or filename,
mutually exclusive, require `insert_images`) control where images are inserted
(default: appended at the end). `remove_pages` takes a page selector string
(e.g. `"1,3-5"`, `"IMG_0012.jpg"`, `"IMG_0012.jpg:L"`) or list of 1-based
indices/filenames. Compatible with `dpi_fix`, `save_project=false` (dry run via
`--no-save`), and `save_as` (save to a new `.ScanTailor` file while leaving the
source project untouched).

**`page_preview`** (`project`, `page`: 1-based index or filename with optional
`:L`/`:R`; optional `step` in `fix-orientation`, `split-pages`, `deskew`,
`select-content`, `margins`, `output`, `max_size` `64..2048` default `1200`,
`overlay` default `true`). Renders a scaled PNG preview of one page without
modifying the project and returns JSON metadata plus an `ImageContent` block.

**`contact_sheet_preview`** (`project`; optional `pages`, `step`, `columns`
`1..8` default `4`, `tile_size` `64..800` default `360`, `overlay` default
`true`). Renders multiple pages into one contact-sheet PNG grid and returns a
JSON tile manifest plus an `ImageContent` block. Read only, creates nothing.

**`project_relink`** (`project`; optional `prefix_map`, `output_folder`,
`save_as`, `save_project` default `true`). Relinks moved image files and/or
updates `outputFolder` in an existing `.ScanTailor` project via `--relink`
without running image processing. `prefix_map` maps `{old_prefix: new_prefix}`
(`old_prefix` may reference an old/external drive or machine path without
containing `=`; `new_prefix` must lie inside an allowed folder). Pass
`save_project=false` (`--no-save`) for a diagnostic dry run reporting missing
and relinked counts without modifying the project file, or `save_as` to write to
a new `.ScanTailor` file (cannot be combined with `save_project=false`). Refused
with `state: refused` when the project is unusable (exit `2`) or locked by
another process (exit `6`).

Path inputs must lie inside an allowed folder, otherwise the tool fails with
`isError`.

The CLI's JSON (camelCase keys) is returned unchanged under `profiles` /
`project` / `status` / `report` / `relink`; `project_diff` returns `"diff"`, and
`page_preview` / `contact_sheet_preview` return JSON metadata alongside an
`ImageContent` (PNG) block. The server's own keys are snake_case.

See [the tool declarations](src/scantailor_ocr_mcp/server.py) for the MCP arguments.
The CLI parses edit documents in [ProjectEditParser.cpp](../../src/core/ProjectEditParser.cpp)
and shares [field definitions](../../src/core/ProjectJsonFields.h) and
[enum names](../../src/core/ProjectJsonValues.h) with project reporting.

## Edit and settings schema (`schemaVersion: 1`)

`run_start` builds a `schemaVersion: 1` JSON document
for `--apply` from `project_settings` (`project`), `defaults`, `image_edits`
(`imageEdits`), and `edits`. Passing none of those four fields starts a normal
run without `--apply`.

Previewing `project_settings` on an existing project without saving:

```json
{
  "project": "book.ScanTailor",
  "last_step": "margins",
  "save_project": false,
  "project_settings": {
    "ocr": { "pageLayout": "single-column" },
    "pdf": { "pdfA": true }
  }
}
```

Pass `save_project: true` (or `save_as`) once the report looks right.

- **`project`** (`project_settings`):
  - `layoutDirection`: `"LTR"` | `"RTL"`
  - `ocr`: `{languages: [string], pageLayout: "auto" | "single-column" | "single-block"}`
  - `exportFormats`: list from `"pdf"`, `"txt"`, `"hocr"`, `"alto"`
  - `pdf`: `{colorCompression, colorQuality (10..100), backgroundScale (1..3), paletteCompression, paletteQuality (10..100), bitonalCompression, pdfA, textLayer}` (`none`, `deflate`, `jpeg`, `jpeg2000`; bitonal: `none`, `deflate`, `ccitt-g4`, `jbig2`)
  - `tiffCompression`: `{bw, color, jpegQuality, palette}` (`none`, `lzw`, `deflate`, `lzma`; `ccitt-g4` for `bw`; `jpeg` for `color`)
  - `blackOnWhiteDetection` (bool), `blackOnWhiteAtOutput` (bool)
  - `outputSizeOptions`: `{ownTargetSize (bool), targetSizeMM: {width, height}, maxEnlargePercent (100..1000), minReducePercent (1..100)}`
  - `pageDetection`: `{boxMM: {width, height}, tolerance (0.0..1.0)}`
- **`defaults`** (start values for `folder` runs or project-level default updates for existing projects; profile on disk stays unchanged; per-step objects without selectors):
  `fixOrientation` (`rotation`), `pageSplit` (`layoutType`, `detectionMethod`),
  `deskew` (`mode`, `angleDeg`, `obliqueMode`, `detection`), `selectContent` (`mode`: `"auto"|"manual"`,
  `pageDetectionMode`, `pageRectSize: {width, height}` in mm, `fineTuneCorners`,
  `detectionOptions`), `margins`
  (`top`, `bottom`, `left`, `right`, `autoMargins`, `alignment`), and `output`
  (same fields as `edits[].output` except `blackOnWhite`).
- **`imageEdits`** (`image_edits`, list of `{images, ...}`):
  - `images`: `"all"`, spec string (e.g. `"1,3-5"`), or `[{file, page?}]`
  - `dpi` (`>= 72` or `{horizontal, vertical}`), `leftHalfRemoved`, `rightHalfRemoved`
  - `fixOrientation`: `{rotation (0|90|180|270), trim: {enabled, left, top, right, bottom}}`
  - `pageSplit`: `{layoutType, detectionMethod ("edges"|"spine-line"), mode, splitLine | splitLines}`
- **`edits`** (`edits`, list of `{pages, ...}`):
  - `pages`: `"all"`, spec string (e.g. `"1,3-5"`, `"IMG_0012.jpg:L"`), or `[{file, side?}]`
  - `deskew`: `{mode, angleDeg, obliqueMode, obliqueDeg, detection ("content"|"top-edge")}`
  - `selectContent`: `{mode ("auto"|"manual"|"disabled"), contentBox: {x,y,w,h}, pageDetectionMode ("auto"|"manual"|"disabled"), pageRect: {x,y,w,h}, fineTuneCorners, detectionOptions: {fillFactor, borderTolerance, ignorePageBox}}`
  - `margins`: `{top, bottom, left, right, autoMargins, alignment: {vertical, horizontal, null, scaleToFit}}`
  - `output`: `{dpi, dpiY, colorMode, binarizationMethod, thresholdAdjustment, methodCoef, methodWindowSize, despeckle|despeckleLevel, dewarping|dewarpingMode, fillOffcut, fillOutsidePageBox, fillMargins, fillingColor, normalizeIlluminationBW, normalizeIlluminationColor, grayscaleOutput, dewarpingPostDeskew, dewarpingEvenOutLetterWidths, depthPerception, blackOnWhite, savitzkyGolaySmoothing, morphologicalSmoothing, lowerBound, upperBound, coloredDimming, pictureShape: {shape, sensitivity, higherSearchSensitivity}, splitting: {splitOutput, mode, originalBackground}, photoAdjustments: {temperature, tint, exposure, contrast, highlights, shadows, whites, blacks, keepWhite}, wiener: {coef, windowSize}, subtractBackground: {coef, radius, white}, chromaDenoise: {enabled, radius, grayLimit}, knn: {coef, radius}, sharpen: {coef, radius}, posterization: {enabled, level, normalizationEnabled, forceBlackAndWhite}, colorSegmenter: {enabled, noiseReduction, redThresholdAdjustment, greenThresholdAdjustment, blueThresholdAdjustment, posterize, kmeans, kmeansColors, kmeansBlackFixed}}`

## A typical run for an agent

1. `profile_list` to see the available profiles.
2. `run_start` with a folder (or an existing project).
3. `run_status` in intervals until the state is no longer `running`.
4. Read the result and the errors from `report`.
5. If the run used `orientation_detect`, inspect the pages whose `rotationDetection`
   is `undecided` before reporting a result.

## Concurrent use

The server runs up to `--max-runs` jobs at once (default 1). Additional jobs are
refused while all slots are occupied. A single CLI job can use several threads.

Close a project in the GUI before asking the server to save changes to it. Read-only
inspection and previews can still run against the saved project. Reopen it after
a change to see the new settings. CLI messages use the application language.

## Canceling and shutting down

- `run_cancel` stops the run like Ctrl+C; the project and the report are saved.
- When the server ends, it cancels running runs and waits up to 30 seconds for
  them to save.
- On Windows the cancellation needs a console. If the server starts without one,
  it allocates a hidden console first.

## Troubleshooting

- **CLI not found.** Set `SCANTAILOR_OCR_CLI` to the binary, or put it on
  `PATH`. The server still starts without a CLI, but every tool fails.
- **"too old".** The CLI predates `--profile-list` (schema version 1). Build
  from this repository's state.
- **Path refused.** The path is outside every allowed folder. Add the folder
  with `--allow-root`, or let the client provide it through MCP `roots`.
- **Logs.** The server logs to standard error, more with `--log-level DEBUG`.
  Where a client shows them depends on the client.

## Development and tests

From `tools/mcp` set `SCANTAILOR_OCR_CLI` to the matching executable for integration
tests. The following commands use the checked-in dependency lock.

```sh
uv sync --locked
uv run --locked pytest -rs
uv run --locked ruff format --check .
uv run --locked ruff check .
```

[CI](../../.github/workflows/ci.yml) runs pytest on Windows and Linux.
[Lint](../../.github/workflows/lint.yml) runs the Ruff checks. Windows
[analysis run 10](../../scripts/analysis/README.md#10--mcp-server) also runs mypy
and collects pytest coverage when the corresponding packages are installed.
See [TESTING.md](../../TESTING.md) for the CLI and test environment.
