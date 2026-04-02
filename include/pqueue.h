/*
 * pqueue.h - Indexed Binary Min-Heap Priority Queue
 *
 * Used by Dijkstra's SPF algorithm for efficient extract-min
 * and decrease-key operations.
 */

#ifndef LSDB_PQUEUE_H
#define LSDB_PQUEUE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct pqueue_entry {
    uint32_t  node_id;    /* Router / vertex identifier */
    uint32_t  distance;   /* Current shortest distance */
} pqueue_entry_t;

typedef struct pqueue {
    pqueue_entry_t *heap;      /* Array-based binary heap */
    int            *index_map; /* node_id -> position in heap (-1 if absent) */
    size_t          size;      /* Current number of elements */
    size_t          capacity;  /* Maximum number of elements */
} pqueue_t;

#define DIST_INFINITY  UINT32_MAX

/* Lifecycle */
pqueue_t *pqueue_create(size_t capacity);
void      pqueue_destroy(pqueue_t *pq);
void      pqueue_reset(pqueue_t *pq);

/* Operations */
int       pqueue_insert(pqueue_t *pq, uint32_t node_id, uint32_t distance);
int       pqueue_extract_min(pqueue_t *pq, uint32_t *node_id, uint32_t *distance);
int       pqueue_decrease_key(pqueue_t *pq, uint32_t node_id, uint32_t new_distance);

/* Accessors */
bool      pqueue_is_empty(const pqueue_t *pq);
bool      pqueue_contains(const pqueue_t *pq, uint32_t node_id);

#endif /* LSDB_PQUEUE_H */
