#include "chart.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static const double process_colors[][3] = {
    {0.00, 0.45, 0.70},
    {0.90, 0.62, 0.00},
    {0.00, 0.62, 0.45},
    {0.84, 0.37, 0.00},
    {0.80, 0.47, 0.65},
    {0.34, 0.71, 0.91},
    {0.94, 0.89, 0.26},
    {0.00, 0.00, 0.00}
};

static const double metric_colors[][3] = {
    {0.00, 0.45, 0.70},
    {0.90, 0.62, 0.00},
    {0.00, 0.62, 0.45}
};

static void set_rgb(cairo_t *cr, const double color[3]) {
    cairo_set_source_rgb(cr, color[0], color[1], color[2]);
}

static void draw_text(cairo_t *cr, double x, double y, const char *text,
                      double size, bool mono, bool bold, const double color[3]) {
    set_rgb(cr, color);
    cairo_select_font_face(cr, mono ? "monospace" : "sans-serif",
                           CAIRO_FONT_SLANT_NORMAL,
                           bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, size);
    cairo_move_to(cr, x, y);
    cairo_show_text(cr, text);
}

static void draw_background(cairo_t *cr, double width, double height, bool dark) {
    if (dark) {
        cairo_set_source_rgb(cr, 0.12, 0.13, 0.15);
    } else {
        cairo_set_source_rgb(cr, 0.98, 0.98, 0.97);
    }
    cairo_rectangle(cr, 0.0, 0.0, width, height);
    cairo_fill(cr);
}

static double text_color_component(bool dark) {
    return dark ? 0.88 : 0.16;
}

static double grid_color_component(bool dark) {
    return dark ? 0.30 : 0.84;
}

static void draw_centered_text(cairo_t *cr, double width, double baseline,
                               const char *text, double size, bool bold,
                               const double color[3]) {
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL,
                           bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, size);
    cairo_text_extents_t extents;
    cairo_text_extents(cr, text, &extents);
    const double x = (width - extents.width) / 2.0 - extents.x_bearing;
    draw_text(cr, x, baseline, text, size, false, bold, color);
}

static void draw_empty_state(cairo_t *cr, double width, double height,
                             const char *title, const char *description, bool dark) {
    const double title_color[3] = {
        text_color_component(dark), text_color_component(dark), text_color_component(dark)
    };
    const double detail = dark ? 0.62 : 0.44;
    const double detail_color[3] = {detail, detail, detail};
    draw_centered_text(cr, width, height / 2.0 - 4.0, title, 15.0, true, title_color);
    draw_centered_text(cr, width, height / 2.0 + 20.0, description, 11.0, false,
                       detail_color);
}

static const char *gantt_algorithm_label(AlgId alg) {
    switch (alg) {
        case ALG_FCFS: return "FCFS";
        case ALG_SJF_PRED: return "SJF predicted";
        case ALG_SJF_ORACLE: return "SJF oracle";
        case ALG_SRTF_PRED: return "SRTF pred.";
        case ALG_SRTF_ORACLE: return "SRTF oracle";
        case ALG_PRIO_NP: return "Priority NP";
        case ALG_PRIO_P: return "Priority P";
        case ALG_RR: return "Round Robin";
        case ALG_MLFQ: return "MLFQ";
        case ALG_COUNT: break;
    }
    return "Unknown";
}

static int32_t chart_min_time(const SimBatch *batch) {
    int32_t first = 0;
    if (batch->count == 0) {
        return first;
    }
    first = batch->results[0].first_arrival;
    for (size_t i = 1; i < batch->count; i++) {
        if (batch->results[i].first_arrival < first) {
            first = batch->results[i].first_arrival;
        }
    }
    return first;
}

static int32_t chart_max_time(const SimBatch *batch) {
    int32_t last = 0;
    for (size_t i = 0; i < batch->count; i++) {
        if (batch->results[i].last_completion > last) {
            last = batch->results[i].last_completion;
        }
    }
    return last;
}

static int tick_step(int32_t span) {
    int32_t rough = span > 0 ? (span + 7) / 8 : 1;
    int32_t magnitude = 1;
    while (magnitude <= rough / 10) {
        magnitude *= 10;
    }
    if (rough <= magnitude) {
        return magnitude;
    }
    if (rough <= magnitude * 2) {
        return magnitude * 2;
    }
    if (rough <= magnitude * 5) {
        return magnitude * 5;
    }
    return magnitude * 10;
}

void chart_draw_gantt(cairo_t *cr, const SimBatch *batch, double pixels_per_tick,
                      int32_t cursor_time, double width, double height, bool dark) {
    draw_background(cr, width, height, dark);
    if (batch->count == 0) {
        draw_empty_state(cr, width, height, "No schedule to display yet",
                         "Run a simulation to see algorithm timelines here.", dark);
        return;
    }
    const double ink[3] = {
        text_color_component(dark), text_color_component(dark), text_color_component(dark)
    };
    const double grid = grid_color_component(dark);
    const double left = 96.0;
    const double top = 43.0;
    const double row_height = 54.0;
    const int32_t first = chart_min_time(batch);
    const int32_t last = chart_max_time(batch);
    const int32_t step = tick_step(last - first);

    cairo_set_line_width(cr, 1.0);
    for (int32_t t = first; t <= last; t += step) {
        const double x = left + (double)(t - first) * pixels_per_tick;
        cairo_set_source_rgb(cr, grid, grid, grid);
        cairo_move_to(cr, x, top - 8.0);
        cairo_line_to(cr, x, height - 19.0);
        cairo_stroke(cr);
        char tick[32];
        snprintf(tick, sizeof(tick), "%d", t);
        draw_text(cr, x - 5.0, 25.0, tick, 11.0, true, false, ink);
    }

    for (size_t a = 0; a < batch->count; a++) {
        const AlgResult *result = &batch->results[a];
        const double y = top + (double)a * row_height;
        draw_text(cr, 8.0, y + 24.0, gantt_algorithm_label(result->alg),
                  12.0, false, true, ink);

        for (size_t i = 0; i < result->seg_count; i++) {
            const GanttSeg *segment = &result->segments[i];
            const double x = left + (double)(segment->start - first) * pixels_per_tick;
            const double segment_width = (double)(segment->end - segment->start) * pixels_per_tick;
            const double block_y = y + 5.0;
            const double block_height = 32.0;

            if (segment->kind == SEG_CPU && segment->pid > 0) {
                const double *color = process_colors[(unsigned int)(segment->pid - 1) %
                                                     (sizeof(process_colors) / sizeof(process_colors[0]))];
                set_rgb(cr, color);
                cairo_rectangle(cr, x, block_y, segment_width, block_height);
                cairo_fill(cr);
                if (segment_width >= 28.0) {
                    char pid[24];
                    snprintf(pid, sizeof(pid), "P%d", segment->pid);
                    const double white[3] = {1.0, 1.0, 1.0};
                    cairo_text_extents_t extents;
                    cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL,
                                           CAIRO_FONT_WEIGHT_BOLD);
                    cairo_set_font_size(cr, 11.0);
                    cairo_text_extents(cr, pid, &extents);
                    draw_text(cr, x + (segment_width - extents.width) / 2.0,
                              block_y + 21.0, pid, 11.0, true, true, white);
                }
            } else if (segment->kind == SEG_CS) {
                cairo_set_source_rgb(cr, dark ? 0.32 : 0.78, dark ? 0.33 : 0.79,
                                     dark ? 0.36 : 0.82);
                cairo_rectangle(cr, x, block_y, segment_width, block_height);
                cairo_fill_preserve(cr);
                cairo_clip(cr);
                cairo_set_source_rgb(cr, dark ? 0.70 : 0.40, dark ? 0.70 : 0.40,
                                     dark ? 0.74 : 0.43);
                cairo_set_line_width(cr, 1.0);
                for (double hx = x - block_height; hx < x + segment_width + block_height; hx += 8.0) {
                    cairo_move_to(cr, hx, block_y + block_height);
                    cairo_line_to(cr, hx + block_height, block_y);
                }
                cairo_stroke(cr);
                cairo_reset_clip(cr);
                if (segment_width >= 44.0) {
                    char label[32];
                    snprintf(label, sizeof(label), "CS P%d", segment->pid);
                    draw_text(cr, x + 3.0, block_y + 21.0, label, 10.0, true, true, ink);
                }
            } else {
                cairo_set_source_rgb(cr, dark ? 0.50 : 0.72, dark ? 0.52 : 0.74,
                                     dark ? 0.55 : 0.78);
                cairo_set_line_width(cr, 1.2);
                cairo_rectangle(cr, x, block_y, segment_width, block_height);
                cairo_stroke(cr);
                if (segment_width >= 44.0) {
                    draw_text(cr, x + 4.0, block_y + 21.0, "idle", 10.0, true, false, ink);
                }
            }
        }
    }

    if (cursor_time >= first && cursor_time <= last) {
        const double x = left + (double)(cursor_time - first) * pixels_per_tick;
        cairo_set_source_rgb(cr, 0.84, 0.16, 0.18);
        cairo_set_line_width(cr, 2.0);
        cairo_move_to(cr, x, top - 12.0);
        cairo_line_to(cr, x, height - 8.0);
        cairo_stroke(cr);
        char cursor[32];
        snprintf(cursor, sizeof(cursor), "t=%d", cursor_time);
        draw_text(cr, x + 5.0, height - 5.0, cursor, 10.0, true, true,
                  (const double[]){0.84, 0.16, 0.18});
    }
}

void chart_draw_comparison(cairo_t *cr, const SimBatch *batch,
                           double width, double height, bool dark) {
    draw_background(cr, width, height, dark);
    if (batch->count == 0) {
        draw_empty_state(cr, width, height, "No results to compare yet",
                         "Run a simulation to populate the comparison chart.", dark);
        return;
    }
    const double ink[3] = {
        text_color_component(dark), text_color_component(dark), text_color_component(dark)
    };
    const double grid = grid_color_component(dark);
    const double left = 52.0;
    const double top = 52.0;
    const double bottom = height - 46.0;
    const double plot_height = bottom - top;
    const double plot_width = width - left - 18.0;
    double max_value = 1.0;

    for (size_t a = 0; a < batch->count; a++) {
        const AlgResult *r = &batch->results[a];
        if (r->avg_waiting > max_value) max_value = r->avg_waiting;
        if (r->avg_turnaround > max_value) max_value = r->avg_turnaround;
        if (r->avg_response > max_value) max_value = r->avg_response;
    }
    max_value = ceil(max_value / 10.0) * 10.0;

    cairo_set_line_width(cr, 1.0);
    for (int i = 0; i <= 4; i++) {
        const double y = bottom - plot_height * (double)i / 4.0;
        cairo_set_source_rgb(cr, grid, grid, grid);
        cairo_move_to(cr, left, y);
        cairo_line_to(cr, width - 12.0, y);
        cairo_stroke(cr);
        char label[32];
        snprintf(label, sizeof(label), "%.0f", max_value * (double)i / 4.0);
        draw_text(cr, 8.0, y + 4.0, label, 10.0, true, false, ink);
    }

    const double group_width = batch->count > 0 ? plot_width / (double)batch->count : plot_width;
    const double bar_width = fmin(18.0, group_width / 5.0);
    for (size_t a = 0; a < batch->count; a++) {
        const AlgResult *r = &batch->results[a];
        const double values[3] = {r->avg_waiting, r->avg_turnaround, r->avg_response};
        const double center = left + group_width * ((double)a + 0.5);
        for (size_t m = 0; m < 3; m++) {
            const double bar_height = plot_height * values[m] / max_value;
            const double x = center + ((double)m - 1.0) * (bar_width + 2.0) - bar_width / 2.0;
            set_rgb(cr, metric_colors[m]);
            cairo_rectangle(cr, x, bottom - bar_height, bar_width, bar_height);
            cairo_fill(cr);
        }
        draw_text(cr, center - 30.0, height - 25.0, r->name, 9.0, false, false, ink);
    }

    const char *legend[] = {"Waiting", "Turnaround", "Response"};
    for (size_t m = 0; m < 3; m++) {
        const double x = left + 10.0 + (double)m * 105.0;
        set_rgb(cr, metric_colors[m]);
        cairo_rectangle(cr, x, 18.0, 12.0, 12.0);
        cairo_fill(cr);
        draw_text(cr, x + 18.0, 28.0, legend[m], 11.0, false, false, ink);
    }
}

int chart_write_gantt_png(const SimBatch *batch, const char *path,
                          int width, int height) {
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return -1;
    }
    cairo_t *cr = cairo_create(surface);
    const int32_t span = chart_max_time(batch) - chart_min_time(batch);
    const double scale = span > 0 ? (double)(width - 120) / (double)span : 1.0;
    chart_draw_gantt(cr, batch, scale, -1, (double)width, (double)height, false);
    cairo_destroy(cr);
    const cairo_status_t status = cairo_surface_write_to_png(surface, path);
    cairo_surface_destroy(surface);
    return status == CAIRO_STATUS_SUCCESS ? 0 : -1;
}

int chart_write_comparison_png(const SimBatch *batch, const char *path,
                               int width, int height) {
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return -1;
    }
    cairo_t *cr = cairo_create(surface);
    chart_draw_comparison(cr, batch, (double)width, (double)height, false);
    cairo_destroy(cr);
    const cairo_status_t status = cairo_surface_write_to_png(surface, path);
    cairo_surface_destroy(surface);
    return status == CAIRO_STATUS_SUCCESS ? 0 : -1;
}

static void draw_state_span(cairo_t *cr, ProcState state, int32_t pid, double x,
                            double y, double span, double height,
                            const double ink[3], bool dark) {
    if (span <= 0.0) return;
    const double *base = process_colors[(unsigned int)(pid > 0 ? pid - 1 : 0) %
                                        (sizeof(process_colors) / sizeof(process_colors[0]))];
    static const double state_blend[] = {0.58, 0.32, 0.05, 0.44, 0.70};
    const double blend = state_blend[(unsigned int)state <= STATE_TERMINATED
                                         ? (unsigned int)state : 0U];
    const double target = dark ? 0.0 : 1.0;
    const double color[3] = {
        base[0] * (1.0 - blend) + target * blend,
        base[1] * (1.0 - blend) + target * blend,
        base[2] * (1.0 - blend) + target * blend
    };
    set_rgb(cr, color);
    cairo_rectangle(cr, x, y, span, height);
    cairo_fill(cr);
    if (span >= 42.0) {
        const char *label = proc_state_name(state);
        cairo_text_extents_t extents;
        cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL,
                               CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 9.0);
        cairo_text_extents(cr, label, &extents);
        draw_text(cr, x + fmax(3.0, (span - extents.width) / 2.0),
                  y + height - 7.0, label, 9.0, false, false, ink);
    }
}

void chart_draw_process_states(cairo_t *cr, const Workload *workload,
                               const SimBatch *batch, double width,
                               double height, bool dark) {
    draw_background(cr, width, height, dark);
    if (batch->count == 0 || workload->count == 0) {
        draw_empty_state(cr, width, height, "No process timelines yet",
                         "Run a simulation to inspect states and burst predictions.", dark);
        return;
    }
    const double ink[3] = {
        text_color_component(dark), text_color_component(dark), text_color_component(dark)
    };
    const double left = 150.0;
    const double top = 36.0;
    const double row_height = 29.0;
    const int32_t first = chart_min_time(batch);
    const int32_t last = chart_max_time(batch);
    const int32_t span = last - first;
    const double plot_width = width - left - 12.0;
    const double scale = span > 0 ? plot_width / (double)span : 1.0;
    const int32_t step = tick_step(span);
    for (int32_t t = first; t <= last; t += step) {
        const double x = left + (double)(t - first) * scale;
        const double grid = grid_color_component(dark);
        cairo_set_source_rgb(cr, grid, grid, grid);
        cairo_move_to(cr, x, top - 8.0);
        cairo_line_to(cr, x, height - 8.0);
        cairo_stroke(cr);
        char tick[24];
        snprintf(tick, sizeof(tick), "%d", t);
        draw_text(cr, x - 5.0, 20.0, tick, 9.0, true, false, ink);
    }

    size_t row = 0;
    for (size_t a = 0; a < batch->count; a++) {
        const AlgResult *result = &batch->results[a];
        for (size_t p = 0; p < workload->count; p++) {
            const int32_t pid = workload->procs[p].workload_pid;
            const ProcMetrics *metrics = NULL;
            for (size_t m = 0; m < result->proc_count; m++) {
                if (result->proc_metrics[m].pid == pid) {
                    metrics = &result->proc_metrics[m];
                    break;
                }
            }
            if (!metrics) continue;
            const double y = top + (double)row++ * row_height;
            char label[96];
            snprintf(label, sizeof(label), "%s / P%d", result->name, pid);
            draw_text(cr, 4.0, y + 17.0, label, 9.0, false, false, ink);
            int32_t time = first;
            ProcState state = STATE_NEW;
            for (size_t e = 0; e < result->trans_count; e++) {
                const StateEvent *event = &result->transitions[e];
                if (event->pid != pid) continue;
                const double x = left + (double)(time - first) * scale;
                const double segment_width = (double)(event->time - time) * scale;
                draw_state_span(cr, state, pid, x, y + 2.0, segment_width,
                                21.0, ink, dark);
                time = event->time;
                state = event->to;
            }
            const double x = left + (double)(time - first) * scale;
            const double segment_width = (double)(metrics->completion - time) * scale;
            draw_state_span(cr, state, pid, x, y + 2.0, segment_width,
                            21.0, ink, dark);
            const double ended_x = left + (double)(metrics->completion - first) * scale;
            const double ended_width = (double)(last - metrics->completion) * scale;
            draw_state_span(cr, STATE_TERMINATED, pid, ended_x, y + 2.0,
                            ended_width, 21.0, ink, dark);
        }
    }
}

static void draw_line_panel(cairo_t *cr, const double *values, size_t series_count,
                            size_t points_per_series, double x_start, double y_start,
                            double panel_width, double panel_height, const char *title,
                            bool dark) {
    const double ink[3] = {
        text_color_component(dark), text_color_component(dark), text_color_component(dark)
    };
    const double grid = grid_color_component(dark);
    const double left = x_start + 42.0;
    const double top = y_start + 28.0;
    const double plot_width = panel_width - 60.0;
    const double plot_height = panel_height - 64.0;
    double max_value = 1.0;
    for (size_t s = 0; s < series_count; s++) {
        for (size_t p = 0; p < points_per_series; p++) {
            const double value = values[s * points_per_series + p];
            if (value > max_value) max_value = value;
        }
    }
    max_value = ceil(max_value / 10.0) * 10.0;
    draw_text(cr, x_start + 6.0, y_start + 16.0, title, 12.0, false, true, ink);
    for (int i = 0; i <= 4; i++) {
        const double y = top + plot_height - plot_height * (double)i / 4.0;
        cairo_set_source_rgb(cr, grid, grid, grid);
        cairo_move_to(cr, left, y);
        cairo_line_to(cr, left + plot_width, y);
        cairo_stroke(cr);
        char label[32];
        snprintf(label, sizeof(label), "%.0f", max_value * (double)i / 4.0);
        draw_text(cr, x_start + 3.0, y + 3.0, label, 9.0, true, false, ink);
    }
    for (size_t s = 0; s < series_count; s++) {
        const double *color = process_colors[s % (sizeof(process_colors) / sizeof(process_colors[0]))];
        set_rgb(cr, color);
        cairo_set_line_width(cr, 2.0);
        for (size_t p = 0; p < points_per_series; p++) {
            const double x = left + (points_per_series > 1
                                         ? plot_width * (double)p / (double)(points_per_series - 1)
                                         : 0.0);
            const double y = top + plot_height -
                             plot_height * values[s * points_per_series + p] / max_value;
            if (p == 0) cairo_move_to(cr, x, y);
            else cairo_line_to(cr, x, y);
        }
        cairo_stroke(cr);
        for (size_t p = 0; p < points_per_series; p++) {
            const double x = left + (points_per_series > 1
                                         ? plot_width * (double)p / (double)(points_per_series - 1)
                                         : 0.0);
            const double y = top + plot_height -
                             plot_height * values[s * points_per_series + p] / max_value;
            cairo_arc(cr, x, y, 2.5, 0.0, 6.283185307179586);
            cairo_fill(cr);
        }
    }
}

void chart_draw_rr_study(cairo_t *cr, const double *values,
                         double width, double height, bool dark) {
    static const char *metric_names[] = {
        "Average waiting", "Average turnaround", "Average response", "Context switches"
    };
    static const char *workload_names[] = {"CPU-bound", "I/O-bound", "Mixed"};
    draw_background(cr, width, height, dark);
    const double ink[3] = {
        text_color_component(dark), text_color_component(dark), text_color_component(dark)
    };
    const double panel_width = width / 2.0;
    const double panel_height = (height - 44.0) / 2.0;
    for (size_t metric = 0; metric < 4; metric++) {
        double panel_values[3 * 20];
        for (size_t workload = 0; workload < 3; workload++) {
            for (size_t q = 0; q < 20; q++) {
                panel_values[workload * 20 + q] =
                    values[(workload * 4 + metric) * 20 + q];
            }
        }
        const double x = (metric % 2) * panel_width;
        const double y = 18.0 + (metric / 2) * panel_height;
        draw_line_panel(cr, panel_values, 3, 20, x, y, panel_width, panel_height,
                        metric_names[metric], dark);
    }
    for (size_t workload = 0; workload < 3; workload++) {
        const double *color = process_colors[workload];
        const double x = 20.0 + (double)workload * 140.0;
        set_rgb(cr, color);
        cairo_set_line_width(cr, 2.0);
        cairo_move_to(cr, x, height - 12.0);
        cairo_line_to(cr, x + 20.0, height - 12.0);
        cairo_stroke(cr);
        draw_text(cr, x + 25.0, height - 8.0, workload_names[workload],
                  10.0, false, false, ink);
    }
}

void chart_draw_mlfq_study(cairo_t *cr, const double *values,
                           double width, double height, bool dark) {
    static const char *metric_names[] = {
        "Average waiting", "Average turnaround", "Average response"
    };
    static const char *workload_names[] = {"CPU", "I/O", "Mixed"};
    draw_background(cr, width, height, dark);
    const double ink[3] = {
        text_color_component(dark), text_color_component(dark), text_color_component(dark)
    };
    const double panel_width = width / 3.0;
    const double top = 38.0;
    const double bottom = height - 54.0;
    const double plot_height = bottom - top;
    const double config_names[4] = {2.0, 3.0, 4.0, 5.0};
    for (size_t metric = 0; metric < 3; metric++) {
        const double left = panel_width * (double)metric + 42.0;
        const double plot_width = panel_width - 58.0;
        double max_value = 1.0;
        for (size_t workload = 0; workload < 3; workload++) {
            for (size_t config = 0; config < 4; config++) {
                const double value = values[(workload * 4 + config) * 3 + metric];
                if (value > max_value) max_value = value;
            }
        }
        max_value = ceil(max_value / 10.0) * 10.0;
        draw_text(cr, panel_width * (double)metric + 8.0, 22.0,
                  metric_names[metric], 11.0, false, true, ink);
        for (int tick = 0; tick <= 4; tick++) {
            const double y = bottom - plot_height * (double)tick / 4.0;
            cairo_set_source_rgb(cr, grid_color_component(dark),
                                grid_color_component(dark), grid_color_component(dark));
            cairo_move_to(cr, left, y);
            cairo_line_to(cr, left + plot_width, y);
            cairo_stroke(cr);
            char label[24];
            snprintf(label, sizeof(label), "%.0f", max_value * (double)tick / 4.0);
            draw_text(cr, panel_width * (double)metric + 4.0, y + 3.0,
                      label, 8.0, true, false, ink);
        }
        for (size_t workload = 0; workload < 3; workload++) {
            set_rgb(cr, process_colors[workload]);
            cairo_set_line_width(cr, 2.0);
            for (size_t config = 0; config < 4; config++) {
                const double x = left + plot_width * (double)config / 3.0;
                const double value = values[(workload * 4 + config) * 3 + metric];
                const double y = bottom - plot_height * value / max_value;
                if (config == 0) cairo_move_to(cr, x, y);
                else cairo_line_to(cr, x, y);
                cairo_arc(cr, x, y, 2.5, 0.0, 6.283185307179586);
                cairo_fill(cr);
                if (config < 3) {
                    const double next_x = left + plot_width * (double)(config + 1) / 3.0;
                    const double next_value =
                        values[(workload * 4 + config + 1) * 3 + metric];
                    const double next_y = bottom - plot_height * next_value / max_value;
                    cairo_move_to(cr, x, y);
                    cairo_line_to(cr, next_x, next_y);
                    cairo_stroke(cr);
                }
            }
        }
        for (size_t config = 0; config < 4; config++) {
            char label[16];
            snprintf(label, sizeof(label), "%.0fQ", config_names[config]);
            const double x = left + plot_width * (double)config / 3.0 - 8.0;
            draw_text(cr, x, bottom + 16.0, label, 9.0, true, false, ink);
        }
    }
    for (size_t workload = 0; workload < 3; workload++) {
        const double x = 18.0 + (double)workload * 85.0;
        set_rgb(cr, process_colors[workload]);
        cairo_set_line_width(cr, 2.0);
        cairo_move_to(cr, x, height - 15.0);
        cairo_line_to(cr, x + 16.0, height - 15.0);
        cairo_stroke(cr);
        draw_text(cr, x + 20.0, height - 11.0, workload_names[workload],
                  9.0, false, false, ink);
    }
}

static int write_study_png(const char *path, int width, int height,
                           const double *values, bool mlfq) {
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return -1;
    }
    cairo_t *cr = cairo_create(surface);
    if (mlfq) chart_draw_mlfq_study(cr, values, (double)width, (double)height, false);
    else chart_draw_rr_study(cr, values, (double)width, (double)height, false);
    cairo_destroy(cr);
    const cairo_status_t status = cairo_surface_write_to_png(surface, path);
    cairo_surface_destroy(surface);
    return status == CAIRO_STATUS_SUCCESS ? 0 : -1;
}

int chart_write_rr_study_png(const double *values, const char *path,
                             int width, int height) {
    return write_study_png(path, width, height, values, false);
}

int chart_write_mlfq_study_png(const double *values, const char *path,
                               int width, int height) {
    return write_study_png(path, width, height, values, true);
}
