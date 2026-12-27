"""Tests for the async MCP export_only tool."""

from __future__ import annotations

import asyncio
import hashlib
import os
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

import pytest
from _png import Canvas
from mcp.client.client import Client
from mcp.server.mcpserver.exceptions import ToolError

from scantailor_ocr_mcp.jobs import Job, JobManager
from scantailor_ocr_mcp.server import build_server


def run_async(coro):
    return asyncio.run(coro)


def make_page(path: Path, label: str = "A") -> None:
    canvas = Canvas(600, 800)
    for y in range(60, 740, 40):
        canvas.hline(60, 540, y, width=3)
    canvas.stroke_rect(100, 100, 500, 260, width=4)
    # Encode the label as distinct vertical bars so each generated page differs.
    x = 240
    for ch in label:
        code = ord(ch)
        for bit in range(8):
            if (code >> bit) & 1:
                canvas.fill_rect(x, 150, x + 6, 210)
            x += 12
    canvas.save_png(path, dpi=(300, 300))


def make_output_project(tmp_path: Path, cli: Path, pages: int = 2) -> tuple[Path, Path, Path]:
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    for i in range(1, pages + 1):
        make_page(book / f"page{i}.png", str(i))
    subprocess.run(
        [str(cli), str(book), "--profile=Default", "--last-step=output"],
        check=True,
        capture_output=True,
        text=True,
    )
    project = book / "book.ScanTailor"
    assert project.is_file()
    _set_text_layer(project, False)
    return project, allowed, book


def _set_text_layer(project: Path, enabled: bool) -> None:
    tree = ET.parse(project)
    root = tree.getroot()
    proc = root.find("processing-options")
    assert proc is not None
    pdf = proc.find("pdf")
    if pdf is None:
        pdf = ET.SubElement(proc, "pdf")
    pdf.set("textLayer", "1" if enabled else "0")
    tree.write(project, encoding="utf-8", xml_declaration=True)


def _mutate_output_dpi(project: Path, page_idx: int, dpi: int) -> None:
    tree = ET.parse(project)
    root = tree.getroot()
    output_el = root.find(".//output")
    assert output_el is not None
    page_els = output_el.findall("page")
    dpi_el = page_els[page_idx].find("./params/dpi")
    assert dpi_el is not None
    dpi_el.set("horizontal", str(dpi))
    dpi_el.set("vertical", str(dpi))
    tree.write(project, encoding="utf-8", xml_declaration=True)


def _snapshot(root: Path) -> dict[str, tuple[int, int, str]]:
    snap: dict[str, tuple[int, int, str]] = {}
    for p in sorted(root.rglob("*")):
        rel = str(p.relative_to(root))
        if p.is_file():
            st = p.stat()
            h = hashlib.sha256(p.read_bytes()).hexdigest()
            snap[rel] = (st.st_size, st.st_mtime_ns, h)
        elif p.is_dir():
            snap[rel] = (-1, -1, "DIR")
    return snap


async def _wait_finished(client: Client, job_id: str, timeout: float = 60.0) -> dict:
    loop = asyncio.get_running_loop()
    deadline = loop.time() + timeout
    while loop.time() < deadline:
        r = await client.call_tool("run_status", {"job_id": job_id})
        sc = r.structured_content
        if sc["state"] != "running":
            return sc
        await asyncio.sleep(0.1)
    raise AssertionError(f"Job {job_id} did not finish in {timeout}s")


def test_run_start_has_no_export_only_param(cli: Path, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            tools = await client.list_tools()
            by_name = {t.name: t for t in tools.tools}
            assert "export_only" in by_name
            run_start_props = by_name["run_start"].input_schema.get("properties", {})
            assert "export_only" not in run_start_props
            assert "allow_outdated" not in run_start_props
            assert "overwrite" not in run_start_props

    run_async(main())


def test_export_only_success_subset_and_immutability(cli: Path, tmp_path: Path):
    project, allowed, book = make_output_project(tmp_path, cli, pages=2)
    export_dir = allowed / "exports"
    before = _snapshot(book)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            start = await client.call_tool(
                "export_only",
                {
                    "project": str(project),
                    "export_folder": str(export_dir),
                    "export_name": "full",
                    "export_formats": ["pdf"],
                    "threads": 1,
                },
            )
            assert start.is_error is False
            job_id = start.structured_content["job_id"]
            st = await _wait_finished(client, job_id)
            assert st["state"] == "succeeded"
            assert st["exit_code"] == 0
            assert st["report"]["run"]["mode"] == "export-only"
            assert st["report"]["run"]["saved"] is False
            assert (export_dir / "full.pdf").is_file()

            # Subset export
            start_sub = await client.call_tool(
                "export_only",
                {
                    "project": str(project),
                    "pages": "2",
                    "export_folder": str(export_dir),
                    "export_name": "only2",
                    "export_formats": "pdf",
                },
            )
            assert start_sub.is_error is False
            st_sub = await _wait_finished(client, start_sub.structured_content["job_id"])
            assert st_sub["state"] == "succeeded"
            assert (export_dir / "only2.pdf").is_file()

    run_async(main())
    assert _snapshot(book) == before


def test_export_only_gates_outdated_overwrite_and_missing(cli: Path, tmp_path: Path):
    project, allowed, book = make_output_project(tmp_path, cli, pages=2)
    export_dir = allowed / "exports"
    export_dir.mkdir()
    existing_pdf = export_dir / "out.pdf"
    sentinel = b"%PDF-sentinel"
    existing_pdf.write_bytes(sentinel)

    _mutate_output_dpi(project, 0, 150)
    before = _snapshot(book)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            # overwrite=True does NOT bypass outdated refusal.
            r1 = await client.call_tool(
                "export_only",
                {
                    "project": str(project),
                    "export_folder": str(export_dir),
                    "export_name": "out",
                    "export_formats": ["pdf"],
                    "allow_outdated": False,
                    "overwrite": True,
                },
            )
            st1 = await _wait_finished(client, r1.structured_content["job_id"])
            assert st1["state"] == "export_failed"
            assert st1["exit_code"] == 4
            assert existing_pdf.read_bytes() == sentinel

            # allow_outdated=True does NOT bypass overwrite refusal.
            r2 = await client.call_tool(
                "export_only",
                {
                    "project": str(project),
                    "export_folder": str(export_dir),
                    "export_name": "out",
                    "export_formats": ["pdf"],
                    "allow_outdated": True,
                    "overwrite": False,
                },
            )
            st2 = await _wait_finished(client, r2.structured_content["job_id"])
            assert st2["state"] == "export_failed"
            assert st2["exit_code"] == 4
            assert existing_pdf.read_bytes() == sentinel

            # Both True succeeds.
            r3 = await client.call_tool(
                "export_only",
                {
                    "project": str(project),
                    "export_folder": str(export_dir),
                    "export_name": "out",
                    "export_formats": ["pdf"],
                    "allow_outdated": True,
                    "overwrite": True,
                },
            )
            st3 = await _wait_finished(client, r3.structured_content["job_id"])
            assert st3["state"] == "succeeded"
            assert st3["exit_code"] == 0
            assert st3["report"]["run"]["exportedOutdatedPages"] == 1
            assert existing_pdf.read_bytes() != sentinel

            # Deleting an output TIFF -> missing unconditionally refused.
            (book / "out" / "page1.tif").unlink()
            r4 = await client.call_tool(
                "export_only",
                {
                    "project": str(project),
                    "export_folder": str(export_dir),
                    "export_name": "out2",
                    "export_formats": ["pdf"],
                    "allow_outdated": True,
                    "overwrite": True,
                },
            )
            st4 = await _wait_finished(client, r4.structured_content["job_id"])
            assert st4["state"] == "export_failed"
            assert st4["exit_code"] == 4
            assert not (export_dir / "out2.pdf").exists()

    run_async(main())
    # Verify book dir only lost page1.tif that the test explicitly deleted.
    after = _snapshot(book)
    before_minus_p1 = {k: v for k, v in before.items() if k != str(Path("out") / "page1.tif")}
    assert after == before_minus_p1


def test_export_only_bounds_and_validation(cli: Path, tmp_path: Path):
    project, allowed, _book = make_output_project(tmp_path, cli, pages=1)
    outside = tmp_path / "outside"
    outside.mkdir()
    outside_target = outside / "escape.pdf"
    outside_target.write_bytes(b"secret")

    export_dir = allowed / "exports"
    export_dir.mkdir()
    symlink_pdf = export_dir / "linked.pdf"
    symlink_created = False
    try:
        os.symlink(outside_target, symlink_pdf)
        symlink_created = True
    except OSError:
        symlink_created = False

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            for bad_args in (
                {"project": str(outside / "x.ScanTailor")},
                {"project": str(project), "export_folder": str(outside)},
                {"project": str(project), "export_name": "../escape"},
                {"project": str(project), "export_formats": ["docx"]},
                {"project": str(project), "allow_outdated": "yes"},
                {"project": str(project), "overwrite": 1},
                {"project": str(project), "threads": 0},
                {"project": str(project), "threads": True},
                {"project": str(project), "pages": []},
                {"project": str(project), "export_folder": ""},
            ):
                r = await client.call_tool("export_only", bad_args)
                assert r.is_error is True, f"Expected ToolError for {bad_args}"

            if symlink_created:
                r_sym = await client.call_tool(
                    "export_only",
                    {
                        "project": str(project),
                        "export_folder": str(export_dir),
                        "export_name": "linked",
                        "export_formats": ["pdf"],
                        "overwrite": True,
                    },
                )
                assert r_sym.is_error is True

            # Project referencing an outputDirectory outside allowed roots must be rejected.
            bad_proj = allowed / "bad_out.ScanTailor"
            tree = ET.parse(project)
            root = tree.getroot()
            root.set("outputDirectory", str(outside))
            tree.write(bad_proj, encoding="utf-8", xml_declaration=True)
            r_bad_out = await client.call_tool(
                "export_only",
                {"project": str(bad_proj), "export_folder": str(export_dir)},
            )
            assert r_bad_out.is_error is True

    run_async(main())


def test_export_only_conflict_detection(cli: Path, tmp_path: Path):
    project1, allowed, _b1 = make_output_project(tmp_path, cli, pages=1)
    book2 = allowed / "book2"
    book2.mkdir()
    make_page(book2 / "page1.png", "B")
    subprocess.run(
        [str(cli), str(book2), "--profile=Default", "--last-step=output"],
        check=True,
        capture_output=True,
        text=True,
    )
    project2 = book2 / "book2.ScanTailor"
    _set_text_layer(project2, False)

    # Simulate an active job on project1 targeting shared export base.
    manager = JobManager(cli, True, "", [allowed], max_runs=2)
    shared_dir = allowed / "shared"
    shared_dir.mkdir()
    fake = Job(
        "active-1",
        cli,
        str(project1.resolve()).casefold() if sys.platform == "win32" else str(project1.resolve()),
        tmp_path / "r1",
        tmp_path / "r1" / "r.json",
        export_key=(
            str((shared_dir / "same").resolve()).casefold()
            if sys.platform == "win32"
            else str((shared_dir / "same").resolve())
        ),
    )
    manager.jobs[fake.id] = fake

    async def main():
        # Same project conflict
        with pytest.raises(ToolError, match="already in progress for this project"):
            await manager.start_export_only(None, project=str(project1))
        # Different project, same export target conflict
        with pytest.raises(ToolError, match="already in progress for this target"):
            await manager.start_export_only(
                None,
                project=str(project2),
                export_folder=str(shared_dir),
                export_name="same",
                export_formats=["pdf"],
            )

    run_async(main())


def test_missing_report_on_export_exit_4_is_not_succeeded(tmp_path: Path):
    """If CLI exits 4 (e.g. failed report write), MCP must never report succeeded."""
    report_dir = tmp_path / "rep"
    report_dir.mkdir()
    job = Job("j1", Path("cli"), "proj", report_dir, report_dir / "missing.json")
    job.exit_code = 4
    job.stderr_tail = "The report file could not be written."
    run_async(job._finalize())
    assert job.state == "crashed"
    assert job.state != "succeeded"
    assert job.exit_code == 4


def test_export_only_refused_on_missing_project(cli: Path, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()

    async def main():
        server, _ = build_server([allowed])
        async with Client(server, raise_exceptions=False) as client:
            r = await client.call_tool(
                "export_only",
                {"project": str(allowed / "missing.ScanTailor")},
            )
            assert r.is_error is False
            st = await _wait_finished(client, r.structured_content["job_id"])
            assert st["state"] == "refused"
            assert st["exit_code"] == 2

    run_async(main())
