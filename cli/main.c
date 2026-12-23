#include "common.h"
#include "export.h"
#include "launcher.h"
#include "runner.h"
#include "workload_io.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage: %s -f <workload.txt> [options]\n"
            "Options:\n"
            "  -f, --file <path>          Workload file (required)\n"
            "  --alg <list|all>           Comma-separated: fcfs,sjf_pred,sjf_oracle,srtf_pred,\n"
            "                             srtf_oracle,prio_np,prio_p,rr,mlfq (default: all)\n"
            "  --cs <n>                   Context switch cost (default: %d)\n"
            "  --alpha <f>                EWMA alpha in [0,1] (default: %.1f)\n"
            "  --tau0 <f>                 Initial burst prediction > 0 (default: %.1f)\n"
            "  --aging <n>                Priority aging interval, 0=off (default: %d)\n"
            "  --quantum <n>              RR quantum >= 1 (default: %d)\n"
            "  --mlfq-queues <2..5>       Number of MLFQ queues (default: %d)\n"
            "  --mlfq-quanta <q0,q1,...>  MLFQ quanta (last queue is FCFS / 0)\n"
            "  --mlfq-boost <n>           MLFQ boost interval, 0=off (default: %d)\n"
            "  --format <json|csv|text>   Output format (default: json)\n"
            "  --out <path>               Output file path (default: stdout)\n"
            "  --worker-bin <path>        Override path to worker binary\n",
            prog, DEFAULT_CS, DEFAULT_ALPHA, DEFAULT_TAU0,
            DEFAULT_AGING_INTERVAL, DEFAULT_RR_QUANTUM,
            DEFAULT_MLFQ_QUEUES, DEFAULT_MLFQ_BOOST);
}

static int parse_alg_list(const char *arg, uint32_t *out_mask) {
    if (strcmp(arg, "all") == 0) {
        *out_mask = (1u << ALG_COUNT) - 1u;
        return 0;
    }
    uint32_t mask = 0;
    const char *p = arg;
    while (*p) {
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len == 0 || len >= 64) {
            return -1;
        }
        char tok[64];
        memcpy(tok, p, len);
        tok[len] = '\0';
        AlgId id;
        if (!alg_id_from_key(tok, &id)) {
            fprintf(stderr, "error: unknown algorithm '%s'\n", tok);
            return -1;
        }
        mask |= (1u << (int)id);
        if (!comma) break;
        p = comma + 1;
    }
    if (mask == 0) return -1;
    *out_mask = mask;
    return 0;
}

static int parse_int_arg(const char *s, int32_t lo, int32_t hi, int32_t *out) {
    errno = 0;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (errno != 0 || !end || *end != '\0' || v < lo || v > hi) {
        return -1;
    }
    *out = (int32_t)v;
    return 0;
}

static int parse_mlfq_quanta(const char *arg, int32_t quanta[MAX_MLFQ_Q], int32_t *out_n) {
    int32_t count = 0;
    const char *p = arg;
    while (*p) {
        if (count >= MAX_MLFQ_Q) return -1;
        const char *comma = strchr(p, ',');
        size_t len = comma ? (size_t)(comma - p) : strlen(p);
        if (len == 0 || len >= 32) return -1;
        char tok[32];
        memcpy(tok, p, len);
        tok[len] = '\0';
        int32_t val = 0;
        if (parse_int_arg(tok, 0, 100000, &val) != 0) return -1;
        quanta[count++] = val;
        if (!comma) break;
        p = comma + 1;
    }
    if (count < MIN_MLFQ_Q) return -1;
    quanta[count - 1] = 0; /* last queue is always FCFS */
    *out_n = count;
    return 0;
}

int main(int argc, char **argv) {
    const char *file_path = NULL;
    const char *out_path = NULL;
    const char *format = "json";
    const char *worker_bin = NULL;
    bool explicit_quanta = false;
    int32_t parsed_quanta_count = 0;

    SimConfig cfg;
    sim_config_default(&cfg);

    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "-f") == 0 || strcmp(argv[i], "--file") == 0) && i + 1 < argc) {
            file_path = argv[++i];
        } else if (strcmp(argv[i], "--alg") == 0 && i + 1 < argc) {
            if (parse_alg_list(argv[++i], &cfg.alg_mask) != 0) return 1;
        } else if (strcmp(argv[i], "--cs") == 0 && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 1000, &cfg.cs) != 0) {
                fprintf(stderr, "error: invalid --cs '%s'\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--alpha") == 0 && i + 1 < argc) {
            char *end = NULL;
            double v = strtod(argv[++i], &end);
            if (!end || *end != '\0' || v < 0.0 || v > 1.0) {
                fprintf(stderr, "error: invalid --alpha '%s' (must be in [0,1])\n", argv[i]);
                return 1;
            }
            cfg.alpha = v;
        } else if (strcmp(argv[i], "--tau0") == 0 && i + 1 < argc) {
            char *end = NULL;
            double v = strtod(argv[++i], &end);
            if (!end || *end != '\0' || v <= 0.0 || v > 1e6) {
                fprintf(stderr, "error: invalid --tau0 '%s' (must be > 0)\n", argv[i]);
                return 1;
            }
            cfg.tau0 = v;
        } else if (strcmp(argv[i], "--aging") == 0 && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 100000, &cfg.aging_interval) != 0) {
                fprintf(stderr, "error: invalid --aging '%s'\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--quantum") == 0 && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 1, 100000, &cfg.rr_quantum) != 0) {
                fprintf(stderr, "error: invalid --quantum '%s'\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--mlfq-queues") == 0 && i + 1 < argc) {
            if (parse_int_arg(argv[++i], MIN_MLFQ_Q, MAX_MLFQ_Q, &cfg.mlfq_queues) != 0) {
                fprintf(stderr, "error: invalid --mlfq-queues '%s' (must be 2..5)\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--mlfq-quanta") == 0 && i + 1 < argc) {
            if (parse_mlfq_quanta(argv[++i], cfg.mlfq_quanta, &parsed_quanta_count) != 0) {
                fprintf(stderr, "error: invalid --mlfq-quanta '%s'\n", argv[i]);
                return 1;
            }
            explicit_quanta = true;
        } else if (strcmp(argv[i], "--mlfq-boost") == 0 && i + 1 < argc) {
            if (parse_int_arg(argv[++i], 0, 1000000, &cfg.mlfq_boost) != 0) {
                fprintf(stderr, "error: invalid --mlfq-boost '%s'\n", argv[i]);
                return 1;
            }
        } else if (strcmp(argv[i], "--format") == 0 && i + 1 < argc) {
            format = argv[++i];
        } else if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--out") == 0) && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--worker-bin") == 0 && i + 1 < argc) {
            worker_bin = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "error: unknown or incomplete option '%s'\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }

    if (!file_path) {
        fprintf(stderr, "error: -f <workload.txt> is required\n");
        usage(argv[0]);
        return 1;
    }

    if (explicit_quanta) {
        cfg.mlfq_queues = parsed_quanta_count;
    } else {
        /* Fill sensible doubling defaults if only --mlfq-queues was overridden */
        int32_t q = 2;
        if (cfg.mlfq_queues <= 3) q = 4;
        for (int i = 0; i < cfg.mlfq_queues - 1; i++) {
            if (cfg.mlfq_quanta[i] <= 0) {
                cfg.mlfq_quanta[i] = q;
            }
            q *= 2;
        }
        cfg.mlfq_quanta[cfg.mlfq_queues - 1] = 0;
    }

    char err[512] = {0};
    Workload spec, live;
    if (workload_load_file(file_path, &spec, err, sizeof(err)) != 0) {
        fprintf(stderr, "error: %s\n", err);
        return 1;
    }

    if (launcher_collect_workload(&spec, worker_bin, &live, err, sizeof(err)) != 0) {
        fprintf(stderr, "error: %s\n", err);
        workload_free(&spec);
        return 1;
    }
    workload_free(&spec);

    SimBatch batch;
    if (sched_run_parallel(&live, &cfg, &batch, err, sizeof(err)) != 0) {
        fprintf(stderr, "error: %s\n", err);
        workload_free(&live);
        return 1;
    }

    FILE *fp = stdout;
    if (out_path) {
        fp = fopen(out_path, "w");
        if (!fp) {
            fprintf(stderr, "error: cannot open output '%s': %s\n", out_path, strerror(errno));
            sim_batch_free(&batch);
            workload_free(&live);
            return 1;
        }
    }

    int rc = 0;
    if (strcmp(format, "json") == 0) {
        rc = export_sim_json(fp, &live, &cfg, &batch);
    } else if (strcmp(format, "csv") == 0) {
        rc = export_summary_csv(fp, &batch);
    } else if (strcmp(format, "csv-procs") == 0) {
        rc = export_processes_csv(fp, &batch);
    } else if (strcmp(format, "text") == 0) {
        rc = export_summary_text(fp, &live, &cfg, &batch);
    } else {
        fprintf(stderr, "error: unknown format '%s' (expected json, csv, csv-procs, or text)\n", format);
        rc = -1;
    }

    if (out_path && fclose(fp) != 0) {
        rc = -1;
    }

    sim_batch_free(&batch);
    workload_free(&live);
    return rc == 0 ? 0 : 1;
}
