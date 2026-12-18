"""Resolving and checking allowed folders."""

from __future__ import annotations

import logging
import os
import sys
import warnings
import xml.etree.ElementTree as ET
from pathlib import Path
from urllib.parse import unquote, urlparse

from mcp import MCPDeprecationWarning, types

logger = logging.getLogger(__name__)

MAX_PROJECT_XML_BYTES = 50 * 1024 * 1024


def _is_unc_or_device_text(raw: str) -> bool:
    if sys.platform != "win32":
        return False
    return raw.replace("/", "\\").startswith("\\\\")


def _unc_share_prefix(path: str | Path) -> tuple[str, str] | None:
    if sys.platform != "win32":
        return None
    norm = str(path).replace("/", "\\")
    if norm.startswith("\\\\?\\") or norm.startswith("\\\\.\\"):
        return None
    if not norm.startswith("\\\\"):
        return None
    parts = [part for part in norm[2:].split("\\") if part]
    if len(parts) < 2:
        return None
    return (parts[0].casefold(), parts[1].casefold())


def _preflight_unc_allowed(path: str | Path, allowed: list[Path]) -> bool:
    if sys.platform != "win32":
        return True
    raw = str(path)
    if not _is_unc_or_device_text(raw):
        return True
    target_share = _unc_share_prefix(raw)
    if target_share is None:
        return False
    return any(_unc_share_prefix(root) == target_share for root in allowed)


def resolve_path(path: str | Path) -> Path:
    return Path(path).expanduser().resolve()


def _norm(p: Path) -> str:
    s = str(p)
    if sys.platform == "win32":
        s = s.casefold()
    return s


def _parts(p: Path) -> tuple[str, ...]:
    """The components of the path for comparing, without case on Windows."""
    if sys.platform == "win32":
        return tuple(part.casefold() for part in p.parts)
    return p.parts


def is_allowed(path: str | Path, allowed: list[Path]) -> bool:
    """True if the resolved path equals an allowed folder or lies inside it.

    Compared by path components, not by text: "C:\\Books2" is not inside "C:\\Books", and a drive
    root or "/" contains everything on it.
    """
    if not _preflight_unc_allowed(path, allowed):
        return False
    try:
        target = _parts(resolve_path(path))
    except (OSError, RuntimeError):
        return False
    for root in allowed:
        try:
            base = _parts(root.resolve())
        except (OSError, RuntimeError):
            continue
        if target[: len(base)] == base:
            return True
    return False


def normalize_path_key(path: Path) -> str:
    """Return a normalized comparison key for *path*."""
    return _norm(resolve_path(path))


def resolve_allowed_path(path: str | Path, allowed: list[Path]) -> Path:
    """Resolve *path* and ensure it is within *allowed*, or raise ValueError."""
    if not _preflight_unc_allowed(path, allowed):
        raise ValueError(f"Path is outside the allowed folders: {path}")
    try:
        resolved = resolve_path(path)
    except (OSError, RuntimeError) as exc:
        raise ValueError(f"Could not resolve path: {exc}") from exc
    if not is_allowed(resolved, allowed):
        raise ValueError(f"Path is outside the allowed folders: {resolved}")
    return resolved


def file_uri_to_path(uri: str) -> Path | None:
    parsed = urlparse(uri)
    if parsed.scheme != "file":
        return None
    netloc = unquote(parsed.netloc)
    raw_path = unquote(parsed.path)
    if "\x00" in netloc or "\x00" in raw_path:
        return None

    if sys.platform == "win32":
        if netloc and netloc.lower() != "localhost":
            if any(ch in netloc for ch in ("/", "\\", ":")):
                return None
            if not raw_path.startswith("/") or not any(seg for seg in raw_path.split("/")):
                return None
            candidate = Path("\\\\" + netloc + raw_path.replace("/", "\\"))
        else:
            if (
                len(raw_path) >= 3
                and raw_path[0] == "/"
                and raw_path[1].isalpha()
                and raw_path[2] == ":"
            ):
                raw_path = raw_path[1:]
            if not raw_path:
                return None
            candidate = Path(raw_path)
    else:
        if netloc and netloc.lower() != "localhost":
            return None
        if not raw_path.startswith("/"):
            return None
        candidate = Path(raw_path)

    return candidate if candidate.is_absolute() else None


async def client_roots(ctx) -> list[Path]:
    """Best-effort roots from the client session."""
    result: list[Path] = []
    session = getattr(ctx, "session", None)
    if session is None:
        logger.info("The client provides no roots: no session")
        return result
    check_capability = getattr(session, "check_client_capability", None)
    if callable(check_capability) and not check_capability(
        types.ClientCapabilities(roots=types.RootsCapability())
    ):
        logger.info("The client does not declare the roots capability.")
        return result
    try:
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", MCPDeprecationWarning)
            list_roots_coro = session.list_roots()
        lr = await list_roots_coro
    except Exception as exc:
        # A client without roots is fine; the log says so, as it decides what is allowed.
        logger.info("The client provides no roots: %s", exc)
        return result
    for root in getattr(lr, "roots", []) or []:
        uri = getattr(root, "uri", None)
        if uri is None:
            continue
        p = file_uri_to_path(str(uri))
        if p is not None and p.is_absolute():
            if _is_unc_or_device_text(str(p)):
                resolved = Path(os.path.normpath(str(p)))
            else:
                try:
                    resolved = p.resolve()
                except (OSError, RuntimeError):
                    resolved = p
            if resolved.is_absolute():
                result.append(resolved)
        else:
            logger.info("Root of the client that isn't a local folder, ignored: %s", uri)
    logger.info("Roots of the client: %s", ", ".join(str(p) for p in result) or "none")
    return result


async def allowed_roots(ctx, configured: list[Path]) -> list[Path]:
    if configured:
        roots = list(configured)
    else:
        roots = await client_roots(ctx)
    # de-duplicate while preserving order
    seen: set[str] = set()
    unique: list[Path] = []
    for r in roots:
        key = _norm(r)
        if key in seen:
            continue
        seen.add(key)
        unique.append(r)
    return unique


def _join_xml_path(base_dir: Path, raw: str) -> str | Path:
    if _is_unc_or_device_text(raw):
        return raw
    return base_dir / raw


def validate_project_paths(
    project_path: Path, allowed: list[Path], *, check_output: bool = True
) -> None:
    """Ensure all directories, files, and outputDirectory in a .ScanTailor XML lie in *allowed*."""
    if not project_path.is_file():
        return
    try:
        if project_path.stat().st_size > MAX_PROJECT_XML_BYTES:
            raise ValueError(f"Project file exceeds maximum supported size: {project_path}")
        data = project_path.read_bytes()
        root = ET.fromstring(data)
    except (OSError, ET.ParseError):
        return

    project_dir = project_path.parent
    if check_output:
        raw_out = root.attrib.get("outputDirectory", "").strip()
        if raw_out:
            resolve_allowed_path(_join_xml_path(project_dir, raw_out), allowed)

    dir_map: dict[str, Path] = {}
    dirs_el = root.find("directories")
    if dirs_el is not None:
        for dir_el in dirs_el.findall("directory"):
            dir_id = dir_el.attrib.get("id", "").strip()
            raw_path = dir_el.attrib.get("path", "").strip()
            if not dir_id or not raw_path:
                continue
            resolved_dir = resolve_allowed_path(_join_xml_path(project_dir, raw_path), allowed)
            dir_map[dir_id] = resolved_dir

    files_el = root.find("files")
    if files_el is not None:
        for file_el in files_el.findall("file"):
            dir_id = file_el.attrib.get("dirId", "").strip()
            raw_name = file_el.attrib.get("name", "").strip()
            if not dir_id or not raw_name or dir_id not in dir_map:
                continue
            resolve_allowed_path(_join_xml_path(dir_map[dir_id], raw_name), allowed)
