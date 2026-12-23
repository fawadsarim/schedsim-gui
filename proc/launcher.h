#ifndef SCHEDSIM_LAUNCHER_H
#define SCHEDSIM_LAUNCHER_H

#include "common.h"

/* Spawn one `worker` child process per entry in `spec`, collect all fixed-size
 * WorkerRecord structs atomically over a pipe, reap every child with waitpid(),
 * and populate `out` with the IPC-received records and real lifecycle events.
 *
 * Returns 0 on success, -1 on failure (with clear message in err[err_sz]).
 * Guarantees no zombies and no leaked file descriptors even on error. */
int launcher_collect_workload(const Workload *spec,
                              const char *worker_bin,
                              Workload *out,
                              char *err,
                              size_t err_sz);

#endif /* SCHEDSIM_LAUNCHER_H */
