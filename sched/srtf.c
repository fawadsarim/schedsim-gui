#include "engine.h"

#include <math.h>

static void srtf_enqueue(SimCtx *ctx, size_t idx, bool to_front) {
    if (to_front) {
        rq_push_front(&ctx->queues[0], idx);
    } else {
        rq_push_back(&ctx->queues[0], idx);
    }
}

static bool srtf_tick_done(SimCtx *ctx, size_t idx, bool burst_finished) {
    (void)ctx;
    (void)idx;
    (void)burst_finished;
    return false;
}

static double rem_pred(const SimCtx *ctx, const SimProc *p) {
    (void)ctx;
    double r = p->tau - (double)p->cpu_used_in_burst;
    return r > 0.0 ? r : 0.0;
}

static double rem_oracle(const SimCtx *ctx, const SimProc *p) {
    (void)ctx;
    return (double)p->burst_rem;
}

static bool srtf_should_preempt_impl(SimCtx *ctx, size_t running_idx,
                                     double (*score)(const SimCtx *, const SimProc *)) {
    ReadyQueue *q = &ctx->queues[0];
    size_t n = rq_len(q);
    if (n == 0) {
        return false;
    }
    double cur = score(ctx, &ctx->procs[running_idx]);
    for (size_t i = 0; i < n; i++) {
        double sc = score(ctx, &ctx->procs[rq_at(q, i)]);
        if (sc < cur - 1e-12) {
            return true;
        }
    }
    return false;
}

static bool srtf_preempt_pred(SimCtx *ctx, size_t running_idx) {
    return srtf_should_preempt_impl(ctx, running_idx, rem_pred);
}

static bool srtf_preempt_oracle(SimCtx *ctx, size_t running_idx) {
    return srtf_should_preempt_impl(ctx, running_idx, rem_oracle);
}

static bool srtf_pick_pred(SimCtx *ctx, size_t *out_idx) {
    return sched_pick_best_from_q0(ctx, rem_pred, out_idx);
}

static bool srtf_pick_oracle(SimCtx *ctx, size_t *out_idx) {
    return sched_pick_best_from_q0(ctx, rem_oracle, out_idx);
}

static const SchedOps OPS_SRTF_PRED = {
    .id              = ALG_SRTF_PRED,
    .uses_prediction = true,
    .uses_oracle     = false,
    .uses_aging      = false,
    .is_mlfq         = false,
    .enqueue         = srtf_enqueue,
    .on_tick_done    = srtf_tick_done,
    .on_boost        = NULL,
    .should_preempt  = srtf_preempt_pred,
    .pick_next       = srtf_pick_pred
};

static const SchedOps OPS_SRTF_ORACLE = {
    .id              = ALG_SRTF_ORACLE,
    .uses_prediction = false,
    .uses_oracle     = true,
    .uses_aging      = false,
    .is_mlfq         = false,
    .enqueue         = srtf_enqueue,
    .on_tick_done    = srtf_tick_done,
    .on_boost        = NULL,
    .should_preempt  = srtf_preempt_oracle,
    .pick_next       = srtf_pick_oracle
};

const SchedOps *sched_ops_srtf(bool oracle) {
    return oracle ? &OPS_SRTF_ORACLE : &OPS_SRTF_PRED;
}
