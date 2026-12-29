#!/usr/bin/env bash
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
usage() {
  printf 'Usage: %s [--list | TEST]\n' "${0##*/}"
  printf 'No argument runs all positive checks and expected-failure controls.\n'
}
if (( $# > 1 )); then usage >&2; exit 2; fi
selection=${1:-}
case "$selection" in
  -h|--help) usage; exit 0 ;;
  --list|'') ;;
  -*) usage >&2; exit 2 ;;
esac
mapfile -t cases < <(cd "$root" && find . -type f -name '*.cxx' | sed 's#^\./##' | LC_ALL=C sort)
if [[ "$selection" == --list ]]; then printf '%s\n' "${cases[@]}"; exit 0; fi
if [[ -n "$selection" ]]; then
  found=false
  for name in "${cases[@]}"; do
    if [[ "$name" == "$selection" ]]; then found=true; break; fi
  done
  if [[ "$found" != true ]]; then printf 'Unknown model: %s\n' "$selection" >&2; exit 2; fi
  cases=("$selection")
fi
if (( ${#cases[@]} == 0 )); then echo 'No models found' >&2; exit 2; fi

genmc_bin=${GENMC:-genmc}
if [[ -z ${GENMC:-} ]] && ! command -v "$genmc_bin" >/dev/null 2>&1; then
  genmc_bin="$root/../../genmc/RelWithDebInfo/bin/genmc"
fi
if ! command -v "$genmc_bin" >/dev/null 2>&1; then
  printf 'GenMC executable not found: %s\n' "$genmc_bin" >&2; exit 127
fi
limit=${GENMC_TIMEOUT_SECONDS:-300}
if [[ ! "$limit" =~ ^[1-9][0-9]*$ ]]; then echo 'Invalid GENMC_TIMEOUT_SECONDS' >&2; exit 2; fi
logs=${GENMC_LOG_DIR:-"$root/../build/genmc/logs"}
mkdir -p "$logs"
"$genmc_bin" --version 2>&1 | tee "$logs/version.txt"
printf 'model\texpectation\texit\tresult\n' > "$logs/results.tsv"
passed=0
failed=0
for name in "${cases[@]}"; do
  log="$logs/${name%.cxx}.log"
  mkdir -p "$(dirname "$log")"
  expectation=pass
  [[ "$name" != controls/* ]] || expectation=assertion
  printf '\n=== %s (%s) ===\n' "$name" "$expectation"
  status=0
  # Force RC11 even when the queue currently uses only SC atomics.
  # O1 avoids closure copies lowered to unsupported memcpy instructions.
  timeout --kill-after=15s "${limit}s" "$genmc_bin" -rc11 --disable-mm-detector -- \
      -std=c++20 -stdlib=libstdc++ -O1 -UNDEBUG "$root/$name" > "$log" 2>&1 || status=$?
  cat "$log"
  result=FAIL
  if [[ "$expectation" == pass ]]; then
    if (( status == 0 )) &&
       grep -Eq 'Number of complete executions explored: [1-9][0-9]*' "$log" &&
       ! grep -Eq '^Error( detected)?:|^Assertion violation:' "$log"; then result=PASS; fi
  elif (( status != 124 && status != 137 )) &&
       grep -Eq '^Error( detected)?: Safety violation!?' "$log" &&
       grep -Fxq 'Assertion violation: observed == 42' "$log"; then
    result=PASS
  fi
  if [[ "$result" == PASS ]]; then passed=$((passed+1)); else failed=$((failed+1)); fi
  printf '%s\t%s\t%s\t%s\n' "$name" "$expectation" "$status" "$result" >> "$logs/results.tsv"
done
printf '\nGenMC: %d passed, %d failed. Logs: %s\n' "$passed" "$failed" "$logs"
(( failed == 0 ))
