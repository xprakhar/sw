"""Standard-library CI orchestration, invoked from the repository root."""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = ROOT / "build" / "evidence"
LEGACY_STRESS = r"^LSCQTest[.]SupportsConcurrentProducersAndConsumers$"
NON_GATING_TSAN = r"^(experimental-queue|unbounded-queue|non-gating)$"
SENSITIVE = ("include/", "src/", "genmc/", "cmake/", "CMakeLists.txt",
             "CMakePresets.json", "tests/CMakeLists.txt", "tests/unit/CMakeLists.txt",
             ".gitattributes", ".github/workflows/verify.yml", ".github/scripts/")


def run(*args, env=None, capture=False, check=True):
    args = [str(arg) for arg in args]
    print("+", subprocess.list2cmdline(args), flush=True)
    try:
        return subprocess.run(args, cwd=ROOT, env=env, check=check,
                              stdout=subprocess.PIPE if capture else None,
                              stderr=subprocess.STDOUT if capture else None,
                              text=True, encoding="utf-8" if capture else None,
                              errors="replace" if capture else None)
    except subprocess.CalledProcessError as exc:
        if capture and exc.stdout:
            print(exc.stdout, file=sys.stderr)
        raise


def record(final=False):
    EVIDENCE.mkdir(parents=True, exist_ok=True)
    now = datetime.now(timezone.utc).isoformat()
    if final:
        payload = {"job_status": os.getenv("WEFT_EVIDENCE_STATUS"),
                   "non_gating_outcome": os.getenv("WEFT_EVIDENCE_NON_GATING"),
                   "recorded_utc": now}
        name = "outcome.json"
        summary = os.getenv("GITHUB_STEP_SUMMARY")
        if summary:
            with open(summary, "a", encoding="utf-8") as f:
                f.write(f"CI evidence: {payload['job_status']}; non-gating: {payload['non_gating_outcome']}\n")
    else:
        fields = {
            "repository": "GITHUB_REPOSITORY", "commit": "GITHUB_SHA",
            "ref": "GITHUB_REF", "event": "GITHUB_EVENT_NAME",
            "workflow": "GITHUB_WORKFLOW", "job": "GITHUB_JOB",
            "run_id": "GITHUB_RUN_ID", "run_attempt": "GITHUB_RUN_ATTEMPT",
            "os": "RUNNER_OS", "arch": "RUNNER_ARCH", "runner_image": "ImageOS",
            "runner_image_version": "ImageVersion", "category": "WEFT_EVIDENCE_KIND",
            "variant": "WEFT_EVIDENCE_VARIANT", "compiler": "WEFT_EVIDENCE_COMPILER",
            "shared": "WEFT_EVIDENCE_SHARED",
        }
        payload = {"schema_version": 1, **{k: os.getenv(v) for k, v in fields.items()},
                   "recorded_utc": now}
        name = "context.json"
    (EVIDENCE / name).write_text(json.dumps(payload, indent=2) + "\n", encoding="utf-8")


def test_option(cmake_text):
    for option in ("WEFT_BUILD_TESTS", "SW_BUILD_TESTS"):
        if re.search(r"^option\(" + option + r"\b", cmake_text, re.M):
            return option
    raise ValueError("Cannot identify the CMake test option")


def build_env():
    env = dict(os.environ)
    if os.name != "nt":
        return env
    # Initialize the VS-provided developer environment in a child cmd process,
    # then pass its variables directly to CMake/CTest; no custom shell script.
    vswhere = (Path(env["PROGRAMFILES(X86)"]) / "Microsoft Visual Studio"
               / "Installer" / "vswhere.exe")
    installation = run(vswhere, "-latest", "-products", "*", "-requires",
                       "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                       "-property", "installationPath", capture=True).stdout.strip()
    if not installation:
        raise RuntimeError("No Visual Studio installation with MSVC x64 was found")
    devcmd = Path(installation) / "Common7" / "Tools" / "VsDevCmd.bat"
    if not devcmd.is_file():
        raise RuntimeError(f"Missing Visual Studio developer environment: {devcmd}")
    cmd = env.get("COMSPEC", r"C:\Windows\System32\cmd.exe")
    command = f'"{cmd}" /d /u /s /c "call "{devcmd}" -arch=amd64 -host_arch=amd64 >nul && set"'
    result = subprocess.run(command, executable=cmd, cwd=ROOT, check=True,
                            stdout=subprocess.PIPE)
    for line in result.stdout.decode("utf-16-le").splitlines():
        if "=" in line and not line.startswith("="):
            key, value = line.split("=", 1)
            env[key.upper()] = value
    if not shutil.which("cl.exe", path=env.get("PATH")):
        raise RuntimeError("MSVC developer environment did not provide cl.exe")
    return env


def compiler_info(env):
    EVIDENCE.mkdir(parents=True, exist_ok=True)
    if os.name == "nt":
        info = (f"compiler={shutil.which('cl.exe', path=env.get('PATH'))}\n"
                f"VCToolsVersion={env.get('VCTOOLSVERSION', 'unknown')}\n")
    else:
        info = run(env["CXX"], "--version", env=env, capture=True).stdout
    (EVIDENCE / "compiler.txt").write_text(info, encoding="utf-8")


def package():
    env = build_env()
    compiler_info(env)
    option = test_option((ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
    generator = ("-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release")
    run("cmake", "-S", ".", "-B", "build/package", *generator, f"-D{option}=OFF",
        "-DCMAKE_TOOLCHAIN_FILE=", f"-DBUILD_SHARED_LIBS={env['WEFT_CI_SHARED']}", env=env)
    run("cmake", "--build", "build/package", "--config", "Release", "--parallel", env=env)
    run("cmake", "--install", "build/package", "--config", "Release", "--prefix", "build/stage", env=env)
    relocated = ROOT / "build/relocated"
    if relocated.exists():
        raise RuntimeError("Relocated package already exists; use a clean CI build directory")
    (ROOT / "build/stage").rename(relocated)
    run("cmake", "-S", "tests/package", "-B", "build/consumer", *generator,
        "-DCMAKE_TOOLCHAIN_FILE=", f"-DCMAKE_PREFIX_PATH={relocated}", env=env)
    run("cmake", "--build", "build/consumer", "--config", "Release", "--parallel", env=env)
    run("ctest", "--test-dir", "build/consumer", "--build-config", "Release",
        "--output-on-failure", "--no-tests=error", "--output-junit",
        ROOT / "build/consumer/results.xml", env=env)
    shutil.copyfile(EVIDENCE / "context.json", relocated / "BUILD-INFO.json")
    shutil.copyfile(EVIDENCE / "compiler.txt", relocated / "COMPILER.txt")


def gating_selector(preset=None):
    if preset == "tsan":
        return ["--label-exclude", NON_GATING_TSAN]
    return ["-LE", "^non-gating$", "-E", LEGACY_STRESS]


def stress_selector(labels, preset=None):
    if preset == "tsan":
        return ["--label-regex", NON_GATING_TSAN]
    return (["-L", "^non-gating$"] if any(line.strip() == "non-gating" for line in labels.splitlines())
            else ["-R", LEGACY_STRESS])


def test_ctest(base, directory, selector, stem, env, junit=None):
    run("ctest", *base, "--output-on-failure", "--no-tests=error", *selector,
        "--output-junit", directory / (junit or f"{stem}.xml"),
        "--output-log", directory / f"{stem}.log", env=env)


def unit():
    env = build_env()
    toolchain = ["-DCMAKE_TOOLCHAIN_FILE="]
    if os.name == "nt":
        toolchain = [f"-DCMAKE_TOOLCHAIN_FILE={Path(env['VCPKG_INSTALLATION_ROOT']) / 'scripts/buildsystems/vcpkg.cmake'}",
                     "-DVCPKG_TARGET_TRIPLET=x64-windows"]
    failures = []
    for config in ("Debug", "Release"):
        directory = ROOT / f"build/unit-{config}"
        try:
            run("cmake", "-S", ".", "-B", directory, "-G", "Ninja",
                f"-DCMAKE_BUILD_TYPE={config}", *toolchain,
                f"-DBUILD_SHARED_LIBS={env['WEFT_CI_SHARED']}", env=env)
            run("cmake", "--build", directory, "--config", config, "--parallel", env=env)
            (directory / "build-complete").touch()
            test_ctest(["--test-dir", directory, "--build-config", config],
                       directory, gating_selector(), "gating", env, "results.xml")
        except subprocess.CalledProcessError as exc:
            failures.append(config)
            print(f"{config}: {exc}", file=sys.stderr)
    if failures:
        raise RuntimeError(f"Unit test configurations failed: {', '.join(failures)}")


def stress():
    env = build_env()
    directory = ROOT / "build/unit-Release"
    base = ["--test-dir", directory, "--build-config", "Release"]
    labels = run("ctest", *base, "--print-labels", env=env, capture=True).stdout
    test_ctest(base, directory, stress_selector(labels), "stress", env)


def dependencies(kind):
    packages = ["libgtest-dev"] if kind == "gtest" else [
        "g++-14", "clang-19", "llvm-19-dev", "libffi-dev", "zlib1g-dev", "libedit-dev", "ninja-build"]
    run("sudo", "apt-get", "update")
    run("sudo", "apt-get", "install", "-y", *packages)


def sanitizer_build():
    env = build_env()
    compiler_info(env)
    preset = env["WEFT_CI_PRESET"]
    run("cmake", "--preset", preset, "-DCMAKE_TOOLCHAIN_FILE=", env=env)
    run("cmake", "--build", "--preset", preset, "--parallel", env=env)


def sanitizer_test(non_gating=False):
    env = build_env()
    preset = env["WEFT_CI_PRESET"]
    directory = ROOT / f"build/{preset}"
    base = ["--preset", preset]
    if non_gating:
        labels = "" if preset == "tsan" else run("ctest", *base, "--print-labels", env=env, capture=True).stdout
        test_ctest(base, directory, stress_selector(labels, preset), "non-gating", env)
    else:
        test_ctest(base, directory, gating_selector(preset), "gating", env, "results.xml")


def valid_branch(base, head):
    return re.fullmatch(re.escape(base) + r"\.[1-9][0-9]*", head) is not None


def valid_message(message):
    lines = message.splitlines()
    return (len(lines) >= 3 and lines[1] == "" and
            re.fullmatch(r"\[[^\[\]\s](?:[^\[\]]*[^\[\]\s])?\] \S(?:.*\S)?", lines[0]) is not None
            and any(line.strip() for line in lines[2:]))


def conventions():
    EVIDENCE.mkdir(parents=True, exist_ok=True)
    base, head = os.environ["PR_BASE_BRANCH"], os.environ["PR_HEAD_BRANCH"]
    messages = []
    if not valid_branch(base, head):
        messages.append(f"Branch '{head}' must be named '{base}.<issue-number>'.")
    revisions = os.environ["PR_BASE_COMMIT"] + ".." + os.environ["PR_HEAD_COMMIT"]
    commits = run("git", "rev-list", revisions, "--", capture=True).stdout.splitlines()
    for commit in commits:
        message = run("git", "show", "--no-patch", "--format=%B", commit, "--", capture=True).stdout
        if not valid_message(message):
            messages.append(f"{commit} must use '[Component] Title', a blank line, and a short description.")
    report = "\n".join(messages or ["Git conventions passed."])
    print(report)
    (EVIDENCE / "conventions.log").write_text(report + "\n", encoding="utf-8")
    if messages:
        raise RuntimeError("Git conventions failed")


def choose_suite(event, ref, default_branch, diff_status=0):
    if event in ("schedule", "workflow_dispatch"):
        return "full"
    if event == "push" and ref == f"refs/heads/{default_branch}":
        return "full"
    if event == "pull_request" and diff_status != 0:
        return "full"
    return "quick"


def genmc_select():
    event = os.environ["GITHUB_EVENT_NAME"]
    diff_status = 0
    if event == "pull_request":
        diff_status = run("git", "diff", "--quiet", "--no-renames", "HEAD^1", "HEAD",
                          "--", *SENSITIVE, check=False).returncode
    suite = choose_suite(event, os.environ["GITHUB_REF"], os.getenv("DEFAULT_BRANCH", ""), diff_status)
    print(f"GenMC suite: {suite}")
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as f:
        f.write(f"name={suite}\n")
    EVIDENCE.mkdir(parents=True, exist_ok=True)
    (EVIDENCE / "genmc-config.txt").write_text(
        f"suite={suite}\nmodel=RC11\ntimeout_seconds={1800 if suite == 'full' else 300}\n", encoding="utf-8")


def genmc_build():
    run("cmake", "-S", "build/genmc-source", "-B", "build/genmc-tool", "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_C_COMPILER=gcc-14",
        "-DCMAKE_CXX_COMPILER=g++-14", "-DCMAKE_PREFIX_PATH=/usr/lib/llvm-19")
    run("cmake", "--build", "build/genmc-tool", "--parallel", "2")
    EVIDENCE.mkdir(parents=True, exist_ok=True)
    for name, command in (("genmc-version.txt", (ROOT / "build/genmc-tool/bin/genmc", "--version")),
                          ("llvm-version.txt", ("llvm-config-19", "--version"))):
        info = run(*command, capture=True).stdout
        print(info)
        (EVIDENCE / name).write_text(info, encoding="utf-8")


def genmc_run():
    suite = os.environ["GENMC_SUITE"]
    if suite not in ("full", "quick"):
        raise ValueError(f"Invalid GenMC suite: {suite}")
    env = dict(os.environ, GENMC=str(ROOT / "build/genmc-tool/bin/genmc"),
               GENMC_TIMEOUT_SECONDS="1800" if suite == "full" else "300")
    run(sys.executable, ROOT / "genmc/run-local.py", *(["--quick"] if suite == "quick" else []), env=env)


TASKS = {
    "evidence-start": record, "evidence-end": lambda: record(True),
    "package": package, "unit": unit, "stress": stress,
    "install-gtest": lambda: dependencies("gtest"),
    "tsan-layout": lambda: run("sudo", "sysctl", "-w", "vm.mmap_rnd_bits=28"),
    "sanitizer-build": sanitizer_build, "sanitizer-test": sanitizer_test,
    "sanitizer-non-gating": lambda: sanitizer_test(True),
    "conventions": conventions, "genmc-select": genmc_select,
    "install-genmc": lambda: dependencies("genmc"),
    "genmc-build": genmc_build, "genmc-run": genmc_run,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("task", nargs="?", choices=TASKS, default=os.getenv("WEFT_CI_TASK"))
    args = parser.parse_args()
    if args.task not in TASKS:
        parser.error("a CI task is required")
    try:
        TASKS[args.task]()
    except (OSError, subprocess.SubprocessError, RuntimeError, ValueError, KeyError) as exc:
        print(f"CI {args.task}: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
