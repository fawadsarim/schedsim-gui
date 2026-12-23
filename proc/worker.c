#include "common.h"
#include "ipc.h"
#include "workload_io.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int parse_i32(const char *s, int32_t min_v, int32_t *out) {
    if (!s || !*s) {
        return -1;
    }
    errno = 0;
    char *end = NULL;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || !end || *end != '\0' || v < min_v || v > INT32_MAX) {
        return -1;
    }
    *out = (int32_t)v;
    return 0;
}

/* worker <write_fd> <workload_pid> <arrival> <priority> <cpu,io,cpu,...> */
int main(int argc, char **argv) {
    if (argc != 6) {
        fprintf(stderr, "worker: expected 5 arguments, got %d\n", argc - 1);
        return 2;
    }

    int32_t write_fd = -1;
    WorkerRecord rec;
    memset(&rec, 0, sizeof(rec));

    if (parse_i32(argv[1], 0, &write_fd) != 0) {
        fprintf(stderr, "worker: invalid pipe fd '%s'\n", argv[1]);
        return 2;
    }
    if (parse_i32(argv[2], 1, &rec.workload_pid) != 0) {
        fprintf(stderr, "worker: invalid workload_pid '%s'\n", argv[2]);
        close(write_fd);
        return 2;
    }
    if (parse_i32(argv[3], 0, &rec.arrival) != 0) {
        fprintf(stderr, "worker: invalid arrival '%s'\n", argv[3]);
        close(write_fd);
        return 2;
    }
    if (parse_i32(argv[4], 0, &rec.priority) != 0) {
        fprintf(stderr, "worker: invalid priority '%s'\n", argv[4]);
        close(write_fd);
        return 2;
    }

    char err[256];
    if (workload_parse_bursts(argv[5], rec.bursts, &rec.burst_count, err, sizeof(err)) != 0) {
        fprintf(stderr, "worker: invalid bursts '%s': %s\n", argv[5], err);
        close(write_fd);
        return 2;
    }

    rec.os_pid = (int32_t)getpid();

    if (ipc_write_exact(write_fd, &rec, sizeof(rec)) != 0) {
        fprintf(stderr, "worker (pid=%d, os_pid=%d): write to pipe fd %d failed: %s\n",
                rec.workload_pid, rec.os_pid, write_fd, strerror(errno));
        close(write_fd);
        return 3;
    }

    if (close(write_fd) != 0) {
        fprintf(stderr, "worker (pid=%d, os_pid=%d): close pipe fd %d failed: %s\n",
                rec.workload_pid, rec.os_pid, write_fd, strerror(errno));
        return 4;
    }

    return 0;
}
