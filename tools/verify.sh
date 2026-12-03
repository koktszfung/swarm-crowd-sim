#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "${ROOT}"

echo "[1/4] Building release binary (-Wall -Wextra -Werror)..."
gcc *.c -o main -g -O -Wall -Wextra -Werror -std=c17 -lSDL2 -lSDL2_ttf -lm

TMPDIR="$(mktemp -d)"
trap 'rm -rf "${TMPDIR}"' EXIT

echo "[2/4] Running all 13 scenarios and checking invariants..."
SCENARIOS=(door settle compress funnel lanes circle_pit two_doors make_way phantom_jam desire_paths herd sandbox hardcase)
for sc in "${SCENARIOS[@]}"; do
    out="$(./main --headless --scenario "${sc}" --seed 7 --steps 400 --csv "${TMPDIR}/${sc}.csv")"
    echo "  ${out}"
    if echo "${out}" | grep -qE 'nan=[1-9]|escapes=[1-9]|crossings=[1-9]|inside_wall=[1-9]'; then
        echo "FAIL: invariant violation in ${sc}: ${out}" >&2
        exit 1
    fi
done

echo "[3/4] Verifying phantom_jam wave propagation (1000 steps)..."
pj_out="$(./main --headless --scenario phantom_jam --seed 7 --steps 1000 --csv "${TMPDIR}/pj.csv")"
echo "  ${pj_out}"
if echo "${pj_out}" | grep -qE 'nan=[1-9]|escapes=[1-9]|crossings=[1-9]|inside_wall=[1-9]'; then
    echo "FAIL: phantom_jam wall/stability invariant failed" >&2
    exit 1
fi
python3 - "${pj_out}" <<'PY'
import re, sys
s = sys.argv[1]
wave = float(re.search(r"wave_px_s=([-\d.]+)", s).group(1))
agent = float(re.search(r"agent_px_s=([-\d.]+)", s).group(1))
assert wave < 0.0, f"expected backward wave (wave_px_s < 0), got {wave}"
assert agent > 0.0, f"expected forward agents (agent_px_s > 0), got {agent}"
PY

echo "[4/4] Checking determinism (door + phantom_jam)..."
for sc in door phantom_jam; do
    h1="$(./main --headless --scenario "${sc}" --seed 7 --steps 400 --csv "${TMPDIR}/${sc}_1.csv" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
    h2="$(./main --headless --scenario "${sc}" --seed 7 --steps 400 --csv "${TMPDIR}/${sc}_2.csv" | sed -n 's/.*hash=\([0-9]*\).*/\1/p')"
    if [ -z "${h1}" ] || [ "${h1}" != "${h2}" ]; then
        echo "FAIL: nondeterministic hash for ${sc}: ${h1} vs ${h2}" >&2
        exit 1
    fi
done

echo "ALL CHECKS PASSED"
