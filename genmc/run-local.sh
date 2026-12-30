#!/usr/bin/env bash
set -euo pipefail
root=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
usage() {
  printf 'Usage: %s [--quick | --list | --list-quick | TEST]\n' "${0##*/}"
  printf 'No argument runs all positive checks and expected-failure controls.\n'
  printf '%s\n' '--quick skips extended models; --list-quick previews that selection.'
}
if (( $# > 1 )); then usage >&2; exit 2; fi
selection=${1:-}
case "$selection" in
  -h|--help) usage; exit 0 ;;
  --quick|--list|--list-quick|'') ;;
  -*) usage >&2; exit 2 ;;
esac
discovered=$(cd "$root" && find . -type f -name '*.cxx' | sed 's#^\./##' | LC_ALL=C sort)
cases=()
if [[ -n "$discovered" ]]; then mapfile -t cases <<< "$discovered"; fi
if (( ${#cases[@]} == 0 )); then echo 'No models found' >&2; exit 2; fi
if [[ "$selection" == --quick || "$selection" == --list-quick ]]; then
  quick_cases=()
  for name in "${cases[@]}"; do
    if [[ "$name" != controls/* ]] && grep -Eq '^// GenMC tier: extended[[:space:]]*$' "$root/$name"; then
      continue
    fi
    quick_cases+=("$name")
  done
  cases=("${quick_cases[@]}")
  if (( ${#cases[@]} == 0 )); then echo 'No quick models found' >&2; exit 2; fi
fi
if [[ "$selection" == --list || "$selection" == --list-quick ]]; then
  printf '%s\n' "${cases[@]}"
  exit 0
fi
if [[ -n "$selection" && "$selection" != --quick ]]; then
  found=false
  for name in "${cases[@]}"; do
    if [[ "$name" == "$selection" ]]; then found=true; break; fi
  done
  if [[ "$found" != true ]]; then printf 'Unknown model: %s\n' "$selection" >&2; exit 2; fi
  cases=("$selection")
fi

genmc_bin=${GENMC:-genmc}
if [[ -z ${GENMC:-} ]] && ! command -v "$genmc_bin" >/dev/null 2>&1; then
  genmc_bin="$root/../../genmc/RelWithDebInfo/bin/genmc"
fi
if ! command -v "$genmc_bin" >/dev/null 2>&1; then
  printf 'GenMC executable not found: %s\n' "$genmc_bin" >&2; exit 127
fi
limit=${GENMC_TIMEOUT_SECONDS:-300}
if [[ ! "$limit" =~ ^[1-9][0-9]*$ ]]; then echo 'Invalid GENMC_TIMEOUT_SECONDS' >&2; exit 2; fi
commit=$(git -C "$root" rev-parse --verify HEAD 2>/dev/null) || commit=unknown
worktree=unknown
if [[ "$commit" != unknown ]] && changes=$(git -C "$root" status --porcelain 2>/dev/null); then
  worktree=clean
  [[ -z "$changes" ]] || worktree=dirty
fi
log_root=${GENMC_LOG_DIR:-"$root/../build/genmc/logs"}
mkdir -p "$log_root"
logs=$(mktemp -d "$log_root/run-${commit:0:12}-XXXXXXXX")
printf 'Discovered %d model(s) to run | commit %s (%s)\nLogs: %s\n' \
    "${#cases[@]}" "$commit" "$worktree" "$logs"
printf 'commit=%s\nworktree=%s\n' "$commit" "$worktree" > "$logs/revision.txt"
printf '%s\n' "${cases[@]}" > "$logs/models.txt"
"$genmc_bin" --version 2>&1 | tee "$logs/version.txt"
printf 'model\texpectation\texit\tresult\tgraph\n' > "$logs/results.tsv"
passed=0
failed=0
for name in "${cases[@]}"; do
  evidence="models/$name"
  mkdir -p "$logs/$evidence"
  log="$logs/$evidence/output.log"
  graph="$evidence/execution.dot"
  expectation=pass
  [[ "$name" != controls/* ]] || expectation=assertion
  printf '\n=== %s (%s) ===\n' "$name" "$expectation"
  status=0
  # Force RC11 even when the queue currently uses only SC atomics.
  # O1 avoids closure copies lowered to unsupported memcpy instructions.
  timeout --kill-after=15s "${limit}s" "$genmc_bin" -rc11 --disable-mm-detector \
      "-dump-error-graph=$logs/$graph" -- \
      -std=c++20 -stdlib=libstdc++ -O1 -UNDEBUG "$root/$name" > "$log" 2>&1 || status=$?
  if [[ ! -s "$logs/$graph" ]]; then graph=-; fi
  cat "$log"
  result=FAIL
  if [[ "$expectation" == pass ]]; then
    if (( status == 0 )) &&
       grep -Eq 'Number of complete executions explored: [1-9][0-9]*' "$log" &&
       ! grep -Eq '^Error( detected)?:|^Assertion violation:' "$log"; then result=PASS; fi
  else
    expected_assertion=$(sed -n 's/\r$//; s#^// GenMC expected assertion: ##p' "$root/$name")
    if [[ -z "$expected_assertion" || "$expected_assertion" == *$'\n'* ]]; then
      echo 'Expected one nonempty // GenMC expected assertion: comment.' | tee -a "$log"
    elif (( status != 124 && status != 137 )) &&
         grep -Eq '^Error( detected)?: Safety violation!?' "$log" &&
         grep -Fxq "Assertion violation: $expected_assertion" "$log"; then
      if [[ "$graph" != - ]]; then
        result=PASS
      else
        echo 'Expected counterexample graph was not written.' | tee -a "$log"
      fi
    fi
  fi
  if [[ "$result" == PASS ]]; then passed=$((passed+1)); else failed=$((failed+1)); fi
  printf '%s\t%s\t%s\t%s\t%s\n' "$name" "$expectation" "$status" "$result" "$graph" >> "$logs/results.tsv"
done
printf '\nGenMC: %d passed, %d failed. Logs: %s | commit %s\n' "$passed" "$failed" "$logs" "$commit"
(( failed == 0 ))
