#!/usr/bin/env bash
set -eu

script_dir=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
usage() {
  printf 'Usage: %s [--list | TEST]\n' "${0##*/}"
  printf 'With no arguments, run all tests. TEST is a .cxx path relative to genmc/.\n'
}

if (( $# > 1 )); then
  usage >&2
  exit 2
fi

selection=${1:-}
case "$selection" in
  -h|--help) usage; exit 0 ;;
  --list) ;;
  -*) usage >&2; exit 2 ;;
esac

shopt -s globstar nullglob
tests=()
for source in "$script_dir"/**/*.cxx; do
  [[ -f "$source" ]] || continue
  name=${source#"$script_dir"/}
  if [[ "$selection" == --list ]]; then
    printf '%s\n' "$name"
  elif [[ -z "$selection" || "$selection" == "$name" ]]; then
    tests+=("$source")
  fi
done

if [[ "$selection" == --list ]]; then
  exit 0
fi
if (( ${#tests[@]} == 0 )); then
  if [[ -n "$selection" ]]; then
    printf 'Unknown GenMC test: %s. Use --list to see available tests.\n' "$selection" >&2
  else
    printf 'No GenMC .cxx tests found in %s.\n' "$script_dir" >&2
  fi
  exit 2
fi

genmc_bin=${GENMC:-genmc}

# A source build in the sibling checkout may not be on PATH.
if [[ -z ${GENMC:-} ]] && ! command -v "$genmc_bin" >/dev/null 2>&1; then
  genmc_bin="$script_dir/../../genmc/RelWithDebInfo/bin/genmc"
fi

if ! command -v -- "$genmc_bin" >/dev/null 2>&1; then
  printf 'GenMC executable not found: %s\nInstall genmc on PATH or set GENMC to its executable.\n' "$genmc_bin" >&2
  exit 127
fi

# Keep RC11 even if GenMC detects only SC atomics. Optimize away closure
# copies that otherwise produce memcpy calls GenMC cannot interpret.
passed=0
failed=0
result=0
for source in "${tests[@]}"; do
  name=${source#"$script_dir"/}
  printf '\n=== %s ===\n' "$name"
  if "$genmc_bin" -rc11 --disable-mm-detector -- \
      -std=c++20 -stdlib=libstdc++ -O1 "$source"; then
    passed=$((passed + 1))
  else
    result=$?
    printf 'FAIL: %s (GenMC exit %d)\n' "$name" "$result" >&2
    failed=$((failed + 1))
  fi
done

printf '\nGenMC: %d passed, %d failed.\n' "$passed" "$failed"
exit "$result"
