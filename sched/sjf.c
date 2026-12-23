#include "engine.h"

static void sjf_enqueue(SimCtx *ctx, size_t idx, bool to_front) {
    if (to_front) {
        rq_push_front(&ctx->queues[0], idx);
    } else {
        rq_push_back(&ctx->queues[0], idx);
    }
}

static bool sjf_tick_done(SimCtx *ctx, size_t idx, bool burst_finished) {
    (void)ctx;
    (void)idx;
    (void)burst_finished;
    return false;
}

static double score_pred(const SimCtx *ctx, const SimProc *p) {
    (void)ctx;
    return p->tau;
}

static double score_oracle(const SimCtx *ctx, const SimProc *p) {
    (void)ctx;
    return (double)p->burst_rem;
}

static bool sjf_pick_pred(SimCtx *ctx, size_t *out_idx) {
    return sched_pick_best_from_q0(ctx, score_pred, out_idx);
}

static bool sjf_pick_oracle(SimCtx *ctx, size_t *out_idx) {
    return sched_pick_best_from_q0(ctx, score_oracle, out_idx);
}

static const SchedOps OPS_SJF_PRED = {
    .id              = ALG_SJF_PRED,
    .uses_prediction = true,
    .uses_oracle     = false,
    .uses_aging      = false,
    .is_mlfq         = false,
    .enqueue         = sjf_enqueue,
    .on_tick_done    = sjf_tick_done,
    .on_boost        = NULL,
    .should_preempt  = NULL,
    .pick_next       = sjf_pick_pred
};

static const SchedOps OPS_SJF_ORACLE = {
    .id              = ALG_SJF_ORACLE,
    .uses_prediction = false,
    .uses_oracle     = true,
    .uses_aging      = false,
    .is_mlfq         = false,
    .enqueue         = sjf_enqueue,
    .on_tick_done    = sjf_tick_done,
    .on_boost        = NULL,
    .should_preempt  = NULL,
    .pick_next       = sjf_pick_oracle
};

const SchedOps *sched_ops_sjf(bool oracle) {
    return oracle ? &OPS_SJF_ORACLE : &OPS_SJF_PRED;
}
