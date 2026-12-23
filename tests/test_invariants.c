#include "common.h"
#include "runner.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond, msg) do {                                             \
    checks++;                                                             \
    if (!(cond)) {                                                        \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
        failures++;                                                       \
    }                                                                     \
} while (0)

static void verify_result_invariants(const Workload *wl, const SimConfig *cfg, const AlgResult *r) {
    CHECK(r->proc_count == wl->count, "proc_count matches");
    CHECK(r->makespan == r->last_completion - r->first_arrival, "makespan matches bounds");
    CHECK(r->useful_time + r->overhead_time + r->idle_time == r->makespan,
          "useful + overhead + idle == makespan");
    CHECK(r->overhead_time == r->cs_count * cfg->cs, "overhead == cs_count * cs");

    /* Verify non-overlapping contiguous Gantt covering [first_arrival, last_completion) */
    int32_t expected_start = r->first_arrival;
    int32_t seg_useful = 0, seg_ovh = 0, seg_idle = 0;
    for (size_t i = 0; i < r->seg_count; i++) {
        const GanttSeg *s = &r->segments[i];
        CHECK(s->end > s->start, "segment has positive duration");
        CHECK(s->start == expected_start, "contiguous non-overlapping segments");
        expected_start = s->end;
        int32_t d = s->end - s->start;
        if (s->kind == SEG_CPU) seg_useful += d;
        else if (s->kind == SEG_CS) seg_ovh += d;
        else seg_idle += d;
    }
    CHECK(expected_start == r->last_completion, "gantt ends at last_completion");
    CHECK(seg_useful == r->useful_time && seg_ovh == r->overhead_time && seg_idle == r->idle_time,
          "gantt totals match summary totals");

    /* Verify every process executed all its CPU bursts completely */
    int32_t sum_cpu = 0;
    for (size_t i = 0; i < wl->count; i++) {
        const WorkerRecord *rec = &wl->procs[i];
        int32_t rec_cpu = 0, rec_io = 0;
        for (int32_t b = 0; b < rec->burst_count; b++) {
            if ((b % 2) == 0) rec_cpu += rec->bursts[b];
            else rec_io += rec->bursts[b];
        }
        sum_cpu += rec_cpu;

        int32_t gantt_cpu = 0;
        for (size_t s = 0; s < r->seg_count; s++) {
            if (r->segments[s].kind == SEG_CPU && r->segments[s].pid == rec->workload_pid) {
                gantt_cpu += r->segments[s].end - r->segments[s].start;
            }
        }
        CHECK(gantt_cpu == rec_cpu, "all CPU burst ticks executed in Gantt");

        const ProcMetrics *m = NULL;
        for (size_t k = 0; k < r->proc_count; k++) {
            if (r->proc_metrics[k].pid == rec->workload_pid) { m = &r->proc_metrics[k]; break; }
        }
        CHECK(m != NULL, "metrics entry exists");
        if (m) {
            CHECK(m->total_cpu == rec_cpu && m->total_io == rec_io, "totals match workload");
            CHECK(m->first_exec >= m->arrival, "first_exec >= arrival");
            CHECK(m->completion >= m->first_exec + rec_cpu, "completion feasible");
            CHECK(m->turnaround == m->completion - m->arrival, "TAT formula");
            CHECK(m->waiting == m->turnaround - m->total_cpu - m->total_io, "Waiting formula");
            CHECK(m->waiting >= 0, "waiting >= 0");
            CHECK(m->response == m->first_exec - m->arrival, "Response formula");
            CHECK(m->response >= 0, "response >= 0");
        }
    }
    CHECK(r->useful_time == sum_cpu, "useful_time == sum of all CPU bursts");
}

int main(void) {
    Rng rng;
    rng_seed(&rng, 20261223ULL);
    const int num_workloads = 220;

    for (int w = 0; w < num_workloads; w++) {
        Workload wl;
        memset(&wl, 0, sizeof(wl));
        snprintf(wl.name, sizeof(wl.name), "rand_%d", w);
        snprintf(wl.source, sizeof(wl.source), "<random>");
        wl.count = (size_t)rng_range(&rng, 2, 14);
        wl.procs = xcalloc(wl.count, sizeof(WorkerRecord));

        for (size_t i = 0; i < wl.count; i++) {
            WorkerRecord *r = &wl.procs[i];
            r->workload_pid = (int32_t)(i + 1);
            r->arrival = rng_range(&rng, 0, 20);
            r->priority = rng_range(&rng, 0, 8);
            int cb = rng_range(&rng, 1, 5);
            int idx = 0;
            for (int b = 0; b < cb; b++) {
                r->bursts[idx++] = rng_range(&rng, 1, 12);
                if (b + 1 < cb) {
                    r->bursts[idx++] = rng_range(&rng, 1, 10);
                }
            }
            r->burst_count = idx;
        }

        SimConfig cfg;
        sim_config_default(&cfg);
        cfg.cs = rng_range(&rng, 0, 3);
        cfg.alpha = (double)rng_range(&rng, 0, 10) / 10.0;
        cfg.tau0 = (double)rng_range(&rng, 1, 20);
        cfg.aging_interval = rng_range(&rng, 0, 10);
        cfg.rr_quantum = rng_range(&rng, 1, 10);
        cfg.mlfq_queues = rng_range(&rng, 2, 5);
        for (int q = 0; q < cfg.mlfq_queues - 1; q++) {
            cfg.mlfq_quanta[q] = (1 << (q + 1));
        }
        cfg.mlfq_quanta[cfg.mlfq_queues - 1] = 0;
        cfg.mlfq_boost = (w % 4 == 0) ? 0 : rng_range(&rng, 15, 60);

        SimBatch b1, b2;
        char err[256] = {0};
        CHECK(sched_run_parallel(&wl, &cfg, &b1, err, sizeof(err)) == 0, err);
        CHECK(sched_run_parallel(&wl, &cfg, &b2, err, sizeof(err)) == 0, err);
        CHECK(b1.count == ALG_COUNT && b2.count == ALG_COUNT, "all 9 algs executed");

        for (size_t a = 0; a < b1.count; a++) {
            verify_result_invariants(&wl, &cfg, &b1.results[a]);
            /* Determinism check: parallel run 1 == parallel run 2 */
            CHECK(b1.results[a].alg == b2.results[a].alg, "fixed output order");
            CHECK(b1.results[a].makespan == b2.results[a].makespan, "deterministic makespan");
            CHECK(fabs(b1.results[a].avg_waiting - b2.results[a].avg_waiting) < 1e-12,
                  "deterministic avg_waiting");
        }

        sim_batch_free(&b1);
        sim_batch_free(&b2);
        workload_free(&wl);
    }

    printf("test_invariants: %d random workloads x 9 algs, %d checks, %d failed\n",
           num_workloads, checks, failures);
    return failures == 0 ? 0 : 1;
}
