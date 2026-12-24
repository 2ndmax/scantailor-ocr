"""Run jobs: start, status, cancel, and shutdown cleanup."""

from __future__ import annotations

import asyncio
import contextlib
import json
import logging
import math
import shutil
import signal
import subprocess
import sys
import tempfile
import uuid
from collections import deque
from pathlib import Path
from typing import Any, NoReturn

import anyio
from mcp.server.mcpserver.exceptions import ToolError

from .console import ensure_console
from .roots import allowed_roots, normalize_path_key, resolve_allowed_path, validate_project_paths
from .validation import validate_cli_json

logger = logging.getLogger(__name__)

LAST_STEPS = {
    "fix-orientation",
    "split-pages",
    "deskew",
    "select-content",
    "margins",
    "output",
    "export",
}
EXPORT_FORMATS = {"pdf", "txt", "hocr", "alto"}
MAX_STDERR_TAIL = 64 * 1024
MAX_PROGRESS_EVENTS = 1000
MAX_FINISHED_JOBS = 100
CANCEL_WAIT_TIMEOUT = 30.0
CANCEL_GRACE_SECONDS = 10.0
DEFAULT_JOB_TIMEOUT_SECONDS = 3600.0


def _tool_error(message: str) -> NoReturn:
    if message and not message.endswith((".", "!", "?")):
        message = f"{message}."
    raise ToolError(message)


def _resolve_allowed(raw: str | Path, roots: list[Path]) -> Path:
    try:
        return resolve_allowed_path(raw, roots)
    except ValueError as exc:
        _tool_error(str(exc))


def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _normalize_pages_spec(value: Any, name: str) -> str:
    if isinstance(value, str):
        spec = value.strip()
    elif isinstance(value, list):
        if len(value) == 0:
            _tool_error(f"The {name} parameter must not be empty.")
        items: list[str] = []
        for item in value:
            if _is_int(item):
                if item < 1:
                    _tool_error(f"Invalid page index in {name}: {item}.")
                items.append(str(item))
            elif isinstance(item, str) and item.strip():
                items.append(item.strip())
            else:
                _tool_error(f"The {name} list must contain positive integers or filenames.")
        spec = ",".join(items)
    else:
        _tool_error(f"The {name} parameter must be a string or a list of page indices/filenames.")
    if not spec:
        _tool_error(f"The {name} parameter must not be empty.")
    return spec


def _normalize_export_name(value: Any) -> str:
    if not isinstance(value, str) or not value.strip():
        _tool_error("The export_name parameter must not be empty.")
    stripped = value.strip()
    if any(ch in value for ch in ("/", "\\", "\x00")) or stripped in (".", ".."):
        _tool_error("The export_name parameter must be a filename without path separators.")
    return value


def _export_base_name(export_name: str | None, project_path: Path) -> str:
    raw = export_name.strip() if export_name is not None else project_path.stem
    lower = raw.lower()
    for ext in (".pdf", ".txt", ".hocr", ".xml"):
        if lower.endswith(ext):
            raw = raw[: -len(ext)]
            break
    if not raw or raw in (".", "..") or any(ch in raw for ch in ("/", "\\", "\x00")):
        _tool_error("The export_name parameter must produce a valid filename without extension.")
    return raw


def _normalize_export_formats(value: Any) -> list[str]:
    if isinstance(value, str):
        raw_formats = [p.strip().lower() for p in value.replace("+", ",").split(",")]
    elif isinstance(value, list):
        if len(value) == 0:
            _tool_error("export_formats must not be empty.")
        if any(not isinstance(f, str) for f in value):
            _tool_error("The export_formats parameter must be a list of: pdf, txt, hocr, alto.")
        raw_formats = [f.strip().lower() for f in value]
    else:
        _tool_error(
            "The export_formats parameter must be a string or list of: pdf, txt, hocr, alto."
        )
    if not raw_formats or any(f not in EXPORT_FORMATS for f in raw_formats):
        _tool_error("The export_formats parameter must only contain: pdf, txt, hocr, alto.")
    return raw_formats


def _validate_derived_export_targets(
    export_folder: Path,
    base_name: str,
    formats: list[str] | None,
    roots: list[Path],
) -> None:
    check_formats = formats if formats is not None else list(EXPORT_FORMATS)
    for fmt in check_formats:
        target = (
            export_folder / f"{base_name}_alto"
            if fmt == "alto"
            else export_folder / f"{base_name}.{fmt}"
        )
        _resolve_allowed(target, roots)


def _validate_float_range(value: Any, name: str, min_val: float, max_val: float) -> float:
    if (
        isinstance(value, bool)
        or not isinstance(value, (int, float))
        or not math.isfinite(float(value))
    ):
        _tool_error(f"{name} must be a finite number between {min_val} and {max_val}.")
    num = float(value)
    if not (min_val <= num <= max_val):
        _tool_error(f"{name} must be between {min_val} and {max_val}.")
    return num


def _parse_int(value: Any, default: int = 0) -> int:
    if isinstance(value, bool):
        return default
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        try:
            return int(value)
        except ValueError:
            return default
    return default


def parse_dpi_value(value: str) -> bool:
    parts = value.strip().lower().split("x")
    if not parts or len(parts) > 2 or any(not p for p in parts):
        return False
    for part in parts:
        if not part.isascii() or not part.isdigit():
            return False
        if int(part) <= 0:
            return False
    return True


def parse_deviation_value(value: str) -> bool:
    parts = value.strip().split(",")
    if len(parts) != 2:
        return False
    try:
        coef = float(parts[0].strip())
        threshold = float(parts[1].strip())
    except ValueError:
        return False
    return math.isfinite(coef) and math.isfinite(threshold) and coef >= 0.0 and threshold >= 0.0


def default_project_file(folder: Path) -> Path:
    name = folder.name
    if not name:
        name = "project"
    return (folder / (name + ".ScanTailor")).resolve()


class Job:
    """One running or finished CLI run."""

    def __init__(
        self,
        job_id: str,
        cli: Path,
        project_key: str,
        report_dir: Path,
        report_path: Path,
        *,
        export_key: str | None = None,
        cancel_grace: float = CANCEL_GRACE_SECONDS,
        run_timeout: float = DEFAULT_JOB_TIMEOUT_SECONDS,
    ):
        self.id = job_id
        self.cli = cli
        self.project_key = project_key
        self.export_key = export_key
        self.report_dir = report_dir
        self.report_path = report_path
        self.cancel_grace = cancel_grace
        self.run_timeout = run_timeout
        self.args: list[str] = []
        self.process: Any = None
        self.stdout_task: asyncio.Task | None = None
        self.stderr_task: asyncio.Task | None = None
        self.wait_task: asyncio.Task | None = None
        self.cancel_escalation_task: asyncio.Task | None = None
        self.finished = asyncio.Event()

        self.state = "running"
        self.exit_code: int | None = None
        self.step: str | None = None
        self.done: int = 0
        self.total: int = 0
        self.passes_started: int = 0
        self.cancel_requested: bool = False
        self.cancel_signal_sent: bool = False
        self.progress_events: deque[dict[str, Any]] = deque(maxlen=MAX_PROGRESS_EVENTS)
        self.stderr_tail: str = ""
        self.report: dict[str, Any] | None = None
        self.message: str | None = None

    async def _read_stdout(self) -> None:
        buf = b""
        try:
            while True:
                try:
                    data = await self.process.stdout.receive(4096)
                except Exception:
                    break
                if not data:
                    break
                buf += data
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    line = line.rstrip(b"\r")
                    if not line.strip():
                        continue
                    text = line.decode("utf-8", "replace")
                    try:
                        obj = json.loads(text)
                    except json.JSONDecodeError:
                        logger.warning("non-JSON stdout line from CLI: %s", text)
                        continue
                    if not isinstance(obj, dict):
                        logger.warning("non-dict JSON stdout line from CLI: %s", text)
                        continue
                    self.progress_events.append(obj)
                    self._update_progress(obj)
        finally:
            if buf.strip():
                text = buf.decode("utf-8", "replace").strip()
                if text:
                    try:
                        obj = json.loads(text)
                        if isinstance(obj, dict):
                            self.progress_events.append(obj)
                            self._update_progress(obj)
                        else:
                            logger.warning("non-dict JSON stdout line from CLI: %s", text)
                    except json.JSONDecodeError:
                        logger.warning("non-JSON stdout line from CLI: %s", text)

    def _update_progress(self, obj: dict[str, Any]) -> None:
        event = obj.get("event")
        if event == "pass-start":
            self.passes_started += 1
            if "step" in obj and isinstance(obj.get("step"), str):
                self.step = obj.get("step")
            if "total" in obj:
                self.total = _parse_int(obj.get("total"))
            self.done = 0
        elif event == "page":
            if "step" in obj and isinstance(obj.get("step"), str):
                self.step = obj.get("step")
            if "done" in obj:
                self.done = _parse_int(obj.get("done"))
            if "total" in obj:
                self.total = _parse_int(obj.get("total"))
        elif event == "export":
            self.step = "export"
            if "done" in obj:
                self.done = _parse_int(obj.get("done"))
            if "total" in obj:
                self.total = _parse_int(obj.get("total"))

    async def _read_stderr(self) -> None:
        buf = b""
        try:
            while True:
                try:
                    data = await self.process.stderr.receive(4096)
                except Exception:
                    break
                if not data:
                    break
                buf += data
                if len(buf) > MAX_STDERR_TAIL * 2:
                    buf = buf[-MAX_STDERR_TAIL:]
        finally:
            text = buf.decode("utf-8", "replace")
            if len(text) > MAX_STDERR_TAIL:
                text = text[-MAX_STDERR_TAIL:]
            self.stderr_tail = text

    async def _wait(self) -> None:
        try:
            if self.process is None:
                self.state = "crashed"
                self.message = "CLI process was not started."
                return
            try:
                if self.run_timeout > 0:
                    await asyncio.wait_for(self.process.wait(), timeout=self.run_timeout)
                else:
                    await self.process.wait()
            except TimeoutError:
                logger.warning(
                    "CLI run %s timed out after %.1fs; killing", self.id, self.run_timeout
                )
                with contextlib.suppress(Exception):
                    self.process.kill()
                with contextlib.suppress(Exception):
                    await self.process.wait()
                for task in (self.stdout_task, self.stderr_task):
                    if task is not None and not task.done():
                        task.cancel()
                        with contextlib.suppress(asyncio.CancelledError, Exception):
                            await task
                with contextlib.suppress(Exception):
                    await self.process.aclose()
                shutil.rmtree(self.report_dir, ignore_errors=True)
                self.state = "crashed"
                self.message = f"CLI run timed out after {self.run_timeout:g}s."
                return
            except Exception as exc:  # pragma: no cover - defensive
                logger.exception("waiting for CLI failed: %s", exc)
            self.exit_code = self.process.returncode
            # make sure readers are done
            for task in (self.stdout_task, self.stderr_task):
                if task is not None and not task.done():
                    with contextlib.suppress(Exception):
                        await task
            with contextlib.suppress(Exception):
                await self.process.aclose()
            try:
                await self._finalize()
            except Exception as exc:  # pragma: no cover - defensive
                logger.exception("finalizing CLI job %s failed: %s", self.id, exc)
                self.state = "crashed"
                self.message = str(exc) or "Failed to finalize CLI run."
        finally:
            self.finished.set()
            esc = self.cancel_escalation_task
            current = asyncio.current_task()
            if esc is not None and esc is not current and not esc.done():
                esc.cancel()

    async def _finalize(self) -> None:
        report = None
        if self.report_path.exists():
            try:
                report = validate_cli_json(self.report_path.read_text(encoding="utf-8"))
            except (ValueError, OSError, json.JSONDecodeError) as exc:
                logger.warning("could not read report %s: %s", self.report_path, exc)
                report = None
        self.report = report
        # The report is in memory now. Its folder goes at once, as a client may end the server
        # without letting it clean up.
        shutil.rmtree(self.report_dir, ignore_errors=True)

        rc = self.exit_code
        stderr = self.stderr_tail.strip()
        if rc == 0:
            self.state = "succeeded" if report is not None else "crashed"
        elif rc == 3:
            self.state = "pages_failed" if report is not None else "crashed"
        elif rc == 4:
            self.state = "export_failed" if report is not None else "crashed"
        elif rc == 5:
            self.state = "cancelled" if report is not None else "crashed"
        elif rc in (1, 2, 6):
            self.state = "refused"
        else:
            self.state = "crashed"

        if self.state == "crashed":
            self.message = stderr or f"CLI exited with code {rc} without a report."
        elif self.state == "refused":
            self.message = stderr or f"CLI refused inputs with exit code {rc}."

    async def _send_cancel(self) -> None:
        if self.process is None:
            return
        try:
            if sys.platform == "win32":
                self.process.send_signal(signal.CTRL_BREAK_EVENT)
            else:
                self.process.send_signal(signal.SIGINT)
        except (ProcessLookupError, OSError) as exc:
            logger.warning("could not send cancel signal: %s", exc)

    async def _escalate_cancel(self) -> None:
        try:
            await asyncio.wait_for(self.finished.wait(), timeout=self.cancel_grace)
        except TimeoutError:
            if not self.finished.is_set():
                logger.warning(
                    "run %s did not exit within %.1fs after cancel; killing",
                    self.id,
                    self.cancel_grace,
                )
                self.message = "CLI process did not respond to cancel and was killed."
                await self.kill()

    async def cancel(self) -> None:
        if self.finished.is_set():
            self.cancel_requested = False
            return
        if not self.cancel_signal_sent:
            self.cancel_signal_sent = True
            self.cancel_requested = True
            await self._send_cancel()
            if self.cancel_escalation_task is None:
                self.cancel_escalation_task = asyncio.create_task(self._escalate_cancel())
        else:
            self.cancel_requested = True

    def status(self) -> dict[str, Any]:
        if self.state == "running":
            return {
                "job_id": self.id,
                "state": "running",
                "exit_code": None,
                "step": self.step,
                "done": self.done,
                "total": self.total,
                "passes_started": self.passes_started,
                "cancel_requested": self.cancel_requested,
            }
        result: dict[str, Any] = {
            "job_id": self.id,
            "state": self.state,
            "exit_code": self.exit_code,
        }
        if self.state in ("succeeded", "pages_failed", "export_failed", "cancelled"):
            result["report"] = self.report
        elif self.state in ("refused", "crashed"):
            result["message"] = self.message
        return result

    async def kill(self) -> None:
        try:
            if self.state == "running":
                self.state = "crashed"
                self.message = self.message or "CLI process was killed."
            shutil.rmtree(self.report_dir, ignore_errors=True)
            if self.process is not None:
                with contextlib.suppress(Exception):
                    self.process.kill()
            current = asyncio.current_task()
            for task in (
                self.stdout_task,
                self.stderr_task,
                self.wait_task,
                self.cancel_escalation_task,
            ):
                if task is not None and task is not current and not task.done():
                    task.cancel()
                    with contextlib.suppress(asyncio.CancelledError, Exception):
                        await task
            if self.process is not None:
                with contextlib.suppress(Exception):
                    await self.process.wait()
                with contextlib.suppress(Exception):
                    await self.process.aclose()
        finally:
            if self.state == "running":
                self.state = "crashed"
                self.message = self.message or "CLI process was killed."
            self.finished.set()


class JobManager:
    def __init__(
        self,
        cli: Path | None,
        capable: bool,
        capability_message: str,
        configured_roots: list[Path],
        max_runs: int,
        max_finished_jobs: int = MAX_FINISHED_JOBS,
        *,
        cancel_grace: float = CANCEL_GRACE_SECONDS,
        job_timeout: float = DEFAULT_JOB_TIMEOUT_SECONDS,
    ):
        self.cli = cli
        self.capable = capable
        self.capability_message = capability_message
        self.configured_roots = configured_roots
        self.max_runs = max_runs
        self.max_finished_jobs = max_finished_jobs
        self.cancel_grace = cancel_grace
        self.job_timeout = job_timeout
        self.jobs: dict[str, Job] = {}
        self._console_ready = False
        self._shutting_down = False

    def _ensure_capable(self) -> None:
        if self.cli is None or not self.capable:
            _tool_error(self.capability_message)

    def _prune_finished_jobs(self) -> None:
        if self.max_finished_jobs < 0:
            return
        finished_ids = [
            jid
            for jid, job in self.jobs.items()
            if job.state != "running" and job.finished.is_set()
        ]
        excess = len(finished_ids) - self.max_finished_jobs
        for jid in finished_ids[: max(0, excess)]:
            del self.jobs[jid]

    async def start_job(
        self,
        ctx: Any,
        folder: str | None = None,
        project: str | None = None,
        profile: str | None = None,
        dpi: str | None = None,
        dpi_fix: str | None = None,
        project_file: str | None = None,
        output_folder: str | None = None,
        color_mode_detect: bool = False,
        color_detect_min_color: float | None = None,
        color_detect_use_picture_zones: bool | None = None,
        color_detect_min_picture: float | None = None,
        orientation_detect: str | None = None,
        first_step: str | None = None,
        last_step: str | None = None,
        threads: int | None = None,
        pages: str | list[str | int] | None = None,
        save_project: bool = True,
        save_as: str | None = None,
        apply_document: dict[str, Any] | None = None,
        deskew_deviation: str | None = None,
        content_deviation: str | None = None,
        margins_deviation: str | None = None,
        export_folder: str | None = None,
        export_name: str | None = None,
        export_formats: list[str] | None = None,
        insert_images: list[str] | None = None,
        insert_before: str | None = None,
        insert_after: str | None = None,
        remove_pages: str | list[str | int] | None = None,
    ) -> Job:
        self._ensure_capable()
        if self._shutting_down:
            _tool_error("Server is shutting down.")
        self._prune_finished_jobs()

        # source check
        has_folder = folder is not None
        has_project = project is not None
        if has_folder == has_project:
            _tool_error("Exactly one of 'folder' or 'project' is required.")

        creation_options_used = (
            profile is not None
            or dpi is not None
            or project_file is not None
            or (output_folder is not None and save_project)
        )
        if has_project and creation_options_used:
            _tool_error("Creation options cannot be used with 'project'.")

        has_page_modifications = (
            insert_images is not None
            or insert_before is not None
            or insert_after is not None
            or remove_pages is not None
        )
        if has_folder and has_page_modifications:
            _tool_error(
                "insert_images, insert_before, insert_after, and remove_pages are only allowed "
                "with 'project'."
            )

        if insert_images is not None:
            if (
                not isinstance(insert_images, list)
                or len(insert_images) == 0
                or any(not isinstance(p, str) or not p.strip() for p in insert_images)
            ):
                _tool_error("insert_images must be a non-empty list of non-empty file paths.")
        if insert_before is not None and (
            not isinstance(insert_before, str) or not insert_before.strip()
        ):
            _tool_error("insert_before must be a non-empty string.")
        if insert_after is not None and (
            not isinstance(insert_after, str) or not insert_after.strip()
        ):
            _tool_error("insert_after must be a non-empty string.")
        if insert_before is not None and insert_after is not None:
            _tool_error("Cannot combine 'insert_before' with 'insert_after'.")
        if (insert_before is not None or insert_after is not None) and insert_images is None:
            _tool_error("insert_before and insert_after require insert_images.")

        if save_as is not None:
            if has_folder:
                _tool_error("save_as is only for existing projects; use project_file with folder.")
            if not save_project:
                _tool_error("save_as cannot be used with save_project=False.")
            if not isinstance(save_as, str) or not save_as.lower().endswith(".scantailor"):
                _tool_error("save_as path must end with .ScanTailor.")

        has_color_detect_options = (
            color_detect_min_color is not None
            or color_detect_use_picture_zones is not None
            or color_detect_min_picture is not None
        )
        if has_color_detect_options and not color_mode_detect:
            _tool_error("color_detect_* options require color_mode_detect=True.")

        min_color_val: float | None = None
        if color_detect_min_color is not None:
            min_color_val = _validate_float_range(
                color_detect_min_color, "color_detect_min_color", 0.0, 1.0
            )
        if color_detect_use_picture_zones is not None and not isinstance(
            color_detect_use_picture_zones, bool
        ):
            _tool_error("color_detect_use_picture_zones must be a boolean.")
        min_picture_val: float | None = None
        if color_detect_min_picture is not None:
            min_picture_val = _validate_float_range(
                color_detect_min_picture, "color_detect_min_picture", 0.01, 0.95
            )

        # types
        if first_step is not None and (
            not isinstance(first_step, str)
            or first_step not in LAST_STEPS
            or first_step == "export"
        ):
            _tool_error(f"Unknown first_step: {first_step}.")
        if last_step is not None and (
            not isinstance(last_step, str) or last_step not in LAST_STEPS
        ):
            _tool_error(f"Unknown last_step: {last_step}.")
        if orientation_detect is not None:
            if not isinstance(orientation_detect, str) or orientation_detect not in (
                "pages",
                "book",
            ):
                _tool_error("The orientation_detect parameter must be 'pages' or 'book'.")
        if (
            orientation_detect is not None
            and first_step is not None
            and first_step != "fix-orientation"
        ):
            _tool_error("orientation_detect requires first_step='fix-orientation' or omitted.")
        if color_mode_detect and first_step == "output":
            _tool_error("color_mode_detect cannot be used with first_step='output'.")
        if threads is not None:
            if not _is_int(threads) or threads < 1:
                _tool_error("The threads parameter must be an integer >= 1.")
        pages_spec = _normalize_pages_spec(pages, "pages") if pages is not None else None
        remove_pages_spec = (
            _normalize_pages_spec(remove_pages, "remove_pages")
            if remove_pages is not None
            else None
        )
        if export_formats is not None:
            if not isinstance(export_formats, list):
                _tool_error("The export_formats parameter must be a list of: pdf, txt, hocr, alto.")
            if len(export_formats) == 0:
                _tool_error("export_formats must not be empty.")
            if any(not isinstance(f, str) or f not in EXPORT_FORMATS for f in export_formats):
                _tool_error("The export_formats parameter must be a list of: pdf, txt, hocr, alto.")
        if (
            export_formats is not None
            and isinstance(apply_document, dict)
            and isinstance(apply_document.get("project"), dict)
            and "exportFormats" in apply_document["project"]
        ):
            _tool_error("Cannot combine export_formats with project_settings.exportFormats.")
        if dpi is not None:
            if not isinstance(dpi, str) or not parse_dpi_value(dpi):
                _tool_error(f"Invalid dpi value: {dpi}.")
        if dpi_fix is not None:
            if not isinstance(dpi_fix, str) or not parse_dpi_value(dpi_fix):
                _tool_error(f"Invalid dpi_fix value: {dpi_fix}.")
        if dpi is not None and dpi_fix is not None:
            _tool_error("Cannot combine 'dpi' with 'dpi_fix'.")
        deviation_options = (
            ("deskew_deviation", "--deskew-deviation", deskew_deviation),
            ("content_deviation", "--content-deviation", content_deviation),
            ("margins_deviation", "--margins-deviation", margins_deviation),
        )
        for opt_name, _flag, opt_val in deviation_options:
            if opt_val is not None:
                if not isinstance(opt_val, str) or not parse_deviation_value(opt_val):
                    _tool_error(f"Invalid {opt_name} value: {opt_val} (expected 'coef,threshold').")

        roots = await allowed_roots(ctx, self.configured_roots)
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )

        # resolve source
        folder_resolved: Path | None = None
        project_resolved: Path | None = None
        if has_folder:
            folder_resolved = _resolve_allowed(folder, roots)  # type: ignore[arg-type]
        else:
            if not isinstance(project, str) or not project.lower().endswith(".scantailor"):
                _tool_error("Project path must end with .ScanTailor.")
            project_resolved = _resolve_allowed(project, roots)

        # resolve optional paths
        if project_file is not None:
            if not isinstance(project_file, str) or not project_file.lower().endswith(
                ".scantailor"
            ):
                _tool_error("project_file path must end with .ScanTailor.")
        project_file_resolved = (
            _resolve_allowed(project_file, roots) if project_file is not None else None
        )
        save_as_resolved = _resolve_allowed(save_as, roots) if save_as is not None else None
        output_folder_resolved = (
            _resolve_allowed(output_folder, roots) if output_folder is not None else None
        )
        if project_resolved is not None:
            try:
                validate_project_paths(
                    project_resolved, roots, check_output=(output_folder_resolved is None)
                )
            except ValueError as exc:
                _tool_error(str(exc))
        export_folder_resolved = (
            _resolve_allowed(export_folder, roots) if export_folder is not None else None
        )
        insert_images_resolved = (
            [_resolve_allowed(img_path, roots) for img_path in insert_images]
            if insert_images is not None
            else []
        )

        profile_value: str | None = None
        if profile is not None:
            if not isinstance(profile, str) or not profile.strip():
                _tool_error("Invalid profile name.")
            if profile.lower().endswith(".stp"):
                profile_value = str(_resolve_allowed(profile, roots))
            else:
                if (
                    profile in (".", "..")
                    or any(ch in profile for ch in ("/", "\\", ":", "\x00"))
                    or profile.lower().endswith(".xml")
                ):
                    _tool_error(f"Invalid profile name: {profile}.")
                profile_value = profile

        # project key
        if project_resolved is not None:
            project_path = project_resolved
        elif project_file_resolved is not None:
            project_path = project_file_resolved
        else:
            assert folder_resolved is not None
            project_path = default_project_file(folder_resolved)
        project_key = normalize_path_key(project_path)

        # max runs / per-project / export target
        export_key: str | None = None
        if export_folder_resolved is not None or last_step == "export":
            eff_folder = (
                export_folder_resolved
                if export_folder_resolved is not None
                else _resolve_allowed(project_path.parent, roots)
            )
            eff_name = _export_base_name(export_name, project_path)
            _validate_derived_export_targets(eff_folder, eff_name, export_formats, roots)
            export_key = normalize_path_key(eff_folder / eff_name)

        running = [j for j in self.jobs.values() if j.state == "running"]
        if len(running) >= self.max_runs:
            ids = ", ".join(j.id for j in running)
            _tool_error(f"Maximum number of concurrent runs reached ({self.max_runs}): {ids}.")
        for j in running:
            if j.project_key == project_key:
                _tool_error(f"A run is already in progress for this project: {j.id}.")
            if export_key is not None and j.export_key == export_key:
                _tool_error(f"An export is already in progress for this target: {j.id}.")

        # build args
        job_id = uuid.uuid4().hex
        report_dir = Path(tempfile.mkdtemp(prefix=f"scantailor-ocr-mcp-{job_id}-"))
        report_path = report_dir / f"{job_id}.json"
        apply_path: Path | None = None
        if apply_document is not None:
            if not isinstance(apply_document, dict):
                shutil.rmtree(report_dir, ignore_errors=True)
                _tool_error("The apply document must be a JSON object.")
            apply_path = report_dir / "apply.json"
            apply_path.write_text(json.dumps(apply_document), encoding="utf-8")

        args: list[str] = []
        if folder_resolved is not None:
            args.append(str(folder_resolved))
            if profile_value is not None:
                args.append(f"--profile={profile_value}")
            if dpi is not None:
                args.append(f"--dpi={dpi}")
            if project_file_resolved is not None:
                args.append(f"--project-file={project_file_resolved}")
            if output_folder_resolved is not None:
                args.append(f"--output-folder={output_folder_resolved}")
        else:
            assert project_resolved is not None
            args.append(str(project_resolved))
            if save_as_resolved is not None:
                args.append(f"--save-as={save_as_resolved}")
            if not save_project and output_folder_resolved is not None:
                args.append(f"--output-folder={output_folder_resolved}")
            for img_resolved in insert_images_resolved:
                args.append(f"--insert-image={img_resolved}")
            if insert_before is not None:
                args.append(f"--insert-before={insert_before.strip()}")
            if insert_after is not None:
                args.append(f"--insert-after={insert_after.strip()}")
            if remove_pages_spec is not None:
                args.append(f"--remove-pages={remove_pages_spec}")

        if dpi_fix is not None:
            args.append(f"--dpi-fix={dpi_fix}")

        if color_mode_detect:
            args.append("--color-mode-detect")
            if min_color_val is not None:
                args.append(f"--color-detect-min-color={min_color_val}")
            if color_detect_use_picture_zones is not None:
                zones_flag = "true" if color_detect_use_picture_zones else "false"
                args.append(f"--color-detect-picture-zones={zones_flag}")
            if min_picture_val is not None:
                args.append(f"--color-detect-min-picture={min_picture_val}")
        if orientation_detect is not None:
            args.append(f"--orientation-detect={orientation_detect}")

        if not save_project:
            args.append("--no-save")
        if apply_path is not None:
            args.append(f"--apply={apply_path}")
        if pages_spec is not None:
            args.append(f"--pages={pages_spec}")
        if first_step is not None:
            args.append(f"--first-step={first_step}")
        if last_step is not None:
            args.append(f"--last-step={last_step}")
        if threads is not None:
            args.append(f"--threads={threads}")
        for _opt_name, flag, opt_val in deviation_options:
            if opt_val is not None:
                args.append(f"{flag}={opt_val.strip()}")
        if export_folder_resolved is not None:
            args.append(f"--export-folder={export_folder_resolved}")
        if export_name is not None:
            args.append(f"--export-name={export_name}")
        if export_formats:
            args.append("--export-formats=" + ",".join(export_formats))
        args.append("--progress-json")
        args.append(f"--report-file={report_path}")

        # ensure console once
        if not self._console_ready:
            self._console_ready = ensure_console()

        creationflags = 0
        if sys.platform == "win32":
            creationflags = subprocess.CREATE_NEW_PROCESS_GROUP

        cli_path = self.cli
        if cli_path is None:
            _tool_error("scantailor-ocr-cli is not available.")

        job = Job(
            job_id,
            cli_path,
            project_key,
            report_dir,
            report_path,
            export_key=export_key,
            cancel_grace=self.cancel_grace,
            run_timeout=self.job_timeout,
        )
        job.args = args
        # Registered before the first await, so a second call at the same time sees this run
        # in the checks above.
        self.jobs[job_id] = job
        try:
            job.process = await anyio.open_process(
                [str(cli_path), *args],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                creationflags=creationflags,
            )
        except OSError as exc:
            del self.jobs[job_id]
            shutil.rmtree(report_dir, ignore_errors=True)
            _tool_error(f"Could not start CLI process: {exc}.")
        except BaseException:
            del self.jobs[job_id]
            shutil.rmtree(report_dir, ignore_errors=True)
            raise
        if self._shutting_down:
            with contextlib.suppress(Exception):
                job.process.kill()
            with contextlib.suppress(Exception):
                await job.process.wait()
            with contextlib.suppress(Exception):
                await job.process.aclose()
            del self.jobs[job_id]
            shutil.rmtree(report_dir, ignore_errors=True)
            _tool_error("Server is shutting down.")

        job.stdout_task = asyncio.create_task(job._read_stdout())
        job.stderr_task = asyncio.create_task(job._read_stderr())
        job.wait_task = asyncio.create_task(job._wait())

        logger.info("started run %s for %s", job_id, project_key)
        return job

    async def start_export_only(
        self,
        ctx: Any,
        project: str,
        pages: str | list[str | int] | None = None,
        export_folder: str | None = None,
        export_name: str | None = None,
        export_formats: str | list[str] | None = None,
        allow_outdated: bool = False,
        overwrite: bool = False,
        threads: int | None = None,
    ) -> Job:
        self._ensure_capable()
        if self._shutting_down:
            _tool_error("Server is shutting down.")
        self._prune_finished_jobs()

        if not isinstance(project, str) or not project.lower().endswith(".scantailor"):
            _tool_error("Project path must end with .ScanTailor.")
        if not isinstance(allow_outdated, bool):
            _tool_error("allow_outdated must be a boolean.")
        if not isinstance(overwrite, bool):
            _tool_error("overwrite must be a boolean.")
        if threads is not None and (not _is_int(threads) or threads < 1):
            _tool_error("The threads parameter must be an integer >= 1.")
        pages_spec = _normalize_pages_spec(pages, "pages") if pages is not None else None
        normalized_name = _normalize_export_name(export_name) if export_name is not None else None
        formats_list = (
            _normalize_export_formats(export_formats) if export_formats is not None else None
        )

        roots = await allowed_roots(ctx, self.configured_roots)
        if not roots:
            _tool_error(
                "No allowed folders. Pass --allow-root <folder> when starting the server, "
                "or let the client provide roots."
            )
        project_resolved = _resolve_allowed(project, roots)
        try:
            validate_project_paths(project_resolved, roots)
        except ValueError as exc:
            _tool_error(str(exc))

        if export_folder is not None:
            if not isinstance(export_folder, str) or not export_folder.strip():
                _tool_error("The export_folder parameter must not be empty.")
            export_folder_resolved = _resolve_allowed(export_folder, roots)
        else:
            export_folder_resolved = _resolve_allowed(project_resolved.parent, roots)

        base_name = _export_base_name(normalized_name, project_resolved)
        _validate_derived_export_targets(export_folder_resolved, base_name, formats_list, roots)

        project_key = normalize_path_key(project_resolved)
        export_key = normalize_path_key(export_folder_resolved / base_name)

        running = [j for j in self.jobs.values() if j.state == "running"]
        if len(running) >= self.max_runs:
            ids = ", ".join(j.id for j in running)
            _tool_error(f"Maximum number of concurrent runs reached ({self.max_runs}): {ids}.")
        for j in running:
            if j.project_key == project_key:
                _tool_error(f"A run is already in progress for this project: {j.id}.")
            if j.export_key == export_key:
                _tool_error(f"An export is already in progress for this target: {j.id}.")

        job_id = uuid.uuid4().hex
        report_dir = Path(tempfile.mkdtemp(prefix=f"scantailor-ocr-mcp-{job_id}-"))
        report_path = report_dir / f"{job_id}.json"

        args: list[str] = ["--export-only"]
        if pages_spec is not None:
            args.append(f"--pages={pages_spec}")
        if export_folder is not None:
            args.append(f"--export-folder={export_folder_resolved}")
        if normalized_name is not None:
            args.append(f"--export-name={normalized_name}")
        if formats_list is not None:
            args.append("--export-formats=" + ",".join(formats_list))
        if allow_outdated:
            args.append("--allow-outdated")
        if overwrite:
            args.append("--overwrite")
        if threads is not None:
            args.append(f"--threads={threads}")
        args.append("--progress-json")
        args.append(f"--report-file={report_path}")
        args.append(str(project_resolved))

        if not self._console_ready:
            self._console_ready = ensure_console()

        creationflags = 0
        if sys.platform == "win32":
            creationflags = subprocess.CREATE_NEW_PROCESS_GROUP

        cli_path = self.cli
        if cli_path is None:
            shutil.rmtree(report_dir, ignore_errors=True)
            _tool_error("scantailor-ocr-cli is not available.")

        job = Job(
            job_id,
            cli_path,
            project_key,
            report_dir,
            report_path,
            export_key=export_key,
            cancel_grace=self.cancel_grace,
            run_timeout=self.job_timeout,
        )
        job.args = args
        self.jobs[job_id] = job
        try:
            job.process = await anyio.open_process(
                [str(cli_path), *args],
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                creationflags=creationflags,
            )
        except OSError as exc:
            del self.jobs[job_id]
            shutil.rmtree(report_dir, ignore_errors=True)
            _tool_error(f"Could not start CLI process: {exc}.")
        except BaseException:
            del self.jobs[job_id]
            shutil.rmtree(report_dir, ignore_errors=True)
            raise
        if self._shutting_down:
            with contextlib.suppress(Exception):
                job.process.kill()
            with contextlib.suppress(Exception):
                await job.process.wait()
            with contextlib.suppress(Exception):
                await job.process.aclose()
            del self.jobs[job_id]
            shutil.rmtree(report_dir, ignore_errors=True)
            _tool_error("Server is shutting down.")

        job.stdout_task = asyncio.create_task(job._read_stdout())
        job.stderr_task = asyncio.create_task(job._read_stderr())
        job.wait_task = asyncio.create_task(job._wait())

        logger.info("started export_only %s for %s", job_id, project_key)
        return job

    def get_job(self, job_id: str) -> Job:
        job = self.jobs.get(job_id)
        if job is None:
            _tool_error(f"Unknown job_id: {job_id}.")
        return job

    async def shutdown(self) -> None:
        self._shutting_down = True
        running = [j for j in self.jobs.values() if j.state == "running"]
        for job in running:
            job.cancel_requested = True
            if not job.cancel_signal_sent:
                job.cancel_signal_sent = True
                await job._send_cancel()
        # wait up to CANCEL_WAIT_TIMEOUT
        if running:
            try:
                await asyncio.wait_for(
                    asyncio.gather(*(j.finished.wait() for j in running), return_exceptions=True),
                    timeout=CANCEL_WAIT_TIMEOUT,
                )
            except TimeoutError:
                logger.warning("timed out waiting for runs to finish on shutdown")
        # kill leftovers
        for job in running:
            if not job.finished.is_set():
                logger.warning("killing run %s on shutdown", job.id)
                await job.kill()
                # A killed run leaves no report to read, and its folder would stay.
                shutil.rmtree(job.report_dir, ignore_errors=True)
