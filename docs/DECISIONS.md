# Design Decisions (`docs/DECISIONS.md`)

All design choices, ambiguity resolutions, and pre-registered experiment rules are recorded here.

---

## D-01: Cross-compatibility (Ubuntu 22.04 WSL & Ubuntu 24.04 target)
- Development and CI run inside WSL `Ubuntu-22.04` (GTK `4.6.9`, libadwaita `1.1.7`, json-glib `1.6.6`, cairo `1.16.0`, valgrind `3.18.1`).
- Target deployment is Ubuntu `24.04` (GTK `4.14.x`, libadwaita `1.5.x`).
- GUI code sticks to APIs available since GTK `4.6` / libadwaita `1.1` (e.g., `GtkPaned` / `GtkBox`, `AdwApplicationWindow`, `AdwHeaderBar`, `AdwViewStack` / `GtkStack`), guarding newer APIs with `GTK_CHECK_VERSION` / `ADW_CHECK_VERSION` so `-Wall -Wextra -Wpedantic -Werror` succeeds cleanly on both releases.

## D-02: Strict compiler flags and sanitizer builds
- Default flags: `-std=c11 -D_GNU_SOURCE -Wall -Wextra -Wpedantic -Werror -O2 -g`.
- `make asan`: builds with `-fsanitize=address,undefined -fno-omit-frame-pointer -O1 -g`.
- `make tsan`: builds with `-fsanitize=thread -fno-omit-frame-pointer -O1 -g`.
- Separate object directories (`build/rel/`, `build/asan/`, `build/tsan/`) avoid stale object mismatches.

## D-03: Fixed-size IPC struct (`WorkerRecord`) and `MAX_BURSTS`
- `MAX_BURSTS = 63` (up to 32 CPU bursts + 31 I/O bursts, odd count).
- `WorkerRecord` uses fixed-width `int32_t` fields only: `workload_pid`, `os_pid`, `arrival`, `priority`, `burst_count`, `bursts[MAX_BURSTS]`.
- Size = `272 bytes`, enforced at compile time via `_Static_assert(sizeof(WorkerRecord) <= 512 && sizeof(WorkerRecord) <= PIPE_BUF, ...)`, guaranteeing atomic concurrent pipe writes on Linux (`PIPE_BUF = 4096`) and every POSIX platform (`_POSIX_PIPE_BUF = 512`).
- Burst data is passed from parent (`schedsim`) to `worker` via `argv` (`pid`, `arrival`, `priority`, comma-separated bursts, write-FD number) to eliminate extra pipe deadlocks and FD leaks.

## D-04: Context switch rules & idle gaps
- Context switch cost `cs` (default `1`, may be `0`) is charged when dispatching a process whose `workload_pid != last_pid_that_ran`.
- The very first dispatch of the simulation is free (`last_pid_that_ran == -1`).
- If the CPU goes idle and the **same** process that ran before the idle gap is dispatched again (`pid == last_pid_that_ran`), **no** context switch cost is charged.
- A context switch `[t, t+cs)` is **non-interruptible**: once switching to `P` begins at `t`, it finishes at `t+cs`. Any arrivals or I/O completions during `[t, t+cs)` are enqueued at their exact timestamp and become eligible after `P` completes at least 1 useful CPU tick.
- During `[t, t+cs)`, `P`'s burst remaining and RR/MLFQ quantum do **not** decrement.

## D-05: Metrics definitions & time accounting
- `first_exec` = start tick of the process's first **useful CPU tick** (after any initial switch-in overhead).
- `turnaround = completion - arrival`.
- `waiting = turnaround - total_cpu - total_io` (explicitly includes switch-in overhead incurred while waiting to run).
- `response = first_exec - arrival`.
- `makespan = last_completion - first_arrival`.
- `idle_time` counts idle CPU ticks strictly inside `[first_arrival, last_completion)`.
- Hard invariant asserted for every algorithm run: `useful_time + overhead_time + idle_time == makespan`.

## D-06: Tie-breaking and same-instant event order
At every discrete tick `t`, events are applied in this strict order:
1. Complete ongoing useful tick `[t-1, t)` (update burst remaining, MLFQ allotment, RR quantum, burst completion -> I/O or Terminated).
2. Complete ongoing context switch if `t == cs_end`.
3. **MLFQ only:** If `mlfq_boost > 0 && t > 0 && t % mlfq_boost == 0`, boost all non-terminated processes to queue 0 with full allotment `Q[0]` (ready processes appended in order of prior level then ready-queue order; waiting processes keep remaining I/O and enter Q0 on I/O completion).
4. Enqueue new arrivals with `arrival == t`, sorted by ascending `workload_pid`.
5. Enqueue I/O completions with `io_complete_time == t`, sorted by ascending `workload_pid`.
6. Update priority aging for ready processes (if `aging_interval > 0`): `eff_prio = max(0, base_prio - (t - ready_enter_time) / aging_interval)`.
7. Handle quantum expiry (RR / MLFQ) or preemption (SRTF / Preemptive Priority / MLFQ). Preemption is checked **only** if the running process has completed at least `1` useful tick since its most recent dispatch (`run_since_dispatch >= 1`).
8. If CPU is free and ready queue is non-empty, dispatch the best candidate (charging `cs` if `cand->pid != last_pid && last_pid != -1`).
9. Otherwise, record an idle tick (if `t >= first_arrival`).

Tie-breaker between competing candidates:
1. Currently running process keeps the CPU (strictly better criterion required to preempt).
2. Earlier `ready_seq` (ready-queue entry sequence number).
3. Smaller `workload_pid`.

## D-07: Burst prediction (`tau`) for SJF and SRTF
- Stored as IEEE-754 `double`.
- First CPU burst uses `tau_0 = config.tau0` (default `10.0`).
- Updated **only** upon full completion of a CPU burst: `tau_next = alpha * t_actual + (1 - alpha) * tau_prev`.
- SRTF (predicted) compares `max(tau - cpu_used_in_current_burst, 0.0)`.
- Oracle variants (`sjf_oracle`, `srtf_oracle`) compare actual remaining time of the current CPU burst and are clearly labelled `"actual burst (oracle)"`.
- Mean absolute error (`MAE`) averages `|tau_predicted - t_actual|` across all completed CPU bursts.

## D-08: Priority aging
- Lower integer = higher priority.
- Effective priority is `max(0, base_prio - (t - ready_enter_time) / A)` when `A > 0` (default `5`).
- `ready_enter_time` is recorded when entering `READY`; `eff_prio` resets to `base_prio` upon dispatch to `RUNNING`.
- In Preemptive Priority, if an aged ready process reaches strictly higher effective priority (lower number) than the running process (with `run_since_dispatch >= 1`), it preempts the running process immediately at tick `t`.
- **Verified emergent trade-off (`starvation.txt`):** In non-preemptive priority, aging lowers PID 2's wait (`78 -> 61`, `max_wait 78 -> 71`, `cs 7 -> 7`). In preemptive priority, reset-on-dispatch strictly implements the rule and changes PID 2's first execution from tick `82` to `53` (response `81 -> 52`); once dispatched its priority resets to `9/10`, so after 1 tick it is immediately preempted again (`cs 10 -> 29`, `wait 81 -> 100`). This real thrashing phenomenon is preserved verbatim and analyzed in `docs/REPORT.md`.

## D-09: MLFQ mechanics
- Supports `2` to `5` queues (`0` = highest). Default: `3` queues with quanta `4, 8, FCFS` (`mlfq_quanta = {4, 8, 0}`).
- New processes enter queue `0` with full allotment `Q[0]`.
- CPU time used at level `k` (`mlfq_used`) **accumulates across I/O**; when `mlfq_used == Q[k]` (and `k < mlfq_queues - 1`), the process is demoted to queue `k + 1` with `mlfq_used = 0`.
- The lowest queue (`k = mlfq_queues - 1`) is FCFS with no demotion.
- A higher queue preempts a lower one (after `>= 1` useful tick); the preempted process returns to the **front** of its queue keeping its remaining allotment (`mlfq_used` unchanged).
- Note on I/O return: a process returning from I/O enters the back of its current queue `mlfq_level` with its accumulated `mlfq_used` preserved (unless a boost occurred while it was waiting, which resets it to queue `0`, `mlfq_used = 0`).

## D-10: Pre-registered selection rule for RR & MLFQ studies
> Recorded **before** running either study. Applied verbatim regardless of outcome.

- **RR study:** sweep quantum `q = 1..20` across all 3 standard workloads (`cpu_bound`, `io_bound`, `mixed`) with `cs = 1`.
- **MLFQ study:** compare 4 configurations across all 3 standard workloads with `cs = 1`, `boost = 100`:
  - 2 queues: `Q = [4, FCFS]`
  - 3 queues: `Q = [4, 8, FCFS]`
  - 4 queues: `Q = [2, 4, 8, FCFS]`
  - 5 queues: `Q = [2, 4, 8, 16, FCFS]`
- **Metric per candidate (across the 3 workloads):**
  - Compute `M_tat(c)` = mean of `avg_turnaround` across `{cpu_bound, io_bound, mixed}`.
  - Compute `M_resp(c)` = mean of `avg_response` across `{cpu_bound, io_bound, mixed}`.
  - Let `best_tat = min_c M_tat(c)` and `best_resp = min_c M_resp(c)`.
  - **Objective score (lower is better):**
    `score(c) = (M_tat(c) / best_tat) + (M_resp(c) / best_resp)`
- **Tie-breaker:** fewer total context switches across the 3 workloads, then smaller quantum (RR) / fewer queues (MLFQ).
- Per-workload winners using the same formula are also reported to highlight trade-offs.

## D-11: Deterministic PRNG and fixed workload seeds
- `workgen` uses SplitMix64 with zero platform-dependent `rand()` calls, so identical seeds always generate byte-for-byte identical files with no timestamps in output.
- Fixed seeds: `cpu_bound = 1001`, `io_bound = 2002`, `mixed = 3003`, `starvation = 4004`, `hand_calc = fixed`.

## D-12: GUI process model & chart sharing
- `schedsim-gui` contains zero scheduling logic and never calls bare `fork()`; it invokes `schedsim` asynchronously via `GSubprocess` (`g_subprocess_communicate_utf8_async`) and parses JSON via `json-glib`.
- `charts/` depends only on Cairo (`libcairo2`) and `common/`/`metrics/`, never GTK, so `make report` PNGs and GUI live views share identical drawing code.

## D-13: Accepted GUI layout and interaction
- The approved desktop design uses an Adwaita window with a `GtkStackSidebar` for Workload, Setup, Timeline, Processes, Compare, Tuning, and Export.
- Workloads are edited as table rows backed by the canonical plain-text format and validated through the same parser as the CLI. PID and arrival/priority/burst values stay editable; each row supports duplication and deletion.
- Asynchronous generation snapshots the current table and only applies its result if the rows remain unchanged; edits made while generation runs are preserved, and the user is told to regenerate if they want to replace them.
- Gantt lanes use a shared time axis and Cairo renderer. Playback is user-controlled (Play/Pause/Step), the cursor status is selectable by algorithm, and block hover reports the segment interval and type.
- The UI follows the system light/dark preference, uses an Okabe-Ito-derived PID palette, and relies on user-triggered playback rather than automatic motion.

## D-14: Report generation uses the production engine
- `reportgen` loads the committed workloads, runs `sched_run_parallel` for the main comparisons, and runs each RR/MLFQ candidate with `sched_run_single`; it does not contain a second scheduler implementation.
- Study CSVs, PNGs, and `docs/REPORT.md` are regenerated by `make report`. GUI and report images call the same Cairo drawing functions in `charts/`.
