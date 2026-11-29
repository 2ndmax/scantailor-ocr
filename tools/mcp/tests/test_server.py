"""Tests for the MCP server (stage 8)."""

from __future__ import annotations

import asyncio
import os
import subprocess
from pathlib import Path

import pytest
from mcp.client.client import Client
from PIL import Image, ImageDraw

from scantailor_ocr_mcp import server as server_mod
from scantailor_ocr_mcp.server import build_server, parse_args


def run_async(coro):
    return asyncio.run(coro)


def direct_cli(cli: Path, *args: str) -> tuple[int, str, str]:
    # The CLI writes UTF-8, whatever the code page of the console.
    r = subprocess.run([str(cli), *args], capture_output=True, encoding="utf-8")
    return r.returncode, r.stdout, r.stderr


def make_page(path: Path) -> None:
    img = Image.new("RGB", (2480, 3508), "white")
    d = ImageDraw.Draw(img)
    d.rectangle((200, 300, 2280, 3200), outline="black", width=5)
    img.save(path, dpi=(300, 300))


def make_project(tmp_path: Path, cli: Path) -> tuple[Path, Path]:
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    make_page(book / "page1.png")
    make_page(book / "page2.png")
    subprocess.run(
        [str(cli), str(book), "--profile=Default", "--last-step=fix-orientation"],
        check=True,
        capture_output=True,
        text=True,
    )
    project = book / "book.ScanTailor"
    assert project.is_file()
    return project, allowed


def test_list_tools(cli: Path, allowed: Path):
    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            tools = await client.list_tools()
            names = [t.name for t in tools.tools]
            assert names == [
                "profile_list",
                "project_info",
                "run_start",
                "run_status",
                "run_cancel",
                "page_preview",
                "project_apply_edits",
                "project_diff",
                "contact_sheet_preview",
            ]
            for t in tools.tools:
                assert t.input_schema is not None

    run_async(main())


def test_profile_list(cli: Path, allowed: Path):
    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("profile_list", {})
            assert r.is_error is False
            sc = r.structured_content
            assert sc["state"] == "succeeded"
            assert sc["exit_code"] == 0
            assert "Default" in [p["name"] for p in sc["profiles"]["profiles"]]
            assert "Minimal" in [p["name"] for p in sc["profiles"]["profiles"]]
            for p in sc["profiles"]["profiles"]:
                if p["name"] in ("Default", "Minimal"):
                    assert p["source"] == "built-in"
            # compare with direct CLI call
            rc, out, err = direct_cli(cli, "--profile-list")
            assert rc == 0
            import json

            assert sc["profiles"] == json.loads(out)

    run_async(main())


def test_project_info(cli: Path, tmp_path: Path):
    project, allowed = make_project(tmp_path, cli)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("project_info", {"project": str(project)})
            assert r.is_error is False
            sc = r.structured_content
            assert sc["state"] == "succeeded"
            assert sc["exit_code"] == 0
            assert len(sc["project"]["pages"]) == 2
            assert sc["project"]["projectFile"] == str(project)
            rc, out, err = direct_cli(cli, "--project-info", str(project))
            assert rc == 0
            import json

            assert sc["project"] == json.loads(out)

    run_async(main())


def test_project_info_keeps_non_ascii_paths(cli: Path, tmp_path: Path):
    """Folder and file names outside ASCII come back as they are, not in another code page."""
    allowed = tmp_path / "Bücher"
    book = allowed / "Straße"
    book.mkdir(parents=True)
    make_page(book / "Seite.png")
    subprocess.run(
        [str(cli), str(book), "--profile=Default", "--last-step=fix-orientation"],
        check=True,
        capture_output=True,
    )
    project = book / "Straße.ScanTailor"
    assert project.is_file()

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("project_info", {"project": str(project)})
            assert r.is_error is False
            sc = r.structured_content
            assert sc["project"]["projectFile"] == str(project)
            assert sc["project"]["pages"][0]["file"] == str(book / "Seite.png")

    run_async(main())


def test_project_info_creates_nothing(cli: Path, tmp_path: Path):
    project, allowed = make_project(tmp_path, cli)
    before = sorted(str(p.relative_to(allowed)) for p in allowed.rglob("*"))

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("project_info", {"project": str(project)})
            assert r.is_error is False

    run_async(main())
    after = sorted(str(p.relative_to(allowed)) for p in allowed.rglob("*"))
    assert before == after


def test_project_info_refused(cli: Path, tmp_path: Path):
    bad = tmp_path / "allowed" / "bad.ScanTailor"
    allowed = tmp_path / "allowed"
    allowed.mkdir(exist_ok=True)
    bad.write_text("not a project")

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("project_info", {"project": str(bad)})
            assert r.is_error is False
            sc = r.structured_content
            assert sc["state"] == "refused"
            assert sc["exit_code"] == 2
            assert sc["message"]

    run_async(main())


def test_tool_errors(cli: Path, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    outside = tmp_path / "outside.ScanTailor"
    outside.write_text("x")
    # sibling with same prefix
    sibling = tmp_path / "allowed2"
    sibling.mkdir()
    sibling_project = sibling / "p.ScanTailor"
    sibling_project.write_text("x")
    # path via ..
    via_dotdot = allowed / "sub" / ".." / ".." / "outside.ScanTailor"

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            # outside
            r = await client.call_tool("project_info", {"project": str(outside)})
            assert r.is_error is True
            # sibling
            r = await client.call_tool("project_info", {"project": str(sibling_project)})
            assert r.is_error is True
            # via ..
            r = await client.call_tool("project_info", {"project": str(via_dotdot)})
            assert r.is_error is True
            # no .ScanTailor
            r = await client.call_tool("project_info", {"project": str(allowed / "foo.txt")})
            assert r.is_error is True

    run_async(main())

    # no allowed roots
    async def main2():
        server, _ = build_server([])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("project_info", {"project": str(outside)})
            assert r.is_error is True

    run_async(main2())


def test_cli_not_found(tmp_path: Path):
    old = os.environ.get("SCANTAILOR_OCR_CLI")
    os.environ["SCANTAILOR_OCR_CLI"] = str(tmp_path / "nope.exe")
    try:

        async def main():
            server, _ = build_server([])
            async with Client(server, raise_exceptions=False) as client:
                r = await client.call_tool("profile_list", {})
                assert r.is_error is True
                # message surfaces in content text
                text = r.content[0].text
                assert "not found" in text.lower() or "too old" in text.lower()

        run_async(main())
    finally:
        if old is None:
            os.environ.pop("SCANTAILOR_OCR_CLI", None)
        else:
            os.environ["SCANTAILOR_OCR_CLI"] = old


def test_cli_too_old(tmp_path: Path):
    # A stand-in for a CLI from before --profile-list: it refuses the option with exit 1.
    if os.name == "nt":
        fake = tmp_path / "fake_cli.cmd"
        fake.write_text('@echo off\nif "%~1"=="--profile-list" exit /b 1\nexit /b 0\n')
    else:
        fake = tmp_path / "fake_cli"
        fake.write_text('#!/bin/sh\nif [ "$1" = "--profile-list" ]; then exit 1; fi\nexit 0\n')
        fake.chmod(0o755)
    old = os.environ.get("SCANTAILOR_OCR_CLI")
    os.environ["SCANTAILOR_OCR_CLI"] = str(fake)
    try:

        async def main():
            server, _ = build_server([])
            async with Client(server, raise_exceptions=False) as client:
                r = await client.call_tool("profile_list", {})
                assert r.is_error is True
                text = r.content[0].text
                assert "too old" in text.lower()

        run_async(main())
    finally:
        if old is None:
            os.environ.pop("SCANTAILOR_OCR_CLI", None)
        else:
            os.environ["SCANTAILOR_OCR_CLI"] = old


def test_symlink(tmp_path: Path, cli: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    outside = tmp_path / "outside"
    outside.mkdir()
    link = allowed / "escape"
    try:
        os.symlink(outside, link, target_is_directory=True)
    except OSError as exc:
        # Windows allows symbolic links only with a privilege; a directory junction, which
        # leads out of the folder the same way, needs none.
        if os.name != "nt":
            pytest.skip(f"symlink not available: {exc}")
        made = subprocess.run(
            ["cmd", "/c", "mklink", "/J", str(link), str(outside)], capture_output=True
        )
        if made.returncode != 0:
            pytest.skip(f"neither a symlink nor a junction is available: {exc}")
    project = outside / "p.ScanTailor"
    project.write_text("x")
    linked_project = link / "p.ScanTailor"

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("project_info", {"project": str(linked_project)})
            assert r.is_error is True

    run_async(main())


def test_a_drive_root_allows_what_is_on_it(tmp_path: Path):
    """An allowed drive root (or "/") allows every path below it."""
    from scantailor_ocr_mcp.roots import is_allowed

    inside = tmp_path / "book.ScanTailor"
    assert is_allowed(inside, [Path(tmp_path.anchor)])


@pytest.mark.parametrize("bad_max_runs", ["0", "-1"])
def test_parse_args_rejects_non_positive_max_runs(bad_max_runs: str, capsys):
    with pytest.raises(SystemExit) as exc:
        parse_args(["--max-runs", bad_max_runs])
    assert exc.value.code == 2
    assert "--max-runs must be a positive integer" in capsys.readouterr().err


def test_main_expands_tilde_allow_root(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    home = tmp_path / "fakehome"
    books = home / "books"
    books.mkdir(parents=True)
    monkeypatch.setenv("HOME", str(home))
    monkeypatch.setenv("USERPROFILE", str(home))

    captured: dict[str, object] = {}

    class _FakeServer:
        def run(self, transport: str = "stdio") -> None:
            captured["transport"] = transport

    def _fake_build_server(configured_roots: list[Path], max_runs: int = 1):
        captured["roots"] = configured_roots
        captured["max_runs"] = max_runs
        return _FakeServer(), {}

    monkeypatch.setattr(server_mod, "build_server", _fake_build_server)
    monkeypatch.setattr("sys.argv", ["scantailor-ocr-mcp", "--allow-root", "~/books"])
    server_mod.main()

    assert captured["roots"] == [books.resolve()]
    assert captured["max_runs"] == 1
    assert captured["transport"] == "stdio"
