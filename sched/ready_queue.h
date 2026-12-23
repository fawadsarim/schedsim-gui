#ifndef SCHEDSIM_READY_QUEUE_H
#define SCHEDSIM_READY_QUEUE_H

#include <stdbool.h>
#include <stddef.h>

/* Simple index-based deque storing process indices (0..proc_count-1). */
typedef struct {
    size_t *data;
    size_t  cap;
    size_t  head;
    size_t  len;
} ReadyQueue;

void   rq_init(ReadyQueue *q, size_t initial_cap);
void   rq_free(ReadyQueue *q);
void   rq_clear(ReadyQueue *q);
bool   rq_empty(const ReadyQueue *q);
size_t rq_len(const ReadyQueue *q);
void   rq_push_back(ReadyQueue *q, size_t proc_idx);
void   rq_push_front(ReadyQueue *q, size_t proc_idx);
size_t rq_pop_front(ReadyQueue *q);
size_t rq_at(const ReadyQueue *q, size_t pos);
size_t rq_remove_at(ReadyQueue *q, size_t pos);

#endif /* SCHEDSIM_READY_QUEUE_H */
