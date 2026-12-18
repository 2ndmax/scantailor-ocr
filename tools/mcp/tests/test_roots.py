"""Tests for roots and file URI resolution."""

from __future__ import annotations

import asyncio
import sys
import warnings
from pathlib import Path
from types import SimpleNamespace

from mcp import MCPDeprecationWarning

from scantailor_ocr_mcp import roots as roots_mod
from scantailor_ocr_mcp.roots import (
    allowed_roots,
    client_roots,
    file_uri_to_path,
    is_allowed,
    resolve_allowed_path,
    validate_project_paths,
)


def test_file_uri_to_path_rejects_empty_and_invalid_uris(tmp_path: Path):
    assert file_uri_to_path("file://") is None
    assert file_uri_to_path("file://localhost") is None
    assert file_uri_to_path("http://example.com/books") is None
    assert file_uri_to_path("file://server") is None
    assert file_uri_to_path("file://server/") is None
    assert file_uri_to_path(tmp_path.as_uri()) == tmp_path

    if sys.platform == "win32":
        assert file_uri_to_path("file:///") is None
        assert file_uri_to_path("file://localhost/") is None
        assert file_uri_to_path("file:///C:") is None
        assert file_uri_to_path("file:///C:/") == Path("C:/")
        assert file_uri_to_path("file://localhost/C:/Books") == Path("C:/Books")
        assert file_uri_to_path("file://C:/Books") is None
        assert file_uri_to_path("file://server/share/books") == Path("\\\\server\\share\\books")
    else:
        assert file_uri_to_path("file://server/share/books") is None
        assert file_uri_to_path("file:///") == Path("/")


def test_client_roots_never_resolves_bad_uris_to_cwd(tmp_path: Path):
    allowed_dir = tmp_path / "books"
    allowed_dir.mkdir()
    bad_and_good = [
        SimpleNamespace(uri="file://"),
        SimpleNamespace(uri="file:///"),
        SimpleNamespace(uri="file://localhost"),
        SimpleNamespace(uri="file://server/share/books"),
        SimpleNamespace(uri=allowed_dir.as_uri()),
    ]

    async def _list_roots():
        return SimpleNamespace(roots=bad_and_good)

    ctx = SimpleNamespace(session=SimpleNamespace(list_roots=_list_roots))
    roots = asyncio.run(client_roots(ctx))

    assert Path.cwd().resolve() not in roots
    assert allowed_dir.resolve() in roots
    assert all(r.is_absolute() for r in roots)


def test_allowed_roots_prefers_configured_over_client_roots(tmp_path: Path):
    restricted = (tmp_path / "restricted").resolve()
    restricted.mkdir()
    broad = (tmp_path / "broad").resolve()
    broad.mkdir()

    async def _list_roots():
        return SimpleNamespace(roots=[SimpleNamespace(uri=broad.as_uri())])

    ctx = SimpleNamespace(session=SimpleNamespace(list_roots=_list_roots))
    assert asyncio.run(allowed_roots(ctx, [restricted])) == [restricted]
    assert asyncio.run(allowed_roots(ctx, [])) == [broad]


def test_client_roots_skips_list_roots_without_capability():
    called = False

    def _list_roots():
        nonlocal called
        called = True
        raise AssertionError("list_roots must not be called when capability is absent")

    ctx = SimpleNamespace(
        session=SimpleNamespace(
            check_client_capability=lambda _cap: False,
            list_roots=_list_roots,
        )
    )
    assert asyncio.run(client_roots(ctx)) == []
    assert called is False


def test_client_roots_suppresses_mcp_deprecation_warning(tmp_path: Path):
    allowed_dir = tmp_path / "books"
    allowed_dir.mkdir()

    def _list_roots():
        warnings.warn(
            "The roots capability is deprecated as of 2026-07-28 (SEP-2577).",
            MCPDeprecationWarning,
            stacklevel=2,
        )

        async def _coro():
            return SimpleNamespace(roots=[SimpleNamespace(uri=allowed_dir.as_uri())])

        return _coro()

    ctx = SimpleNamespace(
        session=SimpleNamespace(
            check_client_capability=lambda _cap: True,
            list_roots=_list_roots,
        )
    )
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter("always")
        roots = asyncio.run(client_roots(ctx))

    assert roots == [allowed_dir.resolve()]
    assert not any(issubclass(w.category, MCPDeprecationWarning) for w in caught)


def test_unc_and_device_paths_rejected_before_resolve(tmp_path: Path, monkeypatch):
    allowed_dir = tmp_path / "allowed"
    allowed_dir.mkdir()
    monkeypatch.setattr(roots_mod.sys, "platform", "win32")

    def _fail_resolve(_path):
        raise AssertionError("resolve_path must not be called for disallowed UNC/device paths")

    monkeypatch.setattr(roots_mod, "resolve_path", _fail_resolve)

    for bad in (
        r"\\127.0.0.1\share\p.ScanTailor",
        "//127.0.0.1/share/p.ScanTailor",
        r"\\?\C:\Windows\win.ini",
        r"\\.\pipe\test",
        r"\\server",
    ):
        assert is_allowed(bad, [allowed_dir]) is False
        try:
            resolve_allowed_path(bad, [allowed_dir])
        except ValueError as exc:
            assert "outside the allowed folders" in str(exc)
        else:
            raise AssertionError(f"Expected ValueError for {bad}")


def test_validate_project_paths(tmp_path: Path, monkeypatch):
    allowed_dir = (tmp_path / "allowed").resolve()
    allowed_dir.mkdir()
    scans_dir = allowed_dir / "scans"
    scans_dir.mkdir()
    out_dir = allowed_dir / "out"
    out_dir.mkdir()
    outside_dir = (tmp_path / "outside").resolve()
    outside_dir.mkdir()

    valid_project = allowed_dir / "valid.ScanTailor"
    valid_project.write_text(
        f'<project outputDirectory="{out_dir}">'
        f'<directories><directory id="1" path="{scans_dir}"/></directories>'
        '<files><file id="1" dirId="1" name="page1.png"/></files>'
        "</project>",
        encoding="utf-8",
    )
    validate_project_paths(valid_project, [allowed_dir])

    bad_out = allowed_dir / "bad_out.ScanTailor"
    bad_out.write_text(
        f'<project outputDirectory="{outside_dir}">'
        f'<directories><directory id="1" path="{scans_dir}"/></directories>'
        '<files><file id="1" dirId="1" name="page1.png"/></files>'
        "</project>",
        encoding="utf-8",
    )
    try:
        validate_project_paths(bad_out, [allowed_dir])
    except ValueError as exc:
        assert "outside the allowed folders" in str(exc)
    else:
        raise AssertionError("Expected ValueError for external outputDirectory")
    validate_project_paths(bad_out, [allowed_dir], check_output=False)

    bad_dir = allowed_dir / "bad_dir.ScanTailor"
    bad_dir.write_text(
        f'<project outputDirectory="{out_dir}">'
        f'<directories><directory id="1" path="{outside_dir}"/></directories>'
        '<files><file id="1" dirId="1" name="page1.png"/></files>'
        "</project>",
        encoding="utf-8",
    )
    try:
        validate_project_paths(bad_dir, [allowed_dir])
    except ValueError as exc:
        assert "outside the allowed folders" in str(exc)
    else:
        raise AssertionError("Expected ValueError for external directory")

    bad_file = allowed_dir / "bad_file.ScanTailor"
    bad_file.write_text(
        f'<project outputDirectory="{out_dir}">'
        f'<directories><directory id="1" path="{scans_dir}"/></directories>'
        '<files><file id="1" dirId="1" name="../../outside/canary.png"/></files>'
        "</project>",
        encoding="utf-8",
    )
    try:
        validate_project_paths(bad_file, [allowed_dir])
    except ValueError as exc:
        assert "outside the allowed folders" in str(exc)
    else:
        raise AssertionError("Expected ValueError for traversal file name")

    monkeypatch.setattr(roots_mod.sys, "platform", "win32")
    bad_unc = allowed_dir / "bad_unc.ScanTailor"
    bad_unc.write_text(
        f'<project outputDirectory="{out_dir}">'
        '<directories><directory id="1" path="\\\\127.0.0.1\\share"/></directories>'
        '<files><file id="1" dirId="1" name="page1.png"/></files>'
        "</project>",
        encoding="utf-8",
    )
    try:
        validate_project_paths(bad_unc, [allowed_dir])
    except ValueError as exc:
        assert "outside the allowed folders" in str(exc)
    else:
        raise AssertionError("Expected ValueError for UNC directory path")
