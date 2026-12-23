#ifndef SCHEDSIM_IPC_H
#define SCHEDSIM_IPC_H

#include "common.h"

#include <sys/types.h>

/* Read exactly `len` bytes from `fd`, retrying on EINTR and partial reads.
 * Returns number of bytes read:
 *   len   on full read,
 *   0     on clean EOF before any byte was read,
 *   -1    on read error (errno set) or unexpected premature EOF (errno = EPIPE). */
ssize_t ipc_read_exact(int fd, void *buf, size_t len);

/* Write all `len` bytes to `fd`, retrying on EINTR and partial writes.
 * Note: for len <= PIPE_BUF on a pipe, the kernel guarantees atomicity.
 * Returns 0 on success, -1 on error (errno set). */
int ipc_write_exact(int fd, const void *buf, size_t len);

/* Resolve the default path to the `worker` binary relative to /proc/self/exe. */
int ipc_resolve_worker_path(const char *override_path, char *out, size_t out_sz);

#endif /* SCHEDSIM_IPC_H */
