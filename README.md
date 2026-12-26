# ScanTailor OCR – scanned pages to searchable PDF

ScanTailor OCR cleans up scanned pages and turns them into a **compact, searchable PDF**:

* **Direct scanning (Windows):** scan straight from 64-bit and 32-bit TWAIN scanners in step 1
  (*Import*), with a live full-bed preview, interactive scan-area selection, and lossless
  LZW-compressed TIFF output saved directly into the project.
* **PDF export** built in, directly from the project's output: lossless JBIG2 for black and
  white pages, separate text and picture layers for mixed pages, optionally as
  **PDF/A-2b** for long-term archiving.
* **Text recognition (OCR)** with Tesseract adds an invisible text layer, so the PDF can be
  searched and its text copied. More languages can be downloaded in the program.
* **Text formats** TXT, hOCR and ALTO for further processing, also without a PDF.
* A **command line tool**, `scantailor-ocr-cli`, creates, inspects, edits, previews, relinks,
  processes and exports projects headlessly without opening a window.
* An **MCP server** in [tools/mcp](tools/mcp/README.md) lets Antigravity, Claude Code,
  Claude Desktop and other MCP clients use 12 tools to process and export projects.

[Download](#download) · [User manual](https://www.scantailorocr.eu/manual/) · [Build from source](BUILDING.md) · [Website](https://www.scantailorocr.eu/)

## What's different from ScanTailor Advanced

Besides the export, the text recognition and the command line tool, among other things:

* a new automatic oblique (shear) correction in *Deskew*, which takes the angle from the
  straight text edges, and evened-out letter widths after dewarping
* automatic orientation detection in *Import* (and `--orientation-detect` in
  `scantailor-ocr-cli`), which rotates pages based on their text, optionally following
  neighbors or the majority across a book
* *Trapezoid* dewarping for flat pages in *Output*, and *Auto* dewarping that curves a page
  only when its text lines are bent
* new despeckling, which keeps dots over letters, umlauts and punctuation far more often
* direct TWAIN scanning on Windows and automatic import of new scans from a watched folder
* more output options: split output with the original background, grayscale output, TIFF
  compression, removal of color noise
* the settings for the whole project (compression, text recognition) are stored in the project,
  so the settings travel with the project. Source images and OCR language data are separate
* one consistent layout and wording for the options panels of all steps
* the program in English and German

All changes are listed in [CHANGES.md](CHANGES.md).

### Adopted from ScanTailor Experimental

[ScanTailor Experimental](https://github.com/ImageProcessing-ElectronicPublications/scantailor-experimental)
is a separate fork of the original ScanTailor. Its code is structured differently, so these
features were reimplemented:

* scaling pages to a common output size in *Margins*
* the filters "Even out background", "KNN denoiser" and "Sharpen" in *Output*
* five more binarization methods, and settings for every method
* K-means for colored text
* double-click to show the whole page again after zooming in

### Adopted from ScanTailor Spectre

[ScanTailor Spectre](https://github.com/abandoned-industries/scantailor-spectre) is a macOS fork
of ScanTailor Advanced. Taken over from it:

* split line along the spine in *Split Pages*
* settings for the automatic content detection in *Select Content*, for art books and photo pages
* automatic detection of the color mode in *Output*
* photo adjustments in *Output* (exposure, contrast, highlights, shadows, whites and blacks)

### Inspired by andriusval's ScanTailor forks

Ideas for automatic orientation detection (neighbor and book-wide majority rules) as well as
concepts for the headless CLI inspection, preview and editing workflow and the MCP server were
inspired by [andriusval/scantailor-universal](https://github.com/andriusval/scantailor-universal)
(including its `tools/st-mcp`) and
[andriusval/scantailor-advanced](https://github.com/andriusval/scantailor-advanced), and
implemented independently on top of ScanTailor OCR's widget-free core.

The details, including what was deliberately not adopted, are in [CHANGES.md](CHANGES.md).

## Command line and MCP server

Use the CLI to process image files and projects without opening the GUI. To try it from a
terminal with the CLI on `PATH`, inspect a project or list the available profiles.

```sh
scantailor-ocr-cli --profile-list
scantailor-ocr-cli --project-info Book.ScanTailor
```

Both commands print JSON. You can open projects created by the CLI in the GUI.

* **`scantailor-ocr-cli`** ([CLI reference](manual/docs/reference/command-line.md)):
  * **Folder and project modes:** create new projects from image folders or process existing
    projects selectively by step range (`--first-step` / `--last-step`) and page subset
    (`--pages`). `--save-as` writes a separate project. `--no-save` skips the project save.
    For a trial run, combine `--no-save` with `--last-step margins` or direct Output to a separate
    `--output-folder`. Export requires saving.
  * **Inspection and visual previews:** dump structured project/page settings
    (`--project-info`), render single-page step previews (`--render-preview`) or multi-page
    contact sheets (`--render-contact-sheet`) with overlays, and collect per-page metrics and
    deviation flags in JSON reports (`--report-file`).
  * **Scriptable editing and maintenance:** apply versioned JSON edits (`--apply`, covering
    project, defaults, image and per-page settings), insert images or remove pages
    (`--insert-image`, `--remove-pages`), fix missing DPIs (`--dpi-fix`), run orientation and
    color mode detection, and relink moved source/output paths headlessly (`--relink`).
  * **Safe coexistence with the GUI:** a cross-process lockfile prevents concurrent writes when
    a project is open in the GUI.
* **MCP server (`tools/mcp`)** ([MCP setup & API](tools/mcp/README.md),
  [manual overview](manual/docs/reference/mcp.md)):
  * Wraps `scantailor-ocr-cli` as a thin Python MCP server with **12 tools**: `profile_list`,
    `project_info`, `export_status`, `export_only`, `project_diff`, `run_start`, `run_status`,
    `run_cancel`, `project_modify_pages`, `page_preview`, `contact_sheet_preview` and
    `project_relink`.
  * Use `--allow-root` to restrict access to selected folders. If you omit it, the server
    uses the roots supplied by the MCP client. On Windows, run
    `.\scripts\setup\setup.ps1 -Target mcp` to install the server and choose which clients
    to configure. The server requires a working CLI.

## What's changed in 1.2.5

The familiar workflow now runs on a substantially reorganized codebase. The desktop
application and command line tool share more of the code that opens projects,
processes pages and exports results. The changes span more than 700 files, from
image processing and caching to the controls used for profiles and individual pages.

Version 1.2.5 preserves the trim set during import when splitting and previewing
pages. It also fixes alignment settings in profiles and a possible crash when
closing the window. The project file format is unchanged from 1.2.4.

## Download

The [releases page](https://github.com/2ndmax/scantailor-ocr/releases) lists available
packages. The release workflow builds a portable Windows ZIP with TWAIN support and Linux
packages in Debian and AppImage formats. The macOS workflow is for build and sanitizer checks.

## Using the program

The [manual](manual/docs/index.md) explains every step and setting, with a quick start and
screenshots, and shows what the binarization methods, filters, dewarping and compression
actually do. It is also published on the project website under `/manual/`; how it is built
is described in [manual/README.md](manual/README.md). [CHANGES.md](CHANGES.md) lists every
change.

## Project files

ScanTailor OCR writes project file version 10. ScanTailor Advanced cannot open these files.

Projects of ScanTailor Advanced (version 3 of 1.1, version 4 of 1.2) can usually be opened. Some
of their settings may be processed differently, though, so the results can differ from those of
ScanTailor Advanced. Settings that such a project doesn't contain are taken from the active
profile of the default parameters. Once the project is saved in ScanTailor OCR, also
automatically, it has the new format and can no longer be opened in ScanTailor Advanced.
ScanTailor OCR tells this when opening the project and offers to make a backup copy first
(`Book_BACKUP.ScanTailor` next to `Book.ScanTailor`), which stays usable in ScanTailor Advanced.

## How this project came about

ScanTailor OCR started from
[ScanTailor Advanced](https://github.com/ScanTailor-Advanced/scantailor-advanced) 1.2.1, an
interactive post-processing tool for scanned pages (page splitting, deskewing, content
selection, margins, dewarping and more).

AI coding assistants helped with development from the start, initially **Claude Opus 5.5**
and later **Gemini 4 Neon** and **GPT-6.3 Astra**. Their contributions included planning,
implementing and testing new features, adaptations and fixes, as well as work on translations,
documentation and the website.

This would not have been possible without the work of others. Sincere thanks go to everyone
who contributed to ScanTailor and its forks, from the original ScanTailor to ScanTailor
Advanced, ScanTailor Experimental, ScanTailor Spectre and andriusval's forks. They came up with
new features, developed them and built them into their projects with a lot of effort and
dedication, and ScanTailor OCR builds on all of it.

## Building

See [BUILDING.md](BUILDING.md) for building on Windows and Linux and the build options,
[TESTING.md](TESTING.md) for the tests and developer tools, and
[scripts/README.md](scripts/README.md) for the Windows setup, analysis and overview menus.
The [overview tools](scripts/overview/README.md) generate code graphs, UML diagrams and build
dependency graphs.

## License

GNU GPLv3, see [LICENSE](LICENSE). This is a modified version of ScanTailor Advanced;
the modifications are documented in [CHANGES.md](CHANGES.md) and in the commit history.

Some parts are licensed under the Apache License 2.0: the JBIG2 coder taken from
[jbig2enc](https://github.com/agl/jbig2enc) (see [the adaptation notes](src/core/jbig2enc/README.md)),
[DTWAIN](https://github.com/dynarithmic/twain_library) (used on Windows for TWAIN scanner
support), and Tesseract's GlyphLessFont and the head and the end of the hOCR and ALTO files.
The release packages include these license texts and those of the libraries they bundle, such as
Qt (GNU LGPL v3) and Tesseract: the Windows ZIP in its `licenses` folder (including
`licenses/dtwain.txt` and `licenses/nlohmann-json.txt` for the TWAIN helper's
MIT-licensed [JSON parser](https://github.com/nlohmann/json)), the .deb and the
AppImage under `share/doc`.
