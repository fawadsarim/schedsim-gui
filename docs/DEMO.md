# Five-minute demonstration

Run `bash scripts/demo.sh` from the project directory. It builds the
application, prints a headless hand-workload comparison, regenerates the
experiments, and opens the GUI.

Suggested walkthrough:

1. **0:00–0:40 — Workload:** select **Load sample**. Show the five process rows
   and burst lists. Edit an arrival/burst value, demonstrate inline validation,
   then restore or reload the sample.
2. **0:40–1:20 — Setup:** keep the default algorithms and settings. Point out
   the concise algorithm descriptions and the prediction/aging/quantum controls.
3. **1:20–2:10 — Run and Timeline:** run the simulation. Compare FCFS, SRTF,
   and RR lanes; hover a CPU/context-switch/idle block; use Fit, Step, Play, and
   Pause while observing the selected algorithm's ready queues and I/O set.
4. **2:10–3:00 — Processes:** show the state bars and exact state transition
   log; compare first execution, completion, turnaround, waiting, response, and
   burst prediction error.
5. **3:00–3:40 — Compare:** click a metric heading to sort. Explain the
   per-column best markers and grouped bars.
6. **3:40–4:20 — Tuning and report:** open the registered RR and MLFQ studies,
   point out the chosen configuration and the trade-offs in the generated
   table/report.
7. **4:20–5:00 — Export:** save raw JSON, both CSV tables, and PNG charts.

To run the GUI alone after building, use `./schedsim-gui`. For a fast automated
WSLg startup and end-to-end subprocess check, use `./schedsim-gui --smoke-test`.
