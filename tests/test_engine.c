#include "common.h"
#include "engine.h"
#include "workload_io.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static int tests_run = 0;

#define CHECK(cond, msg) do {                                             \
    tests_run++;                                                          \
    if (!(cond)) {                                                        \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
        failures++;                                                       \
    }                                                                     \
} while (0)

static const ProcMetrics *find_pm(const AlgResult *r, int32_t pid) {
    for (size_t i = 0; i < r->proc_count; i++) {
        if (r->proc_metrics[i].pid == pid) {
            return &r->proc_metrics[i];
        }
    }
    return NULL;
}

static void assert_basic_invariants(const AlgResult *r, const char *label) {
    CHECK(r->useful_time + r->overhead_time + r->idle_time == r->makespan, label);
    CHECK(r->last_completion - r->first_arrival == r->makespan, label);
    for (size_t i = 1; i < r->seg_count; i++) {
        CHECK(r->segments[i - 1].end == r->segments[i].start, "contiguous Gantt segments");
    }
}

static void run_one(const char *text, const SimConfig *cfg, AlgId alg, AlgResult *out) {
    Workload wl;
    char err[256] = {0};
    CHECK(workload_load_string(text, "test", &wl, err, sizeof(err)) == 0, err);
    CHECK(sched_run_single(&wl, cfg, alg, out, err, sizeof(err)) == 0, err);
    assert_basic_invariants(out, alg_id_name(alg));
    workload_free(&wl);
}

static void test_idle_gap_same_pid_no_cs(void) {
    /* P1 runs [0,2), I/O [2,6), idle [2,6), resumes [6,9).
     * Same PID after idle gap -> 0 context switches even with cs=2. */
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 2;
    AlgResult r;
    run_one("1 0 1 2,4,3\n", &cfg, ALG_FCFS, &r);
    CHECK(r.cs_count == 0, "same PID after idle gap incurs no CS");
    CHECK(r.overhead_time == 0, "0 overhead");
    CHECK(r.useful_time == 5, "5 useful ticks");
    CHECK(r.idle_time == 4, "4 idle ticks");
    CHECK(r.makespan == 9, "makespan = 9");
    alg_result_free(&r);
}

static void test_first_arrival_after_zero_and_diff_pid_after_idle(void) {
    /* First arrival at t=5: makespan starts at 5.
     * P1 runs [5,7), idle [7,10), P2 arrives at 10 -> diff PID -> cs=1 at [10,11), P2 runs [11,14). */
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 1;
    AlgResult r;
    run_one("1 5 1 2\n2 10 1 3\n", &cfg, ALG_FCFS, &r);
    CHECK(r.first_arrival == 5, "first_arrival = 5");
    CHECK(r.last_completion == 14, "last_completion = 14");
    CHECK(r.makespan == 9, "makespan = 9");
    CHECK(r.idle_time == 3, "idle = [7,10) = 3");
    CHECK(r.overhead_time == 1, "cs=1 charged after idle for different PID");
    CHECK(r.useful_time == 5, "useful = 5");
    const ProcMetrics *p2 = find_pm(&r, 2);
    CHECK(p2 && p2->first_exec == 11 && p2->response == 1 && p2->waiting == 1,
          "P2 response & waiting include switch-in overhead");
    alg_result_free(&r);
}

static void test_simultaneous_arrivals_tie_pid(void) {
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 0;
    AlgResult r;
    /* All arrive at t=0 -> PID order: 1, 2, 3 */
    run_one("3 0 0 2\n1 0 0 2\n2 0 0 2\n", &cfg, ALG_FCFS, &r);
    CHECK(r.seg_count == 3, "3 segments");
    CHECK(r.segments[0].pid == 1 && r.segments[1].pid == 2 && r.segments[2].pid == 3,
          "simultaneous arrivals ordered by ascending PID");
    alg_result_free(&r);
}

static void test_min_one_tick_before_preemption(void) {
    /* P1 dispatched at t=0 (free), runs [0,1), P2 arrives at t=0? No, P1 at t=0, P2 at t=1.
     * Actually check non-interruptible cs: P1 [0,2), P2 arrives 1 (cs to P2? no P1 finishes at 2).
     * Switch from P1->P2 at t=2 with cs=2 [2,4). P3 with shorter burst arrives at t=3 (during cs).
     * P2 MUST execute at least [4,5) before P3 can preempt at t=5! */
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 2;
    AlgResult r;
    run_one("1 0 5 2\n2 2 3 5\n3 3 0 2\n", &cfg, ALG_PRIO_P, &r);
    /* [0,2) P1, [2,4) CS->P2, [4,5) P2 (mandatory 1 tick!), [5,7) CS->P3, [7,9) P3, [9,11) CS->P2, [11,15) P2 */
    CHECK(r.seg_count >= 5, "segments generated");
    CHECK(r.segments[0].kind == SEG_CPU && r.segments[0].pid == 1 && r.segments[0].end == 2, "P1 [0,2)");
    CHECK(r.segments[1].kind == SEG_CS && r.segments[1].pid == 2 && r.segments[1].end == 4, "CS->P2 [2,4)");
    CHECK(r.segments[2].kind == SEG_CPU && r.segments[2].pid == 2 && r.segments[2].start == 4 && r.segments[2].end == 5,
          "P2 runs at least 1 tick before P3 preempts");
    CHECK(r.segments[3].kind == SEG_CS && r.segments[3].pid == 3 && r.segments[3].end == 7, "CS->P3 [5,7)");
    CHECK(r.segments[4].kind == SEG_CPU && r.segments[4].pid == 3 && r.segments[4].end == 9, "P3 [7,9)");
    alg_result_free(&r);
}

static void test_sjf_srtf_prediction_and_oracle(void) {
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 0;
    cfg.alpha = 0.5;
    cfg.tau0 = 10.0;

    AlgResult r_pred, r_oracle;
    run_one("1 0 1 4,2,6\n2 1 1 2\n", &cfg, ALG_SJF_PRED, &r_pred);
    CHECK(r_pred.has_pred_error, "SJF pred reports MAE");
    CHECK(r_pred.pred_count == 3, "3 CPU bursts predicted");
    /* Burst 0 of P1: actual=4, pred=10 -> next_tau=0.5*4+0.5*10=7.0 */
    CHECK(fabs(r_pred.preds[0].predicted - 10.0) < 1e-9, "first tau = tau0");
    CHECK(fabs(r_pred.preds[0].next_tau - 7.0) < 1e-9, "EWMA update correct");

    /* Oracle SRTF preempts P1 (rem=3 at t=1) for P2 (rem=2 at t=1). */
    run_one("1 0 1 4,2,6\n2 1 1 2\n", &cfg, ALG_SRTF_ORACLE, &r_oracle);
    CHECK(!r_oracle.has_pred_error, "oracle does not report pred error");
    CHECK(r_oracle.segments[0].pid == 1 && r_oracle.segments[0].end == 1, "P1 [0,1)");
    CHECK(r_oracle.segments[1].pid == 2 && r_oracle.segments[1].end == 3, "P2 preempts [1,3)");

    alg_result_free(&r_pred);
    alg_result_free(&r_oracle);
}

static void test_starvation_and_aging(void) {
    Workload wl;
    char err[256] = {0};
    CHECK(workload_load_file("workloads/starvation.txt", &wl, err, sizeof(err)) == 0, err);

    SimConfig no_age, with_age;
    sim_config_default(&no_age);
    no_age.cs = 1;
    no_age.aging_interval = 0;

    sim_config_default(&with_age);
    with_age.cs = 1;
    with_age.aging_interval = 5;

    AlgResult r_no, r_yes, rnp_no, rnp_yes;
    CHECK(sched_run_single(&wl, &no_age, ALG_PRIO_P, &r_no, err, sizeof(err)) == 0, err);
    CHECK(sched_run_single(&wl, &with_age, ALG_PRIO_P, &r_yes, err, sizeof(err)) == 0, err);
    CHECK(sched_run_single(&wl, &no_age, ALG_PRIO_NP, &rnp_no, err, sizeof(err)) == 0, err);
    CHECK(sched_run_single(&wl, &with_age, ALG_PRIO_NP, &rnp_yes, err, sizeof(err)) == 0, err);
    assert_basic_invariants(&r_no, "prio_p no aging");
    assert_basic_invariants(&r_yes, "prio_p with aging");
    assert_basic_invariants(&rnp_no, "prio_np no aging");
    assert_basic_invariants(&rnp_yes, "prio_np with aging");

    const ProcMetrics *low2_no  = find_pm(&r_no, 2);
    const ProcMetrics *low2_yes = find_pm(&r_yes, 2);
    const ProcMetrics *np2_no   = find_pm(&rnp_no, 2);
    const ProcMetrics *np2_yes  = find_pm(&rnp_yes, 2);
    printf("  [info] starvation PRIO_NP PID 2 wait: aging=0 -> %d, aging=5 -> %d (max_wait %d -> %d, cs %d -> %d)\n",
           np2_no->waiting, np2_yes->waiting, rnp_no.max_waiting, rnp_yes.max_waiting, rnp_no.cs_count, rnp_yes.cs_count);
    printf("  [info] starvation PRIO_P  PID 2 wait: aging=0 -> %d, aging=5 -> %d (max_wait %d -> %d, cs %d -> %d)\n",
           low2_no->waiting, low2_yes->waiting, r_no.max_waiting, r_yes.max_waiting, r_no.cs_count, r_yes.cs_count);
    printf("  [info] starvation PRIO_P  PID 2 first_exec: aging=0 -> %d, aging=5 -> %d\n",
           low2_no->first_exec, low2_yes->first_exec);
    CHECK(np2_yes->waiting < np2_no->waiting, "PRIO_NP aging reduces low-priority waiting time");
    CHECK(low2_yes->response < low2_no->response, "PRIO_P aging reduces low-priority response time");

    alg_result_free(&rnp_no);
    alg_result_free(&rnp_yes);

    alg_result_free(&r_no);
    alg_result_free(&r_yes);
    workload_free(&wl);
}

static void test_rr_quantum_starts_after_cs_and_single_proc_no_cs(void) {
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 1;
    cfg.rr_quantum = 3;

    AlgResult r;
    run_one("1 0 0 5\n2 0 0 4\n", &cfg, ALG_RR, &r);
    /* [0,3) P1, [3,4) CS->P2, [4,7) P2, [7,8) CS->P1, [8,10) P1, [10,11) CS->P2, [11,12) P2 */
    CHECK(r.segments[0].pid == 1 && r.segments[0].start == 0 && r.segments[0].end == 3, "P1 q=3");
    CHECK(r.segments[1].kind == SEG_CS && r.segments[1].end == 4, "CS [3,4)");
    CHECK(r.segments[2].pid == 2 && r.segments[2].start == 4 && r.segments[2].end == 7,
          "P2 gets full q=3 after CS");
    CHECK(r.cs_count == 3, "3 context switches");
    alg_result_free(&r);

    /* Single process longer than quantum -> no CS when re-picking itself */
    run_one("1 0 0 7\n", &cfg, ALG_RR, &r);
    CHECK(r.cs_count == 0 && r.overhead_time == 0, "solo RR process does not switch to itself");
    alg_result_free(&r);
}

static void test_mlfq_allotment_preempt_and_boost(void) {
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 0;
    cfg.mlfq_queues = 3;
    cfg.mlfq_quanta[0] = 4;
    cfg.mlfq_quanta[1] = 8;
    cfg.mlfq_quanta[2] = 0;
    cfg.mlfq_boost = 0;

    /* P1 runs 2 ticks, does 2 IO, returns to Q0 with 2 ticks left -> after 2 more ticks demotes to Q1! */
    AlgResult r;
    run_one("1 0 0 2,2,5\n", &cfg, ALG_MLFQ, &r);
    CHECK(r.segments[0].queue_level == 0 && r.segments[0].end == 2, "P1 Q0 [0,2)");
    CHECK(r.segments[1].kind == SEG_IDLE && r.segments[1].end == 4, "idle IO [2,4)");
    CHECK(r.segments[2].queue_level == 0 && r.segments[2].start == 4 && r.segments[2].end == 6,
          "P1 finishes remaining 2 ticks in Q0");
    CHECK(r.segments[3].queue_level == 1 && r.segments[3].start == 6 && r.segments[3].end == 9,
          "P1 demoted to Q1 after accumulating 4 ticks across IO");
    alg_result_free(&r);

    /* Test periodic boost brings demoted long job back to Q0. */
    cfg.mlfq_boost = 10;
    run_one("1 0 0 15\n", &cfg, ALG_MLFQ, &r);
    CHECK(r.segments[0].queue_level == 0 && r.segments[0].end == 4, "Q0 [0,4)");
    CHECK(r.segments[1].queue_level == 1 && r.segments[1].end == 10, "Q1 [4,10)");
    CHECK(r.segments[2].queue_level == 0 && r.segments[2].start == 10 && r.segments[2].end == 14,
          "boost at t=10 restores P1 to Q0 with full allotment");
    CHECK(r.segments[3].queue_level == 1 && r.segments[3].start == 14 && r.segments[3].end == 15,
          "demoted again after boost allotment used");
    alg_result_free(&r);

    /* Higher queue preempts lower queue, returning preempted process to front of its queue. */
    cfg.mlfq_boost = 0;
    run_one("1 0 0 10\n2 0 0 10\n3 5 0 2\n", &cfg, ALG_MLFQ, &r);
    /* P1 runs Q0 [0,4) -> demoted Q1. P2 runs Q0 [4,8) (P3 arrives at 5 -> P2 finishes Q0 at 8).
     * P3 runs Q0 [8,10). Then P1 & P2 in Q1. */
    CHECK(r.segments[0].pid == 1 && r.segments[0].queue_level == 0, "P1 Q0");
    CHECK(r.segments[1].pid == 2 && r.segments[1].queue_level == 0, "P2 Q0");
    CHECK(r.segments[2].pid == 3 && r.segments[2].queue_level == 0, "P3 preempts Q1 via Q0");
    alg_result_free(&r);
}

static void test_mlfq_returns_preempted_to_front_of_queue(void) {
    /* P1 runs Q0 [0,4)->Q1, P2 runs Q0 [4,8)->Q1.
     * P1 starts Q1 at [8,9). P3 arrives at t=9 in Q0, preempting P1 (which has 7 left in Q1).
     * P1 MUST return to FRONT of Q1 (ahead of P2), so after P3 completes [9,11), P1 resumes before P2! */
    SimConfig cfg;
    sim_config_default(&cfg);
    cfg.cs = 0;
    cfg.mlfq_queues = 3;
    cfg.mlfq_quanta[0] = 4;
    cfg.mlfq_quanta[1] = 8;
    cfg.mlfq_quanta[2] = 0;
    cfg.mlfq_boost = 0;

    AlgResult r;
    run_one("1 0 0 10\n2 0 0 10\n3 9 0 2\n", &cfg, ALG_MLFQ, &r);
    CHECK(r.segments[2].pid == 1 && r.segments[2].queue_level == 1 && r.segments[2].start == 8 && r.segments[2].end == 9,
          "P1 runs 1 tick in Q1 [8,9)");
    CHECK(r.segments[3].pid == 3 && r.segments[3].queue_level == 0 && r.segments[3].start == 9 && r.segments[3].end == 11,
          "P3 preempts P1 at t=9");
    CHECK(r.segments[4].pid == 1 && r.segments[4].queue_level == 1 && r.segments[4].start == 11,
          "P1 returned to FRONT of Q1 ahead of P2");
    alg_result_free(&r);
}

int main(void) {
    test_idle_gap_same_pid_no_cs();
    test_first_arrival_after_zero_and_diff_pid_after_idle();
    test_simultaneous_arrivals_tie_pid();
    test_min_one_tick_before_preemption();
    test_sjf_srtf_prediction_and_oracle();
    test_starvation_and_aging();
    test_rr_quantum_starts_after_cs_and_single_proc_no_cs();
    test_mlfq_allotment_preempt_and_boost();
    test_mlfq_returns_preempted_to_front_of_queue();

    printf("test_engine: %d checks, %d failed\n", tests_run, failures);
    return failures == 0 ? 0 : 1;
}
