#include "chart.h"

#include <stdint.h>
#include <stdio.h>
#include <fontconfig/fontconfig.h>

int main(void) {
    GanttSeg segments[] = {
        {.kind = SEG_IDLE, .pid = -1, .start = 0, .end = 1900, .queue_level = -1, .burst_idx = -1},
        {.kind = SEG_CPU, .pid = 1, .start = 1900, .end = 2000, .queue_level = -1, .burst_idx = 0}
    };
    AlgResult result = {
        .name = "Long timeline",
        .first_arrival = 0,
        .last_completion = 2000,
        .segments = segments,
        .seg_count = sizeof(segments) / sizeof(segments[0])
    };
    SimBatch batch = {.results = &result, .count = 1};
    const char *path = "build/chart-long-timeline.png";
    if (chart_write_gantt_png(&batch, path, 1800, 120) != 0) {
        fprintf(stderr, "test_chart: PNG generation failed\n");
        return 1;
    }

    cairo_surface_t *surface = cairo_image_surface_create_from_png(path);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "test_chart: generated PNG cannot be reopened\n");
        cairo_surface_destroy(surface);
        return 1;
    }
    cairo_surface_flush(surface);
    const unsigned char *data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    const uint32_t pixel = ((const uint32_t *)(const void *)data)[60 * stride / 4 + 1700];
    cairo_surface_destroy(surface);
    if (((pixel >> 24) & 0xffU) < 200U ||
        ((pixel >> 16) & 0xffU) > 30U ||
        ((pixel >> 8) & 0xffU) < 80U ||
        (pixel & 0xffU) < 100U) {
        fprintf(stderr, "test_chart: final CPU segment is clipped (pixel=0x%08x)\n", pixel);
        cairo_debug_reset_static_data();
        FcFini();
        return 1;
    }

    cairo_surface_t *empty_surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 320, 140);
    cairo_t *empty_cr = cairo_create(empty_surface);
    SimBatch empty_batch = {0};
    chart_draw_gantt(empty_cr, &empty_batch, 16.0, 0, 320.0, 140.0, false);
    cairo_destroy(empty_cr);
    cairo_surface_flush(empty_surface);
    const unsigned char *empty_data = cairo_image_surface_get_data(empty_surface);
    const int empty_stride = cairo_image_surface_get_stride(empty_surface);
    const uint32_t empty_pixel =
        ((const uint32_t *)(const void *)empty_data)[70 * empty_stride / 4 + 96];
    cairo_surface_destroy(empty_surface);
    if (((empty_pixel >> 16) & 0xffU) > 180U &&
        ((empty_pixel >> 8) & 0xffU) < 100U) {
        fprintf(stderr, "test_chart: empty timeline shows a stray cursor (pixel=0x%08x)\n",
                empty_pixel);
        cairo_debug_reset_static_data();
        FcFini();
        return 1;
    }

    cairo_debug_reset_static_data();
    FcFini();
    puts("test_chart: long segments render and empty timelines show no stray cursor");
    return 0;
}
