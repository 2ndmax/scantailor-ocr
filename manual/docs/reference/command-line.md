# Command Line Tool

`scantailor-ocr-cli` processes, inspects, previews, edits, and relinks projects without
opening a window, for example to run many books one after the other, on a server, or from
an AI agent. Processing runs do exactly what the batch processing of the app does, with
the same results.

```text
scantailor-ocr-cli [options] <folder or project file>
```

The tool's messages use the language set in the app. `--help` lists the application
options, `--help-all` includes Qt options and `--version` prints the version.

The examples assume the executable is on `PATH`. In PowerShell, from the extracted
Windows ZIP folder, use `.\scantailor-ocr-cli.exe`. For the Linux AppImage, see
[Installation](../getting-started/installation.md). Quote paths containing spaces.

## Modes

=== "Existing project"

    ```text
    scantailor-ocr-cli Book.ScanTailor
    ```

    Processes the pages of the project, with its own settings, and saves the project (or
    saves to a new file with `--save-as`, or runs without saving with `--no-save`).
    Prepare the project in the app, or pass edits with `--apply`, then let the tool do
    the long work.

=== "Folder"

    ```text
    scantailor-ocr-cli C:\Scans\Book
    ```

    First creates a project from the images in the folder, as the *Project Files* window
    of the app does, then processes it. The images of the folder itself are taken (not
    of subfolders, not hidden files), sorted as in the app. The project file is
    `<folder>\<folder name>.ScanTailor`, the output goes to `<folder>\out`.

    An existing project file is never overwritten: the tool refuses and names the call
    that processes it.

=== "Inspection"

    ```text
    scantailor-ocr-cli --profile-list
    scantailor-ocr-cli --project-info Book.ScanTailor
    ```

    Reads profiles or project structure as JSON (`schemaVersion: 1`) on standard output
    without modifying anything. `--project-info` accepts `--pages <spec>` to inspect a
    subset of pages.

=== "Visual previews"

    ```text
    scantailor-ocr-cli --render-preview .\previews --pages 1-4 Book.ScanTailor
    scantailor-ocr-cli --render-contact-sheet sheet.png Book.ScanTailor
    ```

    Renders scaled PNG previews of individual pages (`--render-preview`) or a multi-page
    grid (`--render-contact-sheet`) from an existing project, and prints a JSON manifest
    on standard output. Does not modify the project or output files.

=== "Relinking"

    ```text
    scantailor-ocr-cli --relink --relink-prefix D:\OldScans=E:\NewScans Book.ScanTailor
    ```

    Updates moved image paths and/or the project's output folder headlessly without
    running image processing, and prints a JSON summary on standard output.

## Options

### Creating the project (folder mode only)

| Option | Meaning |
|---|---|
| `--profile <name or file>` | The start values: `Default`, `Minimal`, a saved profile, or a `.stp` file. Without it, the profile set in the app is used. |
| `--dpi <n or HxV>` | The DPI of all images of the new project, e.g. `300` or `600x300` (mutually exclusive with `--dpi-fix`). |
| `--project-file <file>` | The project file instead of `<folder>\<folder name>.ScanTailor`; its folder must exist. |

Without `--dpi` or `--dpi-fix` (or `imageEdits[].dpi` in `--apply`), images without a
usable resolution are refused and doubtful ones listed as a warning.

### Preparation, detection, and edits

| Option | Meaning |
|---|---|
| `--dpi-fix <n or HxV>` | Sets the DPI of only the images that need fixing (missing or implausible — red and yellow in *Fix DPI*). Works in both folder and existing-project modes (and for `--insert-image`), repairing missing DPIs before processing begins. |
| `--output-folder <folder>` | In folder mode, the output folder instead of `<folder>\out` (created if needed). In existing-project mode, allowed only with `--no-save` to direct dry-run output into a separate folder (must differ from the project's output folder). Also allowed with `--relink`. |
| `--orientation-detect <pages or book>` | Detects page orientation before the first step (folder and existing-project modes; requires `--first-step fix-orientation` or omitted). `pages` rotates pages whose orientation is certain; `book` also rotates uncertain pages like their neighbors or the majority. Images given an explicit rotation via `--apply` are left untouched. |
| `--color-mode-detect` | Detects the color mode of pages after *Margins*, as *Detect Color Mode* in the app does, and reports it per page (folder and existing-project modes). Needs `--last-step margins` or later, and cannot be combined with `--first-step output`. Pages given an explicit color mode via `--apply` are left untouched. |
| `--color-detect-min-color <0..1>` | Overrides the minimum colored share (`0.0` to `1.0`) for `--color-mode-detect`. |
| `--color-detect-picture-zones <true\|false>` | Overrides whether `--color-mode-detect` also looks for picture zones (`true` or `false`). |
| `--color-detect-min-picture <0.01..0.95>` | Overrides the minimum picture-zone share (`0.01` to `0.95`) for `--color-mode-detect`. |
| `--apply <file\|->` | Applies settings and edits from a JSON document (`schemaVersion: 1`, or `-` for standard input) before processing. Top-level keys: `project` (project-wide settings such as `layoutDirection`, `ocr`, `exportFormats`, `pdf`, `tiffCompression`, `blackOnWhiteDetection`, `outputSizeOptions`, `pageDetection`), `defaults` (step start values without selectors; does not alter saved profiles on disk), `imageEdits` (per-image overrides for `dpi`, half removal, `fixOrientation`, `pageSplit`), and `edits` (per-page overrides for `deskew`, `selectContent`, `margins`, `output`). |

All `--color-detect-*` options require `--color-mode-detect`.

### Modifying project pages (existing-project mode only)

| Option | Meaning |
|---|---|
| `--insert-image <file>` | Inserts an image file into the project before processing (repeatable; appended at the end unless `--insert-before` or `--insert-after` is given). |
| `--insert-before <image>` | Inserts `--insert-image` files before this existing image (1-based index or filename/path; requires `--insert-image`, excludes `--insert-after`). |
| `--insert-after <image>` | Inserts `--insert-image` files after this existing image (1-based index or filename/path; requires `--insert-image`, excludes `--insert-before`). |
| `--remove-pages <spec>` | Removes pages from the project before processing, using `--pages` syntax (e.g. `1,3-5` or `img.png:L`). |

### Steps, subsets, saving, and export

| Option | Meaning |
|---|---|
| `--first-step <step>` | Existing-project mode only: starts at `fix-orientation`, `split-pages`, `deskew`, `select-content`, `margins`, or `output`, skipping earlier passes. Cannot be later than `--last-step`. |
| `--last-step <step>` | Where the run ends: `fix-orientation`, `split-pages`, `deskew`, `select-content`, `margins`, `output` (default) or `export`. |
| `--pages <spec>` | Processes or exports (or inspects/previews) only the selected pages: 1-based indices/ranges (e.g. `1,3-5`) and/or filenames with optional `:L` or `:R` side suffix (e.g. `IMG_0012.jpg`, `IMG_0012.jpg:L`). |
| `--save-as <file>` | Existing-project mode (and `--relink`): saves to a new `.ScanTailor` path instead of overwriting the source project file; its folder must exist. Excludes `--no-save`. |
| `--no-save` | Dry run: does not save the project file and does not modify regular output files (and with `--relink`, checks paths without saving). Cannot be used with `--last-step export` or `--save-as`. With `--last-step output`, pass `--output-folder` to write probe outputs elsewhere, or stop earlier with `--last-step margins`. |
| `--export-folder <folder>` | The folder for the exported files instead of the folder of the project file; created if needed. |
| `--export-name <name>` | The file name of the export, without extension. |
| `--export-formats <list>` | The formats instead of those ticked in the project: `pdf`, `txt`, `hocr`, `alto`, separated by commas or plus signs. |

The export options lead the run to the export by themselves; `--last-step export` does
the same with the settings of the project alone.

### Reports, inspection, and performance

| Option | Meaning |
|---|---|
| `--threads <n>` | The number of threads of this run, instead of the setting of the app (at least `1`). |
| `--deskew-deviation <coef,threshold>` | Overrides deskew deviation thresholds for report triage (`coef,threshold`, e.g. `1.5,1.0`). |
| `--content-deviation <coef,threshold>` | Overrides select-content deviation thresholds for report triage (`coef,threshold`, e.g. `0.35,0.0`). |
| `--margins-deviation <coef,threshold>` | Overrides margins deviation thresholds for report triage (`coef,threshold`, e.g. `0.35,0.0`). |
| `--report-file <file.json>` | Writes a JSON report (`schemaVersion: 1`) at the end: `run` metadata (mode, project file, profile, last step, exit code, canceled, saved, deviation thresholds), `pages` (file, DPI, `dpiSource`, color mode, `colorModeDetected`, rotation, optional `rotationDetection`, output file, status, and per-step triage `metrics`), `exports`, and `passedOver` files. |
| `--progress-json` | The progress as JSON lines on the standard output, one per event; all other text goes to the standard error. |
| `--profile-list` | Lists the profiles `--profile` takes, as JSON (`schemaVersion: 1`), and names the one used without it. |
| `--project-info` | Describes a project's metadata, `defaults`, `images`, and `pages` (file, DPI, color mode, output file, and step parameters) as JSON (`schemaVersion: 1`), without modifying anything. Supports `--pages`. |

With `--export-only`, choose a new report filename in an existing folder.
You can save the report directly in the project's output folder. Its `cache`,
`foreground`, `background` and `original_background` subfolders and everything
below them are reserved, even when reached through a directory link.
If the report path conflicts with a protected path or an export target, the CLI
exits with code 1 before writing the report or exporting files. `--overwrite`
does not override this protection.

### Visual previews

| Option | Meaning |
|---|---|
| `--render-preview <folder>` | Renders scaled PNG previews of an existing project into `<folder>` and prints a JSON manifest (`schemaVersion: 1`) on standard output. Read-only. |
| `--render-contact-sheet <file>` | Renders a multi-page contact sheet PNG of an existing project to `<file>` and prints a JSON grid manifest (`schemaVersion: 1`) on standard output. Read-only. |
| `--preview-step <step>` | Step to render: `fix-orientation`, `split-pages`, `deskew`, `select-content`, `margins`, or `output`. Default: `output` if the output file exists, else the latest computed step. |
| `--preview-size <px>` | Maximum edge length in pixels for `--render-preview` (default `1200`, at least `64`), or tile size in pixels for `--render-contact-sheet` (default `360`, at least `64`). |
| `--contact-cols <n>` | Number of columns for `--render-contact-sheet` (at least `1`, default `4`). |
| `--no-overlay` | Disables GUI-analog overlays (split lines, deskew grid, content and page boxes, margins) in `--render-preview` and `--render-contact-sheet`. |

### Headless relinking

| Option | Meaning |
|---|---|
| `--relink` | Relinks moved image files and/or changes the project's output folder without processing images, printing a JSON summary (`schemaVersion: 1`, `missingCount`, `relinkedCount`, `files`, etc.) on standard output. |
| `--relink-prefix <old=new>` | Replaces a file or folder path prefix when relinking, as `old=new` (repeatable; requires `--relink`). |
| `--output-folder <folder>` | Updates the project's output folder during `--relink`. |
| `--save-as <file>` | Saves the relinked project to a new `.ScanTailor` file while leaving the source project untouched. |
| `--no-save` | Dry run during `--relink`: checks paths and reports missing/relinked counts without writing the project file. |

## Examples

### Check a project without changing it

Inspect the first two pages, then draw a contact sheet with the margin overlays.
The first command prints JSON. The second writes `sheet.png` and prints a JSON
description of its tiles.

```text
scantailor-ocr-cli --project-info --pages 1-2 Book.ScanTailor
scantailor-ocr-cli --render-contact-sheet sheet.png --preview-step margins --pages 1-2 Book.ScanTailor
```

To test processing without saving the project, stop at Margins and read the report.
To examine the actual TIFFs, direct Output to a separate folder.

```text
scantailor-ocr-cli --no-save --last-step margins --report-file trial.json Book.ScanTailor
scantailor-ocr-cli --no-save --last-step output --output-folder trial-output Book.ScanTailor
```

The report and trial files remain on disk. Use a fresh directory for each comparison.
`--save-as` changes the project filename. It does not by itself isolate the output files.

### Process and export

Process a folder of scans at 400 DPI and export a PDF using the active profile:

```text
scantailor-ocr-cli --dpi 400 --export-formats pdf C:\Scans\Book
```

The OCR languages, the text layer and the compression come from the profile, here the
one set in the app.

Process an existing project up to *Margins* only, to check it in the app before the
output is made:

```text
scantailor-ocr-cli --last-step margins Book.ScanTailor
```

Export a prepared project as PDF and ALTO into another folder:

```text
scantailor-ocr-cli --export-folder D:\Export --export-formats pdf,alto Book.ScanTailor
```

Reprocess pages 1–5 from *Deskew* onward into a new project file after fixing missing DPIs:

```text
scantailor-ocr-cli --dpi-fix 300 --first-step deskew --pages 1-5 --save-as Book-edited.ScanTailor Book.ScanTailor
```

Relink moved scans to a new drive and check the result:

```text
scantailor-ocr-cli --relink --relink-prefix D:\Scans=E:\Scans --output-folder E:\Scans\out Book.ScanTailor
```

## Checks before the run

The CLI checks the inputs and requested operations before processing. A missing
language matters when the export needs OCR. Pages can still fail while being
decoded or written, so check the exit code and the JSON report.

If the CLI refuses a run, check the following.

- **Older project format.** Open a version 3 or 4 project in the app and
  [save a converted copy](../getting-started/projects.md#projects-from-scantailor-advanced).
- **Missing resolution.** Set the DPI in the app, pass `--dpi` in folder mode,
  pass `--dpi-fix` or supply `imageEdits[].dpi` via `--apply`.
- **Moved files.** Relink missing images or output paths in the app or with `--relink`.
- **Missing OCR languages.** [Install the required models](../methods/ocr.md)
  before starting the CLI. It does not download them.
- **Conflicting filenames.** Choose an export name and folder that preserve the
  project file and its source images.

!!! warning "Concurrent access and project locking"
    ScanTailor OCR and `scantailor-ocr-cli` share an advisory cross-process lockfile
    (`<project>.ScanTailor.lock`) so concurrent writes cannot overwrite each other.
    Any run (or saving `--relink`) targeting a project that is open in the app or locked
    by another writing CLI process is refused with exit code `6`.

    Read-only inspection, visual previews, and `--no-save` dry runs do not take the lock,
    and `--save-as` writes to a different file; even then, an already-open app window
    keeps its own in-memory copy until you reopen the project.

## Canceling

Press ++ctrl+c++ to stop scheduling new pages. Work already in progress can finish.
Completed output files remain on disk. A processing run saves the project unless
you requested `--no-save`. On Windows, ++ctrl+break++ cancels the same way.

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Done |
| 1 | Wrong command line |
| 2 | Input unusable (project, folder, profile, resolution, OCR languages) or project not saved |
| 3 | Pages failed at the last step |
| 4 | Export failed |
| 5 | Canceled |
| 6 | Project is locked by another process (for example, open in the app) |
| 7 | Internal error (unexpected exception) |

For code 7, check standard error. The program may have stopped before it could
write a complete report.
