#!/usr/bin/env bash
set -euo pipefail

reportgen="${1:?reportgen executable path is required}"
out_dir="build/report-test"
mkdir -p "$out_dir"
"$reportgen" --out-dir "$out_dir"

test "$(wc -l < "$out_dir/rr-study.csv")" -eq 61
test "$(wc -l < "$out_dir/mlfq-study.csv")" -eq 13
test "$(wc -l < "$out_dir/comparison.csv")" -eq 28
test "$(wc -l < "$out_dir/starvation-aging.csv")" -eq 33
for image in cpu_bound-gantt.png io_bound-gantt.png mixed-gantt.png \
             cpu_bound-comparison.png io_bound-comparison.png mixed-comparison.png \
             rr-study.png mlfq-study.png; do
    test -s "$out_dir/$image"
done
grep -q 'Selected quantum:' "$out_dir/REPORT.md"
grep -q 'Selected configuration:' "$out_dir/REPORT.md"
grep -Fq '](cpu_bound-gantt.png)' "$out_dir/REPORT.md"
printf '[PASS] report outputs: RR=60, MLFQ=12, comparison=27, starvation=32 data rows; 8 PNGs\n'
