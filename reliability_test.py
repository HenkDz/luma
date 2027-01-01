"""Small Windows cache regressions. Pass an isolated output directory and the test executable."""

import argparse
import os
from pathlib import Path
import re
import subprocess
import time
import uuid


def run(exe, *args):
    result = subprocess.run([str(exe), *map(str, args)], capture_output=True, timeout=25)
    if result.stdout or result.stderr:
        print((result.stdout + result.stderr).decode(errors="replace").strip(), flush=True)
    return result.returncode


def paused_compaction(exe, fixture, gate, transcript):
    with transcript.open("wb") as log:
        worker = subprocess.Popen(
            [str(exe), "--find-log-compact", str(fixture), "1"],
            stdout=log,
            stderr=subprocess.STDOUT,
            env={**os.environ, "LUMA_TEST_MERGE_CONTINUE": str(gate)},
        )
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline and worker.poll() is None:
        if b"merge ready before swap" in transcript.read_bytes():
            return worker
        time.sleep(0.025)
    worker.kill()
    worker.wait(timeout=5)
    raise AssertionError("first compactor did not reach the publication gate")


def ownership(exe, bed):
    fixture = bed / "fixture"
    assert run(exe, "--find-log-check", fixture) == 0
    first = paused_compaction(exe, fixture, bed / "gate", bed / "first.log")
    try:
        assert run(exe, "--find-log-probe", fixture) == 0
        second = run(exe, "--find-log-compact", fixture, 0)
        assert second == 110, f"second process compacted while first was paused, exit {second}"
        assert run(exe, "--find-reliability", "observe", fixture) == 0
    finally:
        first.kill()
        first.wait(timeout=5)
    assert run(exe, "--find-log-compact", fixture, 0) == 0, "crashed owner did not release the cache"
    assert run(exe, "--find-log-probe", fixture) == 0
    assert not list((fixture / "cache").glob("*.pending"))

    normal = bed / "normal"
    gate = bed / "graceful"
    assert run(exe, "--find-log-check", normal) == 0
    first = paused_compaction(exe, normal, gate, bed / "normal.log")
    try:
        assert run(exe, "--find-reliability", "lease", normal) == 129
        gate.touch()
        assert first.wait(timeout=10) == 0
        assert run(exe, "--find-reliability", "lease", normal) == 0
        assert run(exe, "--find-reliability", "observe", normal) == 0
    finally:
        if first.poll() is None:
            first.kill()
            first.wait(timeout=5)


def docs():
    repo = Path(__file__).resolve().parent
    readme = (repo / "README.md").read_text(encoding="utf-8")
    cache = re.search(r'#else\s+const WCHAR \*cache = L"\\\\(file-search-v\d+)"',
                      (repo / "fileindex.h").read_text(encoding="utf-8")).group(1)
    assert f"%LOCALAPPDATA%\\Luma\\{cache}" in readme, f"missing current release cache {cache}"
    assert "Turning saving off keeps" in readme and "it writes nothing about your files" not in readme
    assert "Close Luma before deleting the search cache" in readme


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("scratch", type=Path)
    parser.add_argument("cases", nargs="*", default=[
        "hardlink", "corrupt", "oversize", "epoch-corrupt", "transaction", "owner",
        "diskfull", "close", "growth", "cleanup-depth", "docs"
    ])
    args = parser.parse_args()
    failed = []
    for case in args.cases:
        bed = args.scratch / f"{case}-{uuid.uuid4().hex[:10]}"
        bed.mkdir(parents=True)
        try:
            if case == "owner":
                ownership(args.exe.resolve(), bed)
            elif case == "docs":
                docs()
            else:
                code = run(args.exe.resolve(), "--find-reliability", case, bed)
                assert code == 0, f"exit {code}"
                if case == "growth":
                    stored = [p for p in (bed / "cache").iterdir() if p.is_file()]
                    assert len(stored) <= 2 and sum(p.stat().st_size for p in stored) < 4096
            print(f"PASS {case}", flush=True)
        except (AssertionError, subprocess.TimeoutExpired) as error:
            failed.append(case)
            print(f"FAIL {case} {error}", flush=True)
    return bool(failed)


if __name__ == "__main__":
    raise SystemExit(main())
