#include "ready_queue.h"
#include "common.h"

#include <assert.h>
#include <stdlib.h>

void rq_init(ReadyQueue *q, size_t initial_cap) {
    q->cap = initial_cap < 8 ? 8 : initial_cap;
    q->data = xmalloc(q->cap * sizeof(size_t));
    q->head = 0;
    q->len = 0;
}

void rq_free(ReadyQueue *q) {
    free(q->data);
    q->data = NULL;
    q->cap = 0;
    q->head = 0;
    q->len = 0;
}

void rq_clear(ReadyQueue *q) {
    q->head = 0;
    q->len = 0;
}

bool rq_empty(const ReadyQueue *q) {
    return q->len == 0;
}

size_t rq_len(const ReadyQueue *q) {
    return q->len;
}

static void rq_grow(ReadyQueue *q) {
    size_t new_cap = q->cap * 2;
    size_t *nd = xmalloc(new_cap * sizeof(size_t));
    for (size_t i = 0; i < q->len; i++) {
        nd[i] = q->data[(q->head + i) % q->cap];
    }
    free(q->data);
    q->data = nd;
    q->cap = new_cap;
    q->head = 0;
}

void rq_push_back(ReadyQueue *q, size_t proc_idx) {
    if (q->len == q->cap) {
        rq_grow(q);
    }
    q->data[(q->head + q->len) % q->cap] = proc_idx;
    q->len++;
}

void rq_push_front(ReadyQueue *q, size_t proc_idx) {
    if (q->len == q->cap) {
        rq_grow(q);
    }
    q->head = (q->head + q->cap - 1) % q->cap;
    q->data[q->head] = proc_idx;
    q->len++;
}

size_t rq_pop_front(ReadyQueue *q) {
    assert(q->len > 0);
    size_t val = q->data[q->head];
    q->head = (q->head + 1) % q->cap;
    q->len--;
    return val;
}

size_t rq_at(const ReadyQueue *q, size_t pos) {
    assert(pos < q->len);
    return q->data[(q->head + pos) % q->cap];
}

size_t rq_remove_at(ReadyQueue *q, size_t pos) {
    assert(pos < q->len);
    size_t val = q->data[(q->head + pos) % q->cap];
    for (size_t i = pos; i + 1 < q->len; i++) {
        q->data[(q->head + i) % q->cap] = q->data[(q->head + i + 1) % q->cap];
    }
    q->len--;
    return val;
}
