#include "export.h"

#include <stdio.h>

int export_summary_csv(FILE *fp, const SimBatch *batch) {
    fprintf(fp,
            "alg_id,name,makespan,useful_time,overhead_time,idle_time,cs_count,"
            "avg_turnaround,avg_waiting,avg_response,max_waiting,"
            "throughput,cpu_util_pct,overhead_pct,idle_pct,mae_pred_error\n");
    for (size_t i = 0; i < batch->count; i++) {
        const AlgResult *r = &batch->results[i];
        fprintf(fp, "%s,\"%s\",%d,%d,%d,%d,%d,%.4f,%.4f,%.4f,%d,%.6f,%.2f,%.2f,%.2f,",
                alg_id_key(r->alg), r->name, r->makespan, r->useful_time,
                r->overhead_time, r->idle_time, r->cs_count,
                r->avg_turnaround, r->avg_waiting, r->avg_response, r->max_waiting,
                r->throughput, r->cpu_util_pct, r->overhead_pct, r->idle_pct);
        if (r->has_pred_error) {
            fprintf(fp, "%.4f\n", r->mae_pred_error);
        } else {
            fprintf(fp, "\n");
        }
    }
    return ferror(fp) ? -1 : 0;
}

int export_processes_csv(FILE *fp, const SimBatch *batch) {
    fprintf(fp,
            "alg_id,pid,os_pid,arrival,priority,total_cpu,total_io,"
            "first_exec,completion,turnaround,waiting,response,context_switches\n");
    for (size_t a = 0; a < batch->count; a++) {
        const AlgResult *r = &batch->results[a];
        for (size_t i = 0; i < r->proc_count; i++) {
            const ProcMetrics *m = &r->proc_metrics[i];
            fprintf(fp, "%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                    alg_id_key(r->alg), m->pid, m->os_pid, m->arrival, m->base_priority,
                    m->total_cpu, m->total_io, m->first_exec, m->completion,
                    m->turnaround, m->waiting, m->response, m->context_switches);
        }
    }
    return ferror(fp) ? -1 : 0;
}

int export_summary_text(FILE *fp, const Workload *wl, const SimConfig *cfg, const SimBatch *batch) {
    fprintf(fp, "Workload: %s (%zu processes) | cs=%d alpha=%.2f tau0=%.1f aging=%d rr_q=%d mlfq=%dQ boost=%d\n",
            wl->name, wl->count, cfg->cs, cfg->alpha, cfg->tau0,
            cfg->aging_interval, cfg->rr_quantum, cfg->mlfq_queues, cfg->mlfq_boost);
    fprintf(fp, "%-29s %6s %7s %7s %7s %6s %4s %6s %6s %7s\n",
            "Algorithm", "Span", "AvgTAT", "AvgWt", "AvgRsp", "MaxWt", "CS", "Util%", "Ovh%", "MAE");
    fprintf(fp, "-------------------------------------------------------------------------------------------------\n");
    for (size_t i = 0; i < batch->count; i++) {
        const AlgResult *r = &batch->results[i];
        fprintf(fp, "%-29s %6d %7.2f %7.2f %7.2f %6d %4d %6.2f %6.2f ",
                r->name, r->makespan, r->avg_turnaround, r->avg_waiting,
                r->avg_response, r->max_waiting, r->cs_count,
                r->cpu_util_pct, r->overhead_pct);
        if (r->has_pred_error) {
            fprintf(fp, "%7.3f\n", r->mae_pred_error);
        } else {
            fprintf(fp, "%7s\n", "-");
        }
    }
    return ferror(fp) ? -1 : 0;
}
