#!/usr/bin/env bash
set -euo pipefail

BIN="./main"
CSV="/tmp/swarm_reg_test.csv"
SHOT="/tmp/swarm_reg_shot.ppm"
trap 'rm -f "$CSV" "$SHOT"' EXIT

run_determinism_check() {
  local sc="$1" seed="$2" extra="$3" expected_outcome="$4" check_zero_dead="$5" do_shot="$6"
  local o1 o2 h1 h2
  # shellcheck disable=SC2086
  o1="$(OMP_NUM_THREADS=1 $BIN --headless $extra --scenario "$sc" --seed "$seed" --steps 200)"
  # shellcheck disable=SC2086
  o2="$(OMP_NUM_THREADS=2 $BIN --headless $extra --scenario "$sc" --seed "$seed" --steps 200)"
  echo "  $sc seed=$seed T=1: $o1"
  h1="$(echo "$o1" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
  h2="$(echo "$o2" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
  if [[ -z "$h1" || "$h1" != "$h2" ]]; then
    echo "FAIL: $sc seed=$seed OpenMP determinism mismatch ($h1 vs $h2)"
    exit 1
  fi
  echo "$o1" | grep -q "crossings=0" || { echo "FAIL: $sc seed=$seed had crossings"; exit 1; }
  echo "$o1" | grep -q "nan=0"       || { echo "FAIL: $sc seed=$seed had NaNs"; exit 1; }
  if [[ -n "$expected_outcome" ]]; then
    echo "$o1" | grep -q "$expected_outcome" || { echo "FAIL: $sc expected $expected_outcome"; exit 1; }
  fi
  if [[ "$check_zero_dead" == "1" ]]; then
    echo "$o1" | grep -q "blue_dead=0" || { echo "FAIL: $sc seed=$seed had early start blue casualties"; exit 1; }
    echo "$o1" | grep -q "red_dead=0"  || { echo "FAIL: $sc seed=$seed had early start red casualties"; exit 1; }
  fi
  if [[ "$do_shot" == "1" ]]; then
    $BIN --shot "$sc" --seed "$seed" --out "$SHOT"
    test -s "$SHOT" || { echo "FAIL: empty PPM output for $sc"; exit 1; }
  fi
}

echo "=== 1-3. OpenMP Determinism, Health & Smoke Test (war_shukai) ==="
run_determinism_check "war_shukai" 1 "--csv $CSV" "" 0 1

echo "=== 4. Phase 3A Asymmetric Scenarios (Determinism, Zero-Crossings, Timeout Rules & Shots) ==="
run_determinism_check "war_ridge_assault" 1 "--wego" "winner=2 outcome=timeout_defender" 0 1
run_determinism_check "war_choke_pass"    1 "--wego" "winner=2 outcome=timeout_defender" 0 1
run_determinism_check "war_hammer_anvil"  1 "--wego" "winner=0 outcome=timeout_draw"     0 1

echo "=== 5. Grand Landscapes: Castle Siege & Procedural Random Maps (Determinism, No Start-Snipe & Shots) ==="
run_determinism_check "war_castle_siege"  1 "--wego" "winner=2 outcome=timeout_defender" 1 1
for rseed in 1 2 3 4 5; do
  run_determinism_check "war_random" "$rseed" "--wego" "" 1 "$([[ "$rseed" == "3" ]] && echo 1 || echo 0)"
done

echo "ALL REGRESSION CHECKS PASSED"
