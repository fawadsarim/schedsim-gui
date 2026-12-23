#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORKGEN="${1:-$ROOT_DIR/workgen/workgen}"
OUT_DIR="$ROOT_DIR/workloads"

mkdir -p "$OUT_DIR"

"$WORKGEN" --type cpu        --seed 1001 --count 12 -o "$OUT_DIR/cpu_bound.txt"
"$WORKGEN" --type io         --seed 2002 --count 12 -o "$OUT_DIR/io_bound.txt"
"$WORKGEN" --type mixed      --seed 3003 --count 12 -o "$OUT_DIR/mixed.txt"
"$WORKGEN" --type starvation --seed 4004 --count 8  -o "$OUT_DIR/starvation.txt"
"$WORKGEN" --type hand       --seed 0    --count 5  -o "$OUT_DIR/hand_calc.txt"

echo "Generated 5 workloads in $OUT_DIR"
