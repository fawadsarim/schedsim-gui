#include "ipc.h"

#include <errno.h>
#include <libgen.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

ssize_t ipc_read_exact(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;

    while (got < len) {
        ssize_t n = read(fd, p + got, len - got);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            if (got == 0) {
                return 0; /* clean EOF on record boundary */
            }
            errno = EPIPE; /* truncated record */
            return -1;
        }
        got += (size_t)n;
    }
    return (ssize_t)got;
}

int ipc_write_exact(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;

    while (sent < len) {
        ssize_t n = write(fd, p + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n == 0) {
            errno = EPIPE;
            return -1;
        }
        sent += (size_t)n;
    }
    return 0;
}

int ipc_resolve_worker_path(const char *override_path, char *out, size_t out_sz) {
    if (!out || out_sz == 0) {
        return -1;
    }
    if (override_path && *override_path) {
        int n = snprintf(out, out_sz, "%s", override_path);
        return (n >= 0 && (size_t)n < out_sz) ? 0 : -1;
    }

    char self_path[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", self_path, sizeof(self_path) - 1);
    if (len > 0) {
        self_path[len] = '\0';
        char dir_buf[PATH_MAX];
        snprintf(dir_buf, sizeof(dir_buf), "%s", self_path);
        char *dir = dirname(dir_buf);
        char cand[PATH_MAX];
        int n = snprintf(cand, sizeof(cand), "%s/worker", dir);
        if (n >= 0 && (size_t)n < sizeof(cand) && access(cand, X_OK) == 0) {
            snprintf(out, out_sz, "%s", cand);
            return 0;
        }
        /* Also check repo-root ./worker when running unit tests from build/rel/ */
        n = snprintf(cand, sizeof(cand), "%s/../../worker", dir);
        if (n >= 0 && (size_t)n < sizeof(cand) && access(cand, X_OK) == 0) {
            snprintf(out, out_sz, "%s", cand);
            return 0;
        }
    }

    if (access("./worker", X_OK) == 0) {
        snprintf(out, out_sz, "./worker");
        return 0;
    }

    snprintf(out, out_sz, "./worker");
    return -1;
}
