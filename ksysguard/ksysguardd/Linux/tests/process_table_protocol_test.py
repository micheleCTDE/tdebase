#!/usr/bin/env python3
# Copyright (c) 2026 Trinity Desktop Project
# This file is released under the GNU General Public License version 2 or later.
"""Exercise the real daemon over a deterministic procfs fixture."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

PROMPT = b"ksysguardd> "

def write_record(root, pid):
    item = root / str(pid)
    item.mkdir()
    item.joinpath("stat").write_text(
        f"{pid} (fixture_worker) S 1 1 1 0 -1 4194304 10 0 0 0 "
        f"100 20 0 0 20 0 1 0 {300000 + pid} 4096 2 "
        "0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0\n")
    item.joinpath("status").write_text(
        f"Name:\tfixture_worker\nState:\tS (sleeping)\nTgid:\t{pid}\n"
        f"Pid:\t{pid}\nPPid:\t1\nUid:\t1000\t1000\t1000\t1000\n")
    item.joinpath("cmdline").write_bytes(b"fixture-worker\0")

def reset_fixture(root, pids):
    for item in root.iterdir():
        if item.is_dir():
            shutil.rmtree(item)
    for pid in pids:
        write_record(root, pid)

def read_until(proc, buffer, marker, timeout=15):
    import select
    deadline = time.monotonic() + timeout
    while marker not in buffer:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError(f"daemon output timeout: {bytes(buffer[-160:])!r}")
        ready, _, _ = select.select([proc.stdout], [], [], remaining)
        if not ready:
            continue
        chunk = os.read(proc.stdout.fileno(), 65536)
        if not chunk:
            raise RuntimeError(f"daemon closed stdout, return code {proc.poll()}")
        buffer.extend(chunk)
    end = buffer.index(marker) + len(marker)
    result = bytes(buffer[:end])
    del buffer[:end]
    return result

def query(proc, buffer):
    proc.stdin.write(b"ps\n")
    proc.stdin.flush()
    response = read_until(proc, buffer, b"\n" + PROMPT)
    rows = []
    for line in response[:-len(PROMPT)].rstrip(b"\n").splitlines():
        columns = line.split(b"\t")
        if len(columns) != 13:
            raise AssertionError(f"expected 13 columns, got {len(columns)}")
        rows.append(int(columns[1]))
    if rows != sorted(rows) or len(rows) != len(set(rows)):
        raise AssertionError("rows are not unique and PID ordered")
    return set(rows)

def main():
    daemon = Path(sys.argv[1])
    shim = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(prefix="ksg-proc-table-", dir=sys.argv[3]) as tmp:
        root = Path(tmp)
        fixture = root / "proc"
        fixture.mkdir()
        pids = set(range(51000, 51100))
        reset_fixture(fixture, sorted(pids))
        env = os.environ.copy()
        env["KSG_PROC_FIXTURE"] = str(fixture)
        env["LD_PRELOAD"] = str(shim)
        proc = subprocess.Popen([str(daemon)], stdin=subprocess.PIPE,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                bufsize=0, env=env, cwd=tmp)
        try:
            buffer = bytearray()
            read_until(proc, buffer, PROMPT)
            if query(proc, buffer) != pids:
                raise AssertionError("first collection PID set mismatch")
            time.sleep(1.15)
            if query(proc, buffer) != pids:
                raise AssertionError("stable collection PID set mismatch")
            removed = set(sorted(pids)[-10:])
            added = set(range(52000, 52010))
            for pid in removed:
                shutil.rmtree(fixture / str(pid))
            reset_fixture(fixture, sorted(pids - removed | added))
            time.sleep(1.15)
            if query(proc, buffer) != pids - removed | added:
                raise AssertionError("10 percent churn PID set mismatch")
            reset_fixture(fixture, [])
            time.sleep(1.15)
            if query(proc, buffer):
                raise AssertionError("remove-all cycle retained stale PIDs")
            reset_fixture(fixture, sorted(pids))
            time.sleep(1.15)
            if query(proc, buffer) != pids:
                raise AssertionError("reinsertion PID set mismatch")
            proc.stdin.write(b"quit\n")
            proc.stdin.flush()
            proc.wait(timeout=10)
            if proc.returncode != 0:
                raise AssertionError(f"daemon exit status {proc.returncode}")
            print("PASS real daemon: exact PID sets, 13 columns, stable order, churn, remove-all, reinsertion")
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()

if __name__ == "__main__":
    main()
