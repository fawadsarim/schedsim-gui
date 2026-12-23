#include "common.h"
#include "engine.h"
#include "workload_io.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failures = 0;
static int tests_run = 0;

#define CHECK(cond, msg) do {                                             \
    tests_run++;                                                          \
    if (!(cond)) {                                                        \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
        failures++;                                                       \
    }                                                                     \
} while (0)

#define CHECK_EQ_INT(got, exp, msg) do {                                  \
    tests_run++;                                                          \
    if ((got) != (exp)) {                                                 \
        fprintf(stderr, "[FAIL] %s:%d: %s (got %d, expected %d)\n",       \
                __FILE__, __LINE__, (msg), (int)(got), (int)(exp));       \
        failures++;                                                       \
    }                                                                     \
} while (0)

#define CHECK_EQ_DBL(got, exp, msg) do {                                  \
    tests_run++;                                                          \
    if (fabs((got) - (exp)) > 1e-6) {                                     \
        fprintf(stderr, "[FAIL] %s:%d: %s (got %.6f, expected %.6f)\n",   \
                __FILE__, __LINE__, (msg), (double)(got), (double)(exp)); \
        failures++;                                                       \
    }                                                                     \
} while (0)

static const ProcMetrics *find_pm(const AlgResult *r, int32_t pid) {
    for (size_t i = 0; i < r->proc_count; i++) {
        if (r->proc_metrics[i].pid == pid) return &r->proc_metrics[i];
    }
    return NULL;
}

typedef struct {
    int32_t pid, first_exec, completion, tat, wait, resp;
} ExpProc;

static void verify_proc_table(const AlgResult *r, const ExpProc exp[5], const char *tag) {
    for (int i = 0; i < 5; i++) {
        const ProcMetrics *m = find_pm(r, exp[i].pid);
        CHECK(m != NULL, tag);
        if (!m) continue;
        CHECK_EQ_INT(m->first_exec, exp[i].first_exec, tag);
        CHECK_EQ_INT(m->completion, exp[i].completion, tag);
        CHECK_EQ_INT(m->turnaround, exp[i].tat, tag);
        CHECK_EQ_INT(m->waiting,    exp[i].wait, tag);
        CHECK_EQ_INT(m->response,   exp[i].resp, tag);
    }
}

int main(void) {
    Workload wl;
    char err[256] = {0};
    CHECK(workload_load_file("workloads/hand_calc.txt", &wl, err, sizeof(err)) == 0, err);

    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 1;
    cfg.alpha = 0.5;
    cfg.tau0 = 10.0;
    cfg.rr_quantum = 4;

    /* 1. FCFS */
    AlgResult fcfs;
    CHECK(sched_run_single(&wl, &cfg, ALG_FCFS, &fcfs, err, sizeof(err)) == 0, err);
    const ExpProc fcfs_exp[5] = {
        { 1,  0, 34, 34, 21,  0 },
        { 2,  7, 37, 36, 26,  6 },
        { 3, 11, 19, 17,  9,  9 },
        { 4, 20, 41, 36, 27, 15 },
        { 5, 25, 30, 21, 16, 16 }
    };
    verify_proc_table(&fcfs, fcfs_exp, "FCFS proc");
    CHECK_EQ_INT(fcfs.makespan, 41, "FCFS makespan");
    CHECK_EQ_INT(fcfs.useful_time, 34, "FCFS useful");
    CHECK_EQ_INT(fcfs.overhead_time, 7, "FCFS overhead");
    CHECK_EQ_INT(fcfs.idle_time, 0, "FCFS idle");
    CHECK_EQ_INT(fcfs.cs_count, 7, "FCFS cs_count");
    CHECK_EQ_DBL(fcfs.avg_turnaround, 28.8, "FCFS avg_tat");
    CHECK_EQ_DBL(fcfs.avg_waiting,    19.8, "FCFS avg_wait");
    CHECK_EQ_DBL(fcfs.avg_response,    9.2, "FCFS avg_resp");
    CHECK_EQ_INT(fcfs.max_waiting, 27, "FCFS max_wait");
    alg_result_free(&fcfs);

    /* 2. SRTF (predicted, alpha=0.5, tau0=10.0) */
    AlgResult srtf;
    CHECK(sched_run_single(&wl, &cfg, ALG_SRTF_PRED, &srtf, err, sizeof(err)) == 0, err);
    const ExpProc srtf_exp[5] = {
        { 1,  0, 14, 14,  1,  0 },
        { 2,  7, 19, 18,  8,  6 },
        { 3, 15, 27, 25, 17, 13 },
        { 4, 28, 38, 33, 24, 23 },
        { 5, 33, 43, 34, 29, 24 }
    };
    verify_proc_table(&srtf, srtf_exp, "SRTF proc");
    CHECK_EQ_INT(srtf.makespan, 43, "SRTF makespan");
    CHECK_EQ_INT(srtf.useful_time, 34, "SRTF useful");
    CHECK_EQ_INT(srtf.overhead_time, 9, "SRTF overhead");
    CHECK_EQ_INT(srtf.idle_time, 0, "SRTF idle");
    CHECK_EQ_INT(srtf.cs_count, 9, "SRTF cs_count");
    CHECK_EQ_DBL(srtf.avg_turnaround, 24.8, "SRTF avg_tat");
    CHECK_EQ_DBL(srtf.avg_waiting,    15.8, "SRTF avg_wait");
    CHECK_EQ_DBL(srtf.avg_response,   13.2, "SRTF avg_resp");
    CHECK_EQ_INT(srtf.max_waiting, 29, "SRTF max_wait");
    CHECK(srtf.has_pred_error, "SRTF has_pred_error");
    CHECK_EQ_DBL(srtf.mae_pred_error, 4.6875, "SRTF MAE");
    alg_result_free(&srtf);

    /* 3. RR (q=4, cs=1) */
    AlgResult rr;
    CHECK(sched_run_single(&wl, &cfg, ALG_RR, &rr, err, sizeof(err)) == 0, err);
    const ExpProc rr_exp[5] = {
        { 1,  0, 38, 38, 25,  0 },
        { 2,  5, 29, 28, 18,  4 },
        { 3,  9, 34, 32, 24,  7 },
        { 4, 17, 42, 37, 28, 12 },
        { 5, 22, 44, 35, 30, 13 }
    };
    verify_proc_table(&rr, rr_exp, "RR proc");
    CHECK_EQ_INT(rr.makespan, 44, "RR makespan");
    CHECK_EQ_INT(rr.useful_time, 34, "RR useful");
    CHECK_EQ_INT(rr.overhead_time, 10, "RR overhead");
    CHECK_EQ_INT(rr.idle_time, 0, "RR idle");
    CHECK_EQ_INT(rr.cs_count, 10, "RR cs_count");
    CHECK_EQ_DBL(rr.avg_turnaround, 34.0, "RR avg_tat");
    CHECK_EQ_DBL(rr.avg_waiting,    25.0, "RR avg_wait");
    CHECK_EQ_DBL(rr.avg_response,    7.2, "RR avg_resp");
    CHECK_EQ_INT(rr.max_waiting, 30, "RR max_wait");
    alg_result_free(&rr);

    workload_free(&wl);
    printf("test_hand_calc: %d checks, %d failed\n", tests_run, failures);
    return failures == 0 ? 0 : 1;
}
