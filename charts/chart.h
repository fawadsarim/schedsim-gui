#ifndef SCHEDSIM_CHART_H
#define SCHEDSIM_CHART_H

#include "runner.h"

#include <cairo.h>
#include <stdbool.h>

void chart_draw_gantt(cairo_t *cr, const SimBatch *batch, double pixels_per_tick,
                      int32_t cursor_time, double width, double height, bool dark);
void chart_draw_comparison(cairo_t *cr, const SimBatch *batch,
                           double width, double height, bool dark);
void chart_draw_process_states(cairo_t *cr, const Workload *workload,
                               const SimBatch *batch, double width,
                               double height, bool dark);
int chart_write_gantt_png(const SimBatch *batch, const char *path,
                          int width, int height);
int chart_write_comparison_png(const SimBatch *batch, const char *path,
                               int width, int height);
void chart_draw_rr_study(cairo_t *cr, const double *values,
                         double width, double height, bool dark);
void chart_draw_mlfq_study(cairo_t *cr, const double *values,
                           double width, double height, bool dark);
int chart_write_rr_study_png(const double *values, const char *path,
                             int width, int height);
int chart_write_mlfq_study_png(const double *values, const char *path,
                               int width, int height);

#endif
