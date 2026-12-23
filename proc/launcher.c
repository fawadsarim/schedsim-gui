#include "launcher.h"
#include "ipc.h"
#include "workload_io.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int cmp_records(const void *a, const void *b) {
    const WorkerRecord *pa = (const WorkerRecord *)a;
    const WorkerRecord *pb = (const WorkerRecord *)b;
    if (pa->arrival != pb->arrival) {
        return (pa->arrival < pb->arrival) ? -1 : 1;
    }
    return (pa->workload_pid < pb->workload_pid) ? -1
           : (pa->workload_pid > pb->workload_pid ? 1 : 0);
}

static int cmp_events_by_pid(const void *a, const void *b) {
    const ProcEventLog *ea = (const ProcEventLog *)a;
    const ProcEventLog *eb = (const ProcEventLog *)b;
    return (ea->workload_pid < eb->workload_pid) ? -1
           : (ea->workload_pid > eb->workload_pid ? 1 : 0);
}

static int find_event_by_wpid(ProcEventLog *events, size_t n, int32_t wpid) {
    for (size_t i = 0; i < n; i++) {
        if (events[i].workload_pid == wpid) {
            return (int)i;
        }
    }
    return -1;
}

static int find_event_by_ospid(ProcEventLog *events, size_t n, pid_t ospid) {
    for (size_t i = 0; i < n; i++) {
        if (events[i].os_pid == (int32_t)ospid) {
            return (int)i;
        }
    }
    return -1;
}

int launcher_collect_workload(const Workload *spec,
                              const char *worker_bin,
                              Workload *out,
                              char *err,
                              size_t err_sz) {
    memset(out, 0, sizeof(*out));
    if (!spec || spec->count == 0) {
        snprintf(err, err_sz, "launcher: workload is empty");
        return -1;
    }

    char resolved_worker[PATH_MAX];
    if (ipc_resolve_worker_path(worker_bin, resolved_worker, sizeof(resolved_worker)) != 0 ||
        access(resolved_worker, X_OK) != 0) {
        snprintf(err, err_sz, "launcher: worker binary '%s' is not executable: %s",
                 resolved_worker, strerror(errno ? errno : ENOENT));
        return -1;
    }

    int pfd[2] = { -1, -1 };
    if (pipe(pfd) != 0) {
        snprintf(err, err_sz, "launcher: pipe() failed: %s", strerror(errno));
        return -1;
    }

    /* Prevent read end from leaking into exec'd worker processes. */
    int fl = fcntl(pfd[0], F_GETFD);
    if (fl < 0 || fcntl(pfd[0], F_SETFD, fl | FD_CLOEXEC) < 0) {
        snprintf(err, err_sz, "launcher: fcntl(FD_CLOEXEC) failed: %s", strerror(errno));
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }

    size_t n = spec->count;
    WorkerRecord *received = xcalloc(n, sizeof(WorkerRecord));
    ProcEventLog *events = xcalloc(n, sizeof(ProcEventLog));
    pid_t *children = xcalloc(n, sizeof(pid_t));
    size_t forked = 0;
    int rc = 0;
    int64_t t0 = monotonic_now_ns();

    char fd_str[32];
    snprintf(fd_str, sizeof(fd_str), "%d", pfd[1]);

    for (size_t i = 0; i < n; i++) {
        const WorkerRecord *r = &spec->procs[i];
        char pid_str[32], arr_str[32], prio_str[32], bursts_str[1024];
        snprintf(pid_str, sizeof(pid_str), "%d", r->workload_pid);
        snprintf(arr_str, sizeof(arr_str), "%d", r->arrival);
        snprintf(prio_str, sizeof(prio_str), "%d", r->priority);
        if (workload_format_bursts(r, bursts_str, sizeof(bursts_str)) != 0) {
            snprintf(err, err_sz, "launcher: failed to format bursts for pid %d", r->workload_pid);
            rc = -1;
            break;
        }

        int64_t spawn_ns = monotonic_now_ns() - t0;
        pid_t cpid = fork();
        if (cpid < 0) {
            snprintf(err, err_sz, "launcher: fork() failed for pid %d: %s",
                     r->workload_pid, strerror(errno));
            rc = -1;
            break;
        }
        if (cpid == 0) {
            /* Child: close read end explicitly (also FD_CLOEXEC) and exec worker. */
            close(pfd[0]);
            char *args[] = {
                resolved_worker,
                fd_str,
                pid_str,
                arr_str,
                prio_str,
                bursts_str,
                NULL
            };
            execv(resolved_worker, args);
            fprintf(stderr, "launcher child (pid=%s): execv('%s') failed: %s\n",
                    pid_str, resolved_worker, strerror(errno));
            close(pfd[1]);
            _exit(127);
        }

        children[forked] = cpid;
        events[forked].workload_pid = r->workload_pid;
        events[forked].os_pid = (int32_t)cpid;
        events[forked].spawn_ns = spawn_ns;
        forked++;
    }

    /* Parent MUST close write end so read loop observes EOF once all workers finish. */
    if (close(pfd[1]) != 0 && rc == 0) {
        snprintf(err, err_sz, "launcher: close(write end) failed: %s", strerror(errno));
        rc = -1;
    }
    pfd[1] = -1;

    size_t got_records = 0;
    while (rc == 0 && got_records < forked) {
        WorkerRecord rec;
        ssize_t nread = ipc_read_exact(pfd[0], &rec, sizeof(rec));
        if (nread < 0) {
            snprintf(err, err_sz, "launcher: read() from pipe failed: %s", strerror(errno));
            rc = -1;
            break;
        }
        if (nread == 0) {
            snprintf(err, err_sz,
                     "launcher: unexpected EOF after %zu of %zu worker records",
                     got_records, forked);
            rc = -1;
            break;
        }
        int64_t rec_ns = monotonic_now_ns() - t0;
        received[got_records++] = rec;
        int eidx = find_event_by_wpid(events, forked, rec.workload_pid);
        if (eidx >= 0) {
            events[eidx].record_ns = rec_ns;
            events[eidx].record_bytes = (int32_t)nread;
            if (events[eidx].os_pid != rec.os_pid) {
                snprintf(err, err_sz,
                         "launcher: os_pid mismatch for workload pid %d (fork=%d, record=%d)",
                         rec.workload_pid, events[eidx].os_pid, rec.os_pid);
                rc = -1;
                break;
            }
        } else {
            snprintf(err, err_sz, "launcher: unexpected record for unknown workload pid %d",
                     rec.workload_pid);
            rc = -1;
            break;
        }
    }

    /* Verify clean EOF (no stray trailing bytes in pipe). */
    if (rc == 0) {
        uint8_t extra;
        ssize_t nread = ipc_read_exact(pfd[0], &extra, 1);
        if (nread < 0) {
            snprintf(err, err_sz, "launcher: error verifying pipe EOF: %s", strerror(errno));
            rc = -1;
        } else if (nread > 0) {
            snprintf(err, err_sz, "launcher: unexpected extra bytes in pipe after %zu records",
                     got_records);
            rc = -1;
        }
    }

    if (close(pfd[0]) != 0 && rc == 0) {
        snprintf(err, err_sz, "launcher: close(read end) failed: %s", strerror(errno));
        rc = -1;
    }
    pfd[0] = -1;

    /* ALWAYS reap every forked child to guarantee zero zombies. */
    for (size_t i = 0; i < forked; i++) {
        int status = 0;
        pid_t wpid;
        do {
            wpid = waitpid(children[i], &status, 0);
        } while (wpid < 0 && errno == EINTR);

        int64_t reap_ns = monotonic_now_ns() - t0;
        if (wpid < 0) {
            if (rc == 0) {
                snprintf(err, err_sz, "launcher: waitpid(%d) failed: %s",
                         (int)children[i], strerror(errno));
                rc = -1;
            }
            continue;
        }

        int eidx = find_event_by_ospid(events, forked, wpid);
        if (eidx >= 0) {
            events[eidx].reap_ns = reap_ns;
            if (WIFEXITED(status)) {
                events[eidx].signaled = false;
                events[eidx].exit_code = WEXITSTATUS(status);
                if (events[eidx].exit_code != 0 && rc == 0) {
                    snprintf(err, err_sz,
                             "launcher: worker (pid=%d, os_pid=%d) exited with status %d",
                             events[eidx].workload_pid, (int)wpid, events[eidx].exit_code);
                    rc = -1;
                }
            } else if (WIFSIGNALED(status)) {
                events[eidx].signaled = true;
                events[eidx].exit_code = WTERMSIG(status);
                if (rc == 0) {
                    snprintf(err, err_sz,
                             "launcher: worker (pid=%d, os_pid=%d) killed by signal %d",
                             events[eidx].workload_pid, (int)wpid, events[eidx].exit_code);
                    rc = -1;
                }
            }
        }
    }

    free(children);

    if (rc != 0) {
        free(received);
        free(events);
        return -1;
    }

    qsort(received, got_records, sizeof(WorkerRecord), cmp_records);
    qsort(events, forked, sizeof(ProcEventLog), cmp_events_by_pid);

    snprintf(out->name, sizeof(out->name), "%s", spec->name);
    snprintf(out->source, sizeof(out->source), "%s", spec->source);
    out->count = got_records;
    out->procs = received;
    out->event_count = forked;
    out->events = events;
    return 0;
}
