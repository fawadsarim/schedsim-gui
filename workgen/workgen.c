#include "common.h"
#include "workload_io.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    WT_CPU = 0,
    WT_IO,
    WT_MIXED,
    WT_STARVATION,
    WT_HAND
} WorkloadType;

static void fill_cpu_bound(Rng *rng, int count, WorkerRecord *out) {
    int32_t arrival = 0;
    for (int i = 0; i < count; i++) {
        WorkerRecord *r = &out[i];
        memset(r, 0, sizeof(*r));
        r->workload_pid = i + 1;
        r->arrival = (i == 0) ? 0 : arrival;
        arrival += rng_range(rng, 1, 5);
        r->priority = rng_range(rng, 0, 5);
        int cpu_bursts = rng_range(rng, 1, 3);
        int idx = 0;
        for (int b = 0; b < cpu_bursts; b++) {
            r->bursts[idx++] = rng_range(rng, 18, 42);
            if (b + 1 < cpu_bursts) {
                r->bursts[idx++] = rng_range(rng, 2, 5);
            }
        }
        r->burst_count = idx;
    }
}

static void fill_io_bound(Rng *rng, int count, WorkerRecord *out) {
    int32_t arrival = 0;
    for (int i = 0; i < count; i++) {
        WorkerRecord *r = &out[i];
        memset(r, 0, sizeof(*r));
        r->workload_pid = i + 1;
        r->arrival = (i == 0) ? 0 : arrival;
        arrival += rng_range(rng, 0, 4);
        r->priority = rng_range(rng, 0, 5);
        int cpu_bursts = rng_range(rng, 4, 7);
        int idx = 0;
        for (int b = 0; b < cpu_bursts; b++) {
            r->bursts[idx++] = rng_range(rng, 2, 6);
            if (b + 1 < cpu_bursts) {
                r->bursts[idx++] = rng_range(rng, 9, 20);
            }
        }
        r->burst_count = idx;
    }
}

static void fill_mixed(Rng *rng, int count, WorkerRecord *out) {
    int32_t arrival = 0;
    for (int i = 0; i < count; i++) {
        WorkerRecord *r = &out[i];
        memset(r, 0, sizeof(*r));
        r->workload_pid = i + 1;
        r->arrival = (i == 0) ? 0 : arrival;
        arrival += rng_range(rng, 1, 4);
        r->priority = rng_range(rng, 0, 5);
        bool is_cpu = (i % 2 == 0);
        int cpu_bursts = is_cpu ? rng_range(rng, 1, 3) : rng_range(rng, 3, 6);
        int idx = 0;
        for (int b = 0; b < cpu_bursts; b++) {
            r->bursts[idx++] = is_cpu ? rng_range(rng, 16, 36) : rng_range(rng, 2, 6);
            if (b + 1 < cpu_bursts) {
                r->bursts[idx++] = is_cpu ? rng_range(rng, 2, 6) : rng_range(rng, 8, 18);
            }
        }
        r->burst_count = idx;
    }
}

static void fill_starvation(Rng *rng, int count, WorkerRecord *out) {
    /* First process is a long low-priority job that will starve under
     * preemptive priority scheduling without aging. Remaining processes are
     * high-priority jobs arriving continuously to keep preempting it. */
    int low_jobs = (count >= 6) ? 2 : 1;
    int32_t hi_arrival = 2;
    for (int i = 0; i < count; i++) {
        WorkerRecord *r = &out[i];
        memset(r, 0, sizeof(*r));
        r->workload_pid = i + 1;
        if (i < low_jobs) {
            r->arrival = i;
            r->priority = 9 + i;
            r->bursts[0] = rng_range(rng, 16, 22);
            r->burst_count = 1;
        } else {
            r->arrival = hi_arrival;
            hi_arrival += rng_range(rng, 3, 6);
            r->priority = rng_range(rng, 0, 2);
            r->bursts[0] = rng_range(rng, 7, 11);
            r->burst_count = 1;
        }
    }
}

static void fill_hand_calc(WorkerRecord *out) {
    /* Fixed 5-process workload designed for step-by-step hand verification.
     * Exercises: multi-burst I/O, burst prediction updates, simultaneous arrival
     * vs execution, preemption, and distinct priorities. */
    const struct {
        int32_t pid, arr, prio, cnt;
        int32_t bursts[5];
    } rows[5] = {
        { 1, 0, 2, 3, { 6, 4, 3, 0, 0 } },
        { 2, 1, 1, 3, { 3, 5, 2, 0, 0 } },
        { 3, 2, 3, 1, { 8, 0, 0, 0, 0 } },
        { 4, 5, 0, 3, { 4, 2, 3, 0, 0 } },
        { 5, 9, 2, 1, { 5, 0, 0, 0, 0 } }
    };
    for (int i = 0; i < 5; i++) {
        memset(&out[i], 0, sizeof(out[i]));
        out[i].workload_pid = rows[i].pid;
        out[i].arrival = rows[i].arr;
        out[i].priority = rows[i].prio;
        out[i].burst_count = rows[i].cnt;
        for (int b = 0; b < rows[i].cnt; b++) {
            out[i].bursts[b] = rows[i].bursts[b];
        }
    }
}

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s --type <cpu|io|mixed|starvation|hand> --seed <u64> [--count <n>] [-o <path>]\n",
            prog);
}

static int parse_u64(const char *s, uint64_t *out) {
    if (!s || !*s) {
        return -1;
    }
    errno = 0;
    char *end = NULL;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || !end || *end != '\0') {
        return -1;
    }
    *out = (uint64_t)v;
    return 0;
}

int main(int argc, char **argv) {
    const char *type_str = NULL;
    const char *out_path = NULL;
    uint64_t seed = 0;
    bool have_seed = false;
    int count = -1;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--type") == 0 && i + 1 < argc) {
            type_str = argv[++i];
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            if (parse_u64(argv[++i], &seed) != 0) {
                fprintf(stderr, "error: invalid seed '%s'\n", argv[i]);
                return 1;
            }
            have_seed = true;
        } else if (strcmp(argv[i], "--count") == 0 && i + 1 < argc) {
            char *end = NULL;
            long v = strtol(argv[++i], &end, 10);
            if (!end || *end != '\0' || v < 1 || v > 1000) {
                fprintf(stderr, "error: invalid count '%s' (must be 1..1000)\n", argv[i]);
                return 1;
            }
            count = (int)v;
        } else if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--out") == 0) && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "error: unknown or incomplete option '%s'\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }

    if (!type_str) {
        fprintf(stderr, "error: --type is required\n");
        usage(argv[0]);
        return 1;
    }

    WorkloadType type;
    int default_count = 12;
    if (strcmp(type_str, "cpu") == 0) {
        type = WT_CPU;
    } else if (strcmp(type_str, "io") == 0) {
        type = WT_IO;
    } else if (strcmp(type_str, "mixed") == 0) {
        type = WT_MIXED;
    } else if (strcmp(type_str, "starvation") == 0) {
        type = WT_STARVATION;
        default_count = 8;
    } else if (strcmp(type_str, "hand") == 0) {
        type = WT_HAND;
        default_count = 5;
    } else {
        fprintf(stderr, "error: unknown workload type '%s'\n", type_str);
        return 1;
    }

    if (type != WT_HAND && !have_seed) {
        fprintf(stderr, "error: --seed is required for type '%s'\n", type_str);
        return 1;
    }

    if (type == WT_HAND) {
        count = 5;
    } else if (count < 0) {
        count = default_count;
    }

    Workload w;
    memset(&w, 0, sizeof(w));
    w.count = (size_t)count;
    w.procs = xcalloc((size_t)count, sizeof(WorkerRecord));

    Rng rng;
    rng_seed(&rng, seed);

    switch (type) {
        case WT_CPU:        fill_cpu_bound(&rng, count, w.procs); break;
        case WT_IO:         fill_io_bound(&rng, count, w.procs); break;
        case WT_MIXED:      fill_mixed(&rng, count, w.procs); break;
        case WT_STARVATION: fill_starvation(&rng, count, w.procs); break;
        case WT_HAND:       fill_hand_calc(w.procs); break;
    }

    FILE *fp = stdout;
    if (out_path) {
        fp = fopen(out_path, "w");
        if (!fp) {
            fprintf(stderr, "error: cannot open output '%s': %s\n", out_path, strerror(errno));
            workload_free(&w);
            return 1;
        }
    }

    fprintf(fp, "# Workload type: %s | seed: %" PRIu64 " | count: %d\n", type_str, seed, count);
    fprintf(fp, "# Format: pid arrival priority cpu,io,cpu,...\n");
    char bbuf[1024];
    for (size_t i = 0; i < w.count; i++) {
        const WorkerRecord *r = &w.procs[i];
        if (workload_format_bursts(r, bbuf, sizeof(bbuf)) != 0) {
            fprintf(stderr, "error: burst formatting overflow for pid %d\n", r->workload_pid);
            if (out_path) fclose(fp);
            workload_free(&w);
            return 1;
        }
        fprintf(fp, "%d %d %d %s\n", r->workload_pid, r->arrival, r->priority, bbuf);
    }

    if (out_path) {
        if (ferror(fp) || fclose(fp) != 0) {
            fprintf(stderr, "error: failed writing '%s'\n", out_path);
            workload_free(&w);
            return 1;
        }
    }

    workload_free(&w);
    return 0;
}
