#include "engine.h"

static void rr_enqueue(SimCtx *ctx, size_t idx, bool to_front) {
    if (to_front) {
        rq_push_front(&ctx->queues[0], idx);
    } else {
        rq_push_back(&ctx->queues[0], idx);
    }
}

static bool rr_tick_done(SimCtx *ctx, size_t idx, bool burst_finished) {
    SimProc *p = &ctx->procs[idx];
    if (burst_finished) {
        p->rr_used = 0;
        return false;
    }
    p->rr_used++;
    if (p->rr_used >= ctx->cfg->rr_quantum) {
        p->rr_used = 0;
        return true;
    }
    return false;
}

static bool rr_pick_next(SimCtx *ctx, size_t *out_idx) {
    if (rq_empty(&ctx->queues[0])) {
        return false;
    }
    *out_idx = rq_pop_front(&ctx->queues[0]);
    return true;
}

static const SchedOps OPS_RR = {
    .id              = ALG_RR,
    .uses_prediction = false,
    .uses_oracle     = false,
    .uses_aging      = false,
    .is_mlfq         = false,
    .enqueue         = rr_enqueue,
    .on_tick_done    = rr_tick_done,
    .on_boost        = NULL,
    .should_preempt  = NULL,
    .pick_next       = rr_pick_next
};

const SchedOps *sched_ops_rr(void) {
    return &OPS_RR;
}
