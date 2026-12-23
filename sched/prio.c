#include "engine.h"

static void prio_enqueue(SimCtx *ctx, size_t idx, bool to_front) {
    if (to_front) {
        rq_push_front(&ctx->queues[0], idx);
    } else {
        rq_push_back(&ctx->queues[0], idx);
    }
}

static bool prio_tick_done(SimCtx *ctx, size_t idx, bool burst_finished) {
    (void)ctx;
    (void)idx;
    (void)burst_finished;
    return false;
}

static double prio_score(const SimCtx *ctx, const SimProc *p) {
    (void)ctx;
    return (double)p->eff_prio;
}

static bool prio_pick(SimCtx *ctx, size_t *out_idx) {
    return sched_pick_best_from_q0(ctx, prio_score, out_idx);
}

static bool prio_should_preempt(SimCtx *ctx, size_t running_idx) {
    ReadyQueue *q = &ctx->queues[0];
    size_t n = rq_len(q);
    int32_t cur = ctx->procs[running_idx].eff_prio;
    for (size_t i = 0; i < n; i++) {
        if (ctx->procs[rq_at(q, i)].eff_prio < cur) {
            return true;
        }
    }
    return false;
}

static const SchedOps OPS_PRIO_NP = {
    .id              = ALG_PRIO_NP,
    .uses_prediction = false,
    .uses_oracle     = false,
    .uses_aging      = true,
    .is_mlfq         = false,
    .enqueue         = prio_enqueue,
    .on_tick_done    = prio_tick_done,
    .on_boost        = NULL,
    .should_preempt  = NULL,
    .pick_next       = prio_pick
};

static const SchedOps OPS_PRIO_P = {
    .id              = ALG_PRIO_P,
    .uses_prediction = false,
    .uses_oracle     = false,
    .uses_aging      = true,
    .is_mlfq         = false,
    .enqueue         = prio_enqueue,
    .on_tick_done    = prio_tick_done,
    .on_boost        = NULL,
    .should_preempt  = prio_should_preempt,
    .pick_next       = prio_pick
};

const SchedOps *sched_ops_prio(bool preemptive) {
    return preemptive ? &OPS_PRIO_P : &OPS_PRIO_NP;
}
