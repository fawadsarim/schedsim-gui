# Architecture

## System overview

The project separates workload handling, real process creation, virtual CPU
scheduling, reporting, and presentation. The scheduling engine is the single
source of simulated results; neither the GTK application nor the report
generator implements a second scheduler.

```text
workload text
    |
    v
workgen/workload_io.c ----> parsed Workload
                                  |
                                  v
                           proc/launcher.c
                    pipe + fork + exec + waitpid
                                  |
                       proc/worker.c records
                                  |
                                  v
                          sched/runner.c
              private workload copy per algorithm
                 + one pthread per algorithm
                                  |
                                  v
                         sched/engine.c
                    event-driven integer ticks
                                  |
                  +---------------+---------------+
                  |                               |
                  v                               v
           metrics/export_*.c                AlgResult
       JSON/CSV for CLI and GUI          charts/chart.c (Cairo)
                  |                               |
                  v                               v
             headless CLI                GTK4 GUI / reportgen
```

## Modules

| Directory | Responsibility |
|---|---|
| `common/` | Shared process, workload, configuration, algorithm and result types; deterministic random-number helpers. |
| `workgen/` | Seeded workload generator, text parser, format validation and shell wrapper for the committed sample workloads. |
| `proc/` | Parent launcher, worker executable, pipe IPC and child reaping. |
| `sched/` | Ready queues, common discrete-time engine, each policy implementation, and parallel algorithm runner. |
| `metrics/` | Stable JSON and CSV serialization of workload metadata, lifecycle events, schedule results and metrics. |
| `charts/` | Cairo rendering shared by the GUI and headless report generator. It has no GTK widget dependencies. |
| `gui/` | GTK4/libadwaita application. It runs `schedsim` asynchronously with `GSubprocess`, then displays the returned JSON. |
| `cli/` | Headless `schedsim` command-line interface. |
| `reports/` | Report generator and the output of `make report` (tables, CSV/JSON, charts and generated `REPORT.md`). |
| `tests/` | Parser, IPC, engine, hand-calculation, invariant, chart and report tests. |

## Process creation and IPC

1. The CLI parses and validates the input file into a `Workload`.
2. The parent creates a pipe and forks one child per workload record.
3. Each child closes the pipe's read end and calls `execv()` for `worker`, passing
   the write descriptor and that process's workload fields as arguments.
4. The worker constructs a fixed-size `WorkerRecord`, including its real OS PID,
   and writes it to the pipe. The record is statically constrained to fit in
   `PIPE_BUF`, so a single worker write is atomic relative to other workers.
5. The parent closes its write end, reads complete records (retrying `EINTR`),
   checks EOF and validates the returned OS PIDs.
6. The parent calls `waitpid()` for every child, records spawn/record/reap
   timings and exit status, and rejects failed workers. Thus all children are
   reaped before scheduling begins.

The workload PID is the stable identifier used in schedules. The OS PID is
recorded separately so the GUI can show real process creation and termination
events without confusing them with the simulated lifecycle.

## Simulation and data structures

`common/common.h` defines `WorkerRecord`, `Workload`, `SimConfig` and the
algorithm identifiers. A `WorkerRecord` contains workload PID, OS PID, arrival,
base priority, burst count and an alternating CPU/I/O burst array.

The engine creates a private `SimProc` for each workload record. It tracks the
current state, burst cursor and remaining CPU time, I/O completion time, ready
queue order, prediction estimate, priority, MLFQ level/allotment and per-process
timestamps. The engine writes:

- `GanttSeg`: a half-open CPU, context-switch or idle interval;
- `StateEvent`: a timestamped process-state transition;
- `BurstPred`: actual/predicted burst and prediction error;
- `ProcMetrics`: per-process timing totals; and
- `AlgResult` / `SimBatch`: per-algorithm and ordered batch results.

Time is an integer tick. The engine completes the preceding tick, processes
same-time events in this order, checks preemption, dispatches if possible, and
executes one tick. At an MLFQ boost tick, the boost is applied immediately
before these queue insertions:

1. new arrivals ordered by PID;
2. I/O completions ordered by PID;
3. a process yielding due to quantum expiry or MLFQ demotion;
4. priority-aging update and eligible preemption;
5. dispatch and one unit of CPU, context-switch or idle time.

Ready-queue ties use earlier enqueue order and then smaller PID. A running
process is not displaced on an equal policy score. Context-switch ticks are
charged when dispatching a different PID from the last one run; the first
dispatch is free. Once a switch starts, its destination is fixed for its
duration. A dispatched process gets at least one useful tick before a
preemption check.

## Scheduling policies

- FCFS: first ready, first served; non-preemptive.
- SJF: non-preemptive, using either the exponential prediction or a clearly
  labelled future-burst oracle.
- SRTF: preemptive shortest remaining predicted time. The score is
  `max(tau - CPU time already used in this burst, 0)`; the oracle variant uses
  actual remaining time.
- Priority: preemptive or non-preemptive; lower numeric priority wins. Aging
  improves a ready process's effective priority by one per configured interval,
  down to zero, and dispatch resets it to its base priority.
- Round Robin: FIFO ready queue with configurable quantum; the quantum counts
  useful execution time, not context-switch time.
- MLFQ: 2-5 FIFO queues, with configured allotments in all but the last
  (FCFS) queue. A process accumulates allotment use across I/O, demotes when an
  allotment is consumed, can be preempted by a higher queue, and is moved to
  the top queue on a configured boost.

For SJF/SRTF predictions, each CPU burst completion updates
`tau_next = alpha * actual + (1 - alpha) * tau_previous`. The initial estimate
is `tau0`.

## Parallel comparisons

`sched_run_parallel()` chooses algorithms in stable enum order. Before starting
threads it deep-copies the workload and configuration into one job per
algorithm. Each pthread owns and mutates only its job's simulation state and
result. The caller joins every thread before reading results or writing output.
Results are transferred in fixed algorithm order, independent of thread
completion order.

## GUI, CLI and charts

The GUI never forks. It starts the CLI through `GSubprocess`, communicates
asynchronously so the window remains responsive, parses the JSON document and
updates its workload, timeline, process, comparison and tuning views. The CLI
can run without GTK and supports text, JSON and CSV output.

`chart_draw_gantt()` draws to a Cairo context without GTK-specific types. The
same renderer is used for on-screen timelines and PNGs produced by
`reportgen`, keeping chart semantics consistent.

## JSON schema (version 1)

The top-level document has `schema_version`, `mode`, `workload`, `config`,
`ipc_events` and `results`. Each result contains a summary, per-process
metrics, Gantt intervals, state transitions and (for prediction policies)
burst-prediction records. The following is the shape; arrays are abbreviated:

```json
{
  "schema_version": 1,
  "mode": "simulate",
  "workload": {
    "name": "mixed",
    "source": "workloads/mixed.txt",
    "process_count": 12,
    "processes": [
      {
        "pid": 1,
        "os_pid": 1234,
        "arrival": 0,
        "priority": 2,
        "bursts": [8, 3, 5]
      }
    ]
  },
  "config": {
    "cs": 1,
    "alpha": 0.5,
    "tau0": 10.0,
    "aging_interval": 5,
    "rr_quantum": 4,
    "mlfq_queues": 3,
    "mlfq_quanta": [4, 8, 0],
    "mlfq_boost": 100
  },
  "ipc_events": [
    {
      "workload_pid": 1,
      "os_pid": 1234,
      "spawn_us": 10,
      "record_us": 100,
      "reap_us": 120,
      "record_bytes": 272,
      "exit_code": 0,
      "signaled": false
    }
  ],
  "results": [
    {
      "alg_id": "fcfs",
      "name": "FCFS",
      "summary": {
        "first_arrival": 0,
        "last_completion": 50,
        "makespan": 50,
        "useful_time": 30,
        "overhead_time": 10,
        "idle_time": 10,
        "cs_count": 10,
        "avg_turnaround": 20.0,
        "avg_waiting": 10.0,
        "avg_response": 2.0,
        "max_waiting": 20,
        "throughput": 0.24,
        "cpu_util_pct": 60.0,
        "overhead_pct": 20.0,
        "idle_pct": 20.0,
        "has_pred_error": false,
        "mae_pred_error": null
      },
      "processes": [],
      "gantt": [
        {
          "kind": "cpu",
          "pid": 1,
          "start": 0,
          "end": 5,
          "queue": -1,
          "burst_idx": 0
        }
      ],
      "transitions": [],
      "predictions": []
    }
  ]
}
```

The sample numbers above illustrate field types and are not an expected
simulation result. In real Gantt records, `kind` is `cpu`, `cs` or `idle`;
intervals use inclusive `start` and exclusive `end`. See
`metrics/export_json.c` for the authoritative field list.

## Verification

Run `make`, `make test` and `make report` on Ubuntu. The tests include
deterministic generation, IPC/child cleanup, each algorithm, hand-calculated
reference values, randomized schedule invariants and chart/report generation.
`make asan` and `make tsan` build the sanitizer variants.
