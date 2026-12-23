#include "common.h"
#include "workload_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static int tests_run = 0;

#define CHECK(cond, msg) do {                                  \
    tests_run++;                                               \
    if (!(cond)) {                                             \
        fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
        failures++;                                            \
    }                                                          \
} while (0)

static void test_valid_parse(void) {
    const char *text =
        "# Sample workload\n"
        "\n"
        "2 3 1 5,4,2\n"
        "1 0 2 10\n"
        "3 0 0 2,3,4,5,1\n";
    Workload w;
    char err[256] = {0};
    int rc = workload_load_string(text, "valid", &w, err, sizeof(err));
    CHECK(rc == 0, err);
    CHECK(w.count == 3, "expected 3 processes");
    /* Sorted by (arrival, pid) */
    CHECK(w.procs[0].workload_pid == 1 && w.procs[0].arrival == 0, "first should be pid 1");
    CHECK(w.procs[1].workload_pid == 3 && w.procs[1].arrival == 0, "second should be pid 3");
    CHECK(w.procs[2].workload_pid == 2 && w.procs[2].arrival == 3, "third should be pid 2");
    CHECK(w.procs[1].burst_count == 5 && w.procs[1].bursts[4] == 1, "bursts parsed accurately");
    workload_free(&w);
}

static void expect_reject_line(const char *text, const char *expected_line, const char *label) {
    Workload w;
    char err[256] = {0};
    int rc = workload_load_string(text, "bad", &w, err, sizeof(err));
    CHECK(rc != 0, label);
    CHECK(strstr(err, expected_line) != NULL, err);
    workload_free(&w);
}

static void test_invalid_inputs(void) {
    expect_reject_line("# header\n1 0 1 5,3\n", "line 2", "even burst count rejected");
    expect_reject_line("1 0 1 5\n\n2 1 2 4,,3\n", "line 3", "empty burst entry rejected");
    expect_reject_line("1 0 1 5\n2 1 2 4,3,\n", "line 2", "trailing comma rejected");
    expect_reject_line("1 0 1 5\n2 1 2 ,4\n", "line 2", "leading comma rejected");
    expect_reject_line("0 0 1 5\n", "line 1", "pid 0 rejected");
    expect_reject_line("1 -1 1 5\n", "line 1", "negative arrival rejected");
    expect_reject_line("1 0 -2 5\n", "line 1", "negative priority rejected");
    expect_reject_line("1 0 1 0\n", "line 1", "zero burst rejected");
    expect_reject_line("1 0 1 5 extra\n", "line 1", "extra token rejected");
    expect_reject_line("1 0 1\n", "line 1", "missing field rejected");
    expect_reject_line("1 0 1 5\n1 2 3 4\n", "line 2", "duplicate pid rejected");
    expect_reject_line("1 abc 1 5\n", "line 1", "non-numeric arrival rejected");

    Workload w;
    char err[256] = {0};
    CHECK(workload_load_string("# only comments\n  \n", "empty", &w, err, sizeof(err)) != 0,
          "empty workload rejected");
    workload_free(&w);
}

static void test_rng_determinism(void) {
    Rng a, b;
    rng_seed(&a, 12345ULL);
    rng_seed(&b, 12345ULL);
    for (int i = 0; i < 100; i++) {
        CHECK(rng_next_u64(&a) == rng_next_u64(&b), "rng deterministic");
    }
    rng_seed(&a, 99999ULL);
    rng_seed(&b, 12345ULL);
    CHECK(rng_next_u64(&a) != rng_next_u64(&b), "different seeds diverge");
}

static void test_roundtrip_format(void) {
    WorkerRecord r;
    memset(&r, 0, sizeof(r));
    r.workload_pid = 7;
    r.arrival = 4;
    r.priority = 2;
    r.burst_count = 3;
    r.bursts[0] = 6;
    r.bursts[1] = 2;
    r.bursts[2] = 9;
    char buf[64];
    CHECK(workload_format_bursts(&r, buf, sizeof(buf)) == 0, "format succeeds");
    CHECK(strcmp(buf, "6,2,9") == 0, "format exact match");
}

int main(void) {
    test_valid_parse();
    test_invalid_inputs();
    test_rng_determinism();
    test_roundtrip_format();

    printf("test_workload: %d checks, %d failed\n", tests_run, failures);
    return failures == 0 ? 0 : 1;
}
