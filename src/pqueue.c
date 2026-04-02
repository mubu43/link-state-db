/*
 * pqueue.c - Indexed Binary Min-Heap Priority Queue
 *
 * Supports O(log n) insert, extract-min, and decrease-key.
 * Uses an index map for O(1) lookup of node positions in the heap,
 * enabling efficient decrease-key operations required by Dijkstra.
 */

#include "pqueue.h"
#include <stdlib.h>
#include <string.h>

/* ---- Internal Helpers ---- */

static inline size_t pq_parent(size_t i) { return (i - 1) / 2; }
static inline size_t pq_left(size_t i)   { return 2 * i + 1; }
static inline size_t pq_right(size_t i)  { return 2 * i + 2; }

static void pq_swap(pqueue_t *pq, size_t i, size_t j)
{
    pqueue_entry_t tmp = pq->heap[i];
    pq->heap[i] = pq->heap[j];
    pq->heap[j] = tmp;

    /* Update index map */
    pq->index_map[pq->heap[i].node_id] = (int)i;
    pq->index_map[pq->heap[j].node_id] = (int)j;
}

static void pq_sift_up(pqueue_t *pq, size_t i)
{
    while (i > 0 && pq->heap[pq_parent(i)].distance > pq->heap[i].distance) {
        pq_swap(pq, i, pq_parent(i));
        i = pq_parent(i);
    }
}

static void pq_sift_down(pqueue_t *pq, size_t i)
{
    size_t smallest = i;

    for (;;) {
        size_t l = pq_left(i);
        size_t r = pq_right(i);
        smallest = i;

        if (l < pq->size && pq->heap[l].distance < pq->heap[smallest].distance)
            smallest = l;
        if (r < pq->size && pq->heap[r].distance < pq->heap[smallest].distance)
            smallest = r;

        if (smallest == i)
            break;

        pq_swap(pq, i, smallest);
        i = smallest;
    }
}

/* ---- Public API ---- */

pqueue_t *pqueue_create(size_t capacity)
{
    pqueue_t *pq = calloc(1, sizeof(pqueue_t));
    if (!pq) return NULL;

    pq->heap = calloc(capacity, sizeof(pqueue_entry_t));
    pq->index_map = malloc(capacity * sizeof(int));
    if (!pq->heap || !pq->index_map) {
        free(pq->heap);
        free(pq->index_map);
        free(pq);
        return NULL;
    }

    pq->capacity = capacity;
    pq->size = 0;

    /* Initialize index map: -1 means not in heap */
    for (size_t i = 0; i < capacity; i++)
        pq->index_map[i] = -1;

    return pq;
}

void pqueue_destroy(pqueue_t *pq)
{
    if (!pq) return;
    free(pq->heap);
    free(pq->index_map);
    free(pq);
}

void pqueue_reset(pqueue_t *pq)
{
    pq->size = 0;
    for (size_t i = 0; i < pq->capacity; i++)
        pq->index_map[i] = -1;
}

int pqueue_insert(pqueue_t *pq, uint32_t node_id, uint32_t distance)
{
    if (pq->size >= pq->capacity)
        return -1;
    if (node_id >= pq->capacity)
        return -1;
    if (pq->index_map[node_id] >= 0)
        return -1;  /* Already in queue */

    size_t i = pq->size;
    pq->heap[i].node_id = node_id;
    pq->heap[i].distance = distance;
    pq->index_map[node_id] = (int)i;
    pq->size++;

    pq_sift_up(pq, i);
    return 0;
}

int pqueue_extract_min(pqueue_t *pq, uint32_t *node_id, uint32_t *distance)
{
    if (pq->size == 0)
        return -1;

    *node_id = pq->heap[0].node_id;
    *distance = pq->heap[0].distance;
    pq->index_map[pq->heap[0].node_id] = -1;

    pq->size--;
    if (pq->size > 0) {
        pq->heap[0] = pq->heap[pq->size];
        pq->index_map[pq->heap[0].node_id] = 0;
        pq_sift_down(pq, 0);
    }

    return 0;
}

int pqueue_decrease_key(pqueue_t *pq, uint32_t node_id, uint32_t new_distance)
{
    if (node_id >= pq->capacity)
        return -1;

    int idx = pq->index_map[node_id];
    if (idx < 0)
        return -1;  /* Not in queue */

    if (new_distance >= pq->heap[idx].distance)
        return -1;  /* Not a decrease */

    pq->heap[idx].distance = new_distance;
    pq_sift_up(pq, (size_t)idx);
    return 0;
}

bool pqueue_is_empty(const pqueue_t *pq)
{
    return pq->size == 0;
}

bool pqueue_contains(const pqueue_t *pq, uint32_t node_id)
{
    if (node_id >= pq->capacity)
        return false;
    return pq->index_map[node_id] >= 0;
}
