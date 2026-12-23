#!/usr/bin/env python3
"""Compares start-up time, memory and idle CPU of two Whatly builds.

    tools/perf_check.py --old OLD_COMMAND --new NEW_COMMAND [--runs 3]

Both run on the same machine, taking turns, each with an empty home, so what is
measured is the page with the QR code and not a session with chats. It reports,
and does not fail: a shared runner is too noisy to block anything on.

Linux only. Run it under xvfb-run and dbus-run-session.
"""
import argparse
import os
import shlex
import signal
import statistics
import subprocess
import sys
import tempfile
import time

# What has to be exceeded, both as a share and in absolute terms, to be told.
LIMITS = {
    "start-up (s)": (1.25, 1.0),
    "memory (MB)": (1.15, 40.0),
    "idle CPU (%)": (1.5, 3.0),
}


def worse(name, old, new):
    share, least = LIMITS[name]
    return new > old * share and new - old > least


def report(old, new):
    """Rows for the table and the names of what got worse."""
    rows, bad = [], []
    for name in LIMITS:
        a, b = old.get(name), new.get(name)
        if a is None or b is None:
            rows.append((name, a, b, "not measured"))
            continue
        flag = worse(name, a, b)
        change = f"{(b / a - 1) * 100:+.0f}%" if a else ""
        rows.append((name, a, b, change + (" ⚠️" if flag else "")))
        if flag:
            bad.append(name)
    return rows, bad


def table(rows):
    def cell(v):
        return "?" if v is None else f"{v:.1f}"

    lines = ["| | Before | Now | Change |", "|---|---|---|---|"]
    lines += [f"| {n} | {cell(a)} | {cell(b)} | {c} |" for n, a, b, c in rows]
    return "\n".join(lines)


def tree(root):
    """The process and everything below it."""
    parents = {}
    for entry in os.listdir("/proc"):
        if entry.isdigit():
            try:
                with open(f"/proc/{entry}/stat") as f:
                    fields = f.read().rsplit(")", 1)[1].split()
                parents[int(entry)] = int(fields[1])
            except (OSError, IndexError):
                pass
    found, new = {root}, True
    while new:
        new = {p for p, up in parents.items() if up in found} - found
        found |= new
    return found


def memory_mb(pids):
    """Shared pages are counted once, divided among those who share them."""
    total = 0
    for pid in pids:
        try:
            with open(f"/proc/{pid}/smaps_rollup") as f:
                total += sum(int(l.split()[1]) for l in f if l.startswith("Pss:"))
        except OSError:
            pass
    return total / 1024


def cpu_seconds(pids):
    total = 0
    for pid in pids:
        try:
            with open(f"/proc/{pid}/stat") as f:
                fields = f.read().rsplit(")", 1)[1].split()
            total += int(fields[11]) + int(fields[12])
        except (OSError, IndexError):
            pass
    return total / os.sysconf("SC_CLK_TCK")


def start(command, home, *extra):
    env = dict(os.environ, HOME=home, WHATLY_NO_KEYRING="1")
    for name in ("CONFIG", "DATA", "CACHE", "STATE"):
        env[f"XDG_{name}_HOME"] = f"{home}/{name.lower()}"
    return subprocess.Popen(shlex.split(command) + list(extra), env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                            text=True, start_new_session=True)


def stop(process):
    # Its own session, so this reaches the helpers and nothing else.
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(process.pid, sig)
        except ProcessLookupError:
            break
        time.sleep(2)
    process.wait()


def measure(command, settle, idle):
    result = {}
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as home:
        begin = time.monotonic()
        process = start(command, home, "--self-test")
        try:
            out, _ = process.communicate(timeout=120)
            if process.returncode == 0 and "self-test: ok" in out:
                result["start-up (s)"] = time.monotonic() - begin
        except subprocess.TimeoutExpired:
            pass  # 7.8.0 and older do not know --self-test and stay open
        finally:
            stop(process)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as home:
        process = start(command, home)
        try:
            time.sleep(settle)
            if process.poll() is not None:
                return result
            pids = tree(process.pid)
            before = cpu_seconds(pids)
            time.sleep(idle)
            result["memory (MB)"] = memory_mb(tree(process.pid))
            result["idle CPU (%)"] = (cpu_seconds(pids) - before) / idle * 100
        finally:
            stop(process)
    return result


def median(runs):
    return {name: statistics.median(r[name] for r in runs if name in r)
            for name in LIMITS if any(name in r for r in runs)}


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--old", required=True)
    p.add_argument("--new", required=True)
    p.add_argument("--runs", type=int, default=3)
    p.add_argument("--settle", type=float, default=25)
    p.add_argument("--idle", type=float, default=20)
    a = p.parse_args()
    old, new = [], []
    for _ in range(a.runs):
        old.append(measure(a.old, a.settle, a.idle))
        new.append(measure(a.new, a.settle, a.idle))
    rows, bad = report(median(old), median(new))
    text = "### Start-up, memory and CPU\n\n" + table(rows) + (
        f"\n\nMedian of {a.runs} runs, without a session.\n")
    print(text)
    if os.environ.get("GITHUB_STEP_SUMMARY"):
        with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
            f.write(text)
    for name in bad:
        print(f"::warning::{name} is clearly worse than in the previous release")
    # Nothing measured on the new build means it did not even start.
    return 0 if median(new) else 1


if __name__ == "__main__":
    sys.exit(main())
