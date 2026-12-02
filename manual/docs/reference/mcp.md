# MCP Server

The MCP server lets an AI agent or MCP client — such as Antigravity, Claude Code, or
Claude Desktop — drive the [command line tool](command-line.md): inspect and compare
projects, render visual previews, edit settings or pages, relink moved files, and start,
follow and cancel processing runs. You can then ask the agent things like *"Process the
scans in my folder Book and make a searchable PDF"* or *"Check pages 1 to 10 and fix the
skew on page 4"*.

The server doesn't process pages itself. It starts `scantailor-ocr-cli` for each action
and reports what the tool reports.

## What the agent can do

### Inspecting and comparing

| Tool | Does |
|---|---|
| `profile_list` | Lists the profiles a run can use, plus the default program profile. |
| `project_info` | Reads a project's settings, defaults, images, and pages (optionally filtered with `pages`) without modifying anything. |
| `project_diff` | Compares two `.ScanTailor` project files semantically (project settings, defaults, added/removed/changed pages and images). |

### Visual previews

| Tool | Does |
|---|---|
| `page_preview` | Renders a scaled PNG preview of one page at a chosen step (with optional GUI-analog overlays) without modifying the project. |
| `contact_sheet_preview` | Renders multiple pages into a contact-sheet PNG grid with a tile manifest for quick visual triage. |

### Editing, modifying pages, and relinking

| Tool | Does |
|---|---|
| `project_apply_edits` | Applies per-page overrides (`edits`), per-image overrides (`image_edits`), `defaults`, or `project_settings` to an existing project and reprocesses it. |
| `project_modify_pages` | Inserts new images into or removes pages from an existing project and reprocesses it. |
| `project_relink` | Relinks moved image paths (`prefix_map`) and/or updates `output_folder` without running image processing. |

### Running and controlling jobs

| Tool | Does |
|---|---|
| `run_start` | Starts a background run on a folder or an existing `.ScanTailor` project with the options of the command line tool, returning a `job_id`. |
| `run_status` | Reports the progress of a running job or, when finished, its exit code and full report. |
| `run_cancel` | Cancels a running job like ++ctrl+c++; completed pages keep their output and are saved. |

## Safety

- The server only touches folders you allow, given with `--allow-root` or by the
  client. Every other path is refused.
- It has no network access.
- At most one run at a time by default (`--max-runs`), since each run already uses all
  processor cores.
- **Project locking:** Writing runs and saving relinks share the app's cross-process
  lockfile (`<project>.ScanTailor.lock`). If a project is open in ScanTailor OCR (or
  locked by another writing CLI process), the action is refused with exit code `6`.
- **Non-destructive runs:** `run_start`, `project_apply_edits`, `project_modify_pages`,
  and `project_relink` support `save_project=false` (a dry run via `--no-save` that
  leaves the project file and regular output files untouched) and `save_as` (writing the
  result to a new `.ScanTailor` file while leaving the source project untouched).

## Setting it up

The server is in the folder `tools/mcp` of the source code and needs
[uv](https://docs.astral.sh/uv/).

- **Windows:** `scripts/setup/06-setup-mcp.ps1` installs `uv` and the server if needed
  and registers it in Claude Code, Claude Desktop, and Antigravity.
- **Manual setup and full details:** see the server's
  [README](https://github.com/2ndmax/scantailor-ocr/blob/master/tools/mcp/README.md).
