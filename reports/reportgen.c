#include "chart.h"
#include "common.h"
#include "export.h"
#include "launcher.h"
#include "runner.h"
#include "workload_io.h"

#include <errno.h>
#include <fontconfig/fontconfig.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
    STANDARD_WORKLOADS = 3,
    RR_QUANTUM_COUNT = 20,
    MLFQ_CONFIG_COUNT = 4,
    RR_METRIC_COUNT = 4,
    STUDY_METRIC_COUNT = 3
};

static const char *const workload_ids[STANDARD_WORKLOADS] = {
    "cpu_bound", "io_bound", "mixed"
};
static const char *const workload_names[STANDARD_WORKLOADS] = {
    "CPU-bound", "I/O-bound", "Mixed"
};
static const int32_t mlfq_queue_counts[MLFQ_CONFIG_COUNT] = {2, 3, 4, 5};
static const int32_t mlfq_quanta[MLFQ_CONFIG_COUNT][MAX_MLFQ_Q] = {
    {4, 0, 0, 0, 0},
    {4, 8, 0, 0, 0},
    {2, 4, 8, 0, 0},
    {2, 4, 8, 16, 0}
};
static const char *const mlfq_quanta_names[MLFQ_CONFIG_COUNT] = {
    "4,0", "4,8,0", "2,4,8,0", "2,4,8,16,0"
};
typedef struct {
    double avg_waiting;
    double avg_turnaround;
    double avg_response;
    int32_t context_switches;
} StudyResult;

typedef struct {
    double tat_mean;
    double response_mean;
    int64_t switches;
    double score;
} Candidate;

static int make_directories(const char *path) {
    char copy[PATH_MAX];
    const size_t length = strlen(path);
    if (length == 0 || length >= sizeof(copy)) {
        fprintf(stderr, "reportgen: invalid output directory path\n");
        return -1;
    }
    memcpy(copy, path, length + 1);
    for (char *p = copy + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
                fprintf(stderr, "reportgen: mkdir '%s': %s\n", copy, strerror(errno));
                return -1;
            }
            *p = '/';
        }
    }
    if (mkdir(copy, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "reportgen: mkdir '%s': %s\n", copy, strerror(errno));
        return -1;
    }
    return 0;
}

static int open_output(const char *directory, const char *name, FILE **out) {
    char path[PATH_MAX];
    const int written = snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (written < 0 || (size_t)written >= sizeof(path)) {
        fprintf(stderr, "reportgen: output path is too long\n");
        return -1;
    }
    *out = fopen(path, "w");
    if (!*out) {
        fprintf(stderr, "reportgen: cannot create '%s': %s\n", path, strerror(errno));
        return -1;
    }
    return 0;
}

static int collect_workload(const char *id, const char *worker_path,
                            Workload *out, char *error, size_t error_size) {
    char path[PATH_MAX];
    if (snprintf(path, sizeof(path), "workloads/%s.txt", id) >= (int)sizeof(path)) {
        snprintf(error, error_size, "workload path is too long");
        return -1;
    }
    Workload spec = {0};
    if (workload_load_file(path, &spec, error, error_size) != 0) {
        return -1;
    }
    if (launcher_collect_workload(&spec, worker_path, out, error, error_size) != 0) {
        workload_free(&spec);
        return -1;
    }
    workload_free(&spec);
    return 0;
}

static int write_json_file(const char *directory, const char *name,
                           const Workload *workload, const SimConfig *config,
                           const SimBatch *batch) {
    FILE *file = NULL;
    if (open_output(directory, name, &file) != 0) return -1;
    const int rc = export_sim_json(file, workload, config, batch);
    if (fclose(file) != 0 || rc != 0) {
        fprintf(stderr, "reportgen: failed writing %s\n", name);
        return -1;
    }
    return 0;
}

static int run_one(const Workload *workload, SimConfig *config, AlgId alg,
                   AlgResult *result, char *error, size_t error_size) {
    config->alg_mask = 1u << (unsigned int)alg;
    return sched_run_single(workload, config, alg, result, error, error_size);
}

static int run_rr_study(const Workload workloads[STANDARD_WORKLOADS],
                        StudyResult results[STANDARD_WORKLOADS][RR_QUANTUM_COUNT],
                        double chart_values[STANDARD_WORKLOADS * RR_METRIC_COUNT * RR_QUANTUM_COUNT],
                        Candidate candidates[RR_QUANTUM_COUNT],
                        char *error, size_t error_size) {
    SimConfig config;
    sim_config_default(&config);
    config.cs = 1;
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        for (size_t q = 0; q < RR_QUANTUM_COUNT; q++) {
            config.rr_quantum = (int32_t)q + 1;
            AlgResult result = {0};
            if (run_one(&workloads[w], &config, ALG_RR, &result, error, error_size) != 0) {
                return -1;
            }
            StudyResult *row = &results[w][q];
            row->avg_waiting = result.avg_waiting;
            row->avg_turnaround = result.avg_turnaround;
            row->avg_response = result.avg_response;
            row->context_switches = result.cs_count;
            const double values[RR_METRIC_COUNT] = {
                row->avg_waiting, row->avg_turnaround,
                row->avg_response, (double)row->context_switches
            };
            for (size_t m = 0; m < RR_METRIC_COUNT; m++) {
                chart_values[(w * RR_METRIC_COUNT + m) * RR_QUANTUM_COUNT + q] = values[m];
            }
            alg_result_free(&result);
        }
    }

    double best_tat = HUGE_VAL;
    double best_response = HUGE_VAL;
    for (size_t q = 0; q < RR_QUANTUM_COUNT; q++) {
        candidates[q].tat_mean = 0.0;
        candidates[q].response_mean = 0.0;
        candidates[q].switches = 0;
        for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
            candidates[q].tat_mean += results[w][q].avg_turnaround / STANDARD_WORKLOADS;
            candidates[q].response_mean += results[w][q].avg_response / STANDARD_WORKLOADS;
            candidates[q].switches += results[w][q].context_switches;
        }
        if (candidates[q].tat_mean < best_tat) best_tat = candidates[q].tat_mean;
        if (candidates[q].response_mean < best_response) best_response = candidates[q].response_mean;
    }
    for (size_t q = 0; q < RR_QUANTUM_COUNT; q++) {
        candidates[q].score = candidates[q].tat_mean / best_tat +
                              candidates[q].response_mean / best_response;
    }
    return 0;
}

static int run_mlfq_study(const Workload workloads[STANDARD_WORKLOADS],
                          StudyResult results[STANDARD_WORKLOADS][MLFQ_CONFIG_COUNT],
                          double chart_values[STANDARD_WORKLOADS * MLFQ_CONFIG_COUNT * STUDY_METRIC_COUNT],
                          Candidate candidates[MLFQ_CONFIG_COUNT],
                          char *error, size_t error_size) {
    SimConfig config;
    sim_config_default(&config);
    config.cs = 1;
    config.mlfq_boost = 100;
    for (size_t c = 0; c < MLFQ_CONFIG_COUNT; c++) {
        config.mlfq_queues = mlfq_queue_counts[c];
        memcpy(config.mlfq_quanta, mlfq_quanta[c], sizeof(config.mlfq_quanta));
        for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
            AlgResult result = {0};
            if (run_one(&workloads[w], &config, ALG_MLFQ, &result, error, error_size) != 0) {
                return -1;
            }
            StudyResult *row = &results[w][c];
            row->avg_waiting = result.avg_waiting;
            row->avg_turnaround = result.avg_turnaround;
            row->avg_response = result.avg_response;
            row->context_switches = result.cs_count;
            chart_values[(w * MLFQ_CONFIG_COUNT + c) * STUDY_METRIC_COUNT] =
                row->avg_waiting;
            chart_values[(w * MLFQ_CONFIG_COUNT + c) * STUDY_METRIC_COUNT + 1] =
                row->avg_turnaround;
            chart_values[(w * MLFQ_CONFIG_COUNT + c) * STUDY_METRIC_COUNT + 2] =
                row->avg_response;
            alg_result_free(&result);
        }
    }

    double best_tat = HUGE_VAL;
    double best_response = HUGE_VAL;
    for (size_t c = 0; c < MLFQ_CONFIG_COUNT; c++) {
        candidates[c].tat_mean = 0.0;
        candidates[c].response_mean = 0.0;
        candidates[c].switches = 0;
        for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
            candidates[c].tat_mean += results[w][c].avg_turnaround / STANDARD_WORKLOADS;
            candidates[c].response_mean += results[w][c].avg_response / STANDARD_WORKLOADS;
            candidates[c].switches += results[w][c].context_switches;
        }
        if (candidates[c].tat_mean < best_tat) best_tat = candidates[c].tat_mean;
        if (candidates[c].response_mean < best_response) best_response = candidates[c].response_mean;
    }
    for (size_t c = 0; c < MLFQ_CONFIG_COUNT; c++) {
        candidates[c].score = candidates[c].tat_mean / best_tat +
                              candidates[c].response_mean / best_response;
    }
    return 0;
}

static size_t choose_candidate(const Candidate *candidates, size_t count) {
    size_t best = 0;
    for (size_t i = 1; i < count; i++) {
        if (candidates[i].score < candidates[best].score - 1e-10 ||
            (fabs(candidates[i].score - candidates[best].score) <= 1e-10 &&
             candidates[i].switches < candidates[best].switches)) {
            best = i;
        }
    }
    return best;
}

static size_t choose_workload_candidate(const StudyResult *rows, size_t count,
                                        size_t stride) {
    double best_tat = HUGE_VAL;
    double best_response = HUGE_VAL;
    for (size_t i = 0; i < count; i++) {
        const StudyResult *row = &rows[i * stride];
        if (row->avg_turnaround < best_tat) best_tat = row->avg_turnaround;
        if (row->avg_response < best_response) best_response = row->avg_response;
    }
    size_t best = 0;
    double best_score = HUGE_VAL;
    for (size_t i = 0; i < count; i++) {
        const StudyResult *row = &rows[i * stride];
        const double score = row->avg_turnaround / best_tat + row->avg_response / best_response;
        if (score < best_score - 1e-10 ||
            (fabs(score - best_score) <= 1e-10 &&
             row->context_switches < rows[best * stride].context_switches)) {
            best = i;
            best_score = score;
        }
    }
    return best;
}

static int write_rr_csv(const char *directory,
                        StudyResult results[STANDARD_WORKLOADS][RR_QUANTUM_COUNT],
                        const Candidate candidates[RR_QUANTUM_COUNT]) {
    FILE *file = NULL;
    if (open_output(directory, "rr-study.csv", &file) != 0) return -1;
    fprintf(file, "workload,quantum,avg_waiting,avg_turnaround,avg_response,context_switches,"
                  "overall_score\n");
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        for (size_t q = 0; q < RR_QUANTUM_COUNT; q++) {
            const StudyResult *r = &results[w][q];
            fprintf(file, "%s,%zu,%.4f,%.4f,%.4f,%d,%.8f\n",
                    workload_ids[w], q + 1, r->avg_waiting, r->avg_turnaround,
                    r->avg_response, r->context_switches, candidates[q].score);
        }
    }
    return fclose(file) == 0 ? 0 : -1;
}

static int write_mlfq_csv(const char *directory,
                          StudyResult results[STANDARD_WORKLOADS][MLFQ_CONFIG_COUNT],
                          const Candidate candidates[MLFQ_CONFIG_COUNT]) {
    FILE *file = NULL;
    if (open_output(directory, "mlfq-study.csv", &file) != 0) return -1;
    fprintf(file, "workload,queues,quanta,avg_waiting,avg_turnaround,avg_response,"
                  "context_switches,overall_score\n");
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        for (size_t c = 0; c < MLFQ_CONFIG_COUNT; c++) {
            const StudyResult *r = &results[w][c];
            fprintf(file, "%s,%d,\"%s\",%.4f,%.4f,%.4f,%d,%.8f\n",
                    workload_ids[w], mlfq_queue_counts[c], mlfq_quanta_names[c],
                    r->avg_waiting, r->avg_turnaround, r->avg_response,
                    r->context_switches, candidates[c].score);
        }
    }
    return fclose(file) == 0 ? 0 : -1;
}

static int write_comparison_csv(const char *directory, const SimBatch batches[STANDARD_WORKLOADS]) {
    FILE *file = NULL;
    if (open_output(directory, "comparison.csv", &file) != 0) return -1;
    fprintf(file, "workload,alg_id,name,makespan,avg_turnaround,avg_waiting,avg_response,"
                  "max_waiting,throughput,cpu_util_pct,overhead_pct,idle_pct,cs_count,"
                  "mae_pred_error\n");
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        for (size_t a = 0; a < batches[w].count; a++) {
            const AlgResult *r = &batches[w].results[a];
            fprintf(file, "%s,%s,\"%s\",%d,%.4f,%.4f,%.4f,%d,%.6f,%.4f,%.4f,%.4f,%d,",
                    workload_ids[w], alg_id_key(r->alg), r->name, r->makespan,
                    r->avg_turnaround, r->avg_waiting, r->avg_response,
                    r->max_waiting, r->throughput, r->cpu_util_pct,
                    r->overhead_pct, r->idle_pct, r->cs_count);
            if (r->has_pred_error) fprintf(file, "%.5f\n", r->mae_pred_error);
            else fputc('\n', file);
        }
    }
    return fclose(file) == 0 ? 0 : -1;
}

static int run_starvation(const char *directory, char *markdown, size_t markdown_size,
                          char *error, size_t error_size) {
    Workload workload = {0};
    if (collect_workload("starvation", "./worker", &workload, error, error_size) != 0) {
        return -1;
    }
    FILE *file = NULL;
    if (open_output(directory, "starvation-aging.csv", &file) != 0) {
        workload_free(&workload);
        return -1;
    }
    fprintf(file, "algorithm,aging_interval,pid,avg_waiting,max_waiting,first_exec,response,"
                  "context_switches\n");
    size_t used = 0;
    used += (size_t)snprintf(markdown + used, markdown_size - used,
                             "| Algorithm | Aging interval | PID 2 waiting | First execution | Response | Context switches |\n"
                             "|---|---:|---:|---:|---:|---:|\n");
    const AlgId algorithms[] = {ALG_PRIO_NP, ALG_PRIO_P};
    for (size_t a = 0; a < sizeof(algorithms) / sizeof(algorithms[0]); a++) {
        for (int setting = 0; setting < 2; setting++) {
            SimConfig config;
            sim_config_default(&config);
            config.cs = 1;
            config.aging_interval = setting == 0 ? 0 : DEFAULT_AGING_INTERVAL;
            AlgResult result = {0};
            if (run_one(&workload, &config, algorithms[a], &result, error, error_size) != 0) {
                fclose(file);
                workload_free(&workload);
                return -1;
            }
            for (size_t p = 0; p < result.proc_count; p++) {
                const ProcMetrics *m = &result.proc_metrics[p];
                fprintf(file, "%s,%d,%d,%.4f,%d,%d,%d,%d\n",
                        alg_id_key(result.alg), config.aging_interval, m->pid,
                        result.avg_waiting, result.max_waiting,
                        m->first_exec, m->response, result.cs_count);
                if (m->pid == 2 && used < markdown_size) {
                    used += (size_t)snprintf(markdown + used, markdown_size - used,
                                              "| %s | %d | %d | %d | %d | %d |\n",
                                              result.name, config.aging_interval,
                                              m->waiting, m->first_exec, m->response,
                                              result.cs_count);
                }
            }
            alg_result_free(&result);
        }
    }
    const int close_rc = fclose(file);
    workload_free(&workload);
    return close_rc == 0 ? 0 : -1;
}

static int write_report(const char *out_dir,
                        const SimBatch batches[STANDARD_WORKLOADS],
                        const Candidate rr_candidates[RR_QUANTUM_COUNT],
                        const Candidate mlfq_candidates[MLFQ_CONFIG_COUNT],
                        StudyResult rr_results[STANDARD_WORKLOADS][RR_QUANTUM_COUNT],
                        StudyResult mlfq_results[STANDARD_WORKLOADS][MLFQ_CONFIG_COUNT],
                        const char *starvation_table) {
    char report_path[PATH_MAX];
    int path_length = snprintf(report_path, sizeof(report_path), "%s/REPORT.md", out_dir);
    if (path_length < 0 || (size_t)path_length >= sizeof(report_path)) {
        fprintf(stderr, "reportgen: report path is too long\n");
        return -1;
    }
    FILE *file = fopen(report_path, "w");
    if (!file) {
        fprintf(stderr, "reportgen: cannot write %s: %s\n", report_path, strerror(errno));
        return -1;
    }
    const size_t rr_winner = choose_candidate(rr_candidates, RR_QUANTUM_COUNT);
    const size_t mlfq_winner = choose_candidate(mlfq_candidates, MLFQ_CONFIG_COUNT);
    fprintf(file,
            "# CPU Scheduling Simulator Report\n\n"
            "Generated by `make report` from the deterministic simulator engine. "
            "Every metric and chart below is computed from the committed workload files. "
            "Both studies select the lowest normalized sum of mean turnaround and response "
            "across the three standard workloads; ties prefer fewer context switches.\n\n"
            "## Workloads and method\n\n"
            "| Workload | File | Processes | Seed |\n|---|---|---:|---:|\n"
            "| CPU-bound | `cpu_bound.txt` | 12 | 1001 |\n"
            "| I/O-bound | `io_bound.txt` | 12 | 2002 |\n"
            "| Mixed | `mixed.txt` | 12 | 3003 |\n"
            "| Starvation | `starvation.txt` | 8 | 4004 |\n"
            "| Hand verification | `hand_calc.txt` | 5 | fixed |\n\n"
            "The main comparison runs all nine algorithms with the default prediction and "
            "aging settings. Context-switch cost is one time unit. Burst oracle variants "
            "are labelled separately from prediction-based SJF/SRTF. Each workload's "
            "algorithm implementations run through the same simulation engine.\n\n");

    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        fprintf(file, "### %s workload\n\n"
                      "![%s scheduling timeline](%s-gantt.png)\n\n"
                      "![%s algorithm comparison](%s-comparison.png)\n\n"
                      "| Algorithm | Makespan | Avg turnaround | Avg waiting | Avg response | Max waiting | Throughput | CPU utilization | CS | Prediction MAE |\n"
                      "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n",
                workload_names[w], workload_names[w], workload_ids[w],
                workload_names[w], workload_ids[w]);
        for (size_t a = 0; a < batches[w].count; a++) {
            const AlgResult *r = &batches[w].results[a];
            fprintf(file, "| %s | %d | %.2f | %.2f | %.2f | %d | %.4f | %.2f%% | %d | ",
                    r->name, r->makespan, r->avg_turnaround, r->avg_waiting,
                    r->avg_response, r->max_waiting, r->throughput,
                    r->cpu_util_pct, r->cs_count);
            if (r->has_pred_error) fprintf(file, "%.4f |\n", r->mae_pred_error);
            else fprintf(file, "N/A |\n");
        }
        fprintf(file, "\n");
    }

    fprintf(file,
            "## Round Robin quantum study\n\n"
            "Quantum `q = 1..20`; context-switch cost `cs = 1`; all three standard workloads "
            "are included. The selection objective is `score = M_tat / best_tat + "
            "M_response / best_response`, where each M is the mean across workloads. "
            "Ties prefer fewer switches, then smaller quantum.\n\n"
            "![RR quantum study: waiting, turnaround, response, and context switches](../reports/rr-study.png)\n\n"
            "| Quantum | Mean turnaround | Mean response | Total switches | Normalized score |\n"
            "|---:|---:|---:|---:|---:|\n");
    for (size_t q = 0; q < RR_QUANTUM_COUNT; q++) {
        fprintf(file, "| %zu | %.3f | %.3f | %lld | %.6f |\n",
                q + 1, rr_candidates[q].tat_mean, rr_candidates[q].response_mean,
                (long long)rr_candidates[q].switches, rr_candidates[q].score);
    }
    fprintf(file, "\nSelected quantum: **%zu** (score %.6f). Per-workload winners:\n\n",
            rr_winner + 1, rr_candidates[rr_winner].score);
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        const size_t winner = choose_workload_candidate(&rr_results[w][0],
                                                        RR_QUANTUM_COUNT, 1);
        fprintf(file, "- %s: q=%zu (turnaround %.2f, response %.2f, switches %d)\n",
                workload_names[w], winner + 1, rr_results[w][winner].avg_turnaround,
                rr_results[w][winner].avg_response, rr_results[w][winner].context_switches);
    }

    fprintf(file,
            "\n## MLFQ queue-count study\n\n"
            "Each configuration uses `cs = 1` and boost interval `100`. The lowest queue is "
            "FCFS (`0`); the exact quanta are listed below. The same normalized turnaround "
            "plus response rule applies; ties prefer fewer total switches, then fewer queues.\n\n"
            "![MLFQ queue study](../reports/mlfq-study.png)\n\n"
            "| Queues | Quanta | Mean turnaround | Mean response | Total switches | Normalized score |\n"
            "|---:|---|---:|---:|---:|---:|\n");
    for (size_t c = 0; c < MLFQ_CONFIG_COUNT; c++) {
        fprintf(file, "| %d | `%s` | %.3f | %.3f | %lld | %.6f |\n",
                mlfq_queue_counts[c], mlfq_quanta_names[c],
                mlfq_candidates[c].tat_mean, mlfq_candidates[c].response_mean,
                (long long)mlfq_candidates[c].switches, mlfq_candidates[c].score);
    }
    fprintf(file, "\nSelected configuration: **%d queues, quanta `%s`** (score %.6f). "
                  "Per-workload winners:\n\n",
            mlfq_queue_counts[mlfq_winner], mlfq_quanta_names[mlfq_winner],
            mlfq_candidates[mlfq_winner].score);
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        const size_t winner = choose_workload_candidate(&mlfq_results[w][0],
                                                        MLFQ_CONFIG_COUNT, 1);
        fprintf(file, "- %s: %d queues, quanta `%s` (turnaround %.2f, response %.2f, switches %d)\n",
                workload_names[w], mlfq_queue_counts[winner], mlfq_quanta_names[winner],
                mlfq_results[w][winner].avg_turnaround,
                mlfq_results[w][winner].avg_response,
                mlfq_results[w][winner].context_switches);
    }

    fprintf(file,
            "\n## Priority aging and starvation\n\n"
            "The starvation workload compares aging disabled (`0`) with the default interval "
            "(5) for both non-preemptive and preemptive priority scheduling. Aging improves "
            "access under non-preemptive priority in this workload; preemptive priority also "
            "shows the reset-on-dispatch trade-off.\n\n"
            "%s\n"
            "## Limitations\n\n"
            "- I/O devices are unlimited, so I/O bursts do not contend for a device.\n"
            "- The simulator uses discrete integer time and models useful CPU ticks and "
            "context-switch overhead; it is not a wall-clock benchmark.\n"
            "- Oracle SJF/SRTF use future burst lengths and are comparison bounds, not "
            "implementable prediction policies.\n"
            "- Results depend on the committed synthetic workloads and selected settings; "
            "they should not be generalized as universal workload rankings.\n",
            starvation_table);
    return fclose(file) == 0 ? 0 : -1;
}

static int generate_reports(const char *out_dir) {
    if (make_directories(out_dir) != 0) return -1;
    char worker_path[PATH_MAX];
    if (!realpath("./worker", worker_path)) {
        fprintf(stderr, "reportgen: cannot resolve ./worker: %s\n", strerror(errno));
        return -1;
    }

    Workload workloads[STANDARD_WORKLOADS] = {0};
    SimBatch batches[STANDARD_WORKLOADS] = {0};
    char error[512] = {0};
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        if (collect_workload(workload_ids[w], worker_path, &workloads[w],
                             error, sizeof(error)) != 0) {
            fprintf(stderr, "reportgen: %s\n", error);
            goto fail;
        }
        SimConfig config;
        sim_config_default(&config);
        config.alg_mask = (1u << ALG_COUNT) - 1u;
        if (sched_run_parallel(&workloads[w], &config, &batches[w],
                               error, sizeof(error)) != 0) {
            fprintf(stderr, "reportgen: %s\n", error);
            goto fail;
        }
        char name[96];
        snprintf(name, sizeof(name), "%s.json", workload_ids[w]);
        if (write_json_file(out_dir, name, &workloads[w], &config, &batches[w]) != 0) {
            goto fail;
        }
        snprintf(name, sizeof(name), "%s-gantt.png", workload_ids[w]);
        char image_path[PATH_MAX];
        snprintf(image_path, sizeof(image_path), "%s/%s", out_dir, name);
        if (chart_write_gantt_png(&batches[w], image_path, 1800, 560) != 0) {
            fprintf(stderr, "reportgen: failed rendering %s\n", image_path);
            goto fail;
        }
        snprintf(name, sizeof(name), "%s-comparison.png", workload_ids[w]);
        snprintf(image_path, sizeof(image_path), "%s/%s", out_dir, name);
        if (chart_write_comparison_png(&batches[w], image_path, 1500, 620) != 0) {
            fprintf(stderr, "reportgen: failed rendering %s\n", image_path);
            goto fail;
        }
    }

    StudyResult rr_results[STANDARD_WORKLOADS][RR_QUANTUM_COUNT] = {{{0}}};
    StudyResult mlfq_results[STANDARD_WORKLOADS][MLFQ_CONFIG_COUNT] = {{{0}}};
    double rr_chart[STANDARD_WORKLOADS * RR_METRIC_COUNT * RR_QUANTUM_COUNT] = {0};
    double mlfq_chart[STANDARD_WORKLOADS * MLFQ_CONFIG_COUNT * STUDY_METRIC_COUNT] = {0};
    Candidate rr_candidates[RR_QUANTUM_COUNT] = {{0}};
    Candidate mlfq_candidates[MLFQ_CONFIG_COUNT] = {{0}};
    if (run_rr_study(workloads, rr_results, rr_chart, rr_candidates,
                     error, sizeof(error)) != 0 ||
        run_mlfq_study(workloads, mlfq_results, mlfq_chart, mlfq_candidates,
                       error, sizeof(error)) != 0) {
        fprintf(stderr, "reportgen: %s\n", error);
        goto fail;
    }

    char image_path[PATH_MAX];
    snprintf(image_path, sizeof(image_path), "%s/rr-study.png", out_dir);
    if (chart_write_rr_study_png(rr_chart, image_path, 1400, 820) != 0) {
        fprintf(stderr, "reportgen: failed rendering %s\n", image_path);
        goto fail;
    }
    snprintf(image_path, sizeof(image_path), "%s/mlfq-study.png", out_dir);
    if (chart_write_mlfq_study_png(mlfq_chart, image_path, 1400, 560) != 0) {
        fprintf(stderr, "reportgen: failed rendering %s\n", image_path);
        goto fail;
    }
    if (write_comparison_csv(out_dir, batches) != 0 ||
        write_rr_csv(out_dir, rr_results, rr_candidates) != 0 ||
        write_mlfq_csv(out_dir, mlfq_results, mlfq_candidates) != 0) {
        goto fail;
    }

    char starvation_table[4096] = {0};
    if (run_starvation(out_dir, starvation_table, sizeof(starvation_table),
                       error, sizeof(error)) != 0) {
        fprintf(stderr, "reportgen: %s\n", error);
        goto fail;
    }
    if (write_report(out_dir, batches, rr_candidates, mlfq_candidates,
                     rr_results, mlfq_results, starvation_table) != 0) {
        goto fail;
    }

    const size_t rr_winner = choose_candidate(rr_candidates, RR_QUANTUM_COUNT);
    const size_t mlfq_winner = choose_candidate(mlfq_candidates, MLFQ_CONFIG_COUNT);
    printf("Reports written to %s\n"
           "RR selection: q=%zu (score %.6f)\n"
           "MLFQ selection: %d queues [%s] (score %.6f)\n",
           out_dir, rr_winner + 1, rr_candidates[rr_winner].score,
           mlfq_queue_counts[mlfq_winner], mlfq_quanta_names[mlfq_winner],
           mlfq_candidates[mlfq_winner].score);

    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        sim_batch_free(&batches[w]);
        workload_free(&workloads[w]);
    }
    return 0;

fail:
    for (size_t w = 0; w < STANDARD_WORKLOADS; w++) {
        sim_batch_free(&batches[w]);
        workload_free(&workloads[w]);
    }
    return -1;
}

int main(int argc, char **argv) {
    const char *out_dir = "reports";
    for (int i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "--out-dir") == 0 || strcmp(argv[i], "-o") == 0) &&
            i + 1 < argc) {
            out_dir = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("Usage: %s [--out-dir DIRECTORY]\n", argv[0]);
            return 0;
        } else {
            fprintf(stderr, "reportgen: unknown or incomplete option '%s'\n", argv[i]);
            return 2;
        }
    }
    const int rc = generate_reports(out_dir);
    cairo_debug_reset_static_data();
    FcFini();
    return rc == 0 ? 0 : 1;
}
