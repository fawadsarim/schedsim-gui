#ifndef SCHEDSIM_WORKLOAD_IO_H
#define SCHEDSIM_WORKLOAD_IO_H

#include "common.h"

/* Parse a comma-separated burst list ("cpu,io,cpu,...") into bursts[].
 * Validates strictly: positive ints, no empty entries, odd count in [1, MAX_BURSTS].
 * Returns 0 on success, -1 on error (with message written to err[err_sz]). */
int workload_parse_bursts(const char *csv,
                          int32_t bursts[MAX_BURSTS],
                          int32_t *out_count,
                          char *err,
                          size_t err_sz);

/* Parse a single workload text file.
 * Format per line: `pid arrival priority cpu,io,cpu,...`
 * Blank lines and `#` comments are ignored.
 * Rejects invalid lines with the 1-based line number in err[]. */
int workload_load_file(const char *path, Workload *out, char *err, size_t err_sz);

/* Parse a workload from an in-memory string (used by unit tests). */
int workload_load_string(const char *text, const char *name, Workload *out, char *err, size_t err_sz);

/* Write a workload to disk in canonical plain-text format. */
int workload_save_file(const char *path, const Workload *w, char *err, size_t err_sz);

/* Format a burst list as "c0,i0,c1,..." into buf. Returns 0 on success, -1 if truncated. */
int workload_format_bursts(const WorkerRecord *rec, char *buf, size_t buf_sz);

#endif /* SCHEDSIM_WORKLOAD_IO_H */
