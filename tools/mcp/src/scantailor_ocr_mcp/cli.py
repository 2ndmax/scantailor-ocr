"""Finding and checking the ScanTailor OCR command line tool."""

from __future__ import annotations

import logging
import os
import shutil
import subprocess
import sys
from pathlib import Path

from .validation import validate_cli_json

logger = logging.getLogger(__name__)

ENV_VAR = "SCANTAILOR_OCR_CLI"
PROFILE_LIST_TIMEOUT = 30.0
RUN_TIMEOUT = 120.0


def _find_in_path_windows() -> Path | None:
    raw_path = os.environ.get("PATH", "")
    pathext = [
        ext if ext.startswith(".") else f".{ext}"
        for ext in os.environ.get("PATHEXT", ".COM;.EXE;.BAT;.CMD").split(os.pathsep)
        if ext
    ]
    for entry in raw_path.split(os.pathsep):
        cleaned = entry.strip().strip('"')
        if not cleaned or cleaned in (".", ".\\", "./"):
            continue
        directory = Path(cleaned)
        if not directory.is_absolute():
            continue
        for ext in ("", *pathext):
            candidate = directory / f"scantailor-ocr-cli{ext}"
            if candidate.is_file() and os.access(candidate, os.X_OK):
                return candidate.resolve()
    return None


def find_cli() -> Path | None:
    """Find the CLI in the documented order: env, standard location, PATH.

    There is no single standard install location (the installers put the binary
    in the platform's usual bin folder, which differs by packager), so that
    step is intentionally skipped and reported in the project notes.
    """
    env = os.environ.get(ENV_VAR)
    if env:
        candidate = Path(env).expanduser()
        if candidate.is_file():
            return candidate.resolve()
        logger.warning("%s points to a missing file: %s", ENV_VAR, candidate)
    # Standard location: none unique -> skipped.
    # Avoid shutil.which() on Windows because it searches CWD before PATH.
    if sys.platform == "win32":
        return _find_in_path_windows()
    found = shutil.which("scantailor-ocr-cli")
    if found:
        return Path(found).resolve()
    return None


def run_cli(args: list[str], timeout: float = RUN_TIMEOUT) -> tuple[int, str, str]:
    """Run the CLI once, without a shell, capturing stdout and stderr."""
    try:
        result = subprocess.run(
            args,
            stdin=subprocess.DEVNULL,
            capture_output=True,
            # The CLI writes UTF-8 whatever the code page; the locale default on Windows would
            # turn every path outside ASCII into other characters.
            encoding="utf-8",
            errors="replace",
            timeout=timeout,
        )
    except FileNotFoundError as exc:
        raise RuntimeError(f"CLI not found: {exc}") from exc
    return result.returncode, result.stdout or "", result.stderr or ""


def cli_version(cli: Path) -> str:
    try:
        rc, out, err = run_cli([str(cli), "--version"], timeout=10.0)
    except Exception as exc:  # pragma: no cover - best effort
        return f"<unreadable: {exc}>"
    text = (out or err).strip()
    return text or f"exit {rc}"


def is_capable(cli: Path) -> tuple[bool, str]:
    """Check whether the CLI supports what this server needs."""
    try:
        rc, out, err = run_cli([str(cli), "--profile-list"], timeout=PROFILE_LIST_TIMEOUT)
    except subprocess.TimeoutExpired as exc:
        return False, f"CLI timed out while running --profile-list ({cli}): {str(exc).rstrip('.')}."
    except OSError as exc:
        return False, f"Could not launch CLI ({cli}): {str(exc).rstrip('.')}."
    if rc == 1:
        detail = err.strip() or f"exit code {rc}"
        return (
            False,
            f"The found CLI ({cli}) is too old for this server (--profile-list failed: {detail}).",
        )
    if rc != 0:
        detail = (err.strip() or f"exit code {rc}").rstrip(".")
        return False, f"CLI ({cli}) failed --profile-list with exit code {rc}: {detail}."
    try:
        validate_cli_json(out)
    except ValueError as exc:
        return False, f"CLI ({cli}) returned invalid --profile-list output: {str(exc).rstrip('.')}."
    return True, ""
