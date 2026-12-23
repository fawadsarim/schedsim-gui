# Hand Calculation Verification (`docs/HAND_CALCULATION.md`)

Derived step-by-step **directly from the rules in Section 5** for `workloads/hand_calc.txt`.
Verified automatically by `tests/test_hand_calc.c`.

## Workload (`workloads/hand_calc.txt`)

| PID | Arrival | Priority | Bursts (`CPU, IO, CPU, ...`) | Total CPU | Total IO |
|---:|---:|---:|---|---:|---:|
| 1 | 0 | 2 | `6, 4, 3` | 9 | 4 |
| 2 | 1 | 1 | `3, 5, 2` | 5 | 5 |
| 3 | 2 | 3 | `8` | 8 | 0 |
| 4 | 5 | 0 | `4, 2, 3` | 7 | 2 |
| 5 | 9 | 2 | `5` | 5 | 0 |

Settings: `cs = 1`, `alpha = 0.5`, `tau0 = 10.0`, `rr_quantum = 4`.

Rules applied:
- First dispatch is free (`last_pid = -1`). Switching to a different PID incurs `cs = 1` (non-interruptible).
- Same-instant event order: new arrivals (by PID), then I/O completions (by PID), then preempted/quantum-expired process.
- Running process keeps CPU on ties, and runs at least `1` useful tick before preemption is checked.
- `waiting = turnaround - total_cpu - total_io` (includes switch-in overhead).
- `response = first_useful_exec - arrival`.

---

## 1. FCFS (`cs = 1`)

### Timeline
- `[0, 6)`: **P1** CPU1 (first dispatch free; P2 arrives at 1, P3 at 2, P4 at 5)
- `[6, 7)`: **CS -> P2** (P1 enters I/O `[6, 10)`)
- `[7, 10)`: **P2** CPU1 (P5 arrives at 9)
- `[10, 11)`: **CS -> P3** (P2 enters I/O `[10, 15)`; P1 I/O completes at 10 -> RQ `[P3, P4, P5, P1]`)
- `[11, 19)`: **P3** CPU1 -> **Terminates at 19** (P2 I/O completes at 15 -> RQ `[P4, P5, P1, P2]`)
- `[19, 20)`: **CS -> P4**
- `[20, 24)`: **P4** CPU1 (enters I/O `[24, 26)`)
- `[24, 25)`: **CS -> P5**
- `[25, 30)`: **P5** CPU1 -> **Terminates at 30** (P4 I/O completes at 26 -> RQ `[P1, P2, P4]`)
- `[30, 31)`: **CS -> P1**
- `[31, 34)`: **P1** CPU2 -> **Terminates at 34**
- `[34, 35)`: **CS -> P2**
- `[35, 37)`: **P2** CPU2 -> **Terminates at 37**
- `[37, 38)`: **CS -> P4**
- `[38, 41)`: **P4** CPU2 -> **Terminates at 41**

### Metrics
| PID | FirstExec | Completion | Turnaround | Waiting | Response |
|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 34 | 34 | 21 | 0 |
| 2 | 7 | 37 | 36 | 26 | 6 |
| 3 | 11 | 19 | 17 | 9 | 9 |
| 4 | 20 | 41 | 36 | 27 | 15 |
| 5 | 25 | 30 | 21 | 16 | 16 |

- `makespan = 41`, `useful = 34`, `overhead = 7` (`cs_count = 7`), `idle = 0` (`34 + 7 + 0 = 41`)
- `avg_turnaround = 144 / 5 = 28.8`
- `avg_waiting = 99 / 5 = 19.8` (`max_waiting = 27`)
- `avg_response = 46 / 5 = 9.2`

---

## 2. SRTF (Predicted, `alpha = 0.5`, `tau0 = 10.0`, `cs = 1`)

### Timeline
- `[0, 6)`: **P1** CPU1 (`tau=10`; at t=1/2/5 P2/P3/P4 arrive with `tau=10 > rem_pred`). Completes CPU1: `actual=6, pred=10, err=4, tau_next=8.0`. P1 -> I/O `[6, 10)`.
- `[6, 7)`: **CS -> P2** (RQ `[P2(10), P3(10), P4(10)]`, tie -> earliest arrival P2)
- `[7, 10)`: **P2** CPU1 (P5 arrives at 9 with `tau=10`). Completes CPU1: `actual=3, pred=10, err=7, tau_next=6.5`. P2 -> I/O `[10, 15)`.
- `[10, 11)`: **CS -> P1** (P1 I/O completes at 10 with `tau=8.0` < `10.0`)
- `[11, 14)`: **P1** CPU2 -> **Terminates at 14** (`actual=3, pred=8.0, err=5.0, tau_next=5.5`)
- `[14, 15)`: **CS -> P3** (RQ `[P3(10), P4(10), P5(10)]`, earliest P3)
- `[15, 16)`: **P3** CPU1 runs mandatory 1 tick (`rem_pred = 9.0`). P2 returned from I/O at `t=15` with `tau = 6.5 < 9.0` -> preempts P3 at `t=16`!
- `[16, 17)`: **CS -> P2**
- `[17, 19)`: **P2** CPU2 -> **Terminates at 19** (`actual=2, pred=6.5, err=4.5, tau_next=4.25`)
- `[19, 20)`: **CS -> P3** (RQ `[P4(10), P5(10), P3(9.0)]`, best P3)
- `[20, 27)`: **P3** CPU1 remaining 7 ticks -> **Terminates at 27** (`actual=8, pred=10.0, err=2.0, tau_next=9.0`)
- `[27, 28)`: **CS -> P4** (tie between P4(10) and P5(10) -> earliest P4)
- `[28, 32)`: **P4** CPU1. Completes CPU1: `actual=4, pred=10.0, err=6.0, tau_next=7.0`. P4 -> I/O `[32, 34)`.
- `[32, 33)`: **CS -> P5**
- `[33, 34)`: **P5** CPU1 runs 1 tick (`rem_pred = 9.0`). P4 returned from I/O at `t=34` with `tau = 7.0 < 9.0` -> preempts P5 at `t=34`!
- `[34, 35)`: **CS -> P4**
- `[35, 38)`: **P4** CPU2 -> **Terminates at 38** (`actual=3, pred=7.0, err=4.0, tau_next=5.0`)
- `[38, 39)`: **CS -> P5**
- `[39, 43)`: **P5** CPU1 remaining 4 ticks -> **Terminates at 43** (`actual=5, pred=10.0, err=5.0, tau_next=7.5`)

### Metrics
| PID | FirstExec | Completion | Turnaround | Waiting | Response |
|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 14 | 14 | 1 | 0 |
| 2 | 7 | 19 | 18 | 8 | 6 |
| 3 | 15 | 27 | 25 | 17 | 13 |
| 4 | 28 | 38 | 33 | 24 | 23 |
| 5 | 33 | 43 | 34 | 29 | 24 |

- `makespan = 43`, `useful = 34`, `overhead = 9` (`cs_count = 9`), `idle = 0` (`34 + 9 + 0 = 43`)
- `avg_turnaround = 124 / 5 = 24.8`
- `avg_waiting = 79 / 5 = 15.8` (`max_waiting = 29`)
- `avg_response = 66 / 5 = 13.2`
- `MAE = (4.0 + 7.0 + 5.0 + 4.5 + 2.0 + 6.0 + 4.0 + 5.0) / 8 = 37.5 / 8 = 4.6875`

---

## 3. Round Robin (`quantum = 4`, `cs = 1`)

### Timeline
- `[0, 4)`: **P1** CPU1 (`rem=2`; P2 arrives at 1, P3 at 2; at `t=4` P1 yields -> RQ `[P2, P3, P1]`)
- `[4, 5)`: **CS -> P2**
- `[5, 8)`: **P2** CPU1 finishes (P4 arrives at 5 -> RQ `[P3, P1, P4]`). P2 -> I/O `[8, 13)`.
- `[8, 9)`: **CS -> P3**
- `[9, 13)`: **P3** CPU1 (`rem=4`; P5 arrives at 9 -> RQ `[P1, P4, P5]`).
  At `t=13`, P2 completes I/O AND P3's quantum expires. By Section 5 ordering (I/O completions before preempted/yielded): RQ becomes `[P1, P4, P5, P2, P3]`.
- `[13, 14)`: **CS -> P1**
- `[14, 16)`: **P1** CPU1 finishes -> I/O `[16, 20)`.
- `[16, 17)`: **CS -> P4**
- `[17, 21)`: **P4** CPU1 finishes (P1 I/O done at 20 -> RQ `[P5, P2, P3, P1]`). P4 -> I/O `[21, 23)`.
- `[21, 22)`: **CS -> P5**
- `[22, 26)`: **P5** CPU1 (`rem=1`; P4 I/O done at 23 -> RQ `[P2, P3, P1, P4]`; P5 yields at 26 -> RQ `[P2, P3, P1, P4, P5]`).
- `[26, 27)`: **CS -> P2**
- `[27, 29)`: **P2** CPU2 -> **Terminates at 29**
- `[29, 30)`: **CS -> P3**
- `[30, 34)`: **P3** CPU1 -> **Terminates at 34**
- `[34, 35)`: **CS -> P1**
- `[35, 38)`: **P1** CPU2 -> **Terminates at 38**
- `[38, 39)`: **CS -> P4**
- `[39, 42)`: **P4** CPU2 -> **Terminates at 42**
- `[42, 43)`: **CS -> P5**
- `[43, 44)`: **P5** CPU1 -> **Terminates at 44**

### Metrics
| PID | FirstExec | Completion | Turnaround | Waiting | Response |
|---:|---:|---:|---:|---:|---:|
| 1 | 0 | 38 | 38 | 25 | 0 |
| 2 | 5 | 29 | 28 | 18 | 4 |
| 3 | 9 | 34 | 32 | 24 | 7 |
| 4 | 17 | 42 | 37 | 28 | 12 |
| 5 | 22 | 44 | 35 | 30 | 13 |

- `makespan = 44`, `useful = 34`, `overhead = 10` (`cs_count = 10`), `idle = 0` (`34 + 10 + 0 = 44`)
- `avg_turnaround = 170 / 5 = 34.0`
- `avg_waiting = 125 / 5 = 25.0` (`max_waiting = 30`)
- `avg_response = 36 / 5 = 7.2`
