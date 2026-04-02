/*
 * spf.h - Shortest Path First (Dijkstra) Algorithm
 *
 * Computes shortest-path trees from the LSDB and produces
 * a routing table with next-hop information.
 */

#ifndef LSDB_SPF_H
#define LSDB_SPF_H

#include "lsdb.h"
#include "route_table.h"

/* SPF computation statistics */
typedef struct spf_stats {
    uint32_t  run_count;       /* Total SPF runs */
    uint32_t  last_node_count; /* Nodes processed in last run */
    double    last_duration_ms;/* Duration of last run in milliseconds */
    time_t    last_run_time;   /* Wall-clock time of last run */
} spf_stats_t;

/* SPF context */
typedef struct spf_ctx {
    lsdb_t         *lsdb;
    route_table_t  *rtable;
    uint32_t        local_router_id;  /* "This router" for SPF root */
    spf_stats_t     stats;
} spf_ctx_t;

/* Lifecycle */
spf_ctx_t *spf_create(lsdb_t *lsdb, route_table_t *rtable, uint32_t local_router_id);
void       spf_destroy(spf_ctx_t *ctx);

/*
 * Run full SPF computation.
 * Reads the LSDB, builds a shortest-path tree rooted at local_router_id,
 * and populates the routing table with computed routes.
 * Returns LSDB_OK on success.
 */
int        spf_run(spf_ctx_t *ctx);

/* Get SPF statistics */
void       spf_get_stats(spf_ctx_t *ctx, spf_stats_t *stats);

/* Dump SPF tree (for debugging) */
void       spf_dump_tree(spf_ctx_t *ctx, FILE *out);

#endif /* LSDB_SPF_H */
