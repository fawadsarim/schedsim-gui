#include "engine.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sched_record_event(SimCtx *ctx, int32_t pid, ProcState from, ProcState to,
                        int32_t qlevel, int32_t eff_prio, const char *reason) {
    AlgResult *r = ctx->res;
    if (r->trans_count == r->trans_cap) {
        r->trans_cap = r->trans_cap ? r->trans_cap * 2 : 128;
        r->transitions = xrealloc(r->transitions, r->trans_cap * sizeof(StateEvent));
    }
    StateEvent *ev = &r->transitions[r->trans_count++];
    ev->time = ctx->now;
    ev->pid = pid;
    ev->from = from;
    ev->to = to;
    ev->queue_level = qlevel;
    ev->eff_priority = eff_prio;
    snprintf(ev->reason, sizeof(ev->reason), "%s", reason);
}

static void record_gantt_tick(AlgResult *r, SegKind kind, int32_t pid,
                              int32_t t, int32_t qlevel, int32_t burst_idx) {
    if (r->seg_count > 0) {
        GanttSeg *last = &r->segments[r->seg_count - 1];
        if (last->kind == kind && last->pid == pid &&
            last->queue_level == qlevel && last->burst_idx == burst_idx &&
            last->end == t) {
            last->end = t + 1;
            return;
        }
    }
    if (r->seg_count == r->seg_cap) {
        r->seg_cap = r->seg_cap ? r->seg_cap * 2 : 64;
        r->segments = xrealloc(r->segments, r->seg_cap * sizeof(GanttSeg));
    }
    GanttSeg *seg = &r->segments[r->seg_count++];
    seg->kind = kind;
    seg->pid = pid;
    seg->start = t;
    seg->end = t + 1;
    seg->queue_level = qlevel;
    seg->burst_idx = burst_idx;
}

static void record_prediction(AlgResult *r, int32_t pid, int32_t burst_idx,
                              int32_t actual, double predicted, double next_tau) {
    if (r->pred_count == r->pred_cap) {
        r->pred_cap = r->pred_cap ? r->pred_cap * 2 : 32;
        r->preds = xrealloc(r->preds, r->pred_cap * sizeof(BurstPred));
    }
    BurstPred *bp = &r->preds[r->pred_count++];
    bp->pid = pid;
    bp->burst_idx = burst_idx;
    bp->actual = actual;
    bp->predicted = predicted;
    bp->abs_error = fabs(predicted - (double)actual);
    bp->next_tau = next_tau;
}

int sched_cmp_tie(const SimProc *a, const SimProc *b) {
    if (a->ready_seq != b->ready_seq) {
        return (a->ready_seq < b->ready_seq) ? -1 : 1;
    }
    if (a->rec.workload_pid != b->rec.workload_pid) {
        return (a->rec.workload_pid < b->rec.workload_pid) ? -1 : 1;
    }
    return 0;
}

bool sched_pick_best_from_q0(SimCtx *ctx,
                             double (*score)(const SimCtx *, const SimProc *),
                             size_t *out_idx) {
    ReadyQueue *q = &ctx->queues[0];
    size_t n = rq_len(q);
    if (n == 0) {
        return false;
    }
    size_t best_pos = 0;
    size_t best_idx = rq_at(q, 0);
    double best_score = score(ctx, &ctx->procs[best_idx]);
    for (size_t i = 1; i < n; i++) {
        size_t idx = rq_at(q, i);
        double sc = score(ctx, &ctx->procs[idx]);
        if (sc < best_score - 1e-12 ||
            (fabs(sc - best_score) <= 1e-12 &&
             sched_cmp_tie(&ctx->procs[idx], &ctx->procs[best_idx]) < 0)) {
            best_pos = i;
            best_idx = idx;
            best_score = sc;
        }
    }
    *out_idx = rq_remove_at(q, best_pos);
    return true;
}

const SchedOps *sched_ops_for_alg(AlgId id) {
    switch (id) {
        case ALG_FCFS:        return sched_ops_fcfs();
        case ALG_SJF_PRED:    return sched_ops_sjf(false);
        case ALG_SJF_ORACLE:  return sched_ops_sjf(true);
        case ALG_SRTF_PRED:   return sched_ops_srtf(false);
        case ALG_SRTF_ORACLE: return sched_ops_srtf(true);
        case ALG_PRIO_NP:     return sched_ops_prio(false);
        case ALG_PRIO_P:      return sched_ops_prio(true);
        case ALG_RR:          return sched_ops_rr();
        case ALG_MLFQ:        return sched_ops_mlfq();
        default:              return NULL;
    }
}

static int cmp_idx_by_pid(const void *a, const void *b, void *arg) {
    const SimProc *procs = (const SimProc *)arg;
    size_t ia = *(const size_t *)a;
    size_t ib = *(const size_t *)b;
    int32_t pa = procs[ia].rec.workload_pid;
    int32_t pb = procs[ib].rec.workload_pid;
    return (pa < pb) ? -1 : (pa > pb ? 1 : 0);
}

static void sort_indices_by_pid(size_t *idxs, size_t n, SimProc *procs) {
    if (n <= 1) {
        return;
    }
    /* Tiny insertion sort (also avoids non-standard qsort_r portability nuances). */
    for (size_t i = 1; i < n; i++) {
        size_t key = idxs[i];
        size_t j = i;
        while (j > 0 && cmp_idx_by_pid(&idxs[j - 1], &key, procs) > 0) {
            idxs[j] = idxs[j - 1];
            j--;
        }
        idxs[j] = key;
    }
}

static void finish_tick_work(SimCtx *ctx, int32_t t, size_t *done_count, int32_t *deferred_yield) {
    *deferred_yield = -1;
    if (ctx->cpu_idx >= 0) {
        SimProc *p = &ctx->procs[ctx->cpu_idx];
        p->burst_rem--;
        p->cpu_used_in_burst++;
        p->run_since_dispatch++;

        bool burst_done = (p->burst_rem == 0);
        bool yield_now = ctx->ops->on_tick_done(ctx, (size_t)ctx->cpu_idx, burst_done);

        if (burst_done) {
            int32_t bidx = p->burst_cursor / 2;
            int32_t actual = p->rec.bursts[p->burst_cursor];
            if (ctx->ops->uses_prediction) {
                double prev_tau = p->tau;
                double next_tau = ctx->cfg->alpha * (double)actual +
                                  (1.0 - ctx->cfg->alpha) * prev_tau;
                record_prediction(ctx->res, p->rec.workload_pid, bidx, actual, prev_tau, next_tau);
                p->tau = next_tau;
            }
            p->cpu_used_in_burst = 0;

            if (p->burst_cursor + 1 >= p->rec.burst_count) {
                p->state = STATE_TERMINATED;
                p->completion = t;
                sched_record_event(ctx, p->rec.workload_pid, STATE_RUNNING, STATE_TERMINATED,
                                   ctx->ops->is_mlfq ? p->mlfq_level : -1, p->eff_prio, "complete");
                (*done_count)++;
            } else {
                p->burst_cursor++; /* move to I/O burst */
                int32_t io_len = p->rec.bursts[p->burst_cursor];
                p->io_complete_time = t + io_len;
                p->state = STATE_WAITING;
                sched_record_event(ctx, p->rec.workload_pid, STATE_RUNNING, STATE_WAITING,
                                   ctx->ops->is_mlfq ? p->mlfq_level : -1, p->eff_prio, "io_start");
            }
            ctx->cpu_idx = -1;
        } else if (yield_now) {
            /* Defer enqueue until AFTER arrivals and I/O completions at tick t
             * (Section 5: arrivals -> I/O completions -> preempted/yielded). */
            *deferred_yield = ctx->cpu_idx;
            ctx->cpu_idx = -1;
        }
    } else if (ctx->switch_idx >= 0) {
        ctx->cs_rem--;
        if (ctx->cs_rem == 0) {
            SimProc *p = &ctx->procs[ctx->switch_idx];
            ctx->cpu_idx = ctx->switch_idx;
            ctx->switch_idx = -1;
            ctx->last_pid = p->rec.workload_pid;
            p->state = STATE_RUNNING;
            p->run_since_dispatch = 0;
            p->rr_used = 0;
            p->eff_prio = p->rec.priority;
            if (!p->started) {
                p->started = true;
                p->first_exec = t;
            }
            sched_record_event(ctx, p->rec.workload_pid, STATE_READY, STATE_RUNNING,
                               ctx->ops->is_mlfq ? p->mlfq_level : -1, p->eff_prio, "dispatch");
        }
    }
}

static void compute_final_metrics(SimCtx *ctx, int32_t first_arrival) {
    AlgResult *r = ctx->res;
    size_t n = ctx->proc_count;
    r->proc_count = n;
    r->proc_metrics = xcalloc(n, sizeof(ProcMetrics));
    r->first_arrival = first_arrival;

    int32_t last_completion = first_arrival;
    double sum_tat = 0.0, sum_wait = 0.0, sum_resp = 0.0;
    int32_t max_wait = 0;

    for (size_t i = 0; i < n; i++) {
        const SimProc *p = &ctx->procs[i];
        ProcMetrics *m = &r->proc_metrics[i];
        m->pid = p->rec.workload_pid;
        m->os_pid = p->rec.os_pid;
        m->arrival = p->rec.arrival;
        m->base_priority = p->rec.priority;
        m->total_cpu = p->total_cpu;
        m->total_io = p->total_io;
        m->first_exec = p->first_exec;
        m->completion = p->completion;
        m->turnaround = p->completion - p->rec.arrival;
        m->waiting = m->turnaround - p->total_cpu - p->total_io;
        m->response = p->first_exec - p->rec.arrival;
        m->context_switches = p->cs_in_count;

        if (m->completion > last_completion) {
            last_completion = m->completion;
        }
        if (m->waiting > max_wait) {
            max_wait = m->waiting;
        }
        sum_tat += (double)m->turnaround;
        sum_wait += (double)m->waiting;
        sum_resp += (double)m->response;
    }

    r->last_completion = last_completion;
    r->makespan = last_completion - first_arrival;
    r->avg_turnaround = sum_tat / (double)n;
    r->avg_waiting = sum_wait / (double)n;
    r->avg_response = sum_resp / (double)n;
    r->max_waiting = max_wait;

    if (r->makespan > 0) {
        r->throughput = (double)n / (double)r->makespan;
        r->cpu_util_pct = 100.0 * (double)r->useful_time / (double)r->makespan;
        r->overhead_pct = 100.0 * (double)r->overhead_time / (double)r->makespan;
        r->idle_pct = 100.0 * (double)r->idle_time / (double)r->makespan;
    }

    if (ctx->ops->uses_prediction && r->pred_count > 0) {
        double sum_err = 0.0;
        for (size_t i = 0; i < r->pred_count; i++) {
            sum_err += r->preds[i].abs_error;
        }
        r->has_pred_error = true;
        r->mae_pred_error = sum_err / (double)r->pred_count;
    }

    assert(r->useful_time + r->overhead_time + r->idle_time == r->makespan);
}

int sched_run_single(const Workload *wl, const SimConfig *cfg, AlgId alg,
                     AlgResult *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    if (!wl || wl->count == 0) {
        snprintf(err, err_sz, "scheduler: empty workload");
        return -1;
    }
    const SchedOps *ops = sched_ops_for_alg(alg);
    if (!ops) {
        snprintf(err, err_sz, "scheduler: unknown algorithm id %d", (int)alg);
        return -1;
    }

    out->alg = alg;
    snprintf(out->name, sizeof(out->name), "%s", alg_id_name(alg));

    size_t n = wl->count;
    SimProc *procs = xcalloc(n, sizeof(SimProc));
    int32_t first_arrival = INT32_MAX;

    for (size_t i = 0; i < n; i++) {
        SimProc *p = &procs[i];
        p->rec = wl->procs[i];
        p->state = STATE_NEW;
        p->burst_cursor = 0;
        p->burst_rem = p->rec.bursts[0];
        p->eff_prio = p->rec.priority;
        p->tau = cfg->tau0;
        p->mlfq_level = 0;
        p->mlfq_used = 0;
        if (p->rec.arrival < first_arrival) {
            first_arrival = p->rec.arrival;
        }
        for (int32_t b = 0; b < p->rec.burst_count; b++) {
            if ((b % 2) == 0) {
                p->total_cpu += p->rec.bursts[b];
            } else {
                p->total_io += p->rec.bursts[b];
            }
        }
    }

    SimCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.cfg = cfg;
    ctx.procs = procs;
    ctx.proc_count = n;
    ctx.num_queues = ops->is_mlfq ? cfg->mlfq_queues : 1;
    if (ctx.num_queues < 1) ctx.num_queues = 1;
    if (ctx.num_queues > MAX_MLFQ_Q) ctx.num_queues = MAX_MLFQ_Q;
    for (int i = 0; i < ctx.num_queues; i++) {
        rq_init(&ctx.queues[i], n);
    }
    ctx.cpu_idx = -1;
    ctx.switch_idx = -1;
    ctx.last_pid = -1;
    ctx.res = out;
    ctx.ops = ops;

    size_t *tmp = xmalloc(n * sizeof(size_t));
    size_t done = 0;
    int32_t t = 0;

    while (done < n) {
        ctx.now = t;

        /* 1-2. Finish previous tick [t-1, t) work or context switch */
        int32_t deferred_yield = -1;
        if (t > 0) {
            finish_tick_work(&ctx, t, &done, &deferred_yield);
        }
        if (done == n) {
            break;
        }

        /* 3. MLFQ boost (before arrivals/IO completions at tick t) */
        if (ops->is_mlfq && ops->on_boost && cfg->mlfq_boost > 0 &&
            t > 0 && (t % cfg->mlfq_boost) == 0) {
            ops->on_boost(&ctx, t);
        }

        /* 4. Enqueue new arrivals with arrival == t, sorted by PID */
        size_t cnt = 0;
        for (size_t i = 0; i < n; i++) {
            if (procs[i].state == STATE_NEW && procs[i].rec.arrival == t) {
                tmp[cnt++] = i;
            }
        }
        sort_indices_by_pid(tmp, cnt, procs);
        for (size_t k = 0; k < cnt; k++) {
            size_t i = tmp[k];
            SimProc *p = &procs[i];
            p->state = STATE_READY;
            p->ready_enter_time = t;
            p->ready_seq = ctx.next_seq++;
            p->eff_prio = p->rec.priority;
            p->mlfq_level = 0;
            p->mlfq_used = 0;
            ops->enqueue(&ctx, i, false);
            sched_record_event(&ctx, p->rec.workload_pid, STATE_NEW, STATE_READY,
                               ops->is_mlfq ? 0 : -1, p->eff_prio, "arrival");
        }

        /* 5. Enqueue I/O completions with io_complete_time == t, sorted by PID */
        cnt = 0;
        for (size_t i = 0; i < n; i++) {
            if (procs[i].state == STATE_WAITING && procs[i].io_complete_time == t) {
                tmp[cnt++] = i;
            }
        }
        sort_indices_by_pid(tmp, cnt, procs);
        for (size_t k = 0; k < cnt; k++) {
            size_t i = tmp[k];
            SimProc *p = &procs[i];
            p->burst_cursor++; /* advance to next CPU burst */
            p->burst_rem = p->rec.bursts[p->burst_cursor];
            p->cpu_used_in_burst = 0;
            p->state = STATE_READY;
            p->ready_enter_time = t;
            p->ready_seq = ctx.next_seq++;
            p->eff_prio = p->rec.priority;
            ops->enqueue(&ctx, i, false);
            sched_record_event(&ctx, p->rec.workload_pid, STATE_WAITING, STATE_READY,
                               ops->is_mlfq ? p->mlfq_level : -1, p->eff_prio, "io_done");
        }

        /* 5b. Enqueue quantum-expired / demoted process AFTER arrivals & I/O completions */
        if (deferred_yield >= 0) {
            size_t idx = (size_t)deferred_yield;
            SimProc *p = &procs[idx];
            p->state = STATE_READY;
            p->ready_enter_time = t;
            p->ready_seq = ctx.next_seq++;
            p->eff_prio = p->rec.priority;
            ops->enqueue(&ctx, idx, false);
            sched_record_event(&ctx, p->rec.workload_pid, STATE_RUNNING, STATE_READY,
                               ops->is_mlfq ? p->mlfq_level : -1, p->eff_prio, "quantum");
        }

        /* 6. Update aging for ready processes */
        if (ops->uses_aging && cfg->aging_interval > 0) {
            for (size_t i = 0; i < n; i++) {
                if (procs[i].state == STATE_READY) {
                    int32_t waited = t - procs[i].ready_enter_time;
                    int32_t impr = waited / cfg->aging_interval;
                    int32_t eff = procs[i].rec.priority - impr;
                    procs[i].eff_prio = (eff < 0) ? 0 : eff;
                }
            }
        }

        /* 7. Preemption check (only if running process ran >= 1 useful tick) */
        if (ctx.cpu_idx >= 0 && ops->should_preempt &&
            procs[ctx.cpu_idx].run_since_dispatch >= 1 &&
            ops->should_preempt(&ctx, (size_t)ctx.cpu_idx)) {
            size_t idx = (size_t)ctx.cpu_idx;
            SimProc *p = &procs[idx];
            p->state = STATE_READY;
            p->ready_enter_time = t;
            p->ready_seq = ctx.next_seq++;
            p->eff_prio = p->rec.priority;
            /* MLFQ rule: preempted process returns to FRONT of its queue with remaining allotment */
            ops->enqueue(&ctx, idx, ops->is_mlfq);
            sched_record_event(&ctx, p->rec.workload_pid, STATE_RUNNING, STATE_READY,
                               ops->is_mlfq ? p->mlfq_level : -1, p->eff_prio, "preempt");
            ctx.cpu_idx = -1;
        }

        /* 8. Dispatch if CPU is idle and not already switching */
        if (ctx.cpu_idx < 0 && ctx.switch_idx < 0) {
            size_t cand = 0;
            if (ops->pick_next(&ctx, &cand)) {
                SimProc *p = &procs[cand];
                bool need_cs = (ctx.last_pid != -1 &&
                                ctx.last_pid != p->rec.workload_pid &&
                                cfg->cs > 0);
                if (ctx.last_pid != -1 && ctx.last_pid != p->rec.workload_pid) {
                    out->cs_count++;
                }
                if (need_cs) {
                    ctx.switch_idx = (int32_t)cand;
                    ctx.cs_rem = cfg->cs;
                    p->cs_in_count++;
                } else {
                    ctx.cpu_idx = (int32_t)cand;
                    ctx.last_pid = p->rec.workload_pid;
                    p->state = STATE_RUNNING;
                    p->run_since_dispatch = 0;
                    p->rr_used = 0;
                    p->eff_prio = p->rec.priority;
                    if (!p->started) {
                        p->started = true;
                        p->first_exec = t;
                    }
                    sched_record_event(&ctx, p->rec.workload_pid, STATE_READY, STATE_RUNNING,
                                       ops->is_mlfq ? p->mlfq_level : -1, p->eff_prio, "dispatch");
                }
            }
        }

        /* 9. Execute 1 tick [t, t+1) */
        if (ctx.cpu_idx >= 0) {
            SimProc *p = &procs[ctx.cpu_idx];
            record_gantt_tick(out, SEG_CPU, p->rec.workload_pid, t,
                              ops->is_mlfq ? p->mlfq_level : -1, p->burst_cursor / 2);
            out->useful_time++;
        } else if (ctx.switch_idx >= 0) {
            SimProc *p = &procs[ctx.switch_idx];
            record_gantt_tick(out, SEG_CS, p->rec.workload_pid, t,
                              ops->is_mlfq ? p->mlfq_level : -1, -1);
            out->overhead_time++;
        } else if (t >= first_arrival) {
            record_gantt_tick(out, SEG_IDLE, -1, t, -1, -1);
            out->idle_time++;
        }

        t++;
        /* Safety valve against buggy scheduler loops */
        if (t > 10000000) {
            snprintf(err, err_sz, "scheduler: simulation exceeded tick limit");
            for (int i = 0; i < ctx.num_queues; i++) rq_free(&ctx.queues[i]);
            free(tmp);
            free(procs);
            alg_result_free(out);
            return -1;
        }
    }

    compute_final_metrics(&ctx, first_arrival);

    for (int i = 0; i < ctx.num_queues; i++) {
        rq_free(&ctx.queues[i]);
    }
    free(tmp);
    free(procs);
    return 0;
}

void alg_result_free(AlgResult *r) {
    if (!r) {
        return;
    }
    free(r->proc_metrics);
    free(r->segments);
    free(r->transitions);
    free(r->preds);
    memset(r, 0, sizeof(*r));
}
