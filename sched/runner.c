#include "runner.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    Workload   wl_copy;    /* private deep copy owned exclusively by this thread */
    SimConfig  cfg_copy;   /* private value copy */
    AlgId      alg;
    AlgResult  result;
    int        rc;
    char       err[256];
} ThreadJob;

static void workload_deep_copy(const Workload *src, Workload *dst) {
    memset(dst, 0, sizeof(*dst));
    snprintf(dst->name, sizeof(dst->name), "%s", src->name);
    snprintf(dst->source, sizeof(dst->source), "%s", src->source);
    dst->count = src->count;
    if (src->count > 0 && src->procs) {
        dst->procs = xmalloc(src->count * sizeof(WorkerRecord));
        memcpy(dst->procs, src->procs, src->count * sizeof(WorkerRecord));
    }
    dst->event_count = src->event_count;
    if (src->event_count > 0 && src->events) {
        dst->events = xmalloc(src->event_count * sizeof(ProcEventLog));
        memcpy(dst->events, src->events, src->event_count * sizeof(ProcEventLog));
    }
}

static void *worker_thread_fn(void *arg) {
    ThreadJob *job = (ThreadJob *)arg;
    job->rc = sched_run_single(&job->wl_copy, &job->cfg_copy, job->alg,
                               &job->result, job->err, sizeof(job->err));
    return NULL;
}

int sched_run_parallel(const Workload *wl, const SimConfig *cfg,
                       SimBatch *out, char *err, size_t err_sz) {
    memset(out, 0, sizeof(*out));
    if (!wl || wl->count == 0) {
        snprintf(err, err_sz, "runner: workload is empty");
        return -1;
    }

    AlgId algs[ALG_COUNT];
    size_t n = 0;
    for (int i = 0; i < ALG_COUNT; i++) {
        if ((cfg->alg_mask & (1u << i)) != 0) {
            algs[n++] = (AlgId)i;
        }
    }
    if (n == 0) {
        snprintf(err, err_sz, "runner: no algorithms selected");
        return -1;
    }

    ThreadJob *jobs = xcalloc(n, sizeof(ThreadJob));
    pthread_t *threads = xcalloc(n, sizeof(pthread_t));
    bool *started = xcalloc(n, sizeof(bool));

    for (size_t i = 0; i < n; i++) {
        workload_deep_copy(wl, &jobs[i].wl_copy);
        jobs[i].cfg_copy = *cfg;
        jobs[i].alg = algs[i];
        jobs[i].rc = -1;
    }

    int launch_err = 0;
    for (size_t i = 0; i < n; i++) {
        int prc = pthread_create(&threads[i], NULL, worker_thread_fn, &jobs[i]);
        if (prc != 0) {
            snprintf(err, err_sz, "runner: pthread_create failed for %s: %s",
                     alg_id_name(algs[i]), strerror(prc));
            launch_err = -1;
            break;
        }
        started[i] = true;
    }

    /* Always join every started thread before inspecting/freeing results. */
    for (size_t i = 0; i < n; i++) {
        if (started[i]) {
            int jrc = pthread_join(threads[i], NULL);
            if (jrc != 0 && launch_err == 0) {
                snprintf(err, err_sz, "runner: pthread_join failed for %s: %s",
                         alg_id_name(algs[i]), strerror(jrc));
                launch_err = -1;
            }
        }
    }

    if (launch_err == 0) {
        for (size_t i = 0; i < n; i++) {
            if (jobs[i].rc != 0) {
                snprintf(err, err_sz, "runner: %s failed: %s",
                         alg_id_name(algs[i]), jobs[i].err);
                launch_err = -1;
                break;
            }
        }
    }

    if (launch_err != 0) {
        for (size_t i = 0; i < n; i++) {
            alg_result_free(&jobs[i].result);
            workload_free(&jobs[i].wl_copy);
        }
        free(jobs);
        free(threads);
        free(started);
        return -1;
    }

    /* Fixed-order transfer (algs[] is strictly ascending by AlgId). */
    out->count = n;
    out->results = xcalloc(n, sizeof(AlgResult));
    for (size_t i = 0; i < n; i++) {
        out->results[i] = jobs[i].result;
        workload_free(&jobs[i].wl_copy);
    }

    free(jobs);
    free(threads);
    free(started);
    return 0;
}

void sim_batch_free(SimBatch *b) {
    if (!b) {
        return;
    }
    for (size_t i = 0; i < b->count; i++) {
        alg_result_free(&b->results[i]);
    }
    free(b->results);
    memset(b, 0, sizeof(*b));
}
