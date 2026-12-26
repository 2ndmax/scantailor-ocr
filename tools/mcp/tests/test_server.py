"""Tests for the MCP server (stage 8)."""

from __future__ import annotations

import asyncio
import json
import os
import subprocess
from pathlib import Path
from types import SimpleNamespace

import anyio
import pytest
from mcp.client.client import Client
from mcp.server.mcpserver.exceptions import ToolError
from PIL import Image, ImageDraw

from scantailor_ocr_mcp import server as server_mod
from scantailor_ocr_mcp.jobs import parse_deviation_value
from scantailor_ocr_mcp.server import (
    _build_apply_document,
    _diff_projects,
    build_server,
    parse_args,
)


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
                "export_status",
                "export_only",
                "run_start",
                "run_status",
                "run_cancel",
                "page_preview",
                "project_modify_pages",
                "project_diff",
                "contact_sheet_preview",
                "project_relink",
            ]
            assert len(names) == 12
            assert "project_apply_edits" not in names
            for t in tools.tools:
                assert t.input_schema is not None

    run_async(main())


def test_export_status_basic_and_bounds(cli: Path, tmp_path: Path):
    project, allowed = make_project(tmp_path, cli)
    outside = tmp_path / "outside"
    outside.mkdir()

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool(
                "export_status",
                {
                    "project": str(project),
                    "export_folder": str(allowed / "exports"),
                    "export_name": "book_check",
                    "export_formats": ["pdf"],
                },
            )
            assert r.is_error is False
            sc = r.structured_content
            assert sc["state"] == "succeeded"
            assert sc["exit_code"] == 0
            st = sc["status"]
            assert st["schemaVersion"] == 1
            assert st["mode"] == "export-status"
            assert st["summary"]["selectedPages"] == 2
            assert st["summary"]["missing"] == 2

            # Reject export_folder outside allowed root.
            r_out = await client.call_tool(
                "export_status",
                {"project": str(project), "export_folder": str(outside)},
            )
            assert r_out.is_error is True

            # Reject export_name with path separator.
            r_name = await client.call_tool(
                "export_status",
                {"project": str(project), "export_name": "../escape"},
            )
            assert r_name.is_error is True

            # Reject invalid export_formats.
            r_fmt = await client.call_tool(
                "export_status",
                {"project": str(project), "export_formats": ["docx"]},
            )
            assert r_fmt.is_error is True

            # Reject project outside allowed root.
            r_proj = await client.call_tool(
                "export_status",
                {"project": str(outside / "x.ScanTailor")},
            )
            assert r_proj.is_error is True

            # Missing project inside allowed root returns refused (exit 2).
            r_miss = await client.call_tool(
                "export_status",
                {"project": str(allowed / "does_not_exist.ScanTailor")},
            )
            assert r_miss.is_error is False
            assert r_miss.structured_content["state"] == "refused"
            assert r_miss.structured_content["exit_code"] == 2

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


def test_diff_projects_images_added_removed_changed():
    before = {
        "project": {},
        "defaults": {},
        "pages": [],
        "images": [
            {
                "file": "C:/before/page1.png",
                "imageIndex": 1,
                "dpi": {"horizontal": 300, "vertical": 300},
                "dpiSource": "image",
                "fixOrientation": {"rotation": 0},
                "pageSplit": {"layoutType": "single-uncut"},
            },
            {
                "file": "C:/before/scan.tif",
                "page": 1,
                "imageIndex": 2,
                "dpi": {"horizontal": 300, "vertical": 300},
                "dpiSource": "image",
                "fixOrientation": {"rotation": 0},
            },
            {
                "file": "C:/before/removed.png",
                "imageIndex": 3,
                "fixOrientation": {"rotation": 0},
            },
        ],
    }
    after = {
        "project": {},
        "defaults": {},
        "pages": [],
        "images": [
            {
                # Only volatile/read-only fields differ -> no change reported.
                "file": "D:/after/page1.png",
                "imageIndex": 10,
                "dpi": {"horizontal": 300, "vertical": 300},
                "dpiSource": "cli",
                "fixOrientation": {"rotation": 0},
                "pageSplit": {"layoutType": "single-uncut"},
            },
            {
                "file": "D:/after/scan.tif",
                "page": 1,
                "imageIndex": 11,
                "dpi": {"horizontal": 300, "vertical": 300},
                "dpiSource": "image",
                "fixOrientation": {"rotation": 90},
            },
            {
                "file": "D:/after/added.png",
                "imageIndex": 12,
                "fixOrientation": {"rotation": 0},
            },
        ],
    }
    diff = _diff_projects(before, after)
    assert diff["hasChanges"] is True
    assert diff["imagesAdded"] == ["added.png"]
    assert diff["imagesRemoved"] == ["removed.png"]
    assert diff["imagesChanged"] == [
        {
            "image": "scan.tif#1",
            "changes": {"fixOrientation": {"rotation": {"before": 0, "after": 90}}},
        }
    ]


def test_build_apply_document_includes_image_edits():
    assert _build_apply_document() is None
    doc = _build_apply_document(
        image_edits=[{"images": "1", "fixOrientation": {"rotation": 90}}],
    )
    assert doc == {
        "schemaVersion": 1,
        "imageEdits": [{"images": "1", "fixOrientation": {"rotation": 90}}],
    }


@pytest.mark.parametrize(
    ("raw", "expected"),
    [
        ("1.5,1.0", True),
        ("0.35, 0.0", True),
        ("0,0", True),
        ("", False),
        ("1.5", False),
        ("1.5,1.0,2.0", False),
        ("-0.1,1.0", False),
        ("1.0,-0.1", False),
        ("abc,1.0", False),
        ("nan,1.0", False),
        ("inf,1.0", False),
    ],
)
def test_parse_deviation_value(raw: str, expected: bool):
    assert parse_deviation_value(raw) is expected


def test_run_start_without_edits_omits_apply_document(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")

    captured_apply: list[dict] = []
    _install_fake_cli(monkeypatch, captured_apply)

    async def main():
        server, state = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool(
                "run_start",
                {"project": str(project), "last_step": "margins"},
            )
            assert r.is_error is False
            job = state["job_manager"].jobs[r.structured_content["job_id"]]
            await job.finished.wait()
            assert not any(arg.startswith("--apply=") for arg in job.args)
            assert captured_apply == []

    run_async(main())


def test_run_start_forwards_defaults_to_apply_json(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")

    captured_apply: list[dict] = []
    _install_fake_cli(monkeypatch, captured_apply)

    defaults = {"selectContent": {"pageRectSize": {"width": 140.0, "height": 210.0}}}
    assert _build_apply_document(defaults=defaults) == {
        "schemaVersion": 1,
        "defaults": defaults,
    }

    async def main():
        server, state = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "last_step": "margins",
                    "defaults": defaults,
                },
            )
            assert r.is_error is False
            job = state["job_manager"].jobs[r.structured_content["job_id"]]
            await job.finished.wait()
            assert captured_apply == [
                {
                    "schemaVersion": 1,
                    "defaults": defaults,
                }
            ]

    run_async(main())


def _install_fake_cli(
    monkeypatch: pytest.MonkeyPatch, captured_apply: list[dict] | None = None
) -> None:
    monkeypatch.setattr("scantailor_ocr_mcp.server.find_cli", lambda: Path("fake-cli"))
    monkeypatch.setattr("scantailor_ocr_mcp.server.is_capable", lambda _cli: (True, ""))
    monkeypatch.setattr("scantailor_ocr_mcp.server.cli_version", lambda _cli: "test")

    class _FakeStream:
        async def receive(self, _n: int) -> bytes:
            return b""

    class _FakeProcess:
        def __init__(self):
            self.stdout = _FakeStream()
            self.stderr = _FakeStream()
            self.returncode = 0

        async def wait(self) -> int:
            return 0

        async def aclose(self) -> None:
            return None

    async def _fake_open_process(cmd, **_kwargs):
        if captured_apply is not None:
            for arg in cmd:
                if arg.startswith("--apply="):
                    apply_path = Path(arg.split("=", 1)[1])
                    captured_apply.append(json.loads(apply_path.read_text(encoding="utf-8")))
        return _FakeProcess()

    monkeypatch.setattr(anyio, "open_process", _fake_open_process)


def test_run_start_deviation_args_and_image_edits_apply_json(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()

    captured_apply: list[dict] = []
    _install_fake_cli(monkeypatch, captured_apply)

    async def main():
        server, state = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            # Invalid deviation value is rejected before starting a job.
            bad = await client.call_tool(
                "run_start",
                {"folder": str(book), "deskew_deviation": "bad"},
            )
            assert bad.is_error is True
            assert state["job_manager"].jobs == {}

            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "last_step": "margins",
                    "deskew_deviation": "1.5,1.0",
                    "content_deviation": "0.35,0.0",
                    "margins_deviation": "0.4,0.5",
                    "image_edits": [{"images": "1", "fixOrientation": {"rotation": 90}}],
                },
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            job = state["job_manager"].jobs[job_id]
            await job.finished.wait()
            assert "--deskew-deviation=1.5,1.0" in job.args
            assert "--content-deviation=0.35,0.0" in job.args
            assert "--margins-deviation=0.4,0.5" in job.args
            assert captured_apply == [
                {
                    "schemaVersion": 1,
                    "imageEdits": [{"images": "1", "fixOrientation": {"rotation": 90}}],
                }
            ]

            # Also check project-mode run_start forwards imageEdits into apply.json.
            project = allowed / "book.ScanTailor"
            project.write_text("<project/>")
            r2 = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "last_step": "margins",
                    "image_edits": [{"images": "1", "pageSplit": {"layoutType": "single-uncut"}}],
                },
            )
            assert r2.is_error is False
            job2 = state["job_manager"].jobs[r2.structured_content["job_id"]]
            await job2.finished.wait()
            assert captured_apply[-1] == {
                "schemaVersion": 1,
                "imageEdits": [{"images": "1", "pageSplit": {"layoutType": "single-uncut"}}],
            }

    run_async(main())


def test_run_start_color_detect_validation(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            # Without color_mode_detect=True, every color_detect_* option is rejected.
            for extra in (
                {"color_detect_min_color": 0.5},
                {"color_detect_use_picture_zones": True},
                {"color_detect_min_picture": 0.25},
            ):
                r = await client.call_tool("run_start", {"folder": str(book), **extra})
                assert r.is_error is True
                assert "color_detect_* options require color_mode_detect=True" in r.content[0].text

            # Out-of-range values rejected via MCP tool call.
            for bad_args in (
                {"color_detect_min_color": -0.01},
                {"color_detect_min_color": 1.01},
                {"color_detect_min_picture": 0.009},
                {"color_detect_min_picture": 0.96},
            ):
                r = await client.call_tool(
                    "run_start",
                    {"folder": str(book), "color_mode_detect": True, **bad_args},
                )
                assert r.is_error is True

            # Booleans rejected for float parameters via MCP tool call.
            for bool_val in (True, False):
                r1 = await client.call_tool(
                    "run_start",
                    {
                        "folder": str(book),
                        "color_mode_detect": True,
                        "color_detect_min_color": bool_val,
                    },
                )
                assert r1.is_error is True
                r2 = await client.call_tool(
                    "run_start",
                    {
                        "folder": str(book),
                        "color_mode_detect": True,
                        "color_detect_min_picture": bool_val,
                    },
                )
                assert r2.is_error is True

        # Non-finite floats and booleans rejected directly in JobManager.start_job.
        ctx = SimpleNamespace(session=None)
        for bad_val in (float("nan"), float("inf"), float("-inf"), True, False):
            with pytest.raises(ToolError):
                await jm.start_job(
                    ctx,
                    folder=str(book),
                    color_mode_detect=True,
                    color_detect_min_color=bad_val,  # type: ignore[arg-type]
                )
            with pytest.raises(ToolError):
                await jm.start_job(
                    ctx,
                    folder=str(book),
                    color_mode_detect=True,
                    color_detect_min_picture=bad_val,  # type: ignore[arg-type]
                )

        assert jm.jobs == {}

    run_async(main())


def test_run_start_color_detect_cli_args(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book1 = allowed / "book1"
    book1.mkdir()
    book2 = allowed / "book2"
    book2.mkdir()
    book3 = allowed / "book3"
    book3.mkdir()
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r1 = await client.call_tool(
                "run_start",
                {
                    "folder": str(book1),
                    "last_step": "margins",
                    "color_mode_detect": True,
                    "color_detect_min_color": 0.5,
                    "color_detect_use_picture_zones": True,
                    "color_detect_min_picture": 0.25,
                },
            )
            assert r1.is_error is False
            job1 = state["job_manager"].jobs[r1.structured_content["job_id"]]
            await job1.finished.wait()
            assert "--color-mode-detect" in job1.args
            assert "--color-detect-min-color=0.5" in job1.args
            assert "--color-detect-picture-zones=true" in job1.args
            assert "--color-detect-min-picture=0.25" in job1.args

            r2 = await client.call_tool(
                "run_start",
                {
                    "folder": str(book2),
                    "last_step": "margins",
                    "color_mode_detect": True,
                    "color_detect_min_color": 0.0,
                    "color_detect_use_picture_zones": False,
                    "color_detect_min_picture": 0.95,
                },
            )
            assert r2.is_error is False
            job2 = state["job_manager"].jobs[r2.structured_content["job_id"]]
            await job2.finished.wait()
            assert "--color-mode-detect" in job2.args
            assert "--color-detect-min-color=0.0" in job2.args
            assert "--color-detect-picture-zones=false" in job2.args
            assert "--color-detect-min-picture=0.95" in job2.args

            r3 = await client.call_tool(
                "run_start",
                {
                    "folder": str(book3),
                    "last_step": "margins",
                    "color_mode_detect": True,
                },
            )
            assert r3.is_error is False
            job3 = state["job_manager"].jobs[r3.structured_content["job_id"]]
            await job3.finished.wait()
            assert "--color-mode-detect" in job3.args
            assert not any(a.startswith("--color-detect-") for a in job3.args)

    run_async(main())


def test_run_start_rejects_export_formats_conflict(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            r1 = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "export_formats": ["pdf"],
                    "project_settings": {"exportFormats": ["txt"]},
                },
            )
            assert r1.is_error is True
            assert "Cannot combine export_formats with project_settings.exportFormats." in (
                r1.content[0].text
            )

            r2 = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "export_formats": ["pdf"],
                    "project_settings": {"exportFormats": ["pdf"]},
                },
            )
            assert r2.is_error is True
            assert "Cannot combine export_formats with project_settings.exportFormats." in (
                r2.content[0].text
            )

            # Non-conflicting project_settings without exportFormats is allowed.
            r3 = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "export_formats": ["pdf"],
                    "project_settings": {"layoutDirection": "LTR"},
                },
            )
            assert r3.is_error is False
            job3 = jm.jobs[r3.structured_content["job_id"]]
            await job3.finished.wait()
            assert "--export-formats=pdf" in job3.args

    run_async(main())


def test_run_start_project_mode_detection_and_first_step_validation(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    project1 = allowed / "book1.ScanTailor"
    project1.write_text("<project/>")
    project2 = allowed / "book2.ScanTailor"
    project2.write_text("<project/>")
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            # Invalid first_step combinations are rejected before starting a job.
            r_bad_od = await client.call_tool(
                "run_start",
                {
                    "project": str(project1),
                    "orientation_detect": "pages",
                    "first_step": "deskew",
                },
            )
            assert r_bad_od.is_error is True
            assert "fix-orientation" in r_bad_od.content[0].text

            r_bad_cd = await client.call_tool(
                "run_start",
                {
                    "project": str(project1),
                    "color_mode_detect": True,
                    "first_step": "output",
                },
            )
            assert r_bad_cd.is_error is True
            assert "output" in r_bad_cd.content[0].text
            assert jm.jobs == {}

            # Valid project-mode orientation_detect and color_mode_detect pass CLI flags through.
            r_ok = await client.call_tool(
                "run_start",
                {
                    "project": str(project1),
                    "orientation_detect": "book",
                    "color_mode_detect": True,
                    "color_detect_min_color": 0.5,
                    "color_detect_use_picture_zones": False,
                    "color_detect_min_picture": 0.25,
                    "last_step": "margins",
                },
            )
            assert r_ok.is_error is False
            job1 = jm.jobs[r_ok.structured_content["job_id"]]
            await job1.finished.wait()
            assert "--orientation-detect=book" in job1.args
            assert "--color-mode-detect" in job1.args
            assert "--color-detect-min-color=0.5" in job1.args
            assert "--color-detect-picture-zones=false" in job1.args
            assert "--color-detect-min-picture=0.25" in job1.args

            # Explicit first_step="fix-orientation" with orientation_detect is accepted.
            r_ok2 = await client.call_tool(
                "run_start",
                {
                    "project": str(project2),
                    "orientation_detect": "pages",
                    "first_step": "fix-orientation",
                    "last_step": "margins",
                },
            )
            assert r_ok2.is_error is False
            job2 = jm.jobs[r_ok2.structured_content["job_id"]]
            await job2.finished.wait()
            assert "--orientation-detect=pages" in job2.args
            assert "--first-step=fix-orientation" in job2.args

    run_async(main())


def test_run_start_save_as_validation_and_forwarding(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    outside = (tmp_path / "outside").resolve()
    outside.mkdir()
    book = allowed / "book"
    book.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            # Rejected with folder
            r_folder = await client.call_tool(
                "run_start",
                {"folder": str(book), "save_as": str(allowed / "copy.ScanTailor")},
            )
            assert r_folder.is_error is True
            assert "only for existing projects" in r_folder.content[0].text

            # Rejected with save_project=False
            r_nosave = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "save_project": False,
                    "save_as": str(allowed / "copy.ScanTailor"),
                },
            )
            assert r_nosave.is_error is True
            assert "save_project=False" in r_nosave.content[0].text

            # Rejected without .ScanTailor suffix
            r_suffix = await client.call_tool(
                "run_start",
                {"project": str(project), "save_as": str(allowed / "copy.txt")},
            )
            assert r_suffix.is_error is True
            assert ".ScanTailor" in r_suffix.content[0].text

            # Rejected outside allowed_roots
            r_outside = await client.call_tool(
                "run_start",
                {"project": str(project), "save_as": str(outside / "copy.ScanTailor")},
            )
            assert r_outside.is_error is True
            assert "outside the allowed folders" in r_outside.content[0].text

            assert jm.jobs == {}

            # Accepted with project + save_as (case-insensitive suffix and normalized path)
            unnormalized_target = allowed / "sub" / ".." / "copy.scantailor"
            expected_target = (allowed / "copy.scantailor").resolve()
            r_ok = await client.call_tool(
                "run_start",
                {"project": str(project), "save_as": str(unnormalized_target)},
            )
            assert r_ok.is_error is False
            job = jm.jobs[r_ok.structured_content["job_id"]]
            await job.finished.wait()
            assert f"--save-as={expected_target}" in job.args

    run_async(main())


def test_run_start_dpi_fix_in_project_mode_and_dpi_exclusivity(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            # project + dpi is still rejected as a creation option
            r_dpi = await client.call_tool(
                "run_start",
                {"project": str(project), "dpi": "300"},
            )
            assert r_dpi.is_error is True
            assert "Creation options cannot be used with 'project'" in r_dpi.content[0].text

            # folder + dpi + dpi_fix is rejected as mutually exclusive
            r_both = await client.call_tool(
                "run_start",
                {"folder": str(book), "dpi": "300", "dpi_fix": "300"},
            )
            assert r_both.is_error is True
            assert "dpi_fix" in r_both.content[0].text

            assert jm.jobs == {}

            # project + dpi_fix succeeds and passes --dpi-fix=...
            r_ok = await client.call_tool(
                "run_start",
                {"project": str(project), "dpi_fix": "300x400"},
            )
            assert r_ok.is_error is False
            job = jm.jobs[r_ok.structured_content["job_id"]]
            await job.finished.wait()
            assert "--dpi-fix=300x400" in job.args

    run_async(main())


def test_run_start_forwards_edits_save_as_and_dpi_fix(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")
    target = allowed / "edited.ScanTailor"
    edits = [{"pages": "1", "output": {"colorMode": "color-grayscale"}}]
    captured_apply: list[dict] = []
    _install_fake_cli(monkeypatch, captured_apply)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "edits": edits,
                    "save_as": str(target),
                    "dpi_fix": "300",
                    "last_step": "margins",
                },
            )
            assert r.is_error is False
            job = jm.jobs[r.structured_content["job_id"]]
            await job.finished.wait()
            assert f"--save-as={target}" in job.args
            assert "--dpi-fix=300" in job.args
            assert captured_apply == [{"schemaVersion": 1, "edits": edits}]

    run_async(main())


def test_project_modify_pages_cli_args_and_forwarding(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")
    img1 = allowed / "extra1.png"
    img2 = allowed / "sub" / "extra2.png"
    img2.parent.mkdir()
    img1.write_bytes(b"png1")
    img2.write_bytes(b"png2")
    unnormalized_img2 = allowed / "sub" / ".." / "sub" / "extra2.png"
    target = allowed / "modified.ScanTailor"
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            # 1. Insert multiple images with insert_before, dpi_fix, and save_as
            r1 = await client.call_tool(
                "project_modify_pages",
                {
                    "project": str(project),
                    "insert_images": [str(img1), str(unnormalized_img2)],
                    "insert_before": " 2 ",
                    "dpi_fix": "300x400",
                    "save_as": str(target),
                    "last_step": "margins",
                    "threads": 2,
                },
            )
            assert r1.is_error is False
            assert r1.structured_content["state"] == "running"
            job1 = jm.jobs[r1.structured_content["job_id"]]
            await job1.finished.wait()
            assert job1.args[0] == str(project)
            assert f"--insert-image={img1}" in job1.args
            assert f"--insert-image={img2}" in job1.args
            assert job1.args.index(f"--insert-image={img1}") < job1.args.index(
                f"--insert-image={img2}"
            )
            assert "--insert-before=2" in job1.args
            assert "--dpi-fix=300x400" in job1.args
            assert f"--save-as={target}" in job1.args
            assert "--last-step=margins" in job1.args
            assert "--threads=2" in job1.args

            # 2. Remove pages as string + insert_after + pages subset + save_project=False
            r2 = await client.call_tool(
                "project_modify_pages",
                {
                    "project": str(project),
                    "insert_images": [str(img1)],
                    "insert_after": "IMG_0012.jpg",
                    "remove_pages": "1,3-5,IMG_0012.jpg:L",
                    "pages": "1-2",
                    "save_project": False,
                },
            )
            assert r2.is_error is False
            job2 = jm.jobs[r2.structured_content["job_id"]]
            await job2.finished.wait()
            assert f"--insert-image={img1}" in job2.args
            assert "--insert-after=IMG_0012.jpg" in job2.args
            assert "--remove-pages=1,3-5,IMG_0012.jpg:L" in job2.args
            assert "--pages=1-2" in job2.args
            assert "--no-save" in job2.args

            # 3. Remove pages as list of indices and filenames
            r3 = await client.call_tool(
                "project_modify_pages",
                {
                    "project": str(project),
                    "remove_pages": [1, "3-5", "IMG_0012.jpg:L"],
                },
            )
            assert r3.is_error is False
            job3 = jm.jobs[r3.structured_content["job_id"]]
            await job3.finished.wait()
            assert "--remove-pages=1,3-5,IMG_0012.jpg:L" in job3.args
            assert not any(a.startswith("--insert-") for a in job3.args)

    run_async(main())


def test_project_modify_pages_validation_errors(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    outside = (tmp_path / "outside").resolve()
    outside.mkdir()
    book = allowed / "book"
    book.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")
    img_ok = allowed / "ok.png"
    img_ok.write_bytes(b"ok")
    img_outside = outside / "secret.png"
    img_outside.write_bytes(b"no")
    _install_fake_cli(monkeypatch)

    async def main():
        server, state = build_server([allowed])
        jm = state["job_manager"]
        async with Client(server, raise_exceptions=False) as client:
            # Neither insert_images nor remove_pages
            r_neither = await client.call_tool(
                "project_modify_pages",
                {"project": str(project)},
            )
            assert r_neither.is_error is True
            assert "insert_images" in r_neither.content[0].text
            assert "remove_pages" in r_neither.content[0].text

            # insert_before + insert_after together
            r_both = await client.call_tool(
                "project_modify_pages",
                {
                    "project": str(project),
                    "insert_images": [str(img_ok)],
                    "insert_before": "1",
                    "insert_after": "2",
                },
            )
            assert r_both.is_error is True
            assert "insert_before" in r_both.content[0].text
            assert "insert_after" in r_both.content[0].text

            # insert_before without insert_images
            r_before_only = await client.call_tool(
                "project_modify_pages",
                {
                    "project": str(project),
                    "insert_before": "1",
                    "remove_pages": "2",
                },
            )
            assert r_before_only.is_error is True
            assert "insert_images" in r_before_only.content[0].text

            # insert_after without insert_images
            r_after_only = await client.call_tool(
                "project_modify_pages",
                {
                    "project": str(project),
                    "insert_after": "1",
                    "remove_pages": "2",
                },
            )
            assert r_after_only.is_error is True
            assert "insert_images" in r_after_only.content[0].text

            # Empty / invalid insert_images
            for bad_images in ([], [""], ["   "]):
                r_bad_imgs = await client.call_tool(
                    "project_modify_pages",
                    {"project": str(project), "insert_images": bad_images},
                )
                assert r_bad_imgs.is_error is True

            # Empty insert_before / insert_after
            for key in ("insert_before", "insert_after"):
                r_empty_pos = await client.call_tool(
                    "project_modify_pages",
                    {
                        "project": str(project),
                        "insert_images": [str(img_ok)],
                        key: "   ",
                    },
                )
                assert r_empty_pos.is_error is True

            # Empty / invalid remove_pages
            for bad_remove in ("", "   ", [], [0], [-1], [True]):
                r_bad_rem = await client.call_tool(
                    "project_modify_pages",
                    {"project": str(project), "remove_pages": bad_remove},
                )
                assert r_bad_rem.is_error is True

            # Image path outside allowed_roots (direct and via ..)
            for bad_path in (
                img_outside,
                allowed / "sub" / ".." / ".." / "outside" / "secret.png",
            ):
                r_outside = await client.call_tool(
                    "project_modify_pages",
                    {
                        "project": str(project),
                        "insert_images": [str(img_ok), str(bad_path)],
                    },
                )
                assert r_outside.is_error is True
                assert "outside the allowed folders" in r_outside.content[0].text

            # Non-.ScanTailor project
            r_non_proj = await client.call_tool(
                "project_modify_pages",
                {
                    "project": str(allowed / "not_a_project.txt"),
                    "remove_pages": "1",
                },
            )
            assert r_non_proj.is_error is True
            assert ".ScanTailor" in r_non_proj.content[0].text

            # Folder mode rejection directly in JobManager.start_job
            ctx = SimpleNamespace(session=None)
            for kwargs in (
                {"insert_images": [str(img_ok)]},
                {"insert_before": "1"},
                {"insert_after": "1"},
                {"remove_pages": "1"},
            ):
                with pytest.raises(ToolError, match="only allowed with 'project'"):
                    await jm.start_job(ctx, folder=str(book), **kwargs)

            with pytest.raises(ToolError, match="positive integers or filenames"):
                await jm.start_job(ctx, project=str(project), remove_pages=[True])  # type: ignore[list-item]

            assert jm.jobs == {}

    run_async(main())


def _install_fake_sync_cli(
    monkeypatch: pytest.MonkeyPatch,
    handler,
) -> list[list[str]]:
    captured_cmds: list[list[str]] = []
    monkeypatch.setattr("scantailor_ocr_mcp.server.find_cli", lambda: Path("fake-cli"))
    monkeypatch.setattr("scantailor_ocr_mcp.server.is_capable", lambda _cli: (True, ""))
    monkeypatch.setattr("scantailor_ocr_mcp.server.cli_version", lambda _cli: "test")

    def _fake_run_cli(cmd: list[str], _timeout: float):
        captured_cmds.append(list(cmd))
        return handler(cmd)

    monkeypatch.setattr("scantailor_ocr_mcp.server.run_cli", _fake_run_cli)
    return captured_cmds


def test_project_relink_dry_run_prefix_map_and_options(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    new_scans = allowed / "scans"
    new_scans.mkdir()
    unnormalized_scans = allowed / "sub" / ".." / "scans"
    out_dir = allowed / "out"
    out_dir.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")
    copy_project = allowed / "relinked.scantailor"

    relink_payload = {
        "schemaVersion": 1,
        "projectFile": str(project),
        "saved": False,
        "outputFolder": str(out_dir),
        "outputFolderExists": True,
        "missingCount": 1,
        "relinkedCount": 2,
        "files": [
            {
                "oldPath": "Z:/moved/book/p1.png",
                "newPath": str(new_scans / "p1.png"),
                "status": "relinked",
            }
        ],
    }

    def _handler(_cmd: list[str]) -> tuple[int, str, str]:
        return 0, json.dumps(relink_payload), ""

    captured_cmds = _install_fake_sync_cli(monkeypatch, _handler)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            # 1. Diagnostic dry run with arbitrary old_prefix outside allowed_roots
            r_dry = await client.call_tool(
                "project_relink",
                {
                    "project": str(project),
                    "prefix_map": {
                        " Z:/moved/book ": str(unnormalized_scans),
                        "D:\\old_extra": str(allowed / "extra"),
                    },
                    "output_folder": str(out_dir),
                    "save_project": False,
                },
            )
            assert r_dry.is_error is False
            sc = r_dry.structured_content
            assert sc == {"state": "succeeded", "exit_code": 0, "relink": relink_payload}
            assert captured_cmds[-1] == [
                "fake-cli",
                "--relink",
                f"--relink-prefix=Z:/moved/book={new_scans}",
                f"--relink-prefix=D:\\old_extra={allowed / 'extra'}",
                f"--output-folder={out_dir}",
                "--no-save",
                str(project),
            ]

            # 2. Save to save_as (case-insensitive .ScanTailor) without --no-save
            r_save_as = await client.call_tool(
                "project_relink",
                {
                    "project": str(project),
                    "save_as": str(copy_project),
                },
            )
            assert r_save_as.is_error is False
            assert captured_cmds[-1] == [
                "fake-cli",
                "--relink",
                f"--save-as={copy_project}",
                str(project),
            ]

            # 3. Minimal call (default save_project=True)
            r_min = await client.call_tool("project_relink", {"project": str(project)})
            assert r_min.is_error is False
            assert captured_cmds[-1] == ["fake-cli", "--relink", str(project)]

    run_async(main())


def test_project_relink_refused_and_cli_errors(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")

    responses: list[tuple[int, str, str]] = [
        (1, "", "Conflicting relink prefixes"),
        (2, "", "Project file is damaged"),
        (6, "", "Project is locked by another process"),
        (9, "", "Unexpected failure"),
        (0, "{not valid json", ""),
    ]

    def _handler(_cmd: list[str]) -> tuple[int, str, str]:
        return responses.pop(0)

    _install_fake_sync_cli(monkeypatch, _handler)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r1 = await client.call_tool("project_relink", {"project": str(project)})
            assert r1.is_error is True
            assert "CLI usage error: Conflicting relink prefixes" in r1.content[0].text

            r2 = await client.call_tool("project_relink", {"project": str(project)})
            assert r2.is_error is False
            assert r2.structured_content == {
                "state": "refused",
                "exit_code": 2,
                "message": "Project file is damaged",
            }

            r6 = await client.call_tool("project_relink", {"project": str(project)})
            assert r6.is_error is False
            assert r6.structured_content == {
                "state": "refused",
                "exit_code": 6,
                "message": "Project is locked by another process",
            }

            r9 = await client.call_tool("project_relink", {"project": str(project)})
            assert r9.is_error is True
            assert "CLI failed (exit 9): Unexpected failure" in r9.content[0].text

            r_bad_json = await client.call_tool("project_relink", {"project": str(project)})
            assert r_bad_json.is_error is True
            assert "valid JSON" in r_bad_json.content[0].text

    run_async(main())


def test_project_relink_validation_errors(tmp_path: Path, monkeypatch: pytest.MonkeyPatch):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    outside = (tmp_path / "outside").resolve()
    outside.mkdir()
    project = allowed / "book.ScanTailor"
    project.write_text("<project/>")

    called = False

    def _handler(_cmd: list[str]) -> tuple[int, str, str]:
        nonlocal called
        called = True
        return 0, json.dumps({"schemaVersion": 1}), ""

    _install_fake_sync_cli(monkeypatch, _handler)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            # save_as with save_project=False
            r_nosave = await client.call_tool(
                "project_relink",
                {
                    "project": str(project),
                    "save_as": str(allowed / "copy.ScanTailor"),
                    "save_project": False,
                },
            )
            assert r_nosave.is_error is True
            assert "save_project=False" in r_nosave.content[0].text

            # '=' in old_prefix
            r_eq = await client.call_tool(
                "project_relink",
                {
                    "project": str(project),
                    "prefix_map": {"Z:/a=b": str(allowed)},
                },
            )
            assert r_eq.is_error is True
            assert "'='" in r_eq.content[0].text

            # Empty/whitespace old_prefix or new_prefix
            for bad_map in ({"": str(allowed)}, {"   ": str(allowed)}, {"Z:/old": "   "}):
                r_empty_map = await client.call_tool(
                    "project_relink",
                    {"project": str(project), "prefix_map": bad_map},
                )
                assert r_empty_map.is_error is True

            # new_prefix outside allowed_roots (direct and via ..)
            for bad_new in (
                outside / "scans",
                allowed / "sub" / ".." / ".." / "outside" / "scans",
            ):
                r_new_out = await client.call_tool(
                    "project_relink",
                    {
                        "project": str(project),
                        "prefix_map": {"Z:/moved": str(bad_new)},
                    },
                )
                assert r_new_out.is_error is True
                assert "outside the allowed folders" in r_new_out.content[0].text

            # output_folder empty or outside allowed_roots
            r_out_empty = await client.call_tool(
                "project_relink",
                {"project": str(project), "output_folder": "   "},
            )
            assert r_out_empty.is_error is True

            r_out_outside = await client.call_tool(
                "project_relink",
                {"project": str(project), "output_folder": str(outside / "out")},
            )
            assert r_out_outside.is_error is True
            assert "outside the allowed folders" in r_out_outside.content[0].text

            # save_as outside allowed_roots or non-.ScanTailor
            r_save_outside = await client.call_tool(
                "project_relink",
                {"project": str(project), "save_as": str(outside / "copy.ScanTailor")},
            )
            assert r_save_outside.is_error is True
            assert "outside the allowed folders" in r_save_outside.content[0].text

            r_save_suffix = await client.call_tool(
                "project_relink",
                {"project": str(project), "save_as": str(allowed / "copy.txt")},
            )
            assert r_save_suffix.is_error is True
            assert ".ScanTailor" in r_save_suffix.content[0].text

            # project outside allowed_roots or non-.ScanTailor
            r_proj_outside = await client.call_tool(
                "project_relink",
                {"project": str(outside / "book.ScanTailor")},
            )
            assert r_proj_outside.is_error is True
            assert "outside the allowed folders" in r_proj_outside.content[0].text

            r_proj_suffix = await client.call_tool(
                "project_relink",
                {"project": str(allowed / "book.txt")},
            )
            assert r_proj_suffix.is_error is True
            assert ".ScanTailor" in r_proj_suffix.content[0].text

            assert called is False

    run_async(main())

    # No allowed_roots
    async def main_no_roots():
        server, _ = build_server([])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool("project_relink", {"project": str(project)})
            assert r.is_error is True
            assert "No allowed folders" in r.content[0].text

    run_async(main_no_roots())


def test_project_xml_paths_outside_allowed_roots_rejected(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
):
    allowed = (tmp_path / "allowed").resolve()
    allowed.mkdir()
    outside = (tmp_path / "outside").resolve()
    outside.mkdir()
    scans = allowed / "scans"
    scans.mkdir()
    override_out = allowed / "override_out"
    override_out.mkdir()

    cli_called = False

    def _fail_sync(_cmd: list[str], _timeout: float):
        nonlocal cli_called
        cli_called = True
        raise AssertionError("CLI must not be invoked when XML paths escape allowed_roots")

    async def _fail_open_process(*_args, **_kwargs):
        nonlocal cli_called
        cli_called = True
        raise AssertionError("CLI must not be invoked when XML paths escape allowed_roots")

    monkeypatch.setattr("scantailor_ocr_mcp.server.find_cli", lambda: Path("fake-cli"))
    monkeypatch.setattr("scantailor_ocr_mcp.server.is_capable", lambda _cli: (True, ""))
    monkeypatch.setattr("scantailor_ocr_mcp.server.cli_version", lambda _cli: "test")
    monkeypatch.setattr("scantailor_ocr_mcp.server.run_cli", _fail_sync)
    monkeypatch.setattr(anyio, "open_process", _fail_open_process)

    project_bad_dir = allowed / "bad_dir.ScanTailor"
    project_bad_dir.write_text(
        f'<project outputDirectory="{allowed / "out"}">'
        f'<directories><directory id="1" path="{outside}"/></directories>'
        '<files><file id="1" dirId="1" name="canary.png"/></files>'
        "</project>",
        encoding="utf-8",
    )

    project_bad_out = allowed / "bad_out.ScanTailor"
    project_bad_out.write_text(
        f'<project outputDirectory="{outside / "out"}">'
        f'<directories><directory id="1" path="{scans}"/></directories>'
        '<files><file id="1" dirId="1" name="page1.png"/></files>'
        "</project>",
        encoding="utf-8",
    )

    project_bad_file = allowed / "bad_file.ScanTailor"
    project_bad_file.write_text(
        f'<project outputDirectory="{allowed / "out"}">'
        f'<directories><directory id="1" path="{scans}"/></directories>'
        '<files><file id="1" dirId="1" name="../../outside/canary.png"/></files>'
        "</project>",
        encoding="utf-8",
    )

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            for proj in (project_bad_dir, project_bad_out, project_bad_file):
                r_info = await client.call_tool("project_info", {"project": str(proj)})
                assert r_info.is_error is True
                assert "outside the allowed folders" in r_info.content[0].text

                r_prev = await client.call_tool("page_preview", {"project": str(proj), "page": 1})
                assert r_prev.is_error is True
                assert "outside the allowed folders" in r_prev.content[0].text

                r_run = await client.call_tool("run_start", {"project": str(proj)})
                assert r_run.is_error is True
                assert "outside the allowed folders" in r_run.content[0].text

            assert cli_called is False

    run_async(main())
