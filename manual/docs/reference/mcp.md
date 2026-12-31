# MCP Server

The MCP server lets an AI agent or MCP client — such as Antigravity, Claude Code, or
Claude Desktop — drive the [command line tool](command-line.md): inspect and compare
projects, render visual previews, edit settings or pages, relink moved files, and start,
follow and cancel processing runs. You can then ask the agent things like *"Process the
scans in my folder Book and make a searchable PDF"* or *"Check pages 1 to 10 and fix the
skew on page 4"*.

The optional server provides 12 tools over stdio. It checks paths, reads project XML
for that check and calls `scantailor-ocr-cli` for project operations. Image processing
and OCR run on the machine that hosts the CLI. The connected client receives the
requested results, which can include filenames, settings and page images.

## What the agent can do

### Inspecting and comparing

| Tool | Does |
|---|---|
| `profile_list` | Lists the profiles a run can use, plus the default program profile. |
| `project_info` | Reads a project's settings, defaults, images, and pages (optionally filtered with `pages`) without modifying anything. |
| `export_status` | Checks read-only export readiness, page freshness, target conflicts, and OCR requirements without modifying anything. |
| `project_diff` | Compares two `.ScanTailor` project files semantically (project settings, defaults, added/removed/changed pages and images). |

### Visual previews

| Tool | Does |
|---|---|
| `page_preview` | Renders a scaled PNG preview of one page at a chosen step (with optional GUI-analog overlays) without modifying the project. |
| `contact_sheet_preview` | Renders multiple pages into a contact-sheet PNG grid with a tile manifest for quick visual triage. |

### Modifying pages and relinking

| Tool | Does |
|---|---|
| `project_modify_pages` | Inserts new images into or removes pages from an existing project and reprocesses it. |
| `project_relink` | Relinks moved image paths (`prefix_map`) and/or updates `output_folder` without running image processing. |

### Running, exporting, and controlling jobs

| Tool | Does |
|---|---|
| `run_start` | Starts a background run on a folder or an existing `.ScanTailor` project, optionally applying `project_settings`, `defaults`, `image_edits`, or `edits`, and returning a `job_id`. |
| `export_only` | Exports existing output files in the background without rerunning processing or saving the project; requires explicit flags for outdated pages and overwrites. |
| `run_status` | Returns progress, then the final state and exit code. Check the report when available or the error message if the run was refused. |
| `run_cancel` | Requests cancellation. Poll `run_status` until the job finishes. Completed output files remain on disk. |

## Setting it up

Use the `tools/mcp` directory from the source repository and a matching
[command line tool](command-line.md). The server is installed separately from
the desktop application.

=== "Windows setup"

    From the repository root in PowerShell, run

    ```powershell
    .\scripts\setup\setup.ps1 -Group mcp
    ```

    Step `15 uv` sets up uv and its folders, step `19 mcp-server` checks the CLI and
    installs the server, and step `20 mcp-clients` configures Claude Code, Claude
    Desktop or Antigravity. Pass `-Status` (or press `S` in the menu) to check status.

=== "Other clients"

    Configure a stdio server with [uv](https://docs.astral.sh/uv/) as the command.
    Replace both example paths with absolute paths on your computer.

    ```text
    uv run --locked --directory /path/to/repo/tools/mcp scantailor-ocr-mcp --allow-root /path/to/books
    ```

    Set `SCANTAILOR_OCR_CLI` in the client's environment to the executable's full
    path or make it available on `PATH`.

## Allowed folders

Repeat `--allow-root` for each location the server needs, including separate scan,
output or export folders. Explicit roots take priority over client roots. If you omit
them, the client must provide MCP roots before tools can work with files.

When a project moves, `project_relink` can replace an old path with a destination
inside an allowed folder. Try `save_project=false` first to check the replacements.

## Check changes before saving

1. Ask the assistant to inspect the saved project with `project_info` and show
   a contact sheet for the pages of interest.
2. To try an edit without saving the project, use `run_start` with `project=...`,
   `save_project=false` and `last_step="margins"`. To produce trial TIFFs, use
   `last_step="output"` with a separate `output_folder` inside an allowed root.
3. Follow the returned `job_id` with `run_status`. Check the report and any failed
   pages. A trial run leaves the saved project unchanged, so a new preview of that
   project will still show its saved settings.
4. To keep the edit, run it again with saving enabled. Use `save_as` to write
   a separate project file. Compare the saved versions with `project_diff`.

Close the project in the app before saving to the same file. A writing run or
relink can return exit code `6` if another process holds the project lock.
The server accepts one processing job at a time by default (`--max-runs`).

See the [server README](https://github.com/2ndmax/scantailor-ocr/blob/master/tools/mcp/README.md)
for client configuration examples and the full tool arguments.
