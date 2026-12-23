#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

make all
printf '\n--- Headless hand-workload comparison ---\n'
./schedsim -f workloads/hand_calc.txt --alg all --format text
printf '\n--- Regenerating experiment report ---\n'
make report
printf '\n--- Starting the desktop application ---\n'
exec ./schedsim-gui
