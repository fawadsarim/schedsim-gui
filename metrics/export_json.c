#include "export.h"

#include <stdio.h>
#include <string.h>

static void json_write_escaped(FILE *fp, const char *s) {
    fputc('"', fp);
    for (const char *p = s ? s : ""; *p; p++) {
        switch (*p) {
            case '"':  fputs("\\\"", fp); break;
            case '\\': fputs("\\\\", fp); break;
            case '\b': fputs("\\b", fp);  break;
            case '\f': fputs("\\f", fp);  break;
            case '\n': fputs("\\n", fp);  break;
            case '\r': fputs("\\r", fp);  break;
            case '\t': fputs("\\t", fp);  break;
            default:
                if ((unsigned char)*p < 0x20) {
                    fprintf(fp, "\\u%04x", (unsigned int)(unsigned char)*p);
                } else {
                    fputc(*p, fp);
                }
        }
    }
    fputc('"', fp);
}

static const char *seg_kind_str(SegKind k) {
    switch (k) {
        case SEG_CPU:  return "cpu";
        case SEG_CS:   return "cs";
        case SEG_IDLE: return "idle";
    }
    return "unknown";
}

int export_sim_json(FILE *fp, const Workload *wl, const SimConfig *cfg, const SimBatch *batch) {
    fprintf(fp, "{\n");
    fprintf(fp, "  \"schema_version\": 1,\n");
    fprintf(fp, "  \"mode\": \"simulate\",\n");

    /* Workload metadata + processes */
    fprintf(fp, "  \"workload\": {\n");
    fprintf(fp, "    \"name\": ");
    json_write_escaped(fp, wl->name);
    fprintf(fp, ",\n    \"source\": ");
    json_write_escaped(fp, wl->source);
    fprintf(fp, ",\n    \"process_count\": %zu,\n", wl->count);
    fprintf(fp, "    \"processes\": [\n");
    for (size_t i = 0; i < wl->count; i++) {
        const WorkerRecord *r = &wl->procs[i];
        fprintf(fp, "      { \"pid\": %d, \"os_pid\": %d, \"arrival\": %d, \"priority\": %d, \"bursts\": [",
                r->workload_pid, r->os_pid, r->arrival, r->priority);
        for (int32_t b = 0; b < r->burst_count; b++) {
            fprintf(fp, "%s%d", b == 0 ? "" : ", ", r->bursts[b]);
        }
        fprintf(fp, "] }%s\n", (i + 1 < wl->count) ? "," : "");
    }
    fprintf(fp, "    ]\n  },\n");

    /* Config */
    fprintf(fp, "  \"config\": {\n");
    fprintf(fp, "    \"cs\": %d,\n", cfg->cs);
    fprintf(fp, "    \"alpha\": %.6f,\n", cfg->alpha);
    fprintf(fp, "    \"tau0\": %.6f,\n", cfg->tau0);
    fprintf(fp, "    \"aging_interval\": %d,\n", cfg->aging_interval);
    fprintf(fp, "    \"rr_quantum\": %d,\n", cfg->rr_quantum);
    fprintf(fp, "    \"mlfq_queues\": %d,\n", cfg->mlfq_queues);
    fprintf(fp, "    \"mlfq_quanta\": [");
    for (int i = 0; i < cfg->mlfq_queues; i++) {
        fprintf(fp, "%s%d", i == 0 ? "" : ", ", cfg->mlfq_quanta[i]);
    }
    fprintf(fp, "],\n");
    fprintf(fp, "    \"mlfq_boost\": %d\n", cfg->mlfq_boost);
    fprintf(fp, "  },\n");

    /* Real process creation & termination IPC events */
    fprintf(fp, "  \"ipc_events\": [\n");
    for (size_t i = 0; i < wl->event_count; i++) {
        const ProcEventLog *e = &wl->events[i];
        fprintf(fp,
                "    { \"workload_pid\": %d, \"os_pid\": %d, "
                "\"spawn_us\": %lld, \"record_us\": %lld, \"reap_us\": %lld, "
                "\"record_bytes\": %d, \"exit_code\": %d, \"signaled\": %s }%s\n",
                e->workload_pid, e->os_pid,
                (long long)(e->spawn_ns / 1000),
                (long long)(e->record_ns / 1000),
                (long long)(e->reap_ns / 1000),
                e->record_bytes, e->exit_code,
                e->signaled ? "true" : "false",
                (i + 1 < wl->event_count) ? "," : "");
    }
    fprintf(fp, "  ],\n");

    /* Results */
    fprintf(fp, "  \"results\": [\n");
    for (size_t a = 0; a < batch->count; a++) {
        const AlgResult *r = &batch->results[a];
        fprintf(fp, "    {\n");
        fprintf(fp, "      \"alg_id\": ");
        json_write_escaped(fp, alg_id_key(r->alg));
        fprintf(fp, ",\n      \"name\": ");
        json_write_escaped(fp, r->name);
        fprintf(fp, ",\n      \"summary\": {\n");
        fprintf(fp, "        \"first_arrival\": %d,\n", r->first_arrival);
        fprintf(fp, "        \"last_completion\": %d,\n", r->last_completion);
        fprintf(fp, "        \"makespan\": %d,\n", r->makespan);
        fprintf(fp, "        \"useful_time\": %d,\n", r->useful_time);
        fprintf(fp, "        \"overhead_time\": %d,\n", r->overhead_time);
        fprintf(fp, "        \"idle_time\": %d,\n", r->idle_time);
        fprintf(fp, "        \"cs_count\": %d,\n", r->cs_count);
        fprintf(fp, "        \"avg_turnaround\": %.6f,\n", r->avg_turnaround);
        fprintf(fp, "        \"avg_waiting\": %.6f,\n", r->avg_waiting);
        fprintf(fp, "        \"avg_response\": %.6f,\n", r->avg_response);
        fprintf(fp, "        \"max_waiting\": %d,\n", r->max_waiting);
        fprintf(fp, "        \"throughput\": %.6f,\n", r->throughput);
        fprintf(fp, "        \"cpu_util_pct\": %.4f,\n", r->cpu_util_pct);
        fprintf(fp, "        \"overhead_pct\": %.4f,\n", r->overhead_pct);
        fprintf(fp, "        \"idle_pct\": %.4f,\n", r->idle_pct);
        fprintf(fp, "        \"has_pred_error\": %s,\n", r->has_pred_error ? "true" : "false");
        if (r->has_pred_error) {
            fprintf(fp, "        \"mae_pred_error\": %.6f\n", r->mae_pred_error);
        } else {
            fprintf(fp, "        \"mae_pred_error\": null\n");
        }
        fprintf(fp, "      },\n");

        fprintf(fp, "      \"processes\": [\n");
        for (size_t i = 0; i < r->proc_count; i++) {
            const ProcMetrics *m = &r->proc_metrics[i];
            fprintf(fp,
                    "        { \"pid\": %d, \"os_pid\": %d, \"arrival\": %d, \"priority\": %d, "
                    "\"total_cpu\": %d, \"total_io\": %d, \"first_exec\": %d, \"completion\": %d, "
                    "\"turnaround\": %d, \"waiting\": %d, \"response\": %d, \"context_switches\": %d }%s\n",
                    m->pid, m->os_pid, m->arrival, m->base_priority,
                    m->total_cpu, m->total_io, m->first_exec, m->completion,
                    m->turnaround, m->waiting, m->response, m->context_switches,
                    (i + 1 < r->proc_count) ? "," : "");
        }
        fprintf(fp, "      ],\n");

        fprintf(fp, "      \"gantt\": [\n");
        for (size_t i = 0; i < r->seg_count; i++) {
            const GanttSeg *s = &r->segments[i];
            fprintf(fp,
                    "        { \"kind\": \"%s\", \"pid\": %d, \"start\": %d, \"end\": %d, "
                    "\"queue\": %d, \"burst_idx\": %d }%s\n",
                    seg_kind_str(s->kind), s->pid, s->start, s->end,
                    s->queue_level, s->burst_idx,
                    (i + 1 < r->seg_count) ? "," : "");
        }
        fprintf(fp, "      ],\n");

        fprintf(fp, "      \"transitions\": [\n");
        for (size_t i = 0; i < r->trans_count; i++) {
            const StateEvent *ev = &r->transitions[i];
            fprintf(fp,
                    "        { \"t\": %d, \"pid\": %d, \"from\": \"%s\", \"to\": \"%s\", "
                    "\"queue\": %d, \"eff_prio\": %d, \"reason\": ",
                    ev->time, ev->pid, proc_state_name(ev->from), proc_state_name(ev->to),
                    ev->queue_level, ev->eff_priority);
            json_write_escaped(fp, ev->reason);
            fprintf(fp, " }%s\n", (i + 1 < r->trans_count) ? "," : "");
        }
        fprintf(fp, "      ],\n");

        fprintf(fp, "      \"predictions\": [\n");
        for (size_t i = 0; i < r->pred_count; i++) {
            const BurstPred *bp = &r->preds[i];
            fprintf(fp,
                    "        { \"pid\": %d, \"burst_idx\": %d, \"actual\": %d, "
                    "\"predicted\": %.6f, \"abs_error\": %.6f, \"next_tau\": %.6f }%s\n",
                    bp->pid, bp->burst_idx, bp->actual,
                    bp->predicted, bp->abs_error, bp->next_tau,
                    (i + 1 < r->pred_count) ? "," : "");
        }
        fprintf(fp, "      ]\n");

        fprintf(fp, "    }%s\n", (a + 1 < batch->count) ? "," : "");
    }
    fprintf(fp, "  ]\n");
    fprintf(fp, "}\n");
    return ferror(fp) ? -1 : 0;
}
