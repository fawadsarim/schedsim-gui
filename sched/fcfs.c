#include "engine.h"

static void fcfs_enqueue(SimCtx *ctx, size_t idx, bool to_front) {
    if (to_front) {
        rq_push_front(&ctx->queues[0], idx);
    } else {
        rq_push_back(&ctx->queues[0], idx);
    }
}

static bool fcfs_tick_done(SimCtx *ctx, size_t idx, bool burst_finished) {
    (void)ctx;
    (void)idx;
    (void)burst_finished;
    return false;
}

static bool fcfs_pick_next(SimCtx *ctx, size_t *out_idx) {
    if (rq_empty(&ctx->queues[0])) {
        return false;
    }
    *out_idx = rq_pop_front(&ctx->queues[0]);
    return true;
}

static const SchedOps OPS_FCFS = {
    .id              = ALG_FCFS,
    .uses_prediction = false,
    .uses_oracle     = false,
    .uses_aging      = false,
    .is_mlfq         = false,
    .enqueue         = fcfs_enqueue,
    .on_tick_done    = fcfs_tick_done,
    .on_boost        = NULL,
    .should_preempt  = NULL,
    .pick_next       = fcfs_pick_next
};

const SchedOps *sched_ops_fcfs(void) {
    return &OPS_FCFS;
}
