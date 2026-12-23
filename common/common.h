#ifndef SCHEDSIM_COMMON_H
#define SCHEDSIM_COMMON_H

#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef PIPE_BUF
#define PIPE_BUF 4096
#endif

#define MAX_BURSTS 63   /* Up to 32 CPU bursts + 31 I/O bursts (must be odd) */
#define MAX_MLFQ_Q 5
#define MIN_MLFQ_Q 2

#define DEFAULT_CS             1
#define DEFAULT_ALPHA          0.5
#define DEFAULT_TAU0           10.0
#define DEFAULT_AGING_INTERVAL 5
#define DEFAULT_RR_QUANTUM     4
#define DEFAULT_MLFQ_QUEUES    3
#define DEFAULT_MLFQ_BOOST     100

typedef enum {
    STATE_NEW = 0,
    STATE_READY,
    STATE_RUNNING,
    STATE_WAITING,
    STATE_TERMINATED
} ProcState;

typedef enum {
    ALG_FCFS = 0,
    ALG_SJF_PRED,
    ALG_SJF_ORACLE,
    ALG_SRTF_PRED,
    ALG_SRTF_ORACLE,
    ALG_PRIO_NP,
    ALG_PRIO_P,
    ALG_RR,
    ALG_MLFQ,
    ALG_COUNT
} AlgId;

/* Fixed-size IPC record written atomically by worker -> parent over pipe. */
typedef struct {
    int32_t workload_pid;           /* PID defined in workload file (>= 1) */
    int32_t os_pid;                 /* Real Linux PID from getpid() */
    int32_t arrival;                /* Arrival tick (>= 0) */
    int32_t priority;               /* Base priority (>= 0; lower = higher) */
    int32_t burst_count;            /* Odd number in [1, MAX_BURSTS] */
    int32_t bursts[MAX_BURSTS];     /* Alternating CPU, IO, CPU, ..., CPU (> 0) */
} WorkerRecord;

_Static_assert(sizeof(WorkerRecord) <= 512,
               "WorkerRecord must fit in POSIX minimum PIPE_BUF (512 bytes)");
_Static_assert(sizeof(WorkerRecord) <= PIPE_BUF,
               "WorkerRecord must fit in PIPE_BUF");

/* Process lifecycle log captured by the parent launcher. */
typedef struct {
    int32_t workload_pid;
    int32_t os_pid;
    int64_t spawn_ns;               /* CLOCK_MONOTONIC at fork() */
    int64_t record_ns;              /* CLOCK_MONOTONIC when full record read */
    int64_t reap_ns;                /* CLOCK_MONOTONIC at waitpid() */
    int32_t exit_code;              /* WEXITSTATUS or signal number */
    bool    signaled;               /* true if terminated by signal */
    int32_t record_bytes;           /* bytes received from pipe */
} ProcEventLog;

/* Immutable workload container shared read-only across algorithm threads. */
typedef struct {
    char          name[64];
    char          source[256];
    size_t        count;
    WorkerRecord *procs;
    size_t        event_count;
    ProcEventLog *events;
} Workload;

typedef struct {
    int32_t  cs;
    double   alpha;
    double   tau0;
    int32_t  aging_interval;
    int32_t  rr_quantum;
    int32_t  mlfq_queues;
    int32_t  mlfq_quanta[MAX_MLFQ_Q]; /* Last active queue is FCFS (0). */
    int32_t  mlfq_boost;
    uint32_t alg_mask;
} SimConfig;

/* SplitMix64 deterministic PRNG */
typedef struct {
    uint64_t state;
} Rng;

void     rng_seed(Rng *rng, uint64_t seed);
uint64_t rng_next_u64(Rng *rng);
int32_t  rng_range(Rng *rng, int32_t lo, int32_t hi);

/* Helpers */
void        sim_config_default(SimConfig *cfg);
const char *alg_id_key(AlgId id);
const char *alg_id_name(AlgId id);
bool        alg_id_from_key(const char *key, AlgId *out);
const char *proc_state_name(ProcState st);
void        workload_free(Workload *w);
void        workload_basename(const char *path, char *out, size_t out_sz);
int64_t     monotonic_now_ns(void);
void       *xmalloc(size_t n);
void       *xcalloc(size_t nmemb, size_t size);
void       *xrealloc(void *ptr, size_t n);

#endif /* SCHEDSIM_COMMON_H */
