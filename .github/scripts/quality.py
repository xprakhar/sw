"""Quality and benchmark reports using Clang/LLVM 18 and Google Benchmark."""
from __future__ import annotations

import argparse
import difflib
import json
import os
import re
from pathlib import Path
import subprocess
import sys

import ci

OUT = ci.ROOT / "build/quality"
SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}


def source_files():
    result = ci.run("git", "ls-files", "-z", "--", "include", "src", "tests",
                    "genmc", "benchmarks", capture=True)
    return sorted(ci.ROOT / name for name in result.stdout.split("\0")
                  if name and Path(name).suffix in SUFFIXES)


def install(kind):
    packages = {
        "static": ["clang-18", "clang-format-18", "clang-tidy-18", "libgtest-dev", "ninja-build"],
        "coverage": ["clang-18", "llvm-18", "libclang-rt-18-dev", "libgtest-dev", "ninja-build"],
        "benchmark": ["clang-18", "libbenchmark-dev", "ninja-build"],
    }
    ci.run("sudo", "apt-get", "update")
    ci.run("sudo", "apt-get", "install", "-y", *packages[kind])


def clang_env():
    return dict(os.environ, CC="clang-18", CXX="clang++-18")


def configure_tests(directory, env, extra=()):
    ci.run("cmake", "-S", ".", "-B", directory, "-G", "Ninja",
           "-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_TOOLCHAIN_FILE=",
           "-DBUILD_SHARED_LIBS=OFF", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", *extra, env=env)
    ci.run("cmake", "--build", directory, "--parallel", "2", env=env)


def format_report(directory):
    files = source_files()
    if not files:
        raise RuntimeError("No tracked C/C++ sources found")
    changed = []
    with (directory / "format.patch").open("w", encoding="utf-8") as patch:
        for path in files:
            original = path.read_text(encoding="utf-8")
            formatted = subprocess.run(["clang-format-18", str(path)], cwd=ci.ROOT,
                                       check=True, stdout=subprocess.PIPE, text=True,
                                       encoding="utf-8").stdout
            if original != formatted:
                name = path.relative_to(ci.ROOT).as_posix()
                changed.append(name)
                patch.writelines(difflib.unified_diff(original.splitlines(keepends=True),
                    formatted.splitlines(keepends=True), fromfile=f"a/{name}", tofile=f"b/{name}"))
    (directory / "format-summary.json").write_text(json.dumps({
        "scanned": len(files), "different": changed, "mode": "advisory"}, indent=2) + "\n")
    print(f"Clang-Format: {len(changed)} of {len(files)} files differ from the configured style")


def tidy_report(directory, env):
    build = OUT / "analysis-build"
    configure_tests(build, env)
    entries = json.loads((build / "compile_commands.json").read_text(encoding="utf-8"))
    sources = sorted({str(Path(entry["file"]).resolve()) for entry in entries
                      if Path(entry["file"]).suffix in SUFFIXES})
    if not sources:
        raise RuntimeError("No translation units in compilation database")
    fixes = directory / "fixes"
    fixes.mkdir(exist_ok=True)
    failures = []
    with (directory / "clang-tidy.log").open("w", encoding="utf-8") as log:
        for i, file in enumerate(sources):
            # Warnings are advisory; compiler/tool failures are not ignored.
            cmd = ["clang-tidy-18", "-p", str(build),
                   f"--header-filter=^{re.escape(ci.ROOT.as_posix())}/(include|src|tests|genmc)/",
                   f"--export-fixes={fixes / f'{i}.yaml'}", file]
            print("+", subprocess.list2cmdline(cmd), flush=True)
            result = subprocess.run(cmd, cwd=ci.ROOT, env=env, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")
            log.write(f"\n=== {file} (exit {result.returncode}) ===\n{result.stdout}")
            log.flush()
            if result.returncode:
                failures.append(file)
    print(f"Clang-Tidy: analyzed {len(sources)} translation units; {len(failures)} tool failures")
    if failures:
        raise RuntimeError(f"Clang-Tidy failed for {len(failures)} translation units; see clang-tidy.log")


def static(install_dependencies=True):
    directory = OUT / "analysis"
    directory.mkdir(parents=True, exist_ok=True)
    if install_dependencies:
        install("static")
    env = clang_env()
    ci.compiler_info(env)
    for tool in ("clang-format-18", "clang-tidy-18"):
        (directory / f"{tool}-version.txt").write_text(ci.run(tool, "--version", capture=True).stdout)
    format_report(directory)
    tidy_report(directory, env)


def coverage_objects(test_description, build):
    """Extract distinct test executables from CTest's selected test list."""
    paths = set()
    root = build.resolve()
    for test in test_description.get("tests", []):
        command = test.get("command", [])
        if not command:
            continue
        executable = Path(command[0]).resolve()
        if executable.is_file() and executable.is_relative_to(root):
            paths.add(executable)
    return sorted(paths)


def coverage(install_dependencies=True):
    directory = OUT / "coverage"
    directory.mkdir(parents=True, exist_ok=True)
    profiles = directory / "profiles"
    profiles.mkdir(exist_ok=True)
    if install_dependencies:
        install("coverage")
    env = clang_env()
    ci.compiler_info(env)
    env["LLVM_PROFILE_FILE"] = str(profiles / "%m-%p.profraw")
    build = OUT / "coverage-build"
    configure_tests(build, env, ("-DCMAKE_CXX_FLAGS=-fprofile-instr-generate -fcoverage-mapping",
                                  "-DCMAKE_EXE_LINKER_FLAGS=-fprofile-instr-generate"))
    base = ["ctest", "--test-dir", str(build), *ci.gating_selector()]
    listing = subprocess.run([*base, "--show-only=json-v1"], cwd=ci.ROOT, env=env,
                             check=True, capture_output=True, text=True)
    objects = coverage_objects(json.loads(listing.stdout), build)
    if not objects:
        raise RuntimeError("No instrumented test executables found")
    # Ignore profiles from GoogleTest's test discovery, not actual executions.
    for profile in profiles.glob("*.profraw"):
        profile.unlink()
    ci.run(*base, "--output-on-failure", "--no-tests=error", "--output-junit",
           directory / "results.xml", "--output-log", directory / "ctest.log", env=env)
    if not list(profiles.glob("*.profraw")):
        raise RuntimeError("No LLVM coverage profiles generated")
    merged = directory / "coverage.profdata"
    ci.run("llvm-profdata-18", "merge", "-sparse", *sorted(profiles.glob("*.profraw")), "-o", merged)
    common = [str(objects[0])]
    for obj in objects[1:]:
        common.extend(("-object", str(obj)))
    common.extend((f"-instr-profile={merged}",
                   "-ignore-filename-regex=(^/usr/|^/opt/|/(tests|genmc|benchmarks|build)/)"))
    for name, args in (
        ("summary.txt", ("report",)),
        ("coverage.json", ("export", "-summary-only")),
        ("coverage.lcov", ("export", "-format=lcov")),
    ):
        # Keep stderr separate so warnings do not invalidate machine-readable export.
        result = subprocess.run(["llvm-cov-18", *args, *common], cwd=ci.ROOT, check=True,
                                stdout=subprocess.PIPE)
        (directory / name).write_bytes(result.stdout)
    report = json.loads((directory / "coverage.json").read_text())
    if not report.get("data") or not any(d.get("files") for d in report["data"]):
        raise RuntimeError("Coverage report contains no production sources")
    print((directory / "summary.txt").read_text())


def benchmark_measurements_ok(data):
    rows = data.get("benchmarks", [])
    return bool(rows) and not any(row.get("error_occurred") for row in rows)


def benchmark(install_dependencies=True):
    directory = OUT / "benchmark"
    directory.mkdir(parents=True, exist_ok=True)
    if install_dependencies:
        install("benchmark")
    env = clang_env()
    ci.compiler_info(env)
    option = ci.test_option((ci.ROOT / "CMakeLists.txt").read_text())
    package = OUT / "benchmark-package"
    prefix = OUT / "benchmark-install"
    ci.run("cmake", "-S", ".", "-B", package, "-G", "Ninja",
           "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_TOOLCHAIN_FILE=", f"-D{option}=OFF",
           "-DBUILD_SHARED_LIBS=OFF", env=env)
    ci.run("cmake", "--build", package, "--parallel", "2", env=env)
    ci.run("cmake", "--install", package, "--prefix", prefix, env=env)
    build = OUT / "benchmark-build"
    ci.run("cmake", "-S", "benchmarks", "-B", build, "-G", "Ninja",
           "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_TOOLCHAIN_FILE=", f"-DCMAKE_PREFIX_PATH={prefix}", env=env)
    ci.run("cmake", "--build", build, "--parallel", "2", env=env)
    # Use short, repeated measurements on shared runners, not a latency gate.
    full = os.getenv("GITHUB_EVENT_NAME") in ("schedule", "workflow_dispatch")
    result = directory / "benchmark.json"
    ci.run(build / "weft_benchmarks",
           f"--benchmark_min_time={'0.5' if full else '0.05'}",
           f"--benchmark_repetitions={5 if full else 3}",
           "--benchmark_out_format=json", f"--benchmark_out={result}", env=env)
    data = json.loads(result.read_text())
    if not benchmark_measurements_ok(data):
        raise RuntimeError("Benchmark run did not produce successful measurements")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("task", choices=("static", "coverage", "benchmark"))
    parser.add_argument("--skip-install", action="store_true", help="Use already installed tools")
    args = parser.parse_args()
    try:
        {"static": static, "coverage": coverage, "benchmark": benchmark}[args.task](not args.skip_install)
    except (OSError, subprocess.SubprocessError, RuntimeError, ValueError, KeyError) as exc:
        print(f"Quality {args.task}: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
