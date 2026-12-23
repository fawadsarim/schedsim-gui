#include "engine.h"

static void mlfq_enqueue(SimCtx *ctx, size_t idx, bool to_front) {
    SimProc *p = &ctx->procs[idx];
    int32_t lvl = p->mlfq_level;
    if (lvl < 0) lvl = 0;
    if (lvl >= ctx->num_queues) lvl = ctx->num_queues - 1;
    p->mlfq_level = lvl;
    if (to_front) {
        rq_push_front(&ctx->queues[lvl], idx);
    } else {
        rq_push_back(&ctx->queues[lvl], idx);
    }
}

static bool mlfq_tick_done(SimCtx *ctx, size_t idx, bool burst_finished) {
    SimProc *p = &ctx->procs[idx];
    int32_t lvl = p->mlfq_level;
    /* Lowest queue is FCFS (no allotment limit, no demotion). */
    if (lvl >= ctx->num_queues - 1) {
        return false;
    }
    int32_t q = ctx->cfg->mlfq_quanta[lvl];
    if (q <= 0) {
        return false;
    }
    p->mlfq_used++;
    if (p->mlfq_used >= q) {
        p->mlfq_level = lvl + 1;
        p->mlfq_used = 0;
        /* If burst also ended on this exact tick, return false so engine
         * sends it to I/O (or Terminated); it will resume at lvl + 1. */
        return !burst_finished;
    }
    return false;
}

static void mlfq_on_boost(SimCtx *ctx, int32_t t) {
    (void)t;
    /* Reset queue-0 waiting entries' allotments in place. */
    for (size_t i = 0; i < rq_len(&ctx->queues[0]); i++) {
        size_t idx = rq_at(&ctx->queues[0], i);
        ctx->procs[idx].mlfq_used = 0;
    }
    /* Move lower-queue ready processes to back of queue 0 in queue order. */
    for (int lvl = 1; lvl < ctx->num_queues; lvl++) {
        while (!rq_empty(&ctx->queues[lvl])) {
            size_t idx = rq_pop_front(&ctx->queues[lvl]);
            SimProc *p = &ctx->procs[idx];
            p->mlfq_level = 0;
            p->mlfq_used = 0;
            rq_push_back(&ctx->queues[0], idx);
            sched_record_event(ctx, p->rec.workload_pid, STATE_READY, STATE_READY,
                               0, p->eff_prio, "boost");
        }
    }
    /* Boost waiting, running, and switching processes too. */
    for (size_t i = 0; i < ctx->proc_count; i++) {
        SimProc *p = &ctx->procs[i];
        if (p->state == STATE_WAITING) {
            p->mlfq_level = 0;
            p->mlfq_used = 0;
            sched_record_event(ctx, p->rec.workload_pid, STATE_WAITING, STATE_WAITING,
                               0, p->eff_prio, "boost");
        } else if (p->state == STATE_RUNNING) {
            p->mlfq_level = 0;
            p->mlfq_used = 0;
            sched_record_event(ctx, p->rec.workload_pid, STATE_RUNNING, STATE_RUNNING,
                               0, p->eff_prio, "boost");
        }
    }
    if (ctx->switch_idx >= 0) {
        SimProc *p = &ctx->procs[ctx->switch_idx];
        p->mlfq_level = 0;
        p->mlfq_used = 0;
    }
}

static bool mlfq_should_preempt(SimCtx *ctx, size_t running_idx) {
    int32_t cur_lvl = ctx->procs[running_idx].mlfq_level;
    for (int lvl = 0; lvl < cur_lvl; lvl++) {
        if (!rq_empty(&ctx->queues[lvl])) {
            return true;
        }
    }
    return false;
}

static bool mlfq_pick_next(SimCtx *ctx, size_t *out_idx) {
    for (int lvl = 0; lvl < ctx->num_queues; lvl++) {
        if (!rq_empty(&ctx->queues[lvl])) {
            *out_idx = rq_pop_front(&ctx->queues[lvl]);
            return true;
        }
    }
    return false;
}

static const SchedOps OPS_MLFQ = {
    .id              = ALG_MLFQ,
    .uses_prediction = false,
    .uses_oracle     = false,
    .uses_aging      = false,
    .is_mlfq         = true,
    .enqueue         = mlfq_enqueue,
    .on_tick_done    = mlfq_tick_done,
    .on_boost        = mlfq_on_boost,
    .should_preempt  = mlfq_should_preempt,
    .pick_next       = mlfq_pick_next
};

const SchedOps *sched_ops_mlfq(void) {
    return &OPS_MLFQ;
}
