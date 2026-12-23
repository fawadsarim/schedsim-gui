#include "common.h"
#include "ipc.h"
#include "launcher.h"
#include "workload_io.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures = 0;
static int tests_run = 0;

#define CHECK(cond, msg) do {                                  \
    tests_run++;                                               \
    if (!(cond)) {                                             \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
        failures++;                                            \
    }                                                          \
} while (0)

static int count_open_fds(void) {
    DIR *d = opendir("/proc/self/fd");
    if (!d) {
        return -1;
    }
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") != 0 && strcmp(ent->d_name, "..") != 0) {
            count++;
        }
    }
    closedir(d);
    return count;
}

static void test_launch_file(const char *path) {
    Workload spec, got;
    char err[256] = {0};

    CHECK(workload_load_file(path, &spec, err, sizeof(err)) == 0, err);
    int fd_before = count_open_fds();
    CHECK(fd_before > 0, "count_open_fds before");

    int rc = launcher_collect_workload(&spec, NULL, &got, err, sizeof(err));
    CHECK(rc == 0, err);

    int fd_after = count_open_fds();
    CHECK(fd_after == fd_before, "no leaked file descriptors");

    int status = 0;
    pid_t zombie = waitpid(-1, &status, WNOHANG);
    CHECK(zombie == -1 && errno == ECHILD, "no unreaped children or zombies");

    CHECK(got.count == spec.count, "all records received");
    CHECK(got.event_count == spec.count, "all lifecycle events recorded");

    for (size_t i = 0; i < got.count; i++) {
        CHECK(got.procs[i].workload_pid == spec.procs[i].workload_pid, "pid match");
        CHECK(got.procs[i].arrival == spec.procs[i].arrival, "arrival match");
        CHECK(got.procs[i].priority == spec.procs[i].priority, "priority match");
        CHECK(got.procs[i].burst_count == spec.procs[i].burst_count, "burst_count match");
        CHECK(memcmp(got.procs[i].bursts, spec.procs[i].bursts,
                     (size_t)spec.procs[i].burst_count * sizeof(int32_t)) == 0,
              "burst values match");
        CHECK(got.procs[i].os_pid > 0, "real OS pid assigned");
        CHECK(got.events[i].record_bytes == (int32_t)sizeof(WorkerRecord), "full struct received");
        CHECK(!got.events[i].signaled && got.events[i].exit_code == 0, "worker exited 0");
        CHECK(got.events[i].reap_ns >= got.events[i].spawn_ns, "monotonic reap >= spawn");
    }

    /* Check all OS PIDs are distinct */
    for (size_t i = 0; i < got.count; i++) {
        for (size_t j = i + 1; j < got.count; j++) {
            CHECK(got.procs[i].os_pid != got.procs[j].os_pid, "distinct worker OS PIDs");
        }
    }

    workload_free(&spec);
    workload_free(&got);
}

static void test_missing_worker(void) {
    Workload spec, got;
    char err[256] = {0};
    CHECK(workload_load_string("1 0 1 5\n", "one", &spec, err, sizeof(err)) == 0, err);
    int fd_before = count_open_fds();
    int rc = launcher_collect_workload(&spec, "/nonexistent/worker_bin", &got, err, sizeof(err));
    CHECK(rc != 0, "missing worker fails");
    CHECK(strstr(err, "not executable") != NULL, err);
    CHECK(count_open_fds() == fd_before, "no fd leak on error");
    workload_free(&spec);
}

static void test_concurrent_64_workers(void) {
    Workload spec, got;
    memset(&spec, 0, sizeof(spec));
    snprintf(spec.name, sizeof(spec.name), "stress64");
    snprintf(spec.source, sizeof(spec.source), "<stress>");
    spec.count = 64;
    spec.procs = xcalloc(spec.count, sizeof(WorkerRecord));
    for (size_t i = 0; i < spec.count; i++) {
        spec.procs[i].workload_pid = (int32_t)(i + 1);
        spec.procs[i].arrival = (int32_t)(i % 10);
        spec.procs[i].priority = (int32_t)(i % 5);
        spec.procs[i].burst_count = 3;
        spec.procs[i].bursts[0] = (int32_t)(i + 1);
        spec.procs[i].bursts[1] = 2;
        spec.procs[i].bursts[2] = (int32_t)(i + 3);
    }

    char err[256] = {0};
    int fd_before = count_open_fds();
    int rc = launcher_collect_workload(&spec, NULL, &got, err, sizeof(err));
    CHECK(rc == 0, err);
    CHECK(count_open_fds() == fd_before, "no fd leak after 64 workers");
    CHECK(got.count == 64, "all 64 records received atomically");
    for (size_t i = 0; i < got.count; i++) {
        int32_t pid = got.procs[i].workload_pid;
        CHECK(got.procs[i].bursts[0] == pid && got.procs[i].bursts[2] == pid + 2,
              "no interleaved burst corruption");
    }
    workload_free(&spec);
    workload_free(&got);
}

static void test_partial_read_helper(void) {
    int pfd[2];
    CHECK(pipe(pfd) == 0, "pipe");
    uint8_t send_buf[20] = {0};
    uint8_t recv_buf[20] = {0};
    for (int i = 0; i < 20; i++) send_buf[i] = (uint8_t)(i + 10);

    /* Write in two separate chunks to force partial reads if reader didn't loop. */
    CHECK(ipc_write_exact(pfd[1], send_buf, 7) == 0, "write chunk 1");
    CHECK(ipc_write_exact(pfd[1], send_buf + 7, 13) == 0, "write chunk 2");
    close(pfd[1]);

    CHECK(ipc_read_exact(pfd[0], recv_buf, 20) == 20, "read_exact reassembled 20 bytes");
    CHECK(memcmp(send_buf, recv_buf, 20) == 0, "exact payload match");
    CHECK(ipc_read_exact(pfd[0], recv_buf, 1) == 0, "clean EOF");
    close(pfd[0]);

    /* Truncated stream detection */
    CHECK(pipe(pfd) == 0, "pipe 2");
    CHECK(ipc_write_exact(pfd[1], send_buf, 5) == 0, "write short");
    close(pfd[1]);
    CHECK(ipc_read_exact(pfd[0], recv_buf, 10) == -1 && errno == EPIPE, "truncated EOF flagged");
    close(pfd[0]);
}

int main(void) {
    CHECK(sizeof(WorkerRecord) <= 512, "WorkerRecord <= 512 bytes");
    CHECK(sizeof(WorkerRecord) <= PIPE_BUF, "WorkerRecord <= PIPE_BUF");
    test_launch_file("workloads/hand_calc.txt");
    test_launch_file("workloads/cpu_bound.txt");
    test_launch_file("workloads/io_bound.txt");
    test_launch_file("workloads/mixed.txt");
    test_launch_file("workloads/starvation.txt");
    test_missing_worker();
    test_concurrent_64_workers();
    test_partial_read_helper();

    printf("test_ipc: %d checks, %d failed (sizeof(WorkerRecord)=%zu)\n",
           tests_run, failures, sizeof(WorkerRecord));
    return failures == 0 ? 0 : 1;
}
