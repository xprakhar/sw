#!/usr/bin/env python3
"""Discover and run standalone RC11 models; controls must fail as annotated."""
from __future__ import annotations

import argparse
import csv
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
EXTENDED = re.compile(r"^// GenMC tier: extended\s*$", re.M)
EXPECTED = "// GenMC expected assertion: "
COMPLETE = re.compile(r"Number of complete executions explored: [1-9][0-9]*")
ERROR = re.compile(r"^Error(?: detected)?:|^Assertion violation:", re.M)
SAFETY = re.compile(r"^Error(?: detected)?: Safety violation!?", re.M)


def discover(root=ROOT, quick=False):
    found = sorted(path.relative_to(root).as_posix() for path in root.rglob("*.cxx") if path.is_file())
    if quick:
        found = [name for name in found if name.startswith("controls/") or
                 not EXTENDED.search((root / name).read_text(encoding="utf-8"))]
    return found


def expected_assertion(path):
    matches = [line[len(EXPECTED):] for line in path.read_text(encoding="utf-8").splitlines()
               if line.startswith(EXPECTED)]
    return matches[0] if len(matches) == 1 and matches[0].strip() else None


def verdict(expectation, status, output, graph_exists, expected=None):
    if expectation == "pass":
        return status == 0 and bool(COMPLETE.search(output)) and not ERROR.search(output)
    return (status >= 0 and status not in (124, 137) and expected is not None
            and bool(SAFETY.search(output))
            and f"Assertion violation: {expected}" in output.splitlines()
            and graph_exists)


def git(*args):
    try:
        return subprocess.check_output(["git", "-C", str(ROOT), *args],
                                       stderr=subprocess.DEVNULL, text=True).strip()
    except (OSError, subprocess.CalledProcessError):
        return None


def terminate_group(process, sig):
    try:
        if os.name == "posix":
            os.killpg(process.pid, sig)
        elif sig == signal.SIGTERM:
            process.terminate()
        else:
            process.kill()
    except ProcessLookupError:
        pass


def execute_model(command, log, timeout):
    with log.open("wb") as output:
        process = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT,
                                   start_new_session=os.name == "posix")
        try:
            return process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            terminate_group(process, signal.SIGTERM)
            try:
                process.wait(timeout=15)
                # A child in the same group may outlive its parent.
                if os.name == "posix":
                    terminate_group(process, signal.SIGKILL)
                return 124
            except subprocess.TimeoutExpired:
                terminate_group(process, getattr(signal, "SIGKILL", signal.SIGTERM))
                process.wait()
                return 137
        except BaseException:
            terminate_group(process, getattr(signal, "SIGKILL", signal.SIGTERM))
            process.wait()
            raise


def run_models(cases):
    override = os.getenv("GENMC")
    executable = shutil.which(override or "genmc")
    if not override and not executable:
        executable = shutil.which(str(ROOT.parent.parent / "genmc/RelWithDebInfo/bin/genmc"))
    if not executable:
        print(f"GenMC executable not found: {override or 'genmc'}", file=sys.stderr)
        return 127
    time_limit = os.getenv("GENMC_TIMEOUT_SECONDS", "300")
    if not re.fullmatch(r"[1-9][0-9]*", time_limit):
        print("Invalid GENMC_TIMEOUT_SECONDS", file=sys.stderr)
        return 2
    commit = git("rev-parse", "--verify", "HEAD") or "unknown"
    changes = git("status", "--porcelain") if commit != "unknown" else None
    worktree = "unknown" if changes is None else ("dirty" if changes else "clean")
    log_root = Path(os.getenv("GENMC_LOG_DIR") or ROOT.parent / "build/genmc/logs").resolve()
    log_root.mkdir(parents=True, exist_ok=True)
    logs = Path(tempfile.mkdtemp(prefix=f"run-{commit[:12]}-", dir=log_root))
    print(f"Discovered {len(cases)} model(s) to run | commit {commit} ({worktree})\nLogs: {logs}", flush=True)
    (logs / "revision.txt").write_text(f"commit={commit}\nworktree={worktree}\n", encoding="utf-8")
    (logs / "models.txt").write_text("\n".join(cases) + "\n", encoding="utf-8")
    version = subprocess.run([executable, "--version"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    (logs / "version.txt").write_bytes(version.stdout)
    print(version.stdout.decode("utf-8", errors="replace"))
    if version.returncode:
        return 1
    failed = 0
    with (logs / "results.tsv").open("w", newline="", encoding="utf-8") as summary:
        writer = csv.writer(summary, delimiter="\t", lineterminator="\n")
        writer.writerow(("model", "expectation", "exit", "result", "graph"))
        summary.flush()
        for name in cases:
            evidence = Path("models") / name
            directory = logs / evidence
            directory.mkdir(parents=True)
            log = directory / "output.log"
            graph = directory / "execution.dot"
            expectation = "assertion" if name.startswith("controls/") else "pass"
            print(f"\n=== {name} ({expectation}) ===", flush=True)
            try:
                status = execute_model(
                    [executable, "-rc11", "--disable-mm-detector",
                     f"-dump-error-graph={graph}", "--", "-std=c++20",
                     "-stdlib=libstdc++", "-O1", "-UNDEBUG", str(ROOT / name)],
                    log, int(time_limit))
            except OSError as exc:
                status = 126
                log.write_text(f"Could not run GenMC: {exc}\n", encoding="utf-8")
            graph_exists = graph.is_file() and graph.stat().st_size > 0
            output = log.read_text(encoding="utf-8", errors="replace")
            print(output, end="" if output.endswith("\n") else "\n")
            expected = expected_assertion(ROOT / name) if expectation == "assertion" else None
            ok = verdict(expectation, status, output, graph_exists, expected)
            if expectation == "assertion" and expected is None:
                print("Expected one nonempty // GenMC expected assertion: comment.")
            if status in (124, 137):
                print(f"GenMC model exceeded timeout of {time_limit}s")
            failed += not ok
            writer.writerow((name, expectation, status, "PASS" if ok else "FAIL",
                             (evidence / "execution.dot").as_posix() if graph_exists else "-"))
            summary.flush()
    print(f"\nGenMC: {len(cases) - failed} passed, {failed} failed. Logs: {logs} | commit {commit}")
    return int(bool(failed))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--quick", action="store_true", help="Skip extended models except controls")
    group.add_argument("--list", action="store_true", help="List all discovered models")
    group.add_argument("--list-quick", action="store_true", help="List quick models")
    parser.add_argument("test", nargs="?", help="One model path relative to genmc/")
    args = parser.parse_args()
    if args.test and (args.quick or args.list or args.list_quick):
        parser.error("select a single model or a suite")
    cases = discover(quick=args.quick or args.list_quick)
    if not cases:
        parser.error("No models found")
    if args.list or args.list_quick:
        print("\n".join(cases))
        return 0
    if args.test:
        if args.test not in cases:
            parser.error(f"Unknown model: {args.test}")
        cases = [args.test]
    return run_models(cases)


if __name__ == "__main__":
    sys.exit(main())
