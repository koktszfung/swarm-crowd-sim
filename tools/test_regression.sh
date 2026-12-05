#!/usr/bin/env bash
set -euo pipefail

BIN="./main"
CSV="/tmp/swarm_reg_test.csv"
trap 'rm -f "$CSV"' EXIT

echo "=== 1. Legacy CI Bit-for-Bit Hashes ==="
declare -A EXPECTED=(
  [door]="5415602142201169366"
  [settle]="5801676500566878877"
  [compress]="2387692299896243858"
  [funnel]="4741598124834298032"
)
for sc in door settle compress funnel; do
  out="$($BIN --headless --scenario "$sc" --seed 1 --steps 300 --csv "$CSV")"
  echo "$out"
  if echo "$out" | grep -q "crossings="; then
    echo "$out" | grep -q "crossings=0" || { echo "FAIL: $sc had crossings"; exit 1; }
  fi
  echo "$out" | grep -q "nan=0"       || { echo "FAIL: $sc had NaNs"; exit 1; }
  echo "$out" | grep -q "hash=${EXPECTED[$sc]}" || { echo "FAIL: $sc hash mismatch (expected ${EXPECTED[$sc]})"; exit 1; }
done

echo "=== 2. OpenMP Determinism (war_shukai: 1 vs 2 threads) ==="
out1="$(OMP_NUM_THREADS=1 $BIN --headless --scenario war_shukai --seed 1 --steps 200 --csv "$CSV")"
out2="$(OMP_NUM_THREADS=2 $BIN --headless --scenario war_shukai --seed 1 --steps 200 --csv "$CSV")"
echo "T=1: $out1"
echo "T=2: $out2"
h1="$(echo "$out1" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
h2="$(echo "$out2" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
if [[ -z "$h1" || "$h1" != "$h2" ]]; then
  echo "FAIL: OpenMP determinism mismatch ($h1 vs $h2)"
  exit 1
fi

echo "=== 3. Evacuation & War Scenarios Health Check ==="
for sc in evac_fis evac_lanes evac_react evac_smoke evac_terrain war_ridge war_king war_cannae war_shukai; do
  out="$($BIN --headless --scenario "$sc" --seed 1 --steps 200 --csv "$CSV")"
  echo "$out"
  if echo "$out" | grep -q "crossings="; then
    echo "$out" | grep -q "crossings=0" || { echo "FAIL: $sc had crossings"; exit 1; }
  fi
  echo "$out" | grep -q "nan=0"       || { echo "FAIL: $sc had NaNs"; exit 1; }
done

echo "ALL REGRESSION CHECKS PASSED"
