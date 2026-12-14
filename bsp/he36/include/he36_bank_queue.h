#ifndef HE36_BANK_QUEUE_H
#define HE36_BANK_QUEUE_H

#include <stdatomic.h>
#include <stdint.h>
#include "he36_sensor_map.h"

#define HE36_BANK_QUEUE_CAPACITY 8u
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "bank queue requires lock-free words");

typedef struct {
    uint32_t generation;
    uint32_t bank;
    uint16_t samples[HE36_COLUMN_COUNT];
} he36_bank_snapshot_t;

typedef struct {
    _Atomic uint32_t head; /* ISR owns head. */
    _Atomic uint32_t tail; /* Foreground owns tail. */
    he36_bank_snapshot_t slots[HE36_BANK_QUEUE_CAPACITY];
} he36_bank_queue_t;

/* Return the new queue depth, or 0 if all slots are still consumer-owned. */
static inline uint32_t he36_bank_queue_push(he36_bank_queue_t *queue,
                                            const he36_bank_snapshot_t *record)
{
    const uint32_t head = atomic_load_explicit(&queue->head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(&queue->tail, memory_order_acquire);
    if (head - tail == HE36_BANK_QUEUE_CAPACITY) {
        return 0u;
    }
    queue->slots[head % HE36_BANK_QUEUE_CAPACITY] = *record;
    atomic_store_explicit(&queue->head, head + 1u, memory_order_release);
    return head - tail + 1u;
}

static inline int he36_bank_queue_pop(he36_bank_queue_t *queue,
                                       he36_bank_snapshot_t *record)
{
    const uint32_t tail = atomic_load_explicit(&queue->tail, memory_order_relaxed);
    const uint32_t head = atomic_load_explicit(&queue->head, memory_order_acquire);
    if (head == tail) {
        return 0;
    }
    *record = queue->slots[tail % HE36_BANK_QUEUE_CAPACITY];
    atomic_store_explicit(&queue->tail, tail + 1u, memory_order_release);
    return 1;
}

/* Acquisition must be quiescent before discarding pending records. */
static inline uint32_t he36_bank_queue_discard(he36_bank_queue_t *queue)
{
    const uint32_t head = atomic_load_explicit(&queue->head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(&queue->tail, memory_order_relaxed);
    atomic_store_explicit(&queue->tail, head, memory_order_relaxed);
    return head - tail;
}

#endif
