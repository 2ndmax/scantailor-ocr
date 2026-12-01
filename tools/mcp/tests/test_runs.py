"""Tests for run_start / run_status / run_cancel (stage 9)."""

from __future__ import annotations

import asyncio
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from types import SimpleNamespace

import pytest
from mcp.client.client import Client
from mcp.client.session import ClientSession
from mcp.client.stdio import StdioServerParameters, stdio_client
from mcp.server.mcpserver.exceptions import ToolError
from PIL import Image, ImageDraw

from scantailor_ocr_mcp.server import build_server

REPO_ROOT = Path(__file__).resolve().parents[3]
DATA_DIR = Path(__file__).resolve().parent / "data"


def make_page(path: Path) -> None:
    img = Image.new("RGB", (2480, 3508), "white")
    d = ImageDraw.Draw(img)
    d.rectangle((200, 300, 2280, 3200), outline="black", width=5)
    img.save(path, dpi=(300, 300))


def make_book(folder: Path, pages: int = 1) -> Path:
    folder.mkdir(parents=True, exist_ok=True)
    for i in range(1, pages + 1):
        make_page(folder / f"page{i:02d}.png")
    return folder


def make_text_page(path: Path) -> None:
    """A page of 'text' bars rotated 90 degrees clockwise, so the detector
    returns 270 degrees for it. Drawn from makeTextPage in TestHelpers.h."""
    base = Image.new("RGB", (800, 2100), "white")
    d = ImageDraw.Draw(base)
    for line in range(45):
        y = 50 + line * 40
        for g in range(38):
            x = 60 + g * 18
            d.rectangle([x, y - 20, x + 2, y - 1], fill="black")
            if g % 2 == 0:
                d.rectangle([x, y - 32, x + 2, y - 21], fill="black")
            if g % 17 == 0:
                d.rectangle([x - 2, y - 12, x + 5, y - 10], fill="black")
    out = base.transpose(Image.ROTATE_270)
    out.save(path, dpi=(300, 300))


async def wait_finished(client, job_id, timeout: float = 120.0):
    deadline = time.time() + timeout
    last = None
    running_seen = []
    while time.time() < deadline:
        r = await client.call_tool("run_status", {"job_id": job_id})
        sc = r.structured_content
        last = sc
        if sc.get("state") == "running":
            running_seen.append(sc)
        if sc.get("state") != "running":
            return sc, running_seen
        await asyncio.sleep(0.5)
    raise TimeoutError(f"job {job_id} did not finish within {timeout}s; last={last}")


# 1. success
def test_run_success(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "output"},
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            sc, running = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"
            assert sc["exit_code"] == 0
            assert sc["report"]["run"]["exitCode"] == 0
            # output file exists
            out_dir = book / "out"
            assert any(out_dir.glob("*.tif"))
            # The report goes to the folder of the server, never to a folder of the user.
            assert not list(allowed.rglob("*.json"))

    asyncio.run(main())


# 2. progress (running status collected)
def test_run_progress(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start", {"folder": str(book), "profile": "Default", "last_step": "output"}
            )
            job_id = r.structured_content["job_id"]
            sc, running = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"
            # A short run may end before a status call sees it running, so the progress lines the
            # job took from the CLI are checked instead: what run_status reports while running.
            job = state["job_manager"].jobs[job_id]
            steps = [e["step"] for e in job.progress_events if e.get("event") == "pass-start"]
            assert steps == ["split-pages", "margins", "output"]
            output_pages = [
                e
                for e in job.progress_events
                if e.get("event") == "page" and e.get("step") == "output"
            ]
            assert [e["done"] for e in output_pages] == [1, 2]
            assert all(e["total"] == 2 for e in output_pages)
            # And what a status call saw while running had all three fields.
            assert all(
                rs["step"] is not None and rs["total"] >= rs["done"] for rs in running if rs["step"]
            )

    asyncio.run(main())


# 3. export
def test_run_export(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)
    export_dir = allowed / "export"
    export_dir.mkdir()
    # The built-in profiles recognize German and English text, and the CLI refuses an export
    # whose OCR languages aren't installed, as on the CI runners. This profile turns text
    # recognition off, so the test doesn't depend on the languages of the machine. It is the
    # Default profile with the PDF text layer off and no languages, as written by
    # DefaultParamsProfileManager; profiles of older versions stay readable. The profile is a
    # path, so it has to lie in an allowed folder too.
    profile = allowed / "no-ocr.stp"
    shutil.copyfile(DATA_DIR / "no-ocr.stp", profile)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": str(profile),
                    "last_step": "export",
                    "export_formats": ["pdf"],
                    "export_folder": str(export_dir),
                },
            )
            job_id = r.structured_content["job_id"]
            sc, _ = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"
            assert sc["exit_code"] == 0
            assert any(export_dir.glob("*.pdf"))
            exports = sc["report"].get("exports", [])
            assert exports

    asyncio.run(main())


# 4. refused
def test_run_refused(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "NoSuchProfile", "last_step": "output"},
            )
            job_id = r.structured_content["job_id"]
            sc, _ = await wait_finished(client, job_id)
            assert sc["state"] == "refused"
            assert sc["exit_code"] == 2
            assert sc["message"]

    asyncio.run(main())


# 5. cancel
def test_run_cancel(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 18)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "output", "threads": 1},
            )
            job_id = r.structured_content["job_id"]
            # wait until output step has at least one page done
            deadline = time.time() + 120
            while time.time() < deadline:
                st = await client.call_tool("run_status", {"job_id": job_id})
                sc = st.structured_content
                if (
                    sc.get("state") == "running"
                    and sc.get("step") == "output"
                    and (sc.get("done") or 0) >= 1
                ):
                    break
                if sc.get("state") != "running":
                    break
                await asyncio.sleep(0.2)
            cr = await client.call_tool("run_cancel", {"job_id": job_id})
            assert cr.structured_content["cancel_requested"] is True
            sc, _ = await wait_finished(client, job_id, timeout=120)
            assert sc["state"] == "cancelled"
            assert sc["exit_code"] == 5
            assert sc["report"]["run"].get("canceled") is True
            # The CLI writes the project of a folder after processing; it exists only if the
            # cancel let the CLI end normally.
            assert (book / "book.ScanTailor").is_file()
            out_dir = book / "out"
            tifs = list(out_dir.glob("*.tif")) if out_dir.exists() else []
            assert len(tifs) < 18

    asyncio.run(main())


# 6. one run per project
def test_one_run_per_project(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 3)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r1 = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "output", "threads": 1},
            )
            assert r1.is_error is False
            job_id1 = r1.structured_content["job_id"]
            # second run while first running
            r2 = await client.call_tool(
                "run_start", {"folder": str(book), "profile": "Default", "last_step": "output"}
            )
            assert r2.is_error is True
            await wait_finished(client, job_id1, timeout=120)

    asyncio.run(main())


# 7. max runs
def test_max_runs(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book1 = make_book(allowed / "book1", 3)
    book2 = make_book(allowed / "book2", 3)

    async def main():
        server, _ = build_server([allowed], max_runs=1)
        async with Client(server) as client:
            r1 = await client.call_tool(
                "run_start",
                {"folder": str(book1), "profile": "Default", "last_step": "output", "threads": 1},
            )
            assert r1.is_error is False
            job_id1 = r1.structured_content["job_id"]
            r2 = await client.call_tool(
                "run_start", {"folder": str(book2), "profile": "Default", "last_step": "output"}
            )
            assert r2.is_error is True
            await wait_finished(client, job_id1, timeout=120)

    asyncio.run(main())


# 8. tool errors
def test_run_tool_errors(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)
    outside = tmp_path / "outside.ScanTailor"
    outside.write_text("x")

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            # both sources
            r = await client.call_tool(
                "run_start", {"folder": str(book), "project": str(book / "b.ScanTailor")}
            )
            assert r.is_error is True
            # neither
            r = await client.call_tool("run_start", {})
            assert r.is_error is True
            # anlege with project
            proj = book / "book.ScanTailor"
            # create project first
            subprocess.run(
                [str(cli), str(book), "--profile=Default", "--last-step=fix-orientation"],
                check=True,
                capture_output=True,
            )
            r = await client.call_tool("run_start", {"project": str(proj), "profile": "Minimal"})
            assert r.is_error is True
            # threads 0
            r = await client.call_tool("run_start", {"folder": str(book), "threads": 0})
            assert r.is_error is True
            # unknown last_step
            r = await client.call_tool("run_start", {"folder": str(book), "last_step": "nope"})
            assert r.is_error is True
            # export_formats docx
            r = await client.call_tool(
                "run_start", {"folder": str(book), "export_formats": ["docx"]}
            )
            assert r.is_error is True
            # empty export_formats
            r = await client.call_tool("run_start", {"folder": str(book), "export_formats": []})
            assert r.is_error is True
            assert "empty" in r.content[0].text.lower()
            # export_folder outside
            r = await client.call_tool(
                "run_start", {"folder": str(book), "export_folder": str(tmp_path / "outside")}
            )
            assert r.is_error is True
            # unknown job_id
            r = await client.call_tool("run_status", {"job_id": "deadbeef"})
            assert r.is_error is True
            r = await client.call_tool("run_cancel", {"job_id": "deadbeef"})
            assert r.is_error is True

    asyncio.run(main())


# 9. no console (subprocess without console)
def test_no_console_cancel(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 18)

    async def main():
        env = dict(os.environ)
        env["SCANTAILOR_OCR_CLI"] = str(cli)
        params = StdioServerParameters(
            command=sys.executable,
            args=["-m", "scantailor_ocr_mcp", "--allow-root", str(allowed)],
            env=env,
        )
        async with stdio_client(params) as (read, write):
            async with ClientSession(read, write) as session:
                await session.initialize()
                r = await session.call_tool(
                    "run_start",
                    {
                        "folder": str(book),
                        "profile": "Default",
                        "last_step": "output",
                        "threads": 1,
                    },
                )
                assert r.is_error is False
                job_id = r.structured_content["job_id"]
                deadline = time.time() + 120
                while time.time() < deadline:
                    st = await session.call_tool("run_status", {"job_id": job_id})
                    sc = st.structured_content
                    if (
                        sc.get("state") == "running"
                        and sc.get("step") == "output"
                        and (sc.get("done") or 0) >= 1
                    ):
                        break
                    if sc.get("state") != "running":
                        break
                    await asyncio.sleep(0.2)
                cr = await session.call_tool("run_cancel", {"job_id": job_id})
                assert cr.structured_content["cancel_requested"] is True
                deadline = time.time() + 120
                while time.time() < deadline:
                    st = await session.call_tool("run_status", {"job_id": job_id})
                    sc = st.structured_content
                    if sc.get("state") != "running":
                        break
                    await asyncio.sleep(0.5)
                assert sc["state"] == "cancelled"
                assert sc["exit_code"] == 5
        assert (book / "book.ScanTailor").is_file()
        assert len(list((book / "out").glob("*.tif"))) < 18

    asyncio.run(main())


# 10. server ends during run
def test_server_shutdown_during_run(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 18)

    async def main():
        env = dict(os.environ)
        env["SCANTAILOR_OCR_CLI"] = str(cli)
        params = StdioServerParameters(
            command=sys.executable,
            args=["-m", "scantailor_ocr_mcp", "--allow-root", str(allowed)],
            env=env,
        )
        async with stdio_client(params) as (read, write):
            async with ClientSession(read, write) as session:
                await session.initialize()
                r = await session.call_tool(
                    "run_start",
                    {
                        "folder": str(book),
                        "profile": "Default",
                        "last_step": "output",
                        "threads": 1,
                    },
                )
                assert r.is_error is False
                # The client leaves while the Output step is under way.
                deadline = time.time() + 120
                while not list((book / "out").glob("*.tif")):
                    assert time.time() < deadline, "no output file before leaving"
                    await asyncio.sleep(0.2)
        # Disconnecting triggers server shutdown cancellation: the server cancels the active run
        # and waits up to CANCEL_WAIT_TIMEOUT for a clean exit (or kills leftovers if timed out).
        # The folder's project is written only when the CLI finishes normally, and pages are left.
        assert (book / "book.ScanTailor").is_file()
        assert len(list((book / "out").glob("*.tif"))) < 18

    asyncio.run(main())


# Two calls at the same time must not both pass the check for a running run.
def test_concurrent_starts_on_one_project(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 3)

    async def main():
        server, _ = build_server([allowed], max_runs=2)
        async with Client(server) as client:
            args = {"folder": str(book), "profile": "Default", "last_step": "output", "threads": 1}
            results = await asyncio.gather(
                client.call_tool("run_start", args), client.call_tool("run_start", args)
            )
            started = [r for r in results if not r.is_error]
            assert len(started) == 1
            await wait_finished(client, started[0].structured_content["job_id"], timeout=120)

    asyncio.run(main())


# A client may end the server without letting it clean up, so starting it must not leave a folder.
def test_starting_the_server_creates_no_folder(cli, tmp_path: Path, monkeypatch):
    temp = tmp_path / "temp"
    temp.mkdir()
    monkeypatch.setattr(tempfile, "tempdir", str(temp))

    build_server([tmp_path])

    assert list(temp.iterdir()) == []


# The report is read when the run ends, so its folder goes then, not only when the server ends.
def test_report_folder_goes_when_the_run_ends(cli, tmp_path: Path, monkeypatch):
    temp = tmp_path / "temp"
    temp.mkdir()
    monkeypatch.setattr(tempfile, "tempdir", str(temp))
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start", {"folder": str(book), "profile": "Default", "last_step": "output"}
            )
            final, _ = await wait_finished(client, r.structured_content["job_id"])
            assert final["state"] == "succeeded"
            assert final["report"] is not None
            assert list(temp.iterdir()) == []

    asyncio.run(main())


# orientation detection: pages
def test_run_orientation_detect_pages(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    make_text_page(book / "text1.png")
    make_text_page(book / "text2.png")
    empty = Image.new("RGB", (2100, 800), "white")
    empty.save(book / "empty.png", dpi=(300, 300))

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "output",
                    "orientation_detect": "pages",
                },
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            sc, _ = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"
            assert sc["exit_code"] == 0
            pages = sc["report"]["pages"]
            by_name = {Path(p["file"]).name: p for p in pages}
            assert by_name["text1.png"]["rotation"] == 270
            assert by_name["text1.png"]["rotationDetection"] == "detected"
            assert by_name["text2.png"]["rotation"] == 270
            assert by_name["text2.png"]["rotationDetection"] == "detected"
            assert by_name["empty.png"]["rotationDetection"] == "undecided"

    asyncio.run(main())


# orientation detection: book
def test_run_orientation_detect_book(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    for i in range(5):
        make_text_page(book / f"text{i}.png")
    empty = Image.new("RGB", (2100, 800), "white")
    empty.save(book / "empty.png", dpi=(300, 300))

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "output",
                    "orientation_detect": "book",
                },
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            sc, _ = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"
            pages = sc["report"]["pages"]
            by_name = {Path(p["file"]).name: p for p in pages}
            assert by_name["empty.png"]["rotation"] == 270
            assert by_name["empty.png"]["rotationDetection"] == "book-rule"

    asyncio.run(main())


# orientation detection: tool errors
def test_run_orientation_detect_tool_errors(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    make_page(book / "page1.png")
    proj = book / "book.ScanTailor"
    subprocess.run(
        [str(cli), str(book), "--profile=Default", "--last-step=fix-orientation"],
        check=True,
        capture_output=True,
    )

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            # unknown value: refused by the server, naming the allowed values
            r = await client.call_tool(
                "run_start", {"folder": str(book), "orientation_detect": "nope"}
            )
            assert r.is_error is True
            assert "'pages' or 'book'" in r.content[0].text
            # orientation_detect with first_step != fix-orientation
            r = await client.call_tool(
                "run_start",
                {
                    "project": str(proj),
                    "orientation_detect": "pages",
                    "first_step": "deskew",
                },
            )
            assert r.is_error is True
            # neither call started a run
            assert state["job_manager"].jobs == {}

    asyncio.run(main())


# orientation detection: arguments
def test_run_orientation_detect_args(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    make_page(book / "page1.png")

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "output",
                    "orientation_detect": "book",
                },
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            job = state["job_manager"].jobs[job_id]
            assert "--orientation-detect=book" in job.args
            await wait_finished(client, job_id)

            # without the parameter
            book2 = allowed / "book2"
            book2.mkdir()
            make_page(book2 / "page1.png")
            r2 = await client.call_tool(
                "run_start", {"folder": str(book2), "profile": "Default", "last_step": "output"}
            )
            assert r2.is_error is False
            job_id2 = r2.structured_content["job_id"]
            job2 = state["job_manager"].jobs[job_id2]
            assert not any(a.startswith("--orientation-detect") for a in job2.args)
            await wait_finished(client, job_id2)

    asyncio.run(main())


# orientation detection: progress
def test_run_orientation_detect_progress(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = allowed / "book"
    book.mkdir()
    make_text_page(book / "text1.png")
    make_text_page(book / "text2.png")
    empty = Image.new("RGB", (2100, 800), "white")
    empty.save(book / "empty.png", dpi=(300, 300))

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "output",
                    "orientation_detect": "pages",
                },
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            sc, running = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"
            job = state["job_manager"].jobs[job_id]
            steps = [e["step"] for e in job.progress_events if e.get("event") == "pass-start"]
            assert steps and steps[0] == "orientation-detect"
            od_pages = [
                e
                for e in job.progress_events
                if e.get("event") == "page" and e.get("step") == "orientation-detect"
            ]
            statuses = {e.get("status") for e in od_pages}
            assert "ok" in statuses
            assert "uncertain" in statuses
            ok_events = [e for e in od_pages if e.get("status") == "ok"]
            assert all(e.get("rotation") == 270 for e in ok_events)
            assert all(e.get("rotationDetection") == "detected" for e in ok_events)

    asyncio.run(main())


def test_profile_path_traversal_rejected(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)
    outside_profile = tmp_path / "secret.stp"
    shutil.copyfile(DATA_DIR / "no-ocr.stp", outside_profile)

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            bad_profiles = [
                str(tmp_path / "secret"),
                "../../secret",
                "sub/secret",
                "sub\\secret",
                "..",
                ".",
                "C:secret",
                "",
                str(outside_profile),
            ]
            for profile in bad_profiles:
                r = await client.call_tool(
                    "run_start",
                    {"folder": str(book), "profile": profile, "last_step": "output"},
                )
                assert r.is_error is True, f"profile {profile!r} should have been rejected"
            assert state["job_manager"].jobs == {}

    asyncio.run(main())


def test_non_string_last_step_rejected(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        _, state = build_server([allowed])
        with pytest.raises(ToolError, match="Unknown last_step"):
            await state["job_manager"].start_job(
                SimpleNamespace(session=None),
                folder=str(book),
                last_step=["output"],  # type: ignore[arg-type]
            )

    asyncio.run(main())


def test_run_cancel_finished_job(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "output"},
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            sc, _ = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"

            cr = await client.call_tool("run_cancel", {"job_id": job_id})
            assert cr.is_error is False
            assert cr.structured_content == {
                "job_id": job_id,
                "state": "succeeded",
                "cancel_requested": False,
            }

    asyncio.run(main())


def test_run_no_save_dry_run(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            # First create a project up to margins
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"
            assert sc["report"]["run"]["saved"] is True
            project = book / "book.ScanTailor"
            original_bytes = project.read_bytes()

            # Dry run on existing project with separate probe output folder
            probe_out = allowed / "probe_out"
            r2 = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "last_step": "output",
                    "save_project": False,
                    "output_folder": str(probe_out),
                },
            )
            sc2, _ = await wait_finished(client, r2.structured_content["job_id"])
            assert sc2["state"] == "succeeded"
            assert sc2["report"]["run"]["saved"] is False
            assert project.read_bytes() == original_bytes
            assert any(probe_out.glob("*.tif"))
            regular_out = book / "out"
            assert not regular_out.exists() or not any(regular_out.glob("*.tif"))

    asyncio.run(main())


def test_run_pages_subset(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 3)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "output",
                    "pages": [2],
                },
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"
            statuses = [p["status"] for p in sc["report"]["pages"]]
            assert statuses == ["skipped", "ok", "skipped"]
            metrics = sc["report"]["pages"][1]["metrics"]
            assert "deviant" in metrics
            assert metrics["split"]["layoutType"] in (
                "single-uncut",
                "page-plus-offcut",
                "two-pages",
            )
            assert "angleDeg" in metrics["deskew"]
            assert isinstance(metrics["selectContent"]["empty"], bool)
            out_tifs = list((book / "out").glob("*.tif"))
            assert len(out_tifs) == 1

    asyncio.run(main())


def test_page_preview_returns_image_content(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "output"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            prev = await client.call_tool(
                "page_preview",
                {
                    "project": str(project),
                    "page": 1,
                    "step": "select-content",
                    "max_size": 400,
                },
            )
            assert prev.is_error is False
            content_types = [c.type for c in prev.content]
            assert "text" in content_types
            assert "image" in content_types
            img_block = next(c for c in prev.content if c.type == "image")
            assert img_block.mime_type == "image/png"
            assert len(img_block.data) > 100

    asyncio.run(main())


def test_project_info_extended_and_pages_filter(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "output"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            info = await client.call_tool("project_info", {"project": str(project), "pages": [2]})
            assert info.is_error is False
            data = info.structured_content["project"]
            assert data["project"]["layoutDirection"] == "LTR"
            assert "output" in data["defaults"]
            assert len(data["pages"]) == 1
            page = data["pages"][0]
            assert page["pageIndex"] == 2
            assert "fixOrientation" not in page
            assert "pageSplit" not in page
            assert "deskew" in page
            assert "output" in page
            assert "images" in data
            assert len(data["images"]) >= 1
            assert "fixOrientation" in data["images"][0]
            assert "pageSplit" in data["images"][0]

    asyncio.run(main())


def test_run_start_with_defaults_edits_and_project_apply_edits(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            # 1. Folder mode with defaults + edits applied before processing
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "output",
                    "defaults": {
                        "fixOrientation": {"rotation": 270},
                        "pageSplit": {"layoutType": "single-uncut"},
                        "output": {"dpi": 400},
                    },
                    "edits": [
                        {
                            "pages": "1",
                            "deskew": {"angleDeg": 1.25},
                            "output": {"colorMode": "color-grayscale"},
                        }
                    ],
                },
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            info = await client.call_tool("project_info", {"project": str(project)})
            project_data = info.structured_content["project"]
            pages = project_data["pages"]
            images = project_data["images"]
            assert len(pages) == 2
            assert len(images) == 2
            assert images[0]["fixOrientation"]["rotation"] == 270
            assert images[0]["pageSplit"]["layoutType"] == "single-uncut"
            assert pages[0]["output"]["dpi"] == 400
            assert pages[0]["output"]["colorMode"] == "color-grayscale"
            assert abs(pages[0]["deskew"]["angleDeg"] - 1.25) < 1e-3

            # 2. project_apply_edits dry run (save_project=False) leaves project unchanged
            before_bytes = project.read_bytes()
            r_dry = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "edits": [{"pages": "2", "output": {"colorMode": "mixed"}}],
                    "pages": [2],
                    "last_step": "margins",
                    "save_project": False,
                },
            )
            sc_dry, _ = await wait_finished(client, r_dry.structured_content["job_id"])
            assert sc_dry["state"] == "succeeded"
            assert project.read_bytes() == before_bytes

            # 3. project_apply_edits with save_project=True persists the edit
            r_save = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "edits": [{"pages": "2", "output": {"colorMode": "mixed"}}],
                    "pages": [2],
                    "last_step": "margins",
                    "save_project": True,
                },
            )
            sc_save, _ = await wait_finished(client, r_save.structured_content["job_id"])
            assert sc_save["state"] == "succeeded"

            info2 = await client.call_tool("project_info", {"project": str(project), "pages": [2]})
            assert info2.structured_content["project"]["pages"][0]["output"]["colorMode"] == "mixed"

    asyncio.run(main())


def test_project_diff_detects_changed_page_settings(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            snapshot = book / "before.ScanTailor"
            shutil.copyfile(project, snapshot)

            # Identical projects -> hasChanges False
            d0 = await client.call_tool(
                "project_diff",
                {"before_project": str(snapshot), "after_project": str(project)},
            )
            assert d0.is_error is False
            assert d0.structured_content["diff"]["hasChanges"] is False

            # Apply an edit to page 1 and diff again
            r_edit = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "edits": [{"pages": "1", "output": {"colorMode": "color-grayscale"}}],
                    "pages": [1],
                    "last_step": "margins",
                },
            )
            sc_edit, _ = await wait_finished(client, r_edit.structured_content["job_id"])
            assert sc_edit["state"] == "succeeded"

            d1 = await client.call_tool(
                "project_diff",
                {"before_project": str(snapshot), "after_project": str(project)},
            )
            assert d1.is_error is False
            diff = d1.structured_content["diff"]
            assert diff["hasChanges"] is True
            assert len(diff["pagesChanged"]) == 1
            assert diff["pagesChanged"][0]["changes"]["output"]["colorMode"]["after"] == (
                "color-grayscale"
            )

    asyncio.run(main())


def test_contact_sheet_preview_returns_grid_image(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 3)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            cs = await client.call_tool(
                "contact_sheet_preview",
                {
                    "project": str(project),
                    "pages": "1-3",
                    "step": "select-content",
                    "columns": 2,
                    "tile_size": 200,
                },
            )
            assert cs.is_error is False
            text_block = next(c for c in cs.content if c.type == "text")
            img_block = next(c for c in cs.content if c.type == "image")
            meta = json.loads(text_block.text)
            assert meta["columns"] == 2
            assert meta["rows"] == 2
            assert len(meta["tiles"]) == 3
            assert img_block.mime_type == "image/png"
            assert len(img_block.data) > 100

    asyncio.run(main())


def test_run_start_with_first_step_output(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r1 = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc1, _ = await wait_finished(client, r1.structured_content["job_id"])
            assert sc1["state"] == "succeeded"

            project = book / "book.ScanTailor"
            r2 = await client.call_tool(
                "run_start",
                {"project": str(project), "first_step": "output", "last_step": "output"},
            )
            sc2, _ = await wait_finished(client, r2.structured_content["job_id"])
            assert sc2["state"] == "succeeded"
            assert any((book / "out").glob("*.tif"))

    asyncio.run(main())


def test_run_start_and_project_apply_edits_with_image_edits(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "margins",
                    "image_edits": [{"images": "1", "fixOrientation": {"rotation": 90}}],
                },
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            info = await client.call_tool("project_info", {"project": str(project)})
            images = info.structured_content["project"]["images"]
            assert len(images) == 2
            assert images[0]["fixOrientation"]["rotation"] == 90

            r_edit = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "image_edits": [
                        {
                            "images": "2",
                            "fixOrientation": {"rotation": 180},
                            "pageSplit": {
                                "layoutType": "two-pages",
                                "mode": "manual",
                                "splitLine": 0.45,
                            },
                        }
                    ],
                    "last_step": "margins",
                    "save_project": True,
                },
            )
            sc_edit, _ = await wait_finished(client, r_edit.structured_content["job_id"])
            assert sc_edit["state"] == "succeeded"

            info2 = await client.call_tool("project_info", {"project": str(project)})
            images2 = info2.structured_content["project"]["images"]
            assert images2[1]["fixOrientation"]["rotation"] == 180
            assert images2[1]["pageSplit"]["layoutType"] == "two-pages"
            assert images2[1]["pageSplit"]["splitLines"]

    asyncio.run(main())


def test_project_diff_detects_changed_image_settings(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            snapshot = book / "before.ScanTailor"
            shutil.copyfile(project, snapshot)

            r_edit = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "image_edits": [{"images": "1", "fixOrientation": {"rotation": 90}}],
                    "last_step": "margins",
                },
            )
            sc_edit, _ = await wait_finished(client, r_edit.structured_content["job_id"])
            assert sc_edit["state"] == "succeeded"

            d1 = await client.call_tool(
                "project_diff",
                {"before_project": str(snapshot), "after_project": str(project)},
            )
            assert d1.is_error is False
            diff = d1.structured_content["diff"]
            assert diff["hasChanges"] is True
            assert len(diff["imagesChanged"]) == 1
            assert diff["imagesChanged"][0]["changes"]["fixOrientation"]["rotation"]["after"] == 90

    asyncio.run(main())


def test_run_start_deviation_thresholds(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "margins",
                    "deskew_deviation": "1.5,1.0",
                    "content_deviation": "0.35,0.0",
                    "margins_deviation": "0.35,0.0",
                },
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            job = state["job_manager"].jobs[job_id]
            assert "--deskew-deviation=1.5,1.0" in job.args
            assert "--content-deviation=0.35,0.0" in job.args
            assert "--margins-deviation=0.35,0.0" in job.args
            sc, _ = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"

    asyncio.run(main())


def test_run_start_color_detect_tuning_options(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {
                    "folder": str(book),
                    "profile": "Default",
                    "last_step": "margins",
                    "color_mode_detect": True,
                    "color_detect_min_color": 0.5,
                    "color_detect_use_picture_zones": True,
                    "color_detect_min_picture": 0.25,
                },
            )
            assert r.is_error is False
            job_id = r.structured_content["job_id"]
            job = state["job_manager"].jobs[job_id]
            assert "--color-mode-detect" in job.args
            assert "--color-detect-min-color=0.5" in job.args
            assert "--color-detect-picture-zones=true" in job.args
            assert "--color-detect-min-picture=0.25" in job.args
            sc, _ = await wait_finished(client, job_id)
            assert sc["state"] == "succeeded"
            page = sc["report"]["pages"][0]
            assert page["colorModeDetected"] is True
            assert page["colorMode"] in ("black-and-white", "color-grayscale", "mixed")

    asyncio.run(main())


def test_project_apply_edits_p1a_and_p1b_settings(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            r_edit = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "last_step": "margins",
                    "save_project": True,
                    "project_settings": {
                        "ocr": {"pageLayout": "single-column"},
                        "pdf": {
                            "colorCompression": "jpeg",
                            "colorQuality": 85,
                            "pdfA": True,
                            "textLayer": False,
                        },
                        "outputSizeOptions": {
                            "ownTargetSize": True,
                            "targetSizeMM": {"width": 150.0, "height": 220.0},
                            "maxEnlargePercent": 150,
                            "minReducePercent": 50,
                        },
                    },
                    "image_edits": [
                        {
                            "images": "1",
                            "fixOrientation": {
                                "trim": {
                                    "enabled": True,
                                    "left": 10,
                                    "top": 20,
                                    "right": 15,
                                    "bottom": 25,
                                }
                            },
                        }
                    ],
                    "edits": [{"pages": "1", "output": {"blackOnWhite": False}}],
                },
            )
            assert r_edit.is_error is False
            sc_edit, _ = await wait_finished(client, r_edit.structured_content["job_id"])
            assert sc_edit["state"] == "succeeded"

            info = await client.call_tool("project_info", {"project": str(project)})
            assert info.is_error is False
            data = info.structured_content["project"]
            proj = data["project"]
            assert proj["ocr"]["pageLayout"] == "single-column"
            assert proj["pdf"]["colorCompression"] == "jpeg"
            assert proj["pdf"]["colorQuality"] == 85
            assert proj["pdf"]["pdfA"] is True
            assert proj["pdf"]["textLayer"] is False
            assert proj["outputSizeOptions"]["ownTargetSize"] is True
            assert abs(proj["outputSizeOptions"]["targetSizeMM"]["width"] - 150.0) < 1e-3
            assert abs(proj["outputSizeOptions"]["targetSizeMM"]["height"] - 220.0) < 1e-3
            assert proj["outputSizeOptions"]["maxEnlargePercent"] == 150
            assert proj["outputSizeOptions"]["minReducePercent"] == 50

            assert data["images"][0]["fixOrientation"]["trim"] == {
                "enabled": True,
                "left": 10,
                "top": 20,
                "right": 15,
                "bottom": 25,
            }
            assert data["pages"][0]["output"]["blackOnWhite"] is False

    asyncio.run(main())


def test_run_start_project_mode_color_mode_detect(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, state = build_server([allowed])
        async with Client(server) as client:
            r1 = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            assert r1.is_error is False
            sc1, _ = await wait_finished(client, r1.structured_content["job_id"])
            assert sc1["state"] == "succeeded"

            project = book / "book.ScanTailor"
            r2 = await client.call_tool(
                "run_start",
                {
                    "project": str(project),
                    "color_mode_detect": True,
                    "color_detect_min_color": 0.5,
                    "last_step": "margins",
                },
            )
            assert r2.is_error is False
            job_id = r2.structured_content["job_id"]
            job = state["job_manager"].jobs[job_id]
            assert "--color-mode-detect" in job.args
            assert "--color-detect-min-color=0.5" in job.args
            sc2, _ = await wait_finished(client, job_id)
            assert sc2["state"] == "succeeded"
            page = sc2["report"]["pages"][0]
            assert page["colorModeDetected"] is True
            assert page["colorMode"] in ("black-and-white", "color-grayscale", "mixed")

    asyncio.run(main())


def test_project_apply_edits_defaults_and_select_content_disabled(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 2)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            r_edit = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "last_step": "margins",
                    "save_project": True,
                    "defaults": {
                        "selectContent": {
                            "pageRectSize": {"width": 140.0, "height": 210.0},
                        }
                    },
                    "edits": [
                        {
                            "pages": "1",
                            "selectContent": {"mode": "disabled"},
                        }
                    ],
                },
            )
            assert r_edit.is_error is False
            sc_edit, _ = await wait_finished(client, r_edit.structured_content["job_id"])
            assert sc_edit["state"] == "succeeded"

            info = await client.call_tool("project_info", {"project": str(project)})
            assert info.is_error is False
            data = info.structured_content["project"]
            page_rect_size = data["defaults"]["selectContent"]["pageRectSize"]
            assert abs(page_rect_size["width"] - 140.0) < 1e-3
            assert abs(page_rect_size["height"] - 210.0) < 1e-3
            assert data["pages"][0]["selectContent"]["mode"] == "disabled"

    asyncio.run(main())


def test_project_apply_edits_p2_output_and_deskew_settings(cli, tmp_path: Path):
    allowed = tmp_path / "allowed"
    allowed.mkdir()
    book = make_book(allowed / "book", 1)

    async def main():
        server, _ = build_server([allowed])
        async with Client(server) as client:
            r = await client.call_tool(
                "run_start",
                {"folder": str(book), "profile": "Default", "last_step": "margins"},
            )
            sc, _ = await wait_finished(client, r.structured_content["job_id"])
            assert sc["state"] == "succeeded"

            project = book / "book.ScanTailor"
            r_edit = await client.call_tool(
                "project_apply_edits",
                {
                    "project": str(project),
                    "last_step": "margins",
                    "save_project": True,
                    "edits": [
                        {
                            "pages": "1",
                            "deskew": {"detection": "top-edge"},
                            "output": {
                                "pictureShape": {
                                    "shape": "rectangular",
                                    "sensitivity": 60,
                                    "higherSearchSensitivity": True,
                                },
                                "splitting": {
                                    "splitOutput": True,
                                    "mode": "color",
                                    "originalBackground": True,
                                },
                                "photoAdjustments": {
                                    "temperature": 15,
                                    "tint": -10,
                                    "exposure": 0.5,
                                    "contrast": 20,
                                    "highlights": -15,
                                    "shadows": 10,
                                    "whites": 5,
                                    "blacks": -5,
                                    "keepWhite": True,
                                },
                                "wiener": {"coef": 0.5, "windowSize": 7},
                                "sharpen": {"coef": 0.5, "radius": 3},
                                "posterization": {
                                    "enabled": True,
                                    "level": 8,
                                    "normalizationEnabled": True,
                                    "forceBlackAndWhite": False,
                                },
                                "colorSegmenter": {
                                    "enabled": True,
                                    "noiseReduction": 5,
                                    "redThresholdAdjustment": 2,
                                    "greenThresholdAdjustment": -1,
                                    "blueThresholdAdjustment": 3,
                                    "posterize": True,
                                    "kmeans": True,
                                    "kmeansColors": 4,
                                    "kmeansBlackFixed": False,
                                },
                                "savitzkyGolaySmoothing": False,
                                "lowerBound": 5,
                                "upperBound": 240,
                            },
                        }
                    ],
                },
            )
            assert r_edit.is_error is False
            sc_edit, _ = await wait_finished(client, r_edit.structured_content["job_id"])
            assert sc_edit["state"] == "succeeded"

            info = await client.call_tool("project_info", {"project": str(project)})
            assert info.is_error is False
            page = info.structured_content["project"]["pages"][0]
            assert page["deskew"]["detection"] == "top-edge"

            out = page["output"]
            assert out["pictureShape"] == {
                "shape": "rectangular",
                "sensitivity": 60,
                "higherSearchSensitivity": True,
            }
            assert out["splitting"] == {
                "splitOutput": True,
                "mode": "color",
                "originalBackground": True,
            }
            pa = out["photoAdjustments"]
            assert pa["temperature"] == 15
            assert pa["tint"] == -10
            assert abs(pa["exposure"] - 0.5) < 1e-3
            assert pa["contrast"] == 20
            assert pa["highlights"] == -15
            assert pa["shadows"] == 10
            assert pa["whites"] == 5
            assert pa["blacks"] == -5
            assert pa["keepWhite"] is True

            assert abs(out["wiener"]["coef"] - 0.5) < 1e-3
            assert out["wiener"]["windowSize"] == 7
            assert abs(out["sharpen"]["coef"] - 0.5) < 1e-3
            assert out["sharpen"]["radius"] == 3
            assert out["posterization"] == {
                "enabled": True,
                "level": 8,
                "normalizationEnabled": True,
                "forceBlackAndWhite": False,
            }
            assert out["colorSegmenter"] == {
                "enabled": True,
                "noiseReduction": 5,
                "redThresholdAdjustment": 2,
                "greenThresholdAdjustment": -1,
                "blueThresholdAdjustment": 3,
                "posterize": True,
                "kmeans": True,
                "kmeansColors": 4,
                "kmeansBlackFixed": False,
            }
            assert out["savitzkyGolaySmoothing"] is False
            assert out["lowerBound"] == 5
            assert out["upperBound"] == 240

    asyncio.run(main())
