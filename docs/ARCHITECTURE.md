# Architecture

The project has three user-facing programs and one report tool. All scheduling
decisions are made by the C simulation engine; the desktop program only starts
the CLI and presents its versioned JSON result.

## Modules

| Directory | Responsibility |
|---|---|
| `workgen/` | SplitMix64 workload generator, strict workload parser/writer, and committed workloads |
| `proc/` | `schedsim` parent/worker process creation, fixed-record pipe IPC, child reaping, and event logging |
| `sched/` | Ready queues, discrete-time event engine, nine policies, and parallel algorithm runner |
| `metrics/` | Per-process/algorithm metrics and JSON/CSV/text serialization |
| `charts/` | Cairo rendering for Gantt lanes, process-state timelines, comparison charts, and tuning studies |
| `cli/` | Headless `schedsim` command-line interface |
| `gui/` | GTK4/libadwaita shell, workload table, asynchronous subprocess integration, and result views |
| `reports/` | `reportgen`, which runs the experiments and writes generated CSV, JSON, PNG, and Markdown outputs |
| `tests/` | Workload, IPC, algorithm, hand-calculation, invariant, and report checks |

## Process and IPC lifecycle

```text
workload text
    |
    v
schedsim parent -- parses workload, creates pipe
    |                         ^
    | fork + exec worker      | one fixed-size WorkerRecord per child
    v                         |
worker child -----------------+
    |
    +-- exits; parent reads records, closes pipe ends, waitpid()s all children
    v
live workload + process lifecycle events
```

`WorkerRecord` is 272 bytes, below both the POSIX minimum `PIPE_BUF` and Linux
`PIPE_BUF`. Each child writes one record atomically. The launcher handles short
reads and interrupted syscalls, closes unused pipe ends, checks every exit
status, and reaps each child before returning the live workload.

## Simulation and thread model

The immutable workload and configuration are inputs to the event engine. Each
selected algorithm runs in its own pthread on a private copy of process state.
The engine advances integer simulation time and records:

- Process state transitions and their timestamps.
- CPU, context-switch, and idle segments.
- Prediction observations and per-process/per-algorithm metrics.

The runner joins all algorithm threads before returning results in `AlgId`
order. Output serialization therefore has a stable algorithm order. No wall
clock sleeps are used to model execution.

## GUI boundary

```text
GTK4/libadwaita GUI
    | GSubprocess, asynchronously
    v
schedsim CLI -> worker IPC -> threaded engine -> JSON schema v1
    |
    v
json-glib parser -> GTK views + shared Cairo chart functions
```

The GUI passes workload and settings as process arguments/files, then consumes
the complete JSON document. It has no scheduler policy code and does not call
bare `fork()`; GLib owns subprocess creation and asynchronous communication.
`charts/` includes Cairo and simulator result types only, not GTK. This lets the
same Gantt and comparison renderers target a GTK drawing area or a PNG surface.

## Data structures and JSON

- `WorkerRecord`: workload PID, OS PID, arrival, priority, and alternating CPU
  and I/O bursts.
- `SimProc`: mutable per-algorithm state, ready-queue sequence, remaining
  bursts, prediction, aging, RR quantum, and MLFQ allotment.
- `GanttSeg`: kind, PID, inclusive start, exclusive end, queue, and CPU burst
  index.
- `StateEvent`: timestamped state transition with queue/priority context.
- `AlgResult`: summary metrics plus per-process metrics, segments, transitions,
  and prediction observations.
- `SimBatch`: all selected algorithm results in stable ID order.

JSON has `schema_version: 1` and top-level `workload`, `config`, `ipc_events`,
and `results` objects. Each result includes `alg_id`, `name`, `summary`,
`processes`, `gantt`, `transitions`, and `predictions`. The GUI rejects malformed
or incomplete result data with an explicit status error instead of drawing
success-shaped fallback values.

## Build and report flow

`make` builds `workgen`, `worker`, `schedsim`, `schedsim-gui`, and `reportgen`.
`make report` invokes `reportgen` over the committed deterministic workloads.
It writes the experiment datasets and Cairo charts under `reports/`, and
regenerates `docs/REPORT.md`. The selection rules and algorithm definitions
remain in `docs/DECISIONS.md`; step-by-step hand values are independently
derived in `docs/HAND_CALCULATION.md`.
