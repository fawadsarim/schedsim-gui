# Results report

This is the human-readable entry point for the project report. The detailed
report, including all generated Gantt charts, comparison tables, study tables,
and graphs, is [generated at `reports/REPORT.md`](../reports/REPORT.md) by
`make report`. That generated file is the canonical source for numeric results;
do not copy or hand-edit its values here.

## Workloads and method

| Workload | Process count | Seed |
|---|---:|---:|
| CPU-bound | 12 | 1001 |
| I/O-bound | 12 | 2002 |
| Mixed | 12 | 3003 |
| Starvation | 8 | 4004 |
| Hand verification | 5 | fixed |

Each algorithm receives the same workload data. Scheduling uses integer ticks,
default context-switch cost 1, and the settings recorded in
[`DECISIONS.md`](DECISIONS.md). The simulator reports waiting, turnaround,
response, maximum waiting, makespan, throughput, useful CPU utilization,
context-switch overhead and (for predicted SJF/SRTF) burst prediction error.
The [hand-calculation document](HAND_CALCULATION.md) independently derives
FCFS, predicted SRTF and RR values for the five-process sample.

The generated report includes the per-algorithm tables and Gantt charts for
each standard workload. For a quick visual reference:

- [Mixed workload Gantt chart](../reports/mixed-gantt.png)
- [Mixed workload comparison chart](../reports/mixed-comparison.png)

## Tuning studies and trade-offs

The RR sweep evaluates quantum 1 through 20 on all three standard workloads.
Its selection rule minimizes the equally weighted normalized sum of mean
turnaround and response, with fewer total switches as the tie-breaker.
The current result selects **quantum 1** (score 2.775368), narrowly ahead of
quantum 2 (2.778851). Quantum 1 improves response (9.417 versus 13.556), but
has higher mean turnaround (716.361 versus 540.417) and nearly twice as many
context switches (1390 versus 722). It is the rule's winner, not a universal
best choice.

The MLFQ comparison tests 2-5 queues. The rule selects **4 queues** with
quanta `2,4,8,0` (score 2.096228). Against 3 queues (`4,8,0`), 4 queues have
lower mean response (4.611 versus 13.639), higher mean turnaround (483.528
versus 448.194), and more switches (463 versus 333). Five queues have the same
mean response but slightly higher turnaround and one additional switch.

- [RR study graph](../reports/rr-study.png)
- [MLFQ study graph](../reports/mlfq-study.png)
- [Full generated comparison and study data](../reports/REPORT.md)

## Limitations

I/O devices are unlimited, so I/O bursts do not contend for a device. The
simulator models discrete virtual time rather than wall-clock performance.
Oracle SJF/SRTF use future burst lengths and are comparison bounds, not
implementable prediction policies. Results depend on the supplied synthetic
workloads and settings; they are not universal rankings.
