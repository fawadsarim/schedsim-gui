# CPU Scheduling Simulator

A C11/Linux simulator for comparing FCFS, predicted and oracle SJF/SRTF,
priority with aging, Round Robin, and MLFQ. It includes a headless CLI and a
GTK4/libadwaita desktop application. The GUI delegates all scheduling to the
CLI and renders the engine's JSON results with shared Cairo charts.

![Generated mixed-workload timeline](reports/mixed-gantt.png)

## Requirements

Developed on Ubuntu 22.04 under WSL and targeted at Ubuntu 24.04. Install the
required dependencies:

```sh
sudo apt update
sudo apt install build-essential pkg-config libgtk-4-dev libadwaita-1-dev \
  libjson-glib-dev libcairo2-dev libfontconfig1-dev
```

## Build and verify

The project-local launcher resolves its own directory, checks dependencies, and
keeps compiled outputs under `build/`:

```sh
./run.sh
./run.sh --test
./run.sh --clean
./run.sh --cli -f workloads/hand_calc.txt --alg all --format text
```

The existing Makefile targets and root-level commands remain available:

```sh
make
make test
make report
./schedsim-gui
```

`make report` regenerates `reports/REPORT.md` and the CSV/JSON/PNG artifacts in
`reports/` from the committed workloads. These generated artifacts are ignored
by Git and can be recreated any time. `make asan` and `make tsan` build the
sanitizer variants. The GUI has a built-in `--smoke-test` option that opens the
window, runs the hand-calculation sample through the real CLI asynchronously,
parses the JSON, and exits; it is useful for CI/WSLg startup checks.
`make test` also compares frozen aggregate and per-process CSV results for the
CPU-bound, I/O-bound, and mixed workloads; only the nondeterministic OS PID
column is excluded from those comparisons.

## Headless usage

```sh
./schedsim -f workloads/hand_calc.txt --alg all --format text
./schedsim -f workloads/mixed.txt --alg fcfs,srtf_pred,rr --format json -o run.json
./workgen/workgen --type mixed --seed 3003 --count 12 -o custom-workload.txt
```

The workload format is one process per line:

```text
pid arrival priority cpu,io,cpu,...
```

Blank lines and `#` comments are accepted. CPU and I/O values must be positive;
the first and last burst are CPU bursts. The parser reports invalid input with
its source line number.

## Desktop workflow

1. Use **Workload** to load a sample or file, generate a workload from a seed,
   add/duplicate/delete table rows, validate, and save.
2. Use **Setup** to choose policies and settings, then run a simulation.
3. Use **Timeline** to compare algorithm lanes on a shared axis, inspect block
   hover details, zoom/fit, and play/pause/step through process states.
4. Use **Processes**, **Compare**, and **Tuning** to inspect state timelines,
   metrics, and RR/MLFQ study results.
5. Use **Export** to save JSON, CSV tables, and Cairo PNG charts.

## Five-minute demo

Run `bash scripts/demo.sh` for the five-minute walkthrough. The report generator
includes the RR/MLFQ selection rule and derives all tables and charts from the
committed workloads and simulation engine.

## Documentation

- [Architecture and JSON schema](docs/ARCHITECTURE.md)
- [Recorded design decisions](docs/DECISIONS.md)
- [Independent hand calculation](docs/HAND_CALCULATION.md)
- [Results summary and generated report](docs/REPORT.md)
