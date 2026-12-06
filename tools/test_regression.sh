#!/usr/bin/env bash
set -euo pipefail

BIN="./main"
CSV="/tmp/swarm_reg_test.csv"
SHOT="/tmp/swarm_reg_shot.ppm"
trap 'rm -f "$CSV" "$SHOT"' EXIT

echo "=== 1. OpenMP Determinism (war_shukai: 1 vs 2 threads) ==="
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

echo "=== 2. Shukai Plains Health & Zero-Crossing Check ==="
echo "$out1" | grep -q "crossings=0" || { echo "FAIL: war_shukai had crossings"; exit 1; }
echo "$out1" | grep -q "nan=0"       || { echo "FAIL: war_shukai had NaNs"; exit 1; }

echo "=== 3. Headless Frame Render Smoke Test ==="
$BIN --shot war_shukai --seed 1 --out "$SHOT"
test -s "$SHOT" || { echo "FAIL: empty PPM output"; exit 1; }

echo "=== 4. Phase 3A Asymmetric Scenarios (Determinism, Zero-Crossings, Timeout Rules & Shots) ==="
for sc in war_ridge_assault war_choke_pass war_hammer_anvil; do
  s1="$(OMP_NUM_THREADS=1 $BIN --headless --wego --scenario "$sc" --seed 1 --steps 200)"
  s2="$(OMP_NUM_THREADS=2 $BIN --headless --wego --scenario "$sc" --seed 1 --steps 200)"
  echo "  $sc T=1: $s1"
  sh1="$(echo "$s1" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
  sh2="$(echo "$s2" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
  if [[ -z "$sh1" || "$sh1" != "$sh2" ]]; then
    echo "FAIL: $sc OpenMP determinism mismatch ($sh1 vs $sh2)"
    exit 1
  fi
  echo "$s1" | grep -q "crossings=0" || { echo "FAIL: $sc had crossings"; exit 1; }
  echo "$s1" | grep -q "nan=0"       || { echo "FAIL: $sc had NaNs"; exit 1; }
  if [[ "$sc" == "war_hammer_anvil" ]]; then
    echo "$s1" | grep -q "winner=0 outcome=timeout_draw" || { echo "FAIL: $sc expected timeout_draw"; exit 1; }
  else
    echo "$s1" | grep -q "winner=2 outcome=timeout_defender" || { echo "FAIL: $sc expected timeout_defender"; exit 1; }
  fi
  $BIN --shot "$sc" --seed 1 --out "$SHOT"
  test -s "$SHOT" || { echo "FAIL: empty PPM output for $sc"; exit 1; }
done

echo "ALL REGRESSION CHECKS PASSED"
