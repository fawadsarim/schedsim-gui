#ifndef SCHEDSIM_ENGINE_H
#define SCHEDSIM_ENGINE_H

#include "common.h"
#include "ready_queue.h"

/* Gantt segment kinds */
typedef enum {
    SEG_CPU = 0,
    SEG_CS,
    SEG_IDLE
} SegKind;

typedef struct {
    SegKind kind;
    int32_t pid;        /* workload_pid for SEG_CPU, incoming pid for SEG_CS, -1 for SEG_IDLE */
    int32_t start;      /* inclusive tick */
    int32_t end;        /* exclusive tick (end > start) */
    int32_t queue_level;/* 0..4 for MLFQ, -1 otherwise */
    int32_t burst_idx;  /* 0-based CPU burst index for SEG_CPU, -1 otherwise */
} GanttSeg;

typedef struct {
    int32_t   time;
    int32_t   pid;
    ProcState from;
    ProcState to;
    int32_t   queue_level;
    int32_t   eff_priority;
    char      reason[24];
} StateEvent;

typedef struct {
    int32_t pid;
    int32_t burst_idx;  /* 0-based CPU burst index */
    int32_t actual;
    double  predicted;
    double  abs_error;
    double  next_tau;
} BurstPred;

typedef struct {
    int32_t pid;
    int32_t os_pid;
    int32_t arrival;
    int32_t base_priority;
    int32_t total_cpu;
    int32_t total_io;
    int32_t first_exec;
    int32_t completion;
    int32_t turnaround;
    int32_t waiting;
    int32_t response;
    int32_t context_switches;
} ProcMetrics;

typedef struct {
    AlgId        alg;
    char         name[40];
    int32_t      first_arrival;
    int32_t      last_completion;
    int32_t      makespan;
    int32_t      useful_time;
    int32_t      overhead_time;
    int32_t      idle_time;
    int32_t      cs_count;
    double       avg_turnaround;
    double       avg_waiting;
    double       avg_response;
    int32_t      max_waiting;
    double       throughput;
    double       cpu_util_pct;
    double       overhead_pct;
    double       idle_pct;
    bool         has_pred_error;
    double       mae_pred_error;
    ProcMetrics *proc_metrics;
    size_t       proc_count;
    GanttSeg    *segments;
    size_t       seg_count;
    size_t       seg_cap;
    StateEvent  *transitions;
    size_t       trans_count;
    size_t       trans_cap;
    BurstPred   *preds;
    size_t       pred_count;
    size_t       pred_cap;
} AlgResult;

/* Per-process runtime state (private copy inside each simulation thread) */
typedef struct {
    WorkerRecord rec;
    ProcState    state;
    int32_t      burst_cursor;        /* index into rec.bursts[] (even=CPU, odd=IO) */
    int32_t      burst_rem;           /* remaining ticks in current CPU burst */
    int32_t      cpu_used_in_burst;   /* useful ticks spent in current CPU burst */
    int32_t      total_cpu;
    int32_t      total_io;
    int32_t      io_complete_time;
    int32_t      ready_enter_time;
    uint64_t     ready_seq;
    int32_t      eff_prio;
    double       tau;
    int32_t      mlfq_level;
    int32_t      mlfq_used;           /* accumulates across I/O */
    int32_t      rr_used;
    int32_t      run_since_dispatch;
    bool         started;
    int32_t      first_exec;
    int32_t      completion;
    int32_t      cs_in_count;
} SimProc;

typedef struct SimCtx SimCtx;

/* Policy interface implemented by each algorithm file in sched/ */
typedef struct {
    AlgId id;
    bool  uses_prediction;
    bool  uses_oracle;
    bool  uses_aging;
    bool  is_mlfq;
    /* Called when process `idx` enters READY (arrival, io_done, quantum, preempt). */
    void (*enqueue)(SimCtx *ctx, size_t idx, bool to_front);
    /* Called after a useful CPU tick finishes (burst still remaining).
     * Return true if process must yield because of quantum expiry / demotion. */
    bool (*on_tick_done)(SimCtx *ctx, size_t idx, bool burst_finished);
    /* Called when MLFQ boost fires at tick t (optional). */
    void (*on_boost)(SimCtx *ctx, int32_t t);
    /* Return true if a ready process should preempt currently running `running_idx`
     * (guaranteed run_since_dispatch >= 1). */
    bool (*should_preempt)(SimCtx *ctx, size_t running_idx);
    /* Select and remove next process from ready queue; returns true if found. */
    bool (*pick_next)(SimCtx *ctx, size_t *out_idx);
} SchedOps;

struct SimCtx {
    const SimConfig *cfg;
    SimProc         *procs;
    size_t           proc_count;
    ReadyQueue       queues[MAX_MLFQ_Q];
    int32_t          num_queues;
    uint64_t         next_seq;
    int32_t          now;
    int32_t          cpu_idx;        /* -1 if none */
    int32_t          switch_idx;     /* -1 if none */
    int32_t          cs_rem;
    int32_t          last_pid;       /* workload_pid of last dispatched process, or -1 */
    AlgResult       *res;
    const SchedOps  *ops;
};

/* Helpers exposed to algorithm files */
void sched_record_event(SimCtx *ctx, int32_t pid, ProcState from, ProcState to,
                        int32_t qlevel, int32_t eff_prio, const char *reason);
int  sched_cmp_tie(const SimProc *a, const SimProc *b);
bool sched_pick_best_from_q0(SimCtx *ctx,
                             double (*score)(const SimCtx *, const SimProc *),
                             size_t *out_idx);

/* Algorithm descriptor getters (one per algorithm file) */
const SchedOps *sched_ops_fcfs(void);
const SchedOps *sched_ops_sjf(bool oracle);
const SchedOps *sched_ops_srtf(bool oracle);
const SchedOps *sched_ops_prio(bool preemptive);
const SchedOps *sched_ops_rr(void);
const SchedOps *sched_ops_mlfq(void);
const SchedOps *sched_ops_for_alg(AlgId id);

/* Run one algorithm on a private deep copy of `wl`. Thread-safe. */
int  sched_run_single(const Workload *wl, const SimConfig *cfg, AlgId alg,
                      AlgResult *out, char *err, size_t err_sz);
void alg_result_free(AlgResult *r);

#endif /* SCHEDSIM_ENGINE_H */
