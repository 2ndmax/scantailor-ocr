"""MCP server that drives scantailor-ocr-cli."""

from __future__ import annotations

import argparse
import base64
import json
import logging
import shutil
import subprocess
import sys
import tempfile
from collections.abc import Callable
from contextlib import asynccontextmanager
from pathlib import Path
from typing import Annotated, Any, NoReturn

import anyio
from mcp.server.mcpserver import Context, MCPServer
from mcp.server.mcpserver.exceptions import ToolError
from mcp.types import ImageContent, TextContent
from pydantic import BeforeValidator

from .cli import (
    ENV_VAR,
    RUN_TIMEOUT,
    cli_version,
    find_cli,
    is_capable,
    run_cli,
)
from .jobs import (
    JobManager,
    _normalize_export_formats,
    _normalize_export_name,
    _normalize_pages_spec,
)
from .roots import allowed_roots, resolve_allowed_path, resolve_path, validate_project_paths
from .validation import validate_cli_json

logger = logging.getLogger(__name__)


def _make_tool_error(message: str) -> ToolError:
    if message and not message.endswith((".", "!", "?")):
        message = f"{message}."
    return ToolError(message)


def _tool_error(message: str) -> NoReturn:
    raise _make_tool_error(message)


def _reject_bool(value: Any) -> Any:
    if isinstance(value, bool):
        raise ValueError("Boolean is not a valid numeric value.")
    return value


def _require_bool(value: Any) -> Any:
    if not isinstance(value, bool):
        raise ValueError("Expected a boolean value.")
    return value


def _format_cli_error(prefix: str, err: str) -> str:
    detail = err.strip()
    return f"{prefix}: {detail}" if detail else prefix


def _diff_dicts(before: dict[str, Any], after: dict[str, Any]) -> dict[str, Any]:
    changes: dict[str, Any] = {}
    for key in sorted(set(before.keys()) | set(after.keys())):
        in_b = key in before
        in_a = key in after
        if in_b and not in_a:
            changes[key] = {"before": before[key], "after": None}
        elif not in_b and in_a:
            changes[key] = {"before": None, "after": after[key]}
        elif before[key] != after[key]:
            if isinstance(before[key], dict) and isinstance(after[key], dict):
                nested = _diff_dicts(before[key], after[key])
                if nested:
                    changes[key] = nested
            else:
                changes[key] = {"before": before[key], "after": after[key]}
    return changes


def _page_diff_key(page: dict[str, Any]) -> str:
    base = Path(str(page.get("file", ""))).name
    if "page" in page:
        base = f"{base}#{page['page']}"
    if "subPage" in page:
        base = f"{base}:{page['subPage']}"
    return base


def _image_diff_key(image: dict[str, Any]) -> str:
    base = Path(str(image.get("file", ""))).name
    if image.get("page") is not None:
        base = f"{base}#{image['page']}"
    return base


def _diff_entries(
    before_items: list[dict[str, Any]],
    after_items: list[dict[str, Any]],
    key_fn: Callable[[dict[str, Any]], str],
    ignored_keys: set[str],
    label: str,
) -> tuple[list[str], list[str], list[dict[str, Any]]]:
    def _strip(item: dict[str, Any]) -> dict[str, Any]:
        return {k: v for k, v in item.items() if k not in ignored_keys}

    before_map = {key_fn(item): item for item in before_items}
    after_map = {key_fn(item): item for item in after_items}

    added = sorted(set(after_map.keys()) - set(before_map.keys()))
    removed = sorted(set(before_map.keys()) - set(after_map.keys()))
    changed: list[dict[str, Any]] = []
    for key in sorted(set(before_map.keys()) & set(after_map.keys())):
        delta = _diff_dicts(_strip(before_map[key]), _strip(after_map[key]))
        if delta:
            changed.append({label: key, "changes": delta})
    return added, removed, changed


def _diff_projects(before: dict[str, Any], after: dict[str, Any]) -> dict[str, Any]:
    project_diff = _diff_dicts(before.get("project", {}), after.get("project", {}))
    defaults_diff = _diff_dicts(before.get("defaults", {}), after.get("defaults", {}))

    pages_added, pages_removed, pages_changed = _diff_entries(
        before.get("pages", []),
        after.get("pages", []),
        _page_diff_key,
        {"file", "outputFile", "pageIndex", "dpiSource"},
        "page",
    )
    images_added, images_removed, images_changed = _diff_entries(
        before.get("images", []),
        after.get("images", []),
        _image_diff_key,
        {"file", "imageIndex", "dpiSource"},
        "image",
    )

    has_changes = bool(
        project_diff
        or defaults_diff
        or pages_added
        or pages_removed
        or pages_changed
        or images_added
        or images_removed
        or images_changed
    )
    return {
        "hasChanges": has_changes,
        "project": project_diff,
        "defaults": defaults_diff,
        "pagesAdded": pages_added,
        "pagesRemoved": pages_removed,
        "pagesChanged": pages_changed,
        "imagesAdded": images_added,
        "imagesRemoved": images_removed,
        "imagesChanged": images_changed,
    }


def _build_apply_document(
    project_settings: dict[str, Any] | None = None,
    defaults: dict[str, Any] | None = None,
    edits: list[dict[str, Any]] | None = None,
    image_edits: list[dict[str, Any]] | None = None,
) -> dict[str, Any] | None:
    if project_settings is None and defaults is None and edits is None and image_edits is None:
        return None
    apply_doc: dict[str, Any] = {"schemaVersion": 1}
    if project_settings is not None:
        apply_doc["project"] = project_settings
    if defaults is not None:
        apply_doc["defaults"] = defaults
    if edits is not None:
        apply_doc["edits"] = edits
    if image_edits is not None:
        apply_doc["imageEdits"] = image_edits
    return apply_doc


def build_server(
    configured_roots: list[Path], max_runs: int = 1
) -> tuple[MCPServer, dict[str, Any]]:
    cli = find_cli()
    capable = False
    capability_message = ""
    if cli is None:
        capability_message = (
            "scantailor-ocr-cli was not found. Set " + ENV_VAR + ", install it, or add it to PATH."
        )
    else:
        capable, capability_message = is_capable(cli)
        if capable:
            logger.info("Using CLI %s (%s)", cli, cli_version(cli))

    job_manager = JobManager(cli, capable, capability_message, configured_roots, max_runs)

    state: dict[str, Any] = {
        "cli": cli,
        "capable": capable,
        "capability_message": capability_message,
        "configured_roots": configured_roots,
        "max_runs": max_runs,
        "job_manager": job_manager,
    }

    @asynccontextmanager
    async def lifespan(server: MCPServer) -> Any:
        yield {}
        await job_manager.shutdown()

    server = MCPServer(
        name="scantailor-ocr",
        instructions=(
            "Drives scantailor-ocr-cli. Reads profiles and project information without "
            "side effects, and runs whole books as background jobs. Paths must lie inside "
            "an allowed folder. A project open in ScanTailor OCR must not be processed "
            "here; reopen it in ScanTailor OCR afterward."
        ),
        lifespan=lifespan,
    )

    async def _ensure_capable() -> None:
        if state["cli"] is None or not state["capable"]:
            _tool_error(state["capability_message"])

    async def _run_cli(args: list[str]) -> tuple[int, str, str]:
        cli_path: Path = state["cli"]
        try:
            return await anyio.to_thread.run_sync(run_cli, [str(cli_path), *args], RUN_TIMEOUT)
        except subprocess.TimeoutExpired as exc:
            raise _make_tool_error(f"CLI command timed out after {RUN_TIMEOUT:g}s.") from exc
        except OSError as exc:
            raise _make_tool_error(f"Could not run CLI: {exc}.") from exc

    @server.tool(
        description=(
            "List the profiles scantailor-ocr-cli can use. Reads only, creates nothing. "
            "No path input."
        )
    )
    async def profile_list(ctx: Context) -> dict[str, Any]:
        await _ensure_capable()
        rc, out, err = await _run_cli(["--profile-list"])
        if rc == 1:
            _tool_error(_format_cli_error("CLI usage error", err))
        if rc != 0:
            _tool_error(_format_cli_error(f"CLI failed (exit {rc})", err))
        try:
            data = validate_cli_json(out)
        except ValueError as exc:
            _tool_error(str(exc))
        return {"state": "succeeded", "exit_code": 0, "profiles": data}

    @server.tool(
        description=(
            "Read a .ScanTailor project's settings, defaults, images (fixOrientation, pageSplit), "
            "and pages (deskew, selectContent, margins, output). Reads only, creates nothing. The "
            "project path must lie inside an allowed folder. Pass optional 'pages' (e.g. '1,3-5' "
            "or ['IMG_0012.jpg:L']) to return only a subset of pages."
        )
    )
    async def project_info(
        project: str,
        pages: str | list[str | int] | None = None,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        await _ensure_capable()
        if not project.lower().endswith(".scantailor"):
            _tool_error("Project path must end with .ScanTailor.")
        pages_spec: str | None = None
        if pages is not None:
            if isinstance(pages, str):
                pages_spec = pages.strip()
            elif isinstance(pages, list):
                if len(pages) == 0:
                    _tool_error("The pages parameter must not be empty.")
                items: list[str] = []
                for item in pages:
                    if isinstance(item, int) and not isinstance(item, bool):
                        if item < 1:
                            _tool_error(f"Invalid page index in pages: {item}.")
                        items.append(str(item))
                    elif isinstance(item, str) and item.strip():
                        items.append(item.strip())
                    else:
                        _tool_error("The pages list must contain positive integers or filenames.")
                pages_spec = ",".join(items)
            else:
                _tool_error(
                    "The pages parameter must be a string or a list of page indices/filenames."
                )
            if not pages_spec:
                _tool_error("The pages parameter must not be empty.")
        roots = await allowed_roots(ctx, state["configured_roots"])
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )
        try:
            resolved = resolve_allowed_path(project, roots)
            validate_project_paths(resolved, roots)
        except ValueError as exc:
            _tool_error(str(exc))
        args = ["--project-info"]
        if pages_spec is not None:
            args.append(f"--pages={pages_spec}")
        args.append(str(resolved))
        rc, out, err = await _run_cli(args)
        if rc == 1:
            _tool_error(_format_cli_error("CLI usage error", err))
        if rc == 2:
            return {"state": "refused", "exit_code": 2, "message": err.strip()}
        if rc != 0:
            _tool_error(_format_cli_error(f"CLI failed (exit {rc})", err))
        try:
            data = validate_cli_json(out)
        except ValueError as exc:
            _tool_error(str(exc))
        return {"state": "succeeded", "exit_code": 0, "project": data}

    @server.tool(
        description=(
            "Inspect the read-only export status of a .ScanTailor project without processing, "
            "exporting, creating folders, writing probe files, or copying OCR language files. "
            "Reports per-page status (up-to-date, missing, outdated, unverifiable), summary counts, "
            "quality warnings, target paths, existing overwrite conflicts, project/image "
            "collisions, OCR prerequisites, and export readiness. The project path and any "
            "export_folder must lie inside an allowed folder."
        )
    )
    async def export_status(
        project: str,
        pages: str | list[str | int] | None = None,
        export_folder: str | None = None,
        export_name: str | None = None,
        export_formats: str | list[str] | None = None,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        await _ensure_capable()
        if not isinstance(project, str) or not project.lower().endswith(".scantailor"):
            _tool_error("Project path must end with .ScanTailor.")
        pages_spec = _normalize_pages_spec(pages, "pages") if pages is not None else None

        if export_name is not None:
            _normalize_export_name(export_name)

        formats_arg: str | None = None
        if export_formats is not None:
            formats_arg = ",".join(_normalize_export_formats(export_formats))

        roots = await allowed_roots(ctx, state["configured_roots"])
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )
        try:
            resolved = resolve_allowed_path(project, roots)
            validate_project_paths(resolved, roots)
            export_folder_resolved: Path | None = None
            if export_folder is not None:
                if not isinstance(export_folder, str) or not export_folder.strip():
                    _tool_error("The export_folder parameter must not be empty.")
                export_folder_resolved = resolve_allowed_path(export_folder, roots)
            else:
                # Default export folder is the project file's parent directory.
                resolve_allowed_path(resolved.parent, roots)
        except ValueError as exc:
            _tool_error(str(exc))

        args = ["--export-status"]
        if pages_spec is not None:
            args.append(f"--pages={pages_spec}")
        if export_folder_resolved is not None:
            args.append(f"--export-folder={export_folder_resolved}")
        if export_name is not None:
            args.append(f"--export-name={export_name}")
        if formats_arg is not None:
            args.append(f"--export-formats={formats_arg}")
        args.append(str(resolved))

        rc, out, err = await _run_cli(args)
        if rc == 1:
            _tool_error(_format_cli_error("CLI usage error", err))
        if rc == 2:
            return {"state": "refused", "exit_code": 2, "message": err.strip()}
        if rc != 0:
            _tool_error(_format_cli_error(f"CLI failed (exit {rc})", err))
        try:
            data = validate_cli_json(out)
        except ValueError as exc:
            _tool_error(str(exc))
        return {"state": "succeeded", "exit_code": 0, "status": data}

    @server.tool(
        description=(
            "Export existing output files of a .ScanTailor project as a background job without "
            "running the processing pipeline, modifying or saving the project, creating output "
            "TIFFs, or updating caches. Returns immediately with a job_id (poll with run_status; "
            "cancel with run_cancel). Refuses missing or unreadable pages unconditionally. "
            "Outdated or unverifiable pages are refused unless allow_outdated=True. Existing "
            "export targets are refused unless overwrite=True (independent of allow_outdated). "
            "Note: if OCR is required and installed languages are spread across multiple folders, "
            "they may be copied into the user tessdata folder. The project path, referenced "
            "project paths, export_folder, and derived target paths must lie inside an allowed "
            "folder."
        )
    )
    async def export_only(
        project: str,
        pages: str | list[str | int] | None = None,
        export_folder: str | None = None,
        export_name: str | None = None,
        export_formats: str | list[str] | None = None,
        allow_outdated: Annotated[bool, BeforeValidator(_require_bool)] = False,
        overwrite: Annotated[bool, BeforeValidator(_require_bool)] = False,
        threads: Annotated[int | None, BeforeValidator(_reject_bool)] = None,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        job = await job_manager.start_export_only(
            ctx,
            project=project,
            pages=pages,
            export_folder=export_folder,
            export_name=export_name,
            export_formats=export_formats,
            allow_outdated=allow_outdated,
            overwrite=overwrite,
            threads=threads,
        )
        return {"job_id": job.id, "state": "running"}

    @server.tool(
        description=(
            "Start a run of scantailor-ocr-cli and return immediately with a job_id. "
            "Either 'folder' (create a new project) or 'project' (an existing .ScanTailor) "
            "is required, never both. Poll run_status for progress; cancel with run_cancel. "
            "Do not process a project that is open in ScanTailor OCR. "
            "Creation options (folder only): 'profile', 'dpi', 'project_file', and "
            "'output_folder' (also allowed with 'project' when 'save_project=false'). "
            "DPI override (folder and project): 'dpi_fix' (<n> or <HxV>, e.g. '300' or "
            "'300x300') overrides image DPI metadata (mutually exclusive with 'dpi'). "
            "Detection options (folder and project): 'orientation_detect' ('pages' or 'book', "
            "requires first_step 'fix-orientation' or omitted) detects page orientation before "
            "the first step ('pages' rotates only certain pages; 'book' also rotates uncertain "
            "pages like their neighbors or the majority, and the report carries "
            "'rotationDetection' per page where 'undecided' needs a manual check); "
            "'color_mode_detect' (bool, requires first_step before 'output' and last_step "
            "'margins' or later) detects each page's color mode after the Margins step and "
            "reports it per page; optional tuning flags 'color_detect_min_color' (0.0..1.0), "
            "'color_detect_use_picture_zones' (bool), and 'color_detect_min_picture' "
            "(0.01..0.95) require 'color_mode_detect=True'. "
            "'last_step' stops after 'fix-orientation', 'split-pages', 'deskew', "
            "'select-content', 'margins', 'output' (default), or 'export'. "
            "Use 'pages' (e.g. '1,3-5', 'IMG_0012.jpg:L', or a list of indices/filenames) to "
            "process or export only a subset of pages. "
            "Set 'save_project' to false for a non-destructive dry run (--no-save) that leaves "
            "the project file and regular output files untouched (use 'last_step' <= 'margins', "
            "or pass a separate 'output_folder' for probe outputs). "
            "Pass 'save_as' (project mode only; must end with .ScanTailor inside an allowed "
            "folder; cannot be combined with 'save_project=false') to save the run to a new "
            "project file while leaving the source project untouched. "
            "Optional pre-processing settings (applied before processing via --apply): "
            "'project_settings' (layoutDirection, ocr.languages, exportFormats), "
            "'defaults' (start values for new folder-mode projects; profile on disk stays "
            "unchanged), 'edits' (per-page overrides for deskew, selectContent, margins, and "
            "output with 'pages' selector), and 'image_edits' (per-image overrides for "
            "fixOrientation and pageSplit). "
            "Deviation triage overrides: 'deskew_deviation', 'content_deviation', and "
            "'margins_deviation' accept 'coef,threshold' strings (e.g. '1.5,1.0'). "
            "Export options (require 'export' or omitted 'last_step'): 'export_folder' sets "
            "the destination folder (instead of the project file's folder), 'export_name' sets "
            "the output base filename without extension, and 'export_formats' lists formats "
            "from 'pdf', 'txt', 'hocr', and 'alto' (cannot be combined with "
            "project_settings.exportFormats)."
        )
    )
    async def run_start(
        folder: str | None = None,
        project: str | None = None,
        profile: str | None = None,
        dpi: str | None = None,
        dpi_fix: str | None = None,
        project_file: str | None = None,
        output_folder: str | None = None,
        color_mode_detect: bool = False,
        color_detect_min_color: Annotated[float | None, BeforeValidator(_reject_bool)] = None,
        color_detect_use_picture_zones: bool | None = None,
        color_detect_min_picture: Annotated[float | None, BeforeValidator(_reject_bool)] = None,
        orientation_detect: str | None = None,
        first_step: str | None = None,
        last_step: str | None = None,
        threads: int | None = None,
        pages: str | list[str | int] | None = None,
        save_project: bool = True,
        save_as: str | None = None,
        project_settings: dict[str, Any] | None = None,
        defaults: dict[str, Any] | None = None,
        edits: list[dict[str, Any]] | None = None,
        image_edits: list[dict[str, Any]] | None = None,
        deskew_deviation: str | None = None,
        content_deviation: str | None = None,
        margins_deviation: str | None = None,
        export_folder: str | None = None,
        export_name: str | None = None,
        export_formats: list[str] | None = None,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        apply_doc = _build_apply_document(
            project_settings=project_settings,
            defaults=defaults,
            edits=edits,
            image_edits=image_edits,
        )
        job = await job_manager.start_job(
            ctx,
            folder=folder,
            project=project,
            profile=profile,
            dpi=dpi,
            dpi_fix=dpi_fix,
            project_file=project_file,
            output_folder=output_folder,
            color_mode_detect=color_mode_detect,
            color_detect_min_color=color_detect_min_color,
            color_detect_use_picture_zones=color_detect_use_picture_zones,
            color_detect_min_picture=color_detect_min_picture,
            orientation_detect=orientation_detect,
            first_step=first_step,
            last_step=last_step,
            threads=threads,
            pages=pages,
            save_project=save_project,
            save_as=save_as,
            apply_document=apply_doc,
            deskew_deviation=deskew_deviation,
            content_deviation=content_deviation,
            margins_deviation=margins_deviation,
            export_folder=export_folder,
            export_name=export_name,
            export_formats=export_formats,
        )
        return {"job_id": job.id, "state": "running"}

    @server.tool(
        description=(
            "Return the state of a run started with run_start: 'running' with step/done/total, "
            "or a terminal state. Terminal states 0/3/4/5 carry the full report; 1/2 carry a "
            "message."
        )
    )
    async def run_status(job_id: str, ctx: Context) -> dict[str, Any]:
        job = job_manager.get_job(job_id)
        return job.status()

    @server.tool(
        description=(
            "Cancel a running job. Returns immediately; the final result is available through "
            "run_status (state 'cancelled', exit_code 5). A finished job is not an error."
        )
    )
    async def run_cancel(job_id: str, ctx: Context) -> dict[str, Any]:
        job = job_manager.get_job(job_id)
        if job.finished.is_set():
            return {"job_id": job.id, "state": job.state, "cancel_requested": False}
        await job.cancel()
        return {"job_id": job.id, "state": job.state, "cancel_requested": job.cancel_requested}

    @server.tool(
        description=(
            "Render a scaled PNG preview of a page from an existing .ScanTailor project and "
            "return it directly as an image (plus JSON metadata). Reads only; does not modify "
            "the project or output files. 'page' is a 1-based page index or filename (with "
            "optional :L/:R). 'step' is one of 'fix-orientation', 'split-pages', 'deskew', "
            "'select-content', 'margins', 'output' (default: 'output' if present, else latest "
            "computed step). 'overlay' (default true) draws GUI-analog guides."
        )
    )
    async def page_preview(
        project: str,
        page: str | int,
        step: str | None = None,
        max_size: int = 1200,
        overlay: bool = True,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> list[TextContent | ImageContent]:
        await _ensure_capable()
        if not project.lower().endswith(".scantailor"):
            _tool_error("Project path must end with .ScanTailor.")
        if isinstance(page, bool) or (isinstance(page, int) and page < 1):
            _tool_error("The page parameter must be a positive integer or a page filename.")
        page_spec = str(page).strip() if isinstance(page, str) else str(page)
        if not page_spec:
            _tool_error("The page parameter must not be empty.")
        valid_steps = (
            "fix-orientation",
            "split-pages",
            "deskew",
            "select-content",
            "margins",
            "output",
        )
        if step is not None and step not in valid_steps:
            _tool_error(f"Unknown preview step: {step}.")
        if (
            isinstance(max_size, bool)
            or not isinstance(max_size, int)
            or not (64 <= max_size <= 2048)
        ):
            _tool_error("max_size must be an integer between 64 and 2048.")

        roots = await allowed_roots(ctx, state["configured_roots"])
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )
        try:
            resolved = resolve_allowed_path(project, roots)
            validate_project_paths(resolved, roots)
        except ValueError as exc:
            _tool_error(str(exc))

        preview_dir = Path(tempfile.mkdtemp(prefix="scantailor-ocr-preview-"))
        try:
            args = [
                f"--render-preview={preview_dir}",
                f"--pages={page_spec}",
                f"--preview-size={max_size}",
            ]
            if step is not None:
                args.append(f"--preview-step={step}")
            if not overlay:
                args.append("--no-overlay")
            args.append(str(resolved))

            rc, out, err = await _run_cli(args)
            if rc == 1:
                _tool_error(_format_cli_error("CLI usage error", err))
            if rc != 0:
                _tool_error(_format_cli_error(f"CLI preview failed (exit {rc})", err))
            try:
                manifest = validate_cli_json(out)
            except ValueError as exc:
                _tool_error(str(exc))
            previews = manifest.get("previews")
            if not isinstance(previews, list) or len(previews) == 0:
                _tool_error("CLI produced no preview image.")
            first = previews[0]
            png_path = Path(first["previewFile"])
            if not png_path.resolve().is_relative_to(preview_dir.resolve()):
                _tool_error("Preview image escaped temporary directory.")
            if not png_path.is_file():
                _tool_error(f"Preview image missing: {png_path}.")
            b64 = base64.b64encode(png_path.read_bytes()).decode("ascii")
            meta = {k: v for k, v in first.items() if k != "previewFile"}
            return [
                TextContent(type="text", text=json.dumps(meta)),
                ImageContent(type="image", data=b64, mime_type="image/png"),
            ]
        finally:
            shutil.rmtree(preview_dir, ignore_errors=True)

    @server.tool(
        description=(
            "Apply per-page edits, per-image edits, project defaults, and/or project-wide "
            "settings to an existing .ScanTailor project via scantailor-ocr-cli --apply and "
            "reprocess up to 'last_step'. Returns a job_id (poll with run_status). 'edits' holds "
            "per-page overrides (deskew, selectContent, margins, output) using the same nested "
            "schema as project_info (e.g. {'pages': [{'file': 'IMG_0012.jpg', 'side': 'left'}], "
            "'deskew': {'angleDeg': 1.4}, 'output': {'colorMode': 'color-grayscale'}}). "
            "'image_edits' holds per-image overrides (fixOrientation, pageSplit), and 'defaults' "
            "updates project-level default settings. For existing projects, consider running with "
            "save_project=false first to verify before saving, or pass 'save_as' (a .ScanTailor "
            "path inside an allowed folder; cannot be combined with save_project=false) to save "
            "the edited project to a new file without modifying the source project. Optional "
            "'dpi_fix' (<n> or <HxV>) overrides image DPI metadata."
        )
    )
    async def project_apply_edits(
        project: str,
        edits: list[dict[str, Any]] | None = None,
        image_edits: list[dict[str, Any]] | None = None,
        defaults: dict[str, Any] | None = None,
        project_settings: dict[str, Any] | None = None,
        pages: str | list[str | int] | None = None,
        first_step: str | None = None,
        last_step: str = "output",
        save_project: bool = True,
        save_as: str | None = None,
        output_folder: str | None = None,
        dpi_fix: str | None = None,
        threads: int | None = None,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        apply_doc = _build_apply_document(
            project_settings=project_settings,
            defaults=defaults,
            edits=edits,
            image_edits=image_edits,
        )
        if apply_doc is None:
            _tool_error(
                "Provide at least one of 'edits', 'image_edits', 'defaults', or 'project_settings'."
            )
        job = await job_manager.start_job(
            ctx,
            project=project,
            first_step=first_step,
            last_step=last_step,
            pages=pages,
            save_project=save_project,
            save_as=save_as,
            output_folder=output_folder,
            dpi_fix=dpi_fix,
            threads=threads,
            apply_document=apply_doc,
        )
        return {"job_id": job.id, "state": "running"}

    @server.tool(
        description=(
            "Insert new image files into and/or remove pages/images from an existing .ScanTailor "
            "project and reprocess. Returns immediately with a job_id (poll with run_status). "
            "Provide at least one of 'insert_images' (list of image paths inside an allowed "
            "folder) or 'remove_pages' (page selector string such as '1,3-5' or 'IMG_0012.jpg:L', "
            "or list of 1-based indices/filenames). Optional 'insert_before' or 'insert_after' "
            "(1-based image index or filename, mutually exclusive, require 'insert_images') "
            "controls placement (default: appended at the end). The project path and all inserted "
            "image paths must lie inside an allowed folder. Supports 'dpi_fix' (<n> or <HxV>) to "
            "override image DPI metadata, 'save_project' (set false for a dry run via --no-save), "
            "and 'save_as' (a .ScanTailor path inside an allowed folder; cannot be combined with "
            "save_project=false) to save to a new file while leaving the source project untouched. "
            "Optional 'last_step', 'pages', and 'threads' control reprocessing."
        )
    )
    async def project_modify_pages(
        project: str,
        insert_images: list[str] | None = None,
        insert_before: str | None = None,
        insert_after: str | None = None,
        remove_pages: str | list[str | Annotated[int, BeforeValidator(_reject_bool)]] | None = None,
        dpi_fix: str | None = None,
        save_as: str | None = None,
        save_project: bool = True,
        last_step: str | None = None,
        pages: str | list[str | int] | None = None,
        threads: int | None = None,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        if insert_images is None and remove_pages is None:
            _tool_error("Provide at least one of 'insert_images' or 'remove_pages'.")
        job = await job_manager.start_job(
            ctx,
            project=project,
            insert_images=insert_images,
            insert_before=insert_before,
            insert_after=insert_after,
            remove_pages=remove_pages,
            dpi_fix=dpi_fix,
            save_as=save_as,
            save_project=save_project,
            last_step=last_step,
            pages=pages,
            threads=threads,
        )
        return {"job_id": job.id, "state": "running"}

    @server.tool(
        description=(
            "Compare two .ScanTailor project files semantically using --project-info (no raw XML "
            "noise). Reports differences in project settings, defaults, added/removed/changed "
            "pages, and added/removed/changed images. Reads only; both paths must lie inside an "
            "allowed folder."
        )
    )
    async def project_diff(
        before_project: str,
        after_project: str,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        await _ensure_capable()
        for label, path in (("before_project", before_project), ("after_project", after_project)):
            if not path.lower().endswith(".scantailor"):
                _tool_error(f"{label} path must end with .ScanTailor.")
        roots = await allowed_roots(ctx, state["configured_roots"])
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )
        try:
            before_resolved = resolve_allowed_path(before_project, roots)
            after_resolved = resolve_allowed_path(after_project, roots)
            validate_project_paths(before_resolved, roots)
            validate_project_paths(after_resolved, roots)
        except ValueError as exc:
            _tool_error(str(exc))

        async def _load_info(path: Path) -> dict[str, Any]:
            rc, out, err = await _run_cli(["--project-info", str(path)])
            if rc == 1:
                _tool_error(_format_cli_error("CLI usage error", err))
            if rc == 2:
                _tool_error(_format_cli_error(f"Project unreadable ({path.name})", err))
            if rc != 0:
                _tool_error(_format_cli_error(f"CLI failed (exit {rc})", err))
            try:
                return validate_cli_json(out)
            except ValueError as exc:
                raise _make_tool_error(str(exc)) from exc

        before_data = await _load_info(before_resolved)
        after_data = await _load_info(after_resolved)
        return {
            "state": "succeeded",
            "exit_code": 0,
            "diff": _diff_projects(before_data, after_data),
        }

    @server.tool(
        description=(
            "Render multiple pages of an existing .ScanTailor project into a single contact-sheet "
            "grid PNG and return it directly as an image plus a JSON tile manifest (row/col per "
            "page). Reads only; does not modify the project. Useful for triaging many pages in one "
            "call."
        )
    )
    async def contact_sheet_preview(
        project: str,
        pages: str | list[str | int] | None = None,
        step: str | None = None,
        columns: int = 4,
        tile_size: int = 360,
        overlay: bool = True,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> list[TextContent | ImageContent]:
        await _ensure_capable()
        if not project.lower().endswith(".scantailor"):
            _tool_error("Project path must end with .ScanTailor.")
        pages_spec: str | None = None
        if pages is not None:
            if isinstance(pages, str):
                pages_spec = pages.strip()
            elif isinstance(pages, list):
                if len(pages) == 0:
                    _tool_error("The pages parameter must not be empty.")
                items: list[str] = []
                for item in pages:
                    if isinstance(item, int) and not isinstance(item, bool):
                        if item < 1:
                            _tool_error(f"Invalid page index in pages: {item}.")
                        items.append(str(item))
                    elif isinstance(item, str) and item.strip():
                        items.append(item.strip())
                    else:
                        _tool_error("The pages list must contain positive integers or filenames.")
                pages_spec = ",".join(items)
            else:
                _tool_error(
                    "The pages parameter must be a string or a list of page indices/filenames."
                )
            if not pages_spec:
                _tool_error("The pages parameter must not be empty.")
        valid_steps = (
            "fix-orientation",
            "split-pages",
            "deskew",
            "select-content",
            "margins",
            "output",
        )
        if step is not None and step not in valid_steps:
            _tool_error(f"Unknown preview step: {step}.")
        if isinstance(columns, bool) or not isinstance(columns, int) or not (1 <= columns <= 8):
            _tool_error("columns must be an integer between 1 and 8.")
        if (
            isinstance(tile_size, bool)
            or not isinstance(tile_size, int)
            or not (64 <= tile_size <= 800)
        ):
            _tool_error("tile_size must be an integer between 64 and 800.")

        roots = await allowed_roots(ctx, state["configured_roots"])
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )
        try:
            resolved = resolve_allowed_path(project, roots)
            validate_project_paths(resolved, roots)
        except ValueError as exc:
            _tool_error(str(exc))

        tmp_dir = Path(tempfile.mkdtemp(prefix="scantailor-ocr-contact-"))
        sheet_path = tmp_dir / "contact_sheet.png"
        try:
            args = [
                f"--render-contact-sheet={sheet_path}",
                f"--contact-cols={columns}",
                f"--preview-size={tile_size}",
            ]
            if pages_spec is not None:
                args.append(f"--pages={pages_spec}")
            if step is not None:
                args.append(f"--preview-step={step}")
            if not overlay:
                args.append("--no-overlay")
            args.append(str(resolved))

            rc, out, err = await _run_cli(args)
            if rc == 1:
                _tool_error(_format_cli_error("CLI usage error", err))
            if rc != 0:
                _tool_error(_format_cli_error(f"CLI contact sheet failed (exit {rc})", err))
            try:
                manifest = validate_cli_json(out)
            except ValueError as exc:
                _tool_error(str(exc))
            if not sheet_path.is_file():
                _tool_error("CLI produced no contact sheet image.")
            b64 = base64.b64encode(sheet_path.read_bytes()).decode("ascii")
            meta = {k: v for k, v in manifest.items() if k != "contactSheetFile"}
            return [
                TextContent(type="text", text=json.dumps(meta)),
                ImageContent(type="image", data=b64, mime_type="image/png"),
            ]
        finally:
            shutil.rmtree(tmp_dir, ignore_errors=True)

    @server.tool(
        description=(
            "Relink moved image files and/or update outputFolder in an existing .ScanTailor "
            "project via scantailor-ocr-cli --relink without running image processing. "
            "Pass 'prefix_map' ({old_prefix: new_prefix}) to rewrite matching image/directory "
            "prefixes ('old_prefix' may reference a moved/external path; 'new_prefix' must lie "
            "inside an allowed folder), 'output_folder' to update the project's output folder, "
            "'save_project=false' for a diagnostic dry run (--no-save) reporting missing/relinked "
            "counts without modifying the project file, or 'save_as' to write to a new "
            ".ScanTailor file (cannot be combined with save_project=false)."
        )
    )
    async def project_relink(
        project: str,
        prefix_map: dict[str, str] | None = None,
        output_folder: str | None = None,
        save_as: str | None = None,
        save_project: bool = True,
        ctx: Context = None,  # type: ignore[assignment]
    ) -> dict[str, Any]:
        await _ensure_capable()
        if not isinstance(project, str) or not project.lower().endswith(".scantailor"):
            _tool_error("Project path must end with .ScanTailor.")
        if not isinstance(save_project, bool):
            _tool_error("save_project must be a boolean.")
        if save_as is not None:
            if not save_project:
                _tool_error("save_as cannot be used with save_project=False.")
            if not isinstance(save_as, str) or not save_as.lower().endswith(".scantailor"):
                _tool_error("save_as path must end with .ScanTailor.")
        if output_folder is not None and (
            not isinstance(output_folder, str) or not output_folder.strip()
        ):
            _tool_error("output_folder must be a non-empty string.")
        if prefix_map is not None:
            if not isinstance(prefix_map, dict):
                _tool_error("prefix_map must be a dictionary.")
            for old_prefix, new_prefix in prefix_map.items():
                if not isinstance(old_prefix, str) or not old_prefix.strip():
                    _tool_error("prefix_map keys must be non-empty strings.")
                if "=" in old_prefix:
                    _tool_error("prefix_map keys must not contain '='.")
                if not isinstance(new_prefix, str) or not new_prefix.strip():
                    _tool_error("prefix_map values must be non-empty strings.")

        roots = await allowed_roots(ctx, state["configured_roots"])
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )
        try:
            resolved_project = resolve_allowed_path(project, roots)
            resolved_out = (
                resolve_allowed_path(output_folder, roots) if output_folder is not None else None
            )
            resolved_save_as = resolve_allowed_path(save_as, roots) if save_as is not None else None
            resolved_prefixes: list[tuple[str, Path]] = []
            if prefix_map is not None:
                for old_prefix, new_prefix in prefix_map.items():
                    resolved_prefixes.append(
                        (old_prefix.strip(), resolve_allowed_path(new_prefix, roots))
                    )
        except ValueError as exc:
            _tool_error(str(exc))

        args = ["--relink"]
        for old_prefix, resolved_new in resolved_prefixes:
            args.append(f"--relink-prefix={old_prefix}={resolved_new}")
        if resolved_out is not None:
            args.append(f"--output-folder={resolved_out}")
        if resolved_save_as is not None:
            args.append(f"--save-as={resolved_save_as}")
        if not save_project:
            args.append("--no-save")
        args.append(str(resolved_project))

        rc, out, err = await _run_cli(args)
        if rc == 1:
            _tool_error(_format_cli_error("CLI usage error", err))
        if rc in (2, 6):
            return {"state": "refused", "exit_code": rc, "message": err.strip()}
        if rc != 0:
            _tool_error(_format_cli_error(f"CLI failed (exit {rc})", err))
        try:
            data = validate_cli_json(out)
        except ValueError as exc:
            _tool_error(str(exc))
        return {"state": "succeeded", "exit_code": 0, "relink": data}

    return server, state


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(prog="scantailor-ocr-mcp")
    parser.add_argument(
        "--allow-root",
        action="append",
        default=[],
        metavar="FOLDER",
        help="Allowed folder (may be given more than once).",
    )
    parser.add_argument(
        "--max-runs", type=int, default=1, metavar="N", help="Maximum concurrent runs (default 1)."
    )
    parser.add_argument(
        "--log-level",
        default="INFO",
        choices=["DEBUG", "INFO", "WARNING", "ERROR"],
        help="Logging level for server diagnostics on stderr (default INFO).",
    )
    args = parser.parse_args(argv)
    if args.max_runs <= 0:
        parser.error("--max-runs must be a positive integer")
    return args


def main() -> None:
    args = parse_args()
    logging.basicConfig(
        level=getattr(logging, args.log_level),
        stream=sys.stderr,
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )
    configured = []
    for folder in args.allow_root:
        try:
            configured.append(resolve_path(folder))
        except (OSError, RuntimeError) as exc:
            logger.error("Could not resolve allowed root %s: %s", folder, exc)
    server, _state = build_server(configured, max_runs=args.max_runs)
    server.run(transport="stdio")


if __name__ == "__main__":
    main()
