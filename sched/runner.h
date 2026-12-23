#ifndef SCHEDSIM_RUNNER_H
#define SCHEDSIM_RUNNER_H

#include "engine.h"

typedef struct {
    AlgResult *results;
    size_t     count;
} SimBatch;

/* Execute every algorithm selected in `cfg->alg_mask` concurrently,
 * one pthread per algorithm, each operating on a private deep copy of `wl`.
 * Joins all threads before returning results in fixed AlgId order. */
int  sched_run_parallel(const Workload *wl, const SimConfig *cfg,
                        SimBatch *out, char *err, size_t err_sz);
void sim_batch_free(SimBatch *b);

#endif /* SCHEDSIM_RUNNER_H */
