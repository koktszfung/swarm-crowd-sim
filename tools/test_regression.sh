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

echo "=== 5. Grand Landscapes: Castle Siege & Procedural Random Maps (Determinism, No Start-Snipe & Shots) ==="
c1="$(OMP_NUM_THREADS=1 $BIN --headless --wego --scenario war_castle_siege --seed 1 --steps 200)"
c2="$(OMP_NUM_THREADS=2 $BIN --headless --wego --scenario war_castle_siege --seed 1 --steps 200)"
echo "  war_castle_siege T=1: $c1"
ch1="$(echo "$c1" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
ch2="$(echo "$c2" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
if [[ -z "$ch1" || "$ch1" != "$ch2" ]]; then
  echo "FAIL: war_castle_siege OpenMP determinism mismatch ($ch1 vs $ch2)"
  exit 1
fi
echo "$c1" | grep -q "crossings=0" || { echo "FAIL: war_castle_siege had crossings"; exit 1; }
echo "$c1" | grep -q "nan=0"       || { echo "FAIL: war_castle_siege had NaNs"; exit 1; }
echo "$c1" | grep -q "blue_dead=0" || { echo "FAIL: war_castle_siege had early start-of-battle blue casualties"; exit 1; }
echo "$c1" | grep -q "red_dead=0"  || { echo "FAIL: war_castle_siege had early start-of-battle red casualties"; exit 1; }
echo "$c1" | grep -q "winner=2 outcome=timeout_defender" || { echo "FAIL: war_castle_siege expected timeout_defender"; exit 1; }
$BIN --shot war_castle_siege --seed 1 --out "$SHOT"
test -s "$SHOT" || { echo "FAIL: empty PPM output for war_castle_siege"; exit 1; }

for rseed in 1 2 3 4 5; do
  r1="$(OMP_NUM_THREADS=1 $BIN --headless --wego --scenario war_random --seed "$rseed" --steps 200)"
  r2="$(OMP_NUM_THREADS=2 $BIN --headless --wego --scenario war_random --seed "$rseed" --steps 200)"
  echo "  war_random seed=$rseed T=1: $r1"
  rh1="$(echo "$r1" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
  rh2="$(echo "$r2" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
  if [[ -z "$rh1" || "$rh1" != "$rh2" ]]; then
    echo "FAIL: war_random seed=$rseed OpenMP determinism mismatch ($rh1 vs $rh2)"
    exit 1
  fi
  echo "$r1" | grep -q "crossings=0" || { echo "FAIL: war_random seed=$rseed had crossings"; exit 1; }
  echo "$r1" | grep -q "nan=0"       || { echo "FAIL: war_random seed=$rseed had NaNs"; exit 1; }
  echo "$r1" | grep -q "blue_dead=0" || { echo "FAIL: war_random seed=$rseed had early start blue casualties"; exit 1; }
  echo "$r1" | grep -q "red_dead=0"  || { echo "FAIL: war_random seed=$rseed had early start red casualties"; exit 1; }
done
$BIN --shot war_random --seed 3 --out "$SHOT"
test -s "$SHOT" || { echo "FAIL: empty PPM output for war_random"; exit 1; }

echo "ALL REGRESSION CHECKS PASSED"
