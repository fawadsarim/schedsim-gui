#include "common.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

void rng_seed(Rng *rng, uint64_t seed) {
    rng->state = seed;
}

uint64_t rng_next_u64(Rng *rng) {
    uint64_t z = (rng->state += UINT64_C(0x9e3779b97f4a7c15));
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

int32_t rng_range(Rng *rng, int32_t lo, int32_t hi) {
    if (hi <= lo) {
        return lo;
    }
    uint64_t span = (uint64_t)(hi - lo) + 1u;
    return lo + (int32_t)(rng_next_u64(rng) % span);
}

void sim_config_default(SimConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->cs = DEFAULT_CS;
    cfg->alpha = DEFAULT_ALPHA;
    cfg->tau0 = DEFAULT_TAU0;
    cfg->aging_interval = DEFAULT_AGING_INTERVAL;
    cfg->rr_quantum = DEFAULT_RR_QUANTUM;
    cfg->mlfq_queues = DEFAULT_MLFQ_QUEUES;
    cfg->mlfq_quanta[0] = 4;
    cfg->mlfq_quanta[1] = 8;
    cfg->mlfq_quanta[2] = 0; /* FCFS */
    cfg->mlfq_quanta[3] = 0;
    cfg->mlfq_quanta[4] = 0;
    cfg->mlfq_boost = DEFAULT_MLFQ_BOOST;
    cfg->alg_mask = (1u << ALG_COUNT) - 1u;
}

static const char *const ALG_KEYS[ALG_COUNT] = {
    [ALG_FCFS]        = "fcfs",
    [ALG_SJF_PRED]    = "sjf_pred",
    [ALG_SJF_ORACLE]  = "sjf_oracle",
    [ALG_SRTF_PRED]   = "srtf_pred",
    [ALG_SRTF_ORACLE] = "srtf_oracle",
    [ALG_PRIO_NP]     = "prio_np",
    [ALG_PRIO_P]      = "prio_p",
    [ALG_RR]          = "rr",
    [ALG_MLFQ]        = "mlfq"
};

static const char *const ALG_NAMES[ALG_COUNT] = {
    [ALG_FCFS]        = "FCFS",
    [ALG_SJF_PRED]    = "SJF (predicted)",
    [ALG_SJF_ORACLE]  = "SJF (actual burst / oracle)",
    [ALG_SRTF_PRED]   = "SRTF (predicted)",
    [ALG_SRTF_ORACLE] = "SRTF (actual burst / oracle)",
    [ALG_PRIO_NP]     = "Priority (non-preemptive)",
    [ALG_PRIO_P]      = "Priority (preemptive)",
    [ALG_RR]          = "Round Robin",
    [ALG_MLFQ]        = "MLFQ"
};

const char *alg_id_key(AlgId id) {
    if (id < 0 || id >= ALG_COUNT) {
        return "unknown";
    }
    return ALG_KEYS[id];
}

const char *alg_id_name(AlgId id) {
    if (id < 0 || id >= ALG_COUNT) {
        return "Unknown";
    }
    return ALG_NAMES[id];
}

bool alg_id_from_key(const char *key, AlgId *out) {
    if (!key || !out) {
        return false;
    }
    for (int i = 0; i < ALG_COUNT; i++) {
        if (strcasecmp(key, ALG_KEYS[i]) == 0) {
            *out = (AlgId)i;
            return true;
        }
    }
    /* Convenience aliases */
    if (strcasecmp(key, "sjf") == 0) {
        *out = ALG_SJF_PRED;
        return true;
    }
    if (strcasecmp(key, "srtf") == 0) {
        *out = ALG_SRTF_PRED;
        return true;
    }
    if (strcasecmp(key, "prio") == 0 || strcasecmp(key, "priority") == 0) {
        *out = ALG_PRIO_P;
        return true;
    }
    return false;
}

const char *proc_state_name(ProcState st) {
    switch (st) {
        case STATE_NEW:        return "new";
        case STATE_READY:      return "ready";
        case STATE_RUNNING:    return "running";
        case STATE_WAITING:    return "waiting";
        case STATE_TERMINATED: return "terminated";
    }
    return "unknown";
}

void workload_free(Workload *w) {
    if (!w) {
        return;
    }
    free(w->procs);
    free(w->events);
    memset(w, 0, sizeof(*w));
}

void workload_basename(const char *path, char *out, size_t out_sz) {
    if (!out || out_sz == 0) {
        return;
    }
    out[0] = '\0';
    if (!path || !*path) {
        snprintf(out, out_sz, "unnamed");
        return;
    }
    const char *slash = strrchr(path, '/');
    const char *base = slash ? slash + 1 : path;
    const char *dot = strrchr(base, '.');
    size_t len = (dot && dot > base) ? (size_t)(dot - base) : strlen(base);
    if (len >= out_sz) {
        len = out_sz - 1;
    }
    memcpy(out, base, len);
    out[len] = '\0';
}

int64_t monotonic_now_ns(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * INT64_C(1000000000) + (int64_t)ts.tv_nsec;
}

void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "fatal: out of memory allocating %zu bytes\n", n);
        abort();
    }
    return p;
}

void *xcalloc(size_t nmemb, size_t size) {
    void *p = calloc(nmemb ? nmemb : 1, size ? size : 1);
    if (!p) {
        fprintf(stderr, "fatal: out of memory allocating %zu x %zu bytes\n", nmemb, size);
        abort();
    }
    return p;
}

void *xrealloc(void *ptr, size_t n) {
    void *p = realloc(ptr, n ? n : 1);
    if (!p) {
        fprintf(stderr, "fatal: out of memory reallocating %zu bytes\n", n);
        abort();
    }
    return p;
}
