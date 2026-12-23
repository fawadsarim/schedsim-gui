# Hand calculation: five-process workload

This derivation uses the rules in `docs/DECISIONS.md` and the input in
`workloads/hand_calc.txt`. It is independent of simulator output; the
hard-coded reference values in `tests/test_hand_calc.c` compare the engine
against these calculations for FCFS, predicted SRTF and Round Robin.

## Input and settings

| PID | Arrival | Priority | CPU/I/O bursts | Total CPU | Total I/O |
|---:|---:|---:|---|---:|---:|
| 1 | 0 | 2 | 6, 4, 3 | 9 | 4 |
| 2 | 1 | 1 | 3, 5, 2 | 5 | 5 |
| 3 | 2 | 3 | 8 | 8 | 0 |
| 4 | 5 | 0 | 4, 2, 3 | 7 | 2 |
| 5 | 9 | 2 | 5 | 5 | 0 |
| **Total** | | | | **34** | **11** |

For all three schedules, `cs=1`; the first dispatch is free. SRTF uses
`alpha=0.5`, `tau0=10`. Round Robin uses `q=4`. Each schedule's makespan is
measured from the first arrival at tick 0 through the final completion. The
notation `CS->P2` means one context-switch tick for the incoming PID 2;
intervals are half-open.

For every process:

```text
turnaround = completion - arrival
waiting    = turnaround - total CPU - total I/O
response   = first execution - arrival
```

## FCFS

P1 starts at tick 0. Its first CPU burst ends at 6 and its I/O completes at 10.
P2, which arrived at 1, runs next after switch-in and completes its first CPU
burst at 10; its I/O completes at 15. P3 was already ready before P4 and P5,
so it runs at 11 after the switch. P4 runs at 20, then performs I/O from 24 to
26. P5 is ahead of the I/O-returned P4 and runs at 25. At tick 30 the ready
order is P1, P2, P4, so their final CPU bursts run in that order.

```text
[0,6) P1 | [6,7) CS->P2 | [7,10) P2 | [10,11) CS->P3 |
[11,19) P3 | [19,20) CS->P4 | [20,24) P4 | [24,25) CS->P5 |
[25,30) P5 | [30,31) CS->P1 | [31,34) P1 | [34,35) CS->P2 |
[35,37) P2 | [37,38) CS->P4 | [38,41) P4
```

The seven switches account for 7 overhead ticks. Useful CPU time is the sum of
the input CPU bursts, 34 ticks; there is no idle time. For example, P1 has
`TAT=34-0=34`, `waiting=34-9-4=21`, and `response=0-0=0`.

| PID | First execution | Completion | Turnaround | Waiting | Response |
|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 34 | 34 | 21 | 0 |
| 2 | 7 | 37 | 36 | 26 | 6 |
| 3 | 11 | 19 | 17 | 9 | 9 |
| 4 | 20 | 41 | 36 | 27 | 15 |
| 5 | 25 | 30 | 21 | 16 | 16 |
| **Average** | | | **28.80** | **19.80** | **9.20** |

`makespan=41`, `useful=34`, `overhead=7`, `idle=0`,
`CPU utilization=34/41=82.93%`, and `throughput=5/41=0.1220`.

## SRTF with exponential prediction

Initially each process has `tau=10`. At completion of each CPU burst, update:

```text
tau_next = 0.5 * actual_burst + 0.5 * tau_previous
```

At tick 10, P1 returns from I/O. Its first actual burst was 6, so its next
estimate is `0.5*6 + 0.5*10 = 8`; this is shorter than the other ready
processes' initial estimate of 10, so P1 runs after switch-in. Its second
actual burst of 3 then updates its estimate to 5.5.

At tick 15, P2 returns from I/O with estimate 6.5. P3 is dispatched at that
tick and gets its required first useful tick, ending at 16 with predicted
remaining time `10-1=9`. P2's estimate 6.5 is now smaller, so P3 is preempted
and the engine switches to P2. P2 completes its final burst at 19; P3, with
predicted remaining time 9, then wins over the other ready processes. When P4
returns from I/O at 34 its estimate is 7, less than P5's remaining estimate
of 9 after one tick, so P4 preempts P5.

The burst-prediction updates and absolute errors are:

| PID | CPU burst index | Actual | Estimate used | Absolute error | Next estimate |
|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 6 | 10.0 | 4.0 | 8.0 |
| 2 | 0 | 3 | 10.0 | 7.0 | 6.5 |
| 1 | 1 | 3 | 8.0 | 5.0 | 5.5 |
| 2 | 1 | 2 | 6.5 | 4.5 | 4.25 |
| 3 | 0 | 8 | 10.0 | 2.0 | 9.0 |
| 4 | 0 | 4 | 10.0 | 6.0 | 7.0 |
| 4 | 1 | 3 | 7.0 | 4.0 | 5.0 |
| 5 | 0 | 5 | 10.0 | 5.0 | 7.5 |

The error sum is 37.5 across 8 CPU bursts, so `MAE=37.5/8=4.6875`.

```text
[0,6) P1 | [6,7) CS->P2 | [7,10) P2 | [10,11) CS->P1 |
[11,14) P1 | [14,15) CS->P3 | [15,16) P3 | [16,17) CS->P2 |
[17,19) P2 | [19,20) CS->P3 | [20,27) P3 | [27,28) CS->P4 |
[28,32) P4 | [32,33) CS->P5 | [33,34) P5 | [34,35) CS->P4 |
[35,38) P4 | [38,39) CS->P5 | [39,43) P5
```

There are 9 switches, 34 useful ticks and no idle ticks; thus `makespan=43`
and `CPU utilization=34/43=79.07%`. The first execution and metric values are:

| PID | First execution | Completion | Turnaround | Waiting | Response |
|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 14 | 14 | 1 | 0 |
| 2 | 7 | 19 | 18 | 8 | 6 |
| 3 | 15 | 27 | 25 | 17 | 13 |
| 4 | 28 | 38 | 33 | 24 | 23 |
| 5 | 33 | 43 | 34 | 29 | 24 |
| **Average** | | | **24.80** | **15.80** | **13.20** |

## Round Robin (`q=4`)

P1 uses its first four ticks, so it is requeued with two ticks left in its
first CPU burst. P2 runs for its full 3-tick burst and enters I/O. P3 consumes
one quantum and is requeued with four ticks left. At tick 13, P2's I/O
completion is enqueued before P3's quantum-expired requeue; P1 is ahead of
both and is selected. Arrivals and later I/O completions join the tail in
timestamp order. Each switch consumes one tick and does not use a quantum.

```text
[0,4) P1 | [4,5) CS->P2 | [5,8) P2 | [8,9) CS->P3 |
[9,13) P3 | [13,14) CS->P1 | [14,16) P1 | [16,17) CS->P4 |
[17,21) P4 | [21,22) CS->P5 | [22,26) P5 | [26,27) CS->P2 |
[27,29) P2 | [29,30) CS->P3 | [30,34) P3 | [34,35) CS->P1 |
[35,38) P1 | [38,39) CS->P4 | [39,42) P4 | [42,43) CS->P5 |
[43,44) P5
```

There are 10 switches, 34 useful ticks and no idle ticks. `makespan=44`,
`CPU utilization=34/44=77.27%`, and `throughput=5/44=0.1136`.

| PID | First execution | Completion | Turnaround | Waiting | Response |
|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 38 | 38 | 25 | 0 |
| 2 | 5 | 29 | 28 | 18 | 4 |
| 3 | 9 | 34 | 32 | 24 | 7 |
| 4 | 17 | 42 | 37 | 28 | 12 |
| 5 | 22 | 44 | 35 | 30 | 13 |
| **Average** | | | **34.00** | **25.00** | **7.20** |

## Automated comparison

`make test` runs `tests/test_hand_calc.c`, which checks each per-process first
execution, completion, turnaround, waiting and response value shown above,
along with makespan, useful/overhead/idle time, switch count, averages, maximum
waiting and SRTF prediction MAE. The test compares these independent reference
values to the engine and fails on any mismatch.
