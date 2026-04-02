/*
 * spf.c - Shortest Path First (Dijkstra) Algorithm
 *
 * Builds a shortest-path tree from the LSDB and computes a routing table.
 *
 * Algorithm:
 *  1. Extract adjacency information from Router LSAs in the LSDB
 *  2. Run Dijkstra's algorithm from the local router (SPF root)
 *  3. For each reachable destination, determine the next-hop via
 *     the parent chain back to the root
 *  4. Install computed routes into the routing table
 */

#include "spf.h"
#include "pqueue.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>

#define LOG_MODULE "SPF"

/* Internal representation of a graph vertex */
typedef struct spf_vertex {
    uint32_t  router_id;
    uint32_t  distance;
    uint32_t  parent;       /* Parent router_id in SPF tree */
    uint32_t  next_hop;     /* First-hop toward this destination */
    bool      visited;
} spf_vertex_t;

/* Adjacency: neighbor and cost */
typedef struct spf_adj {
    uint32_t  neighbor_id;
    uint32_t  metric;
    uint32_t  link_data;    /* Interface address */
} spf_adj_t;

/* Adjacency list per vertex */
typedef struct spf_adj_list {
    uint32_t    router_id;
    spf_adj_t   adjs[MAX_LINKS_PER_LSA];
    uint16_t    num_adjs;
    /* Stub networks advertised by this router */
    struct {
        uint32_t network;
        uint32_t mask;
        uint32_t metric;
    } stubs[MAX_LINKS_PER_LSA];
    uint16_t    num_stubs;
} spf_adj_list_t;

/* SPF computation workspace */
typedef struct spf_workspace {
    spf_adj_list_t  adj_lists[MAX_ROUTERS];
    spf_vertex_t    vertices[MAX_ROUTERS];

    /* Map router_id -> index */
    uint32_t        router_ids[MAX_ROUTERS];
    uint32_t        num_routers;
} spf_workspace_t;

/* ---- Internal Helpers ---- */

/* Find or create vertex index for a router_id */
static int ws_find_or_add(spf_workspace_t *ws, uint32_t router_id)
{
    for (uint32_t i = 0; i < ws->num_routers; i++) {
        if (ws->router_ids[i] == router_id)
            return (int)i;
    }
    if (ws->num_routers >= MAX_ROUTERS)
        return -1;

    int idx = (int)ws->num_routers;
    ws->router_ids[idx] = router_id;
    ws->adj_lists[idx].router_id = router_id;
    ws->adj_lists[idx].num_adjs = 0;
    ws->adj_lists[idx].num_stubs = 0;
    ws->vertices[idx].router_id = router_id;
    ws->vertices[idx].distance = DIST_INFINITY;
    ws->vertices[idx].parent = UINT32_MAX;
    ws->vertices[idx].next_hop = 0;
    ws->vertices[idx].visited = false;
    ws->num_routers++;

    return idx;
}

static int ws_find(spf_workspace_t *ws, uint32_t router_id)
{
    for (uint32_t i = 0; i < ws->num_routers; i++) {
        if (ws->router_ids[i] == router_id)
            return (int)i;
    }
    return -1;
}

/* Callback to extract adjacencies from LSDB */
typedef struct {
    spf_workspace_t *ws;
} extract_ctx_t;

static int extract_adj_cb(const lsa_t *lsa, void *ctx)
{
    extract_ctx_t *ec = (extract_ctx_t *)ctx;
    spf_workspace_t *ws = ec->ws;

    if (lsa->type != LSA_TYPE_ROUTER)
        return 0;

    int src_idx = ws_find_or_add(ws, lsa->adv_router);
    if (src_idx < 0) return 0;

    const router_lsa_body_t *body = &lsa->body.router;

    for (uint16_t i = 0; i < body->num_links; i++) {
        const router_link_t *link = &body->links[i];

        if (link->type == LINK_TYPE_P2P || link->type == LINK_TYPE_TRANSIT) {
            /* Add neighbor vertex */
            int dst_idx = ws_find_or_add(ws, link->link_id);
            if (dst_idx < 0) continue;

            /* Add adjacency */
            spf_adj_list_t *adj_list = &ws->adj_lists[src_idx];
            if (adj_list->num_adjs < MAX_LINKS_PER_LSA) {
                spf_adj_t *adj = &adj_list->adjs[adj_list->num_adjs];
                adj->neighbor_id = link->link_id;
                adj->metric = link->metric;
                adj->link_data = link->link_data;
                adj_list->num_adjs++;
            }
        } else if (link->type == LINK_TYPE_STUB) {
            /* Stub network - record for route installation */
            spf_adj_list_t *adj_list = &ws->adj_lists[src_idx];
            if (adj_list->num_stubs < MAX_LINKS_PER_LSA) {
                adj_list->stubs[adj_list->num_stubs].network = link->link_id;
                adj_list->stubs[adj_list->num_stubs].mask = link->link_data;
                adj_list->stubs[adj_list->num_stubs].metric = link->metric;
                adj_list->num_stubs++;
            }
        }
    }

    return 0;
}

/* Trace back through SPF tree to find first-hop next-hop */
static uint32_t find_next_hop(spf_workspace_t *ws, int root_idx, int dest_idx)
{
    if (dest_idx == root_idx)
        return 0;  /* Directly connected */

    int current = dest_idx;
    int prev = dest_idx;

    while (current != root_idx && current >= 0) {
        prev = current;
        uint32_t parent_id = ws->vertices[current].parent;
        if (parent_id == UINT32_MAX)
            return 0;
        current = ws_find(ws, parent_id);
    }

    if (current == root_idx) {
        /* prev is the first-hop neighbor of root */
        /* Use the link_data (interface IP) from root's adj to prev */
        spf_adj_list_t *root_adj = &ws->adj_lists[root_idx];
        for (uint16_t i = 0; i < root_adj->num_adjs; i++) {
            if (root_adj->adjs[i].neighbor_id == ws->router_ids[prev]) {
                return root_adj->adjs[i].neighbor_id;
            }
        }
        return ws->router_ids[prev];
    }

    return 0;
}

/* ---- Public API ---- */

spf_ctx_t *spf_create(lsdb_t *lsdb, route_table_t *rtable, uint32_t local_router_id)
{
    spf_ctx_t *ctx = calloc(1, sizeof(spf_ctx_t));
    if (!ctx) return NULL;

    ctx->lsdb = lsdb;
    ctx->rtable = rtable;
    ctx->local_router_id = local_router_id;

    return ctx;
}

void spf_destroy(spf_ctx_t *ctx)
{
    free(ctx);
}

int spf_run(spf_ctx_t *ctx)
{
    if (!ctx || !ctx->lsdb || !ctx->rtable)
        return LSDB_ERR_PARAM;

    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);

    LOG_INFO(LOG_MODULE, "SPF computation started (root: %u.%u.%u.%u)",
             (ctx->local_router_id >> 24) & 0xFF,
             (ctx->local_router_id >> 16) & 0xFF,
             (ctx->local_router_id >> 8) & 0xFF,
             ctx->local_router_id & 0xFF);

    /* Allocate workspace */
    spf_workspace_t *ws = calloc(1, sizeof(spf_workspace_t));
    if (!ws) return LSDB_ERR_NOMEM;

    ws->num_routers = 0;

    /* Step 1: Build adjacency graph from LSDB */
    extract_ctx_t ec = { .ws = ws };
    lsdb_foreach(ctx->lsdb, extract_adj_cb, &ec);

    if (ws->num_routers == 0) {
        LOG_WARN(LOG_MODULE, "No Router LSAs in LSDB, nothing to compute");
        free(ws);
        return LSDB_OK;
    }

    /* Find root vertex */
    int root_idx = ws_find(ws, ctx->local_router_id);
    if (root_idx < 0) {
        LOG_ERROR(LOG_MODULE, "Local router not found in LSDB");
        free(ws);
        return LSDB_ERR_NOTFOUND;
    }

    /* Step 2: Run Dijkstra */
    pqueue_t *pq = pqueue_create(ws->num_routers);
    if (!pq) {
        free(ws);
        return LSDB_ERR_NOMEM;
    }

    ws->vertices[root_idx].distance = 0;
    pqueue_insert(pq, (uint32_t)root_idx, 0);

    uint32_t nodes_processed = 0;

    while (!pqueue_is_empty(pq)) {
        uint32_t u_idx, u_dist;
        pqueue_extract_min(pq, &u_idx, &u_dist);

        if (ws->vertices[u_idx].visited)
            continue;

        ws->vertices[u_idx].visited = true;
        ws->vertices[u_idx].distance = u_dist;
        nodes_processed++;

        /* Relax neighbors */
        spf_adj_list_t *adj_list = &ws->adj_lists[u_idx];
        for (uint16_t i = 0; i < adj_list->num_adjs; i++) {
            int v_idx = ws_find(ws, adj_list->adjs[i].neighbor_id);
            if (v_idx < 0 || ws->vertices[v_idx].visited)
                continue;

            uint32_t alt = u_dist + adj_list->adjs[i].metric;
            if (alt < ws->vertices[v_idx].distance) {
                ws->vertices[v_idx].distance = alt;
                ws->vertices[v_idx].parent = ws->router_ids[u_idx];

                if (pqueue_contains(pq, (uint32_t)v_idx)) {
                    pqueue_decrease_key(pq, (uint32_t)v_idx, alt);
                } else {
                    pqueue_insert(pq, (uint32_t)v_idx, alt);
                }
            }
        }
    }

    /* Step 3: Compute next-hops and install routes */
    route_table_clear(ctx->rtable);

    for (uint32_t i = 0; i < ws->num_routers; i++) {
        if (!ws->vertices[i].visited)
            continue;

        /* Find next-hop for this destination */
        uint32_t next_hop = find_next_hop(ws, root_idx, (int)i);
        ws->vertices[i].next_hop = next_hop;

        /* Install stub networks as routes */
        spf_adj_list_t *adj_list = &ws->adj_lists[i];
        for (uint16_t s = 0; s < adj_list->num_stubs; s++) {
            route_entry_t route = {
                .dest_prefix = adj_list->stubs[s].network,
                .prefix_len  = mask_to_prefixlen(adj_list->stubs[s].mask),
                .next_hop    = next_hop,
                .adv_router  = ws->router_ids[i],
                .metric      = ws->vertices[i].distance + adj_list->stubs[s].metric,
                .type        = (i == (uint32_t)root_idx)
                                ? ROUTE_TYPE_CONNECTED
                                : ROUTE_TYPE_INTRA_AREA,
                .active      = true,
            };
            route_table_add(ctx->rtable, &route);
        }

        /* Install host route to the router itself (/32) */
        if (i != (uint32_t)root_idx && ws->vertices[i].distance < DIST_INFINITY) {
            route_entry_t host_route = {
                .dest_prefix = ws->router_ids[i],
                .prefix_len  = 32,
                .next_hop    = next_hop,
                .adv_router  = ws->router_ids[i],
                .metric      = ws->vertices[i].distance,
                .type        = ROUTE_TYPE_INTRA_AREA,
                .active      = true,
            };
            route_table_add(ctx->rtable, &host_route);
        }
    }

    pqueue_destroy(pq);

    clock_gettime(CLOCK_MONOTONIC, &end);
    double duration_ms = (end.tv_sec - start.tv_sec) * 1000.0 +
                         (end.tv_nsec - start.tv_nsec) / 1000000.0;

    ctx->stats.run_count++;
    ctx->stats.last_node_count = nodes_processed;
    ctx->stats.last_duration_ms = duration_ms;
    ctx->stats.last_run_time = time(NULL);

    LOG_INFO(LOG_MODULE, "SPF completed: %u nodes, %zu routes, %.3f ms",
             nodes_processed, route_table_count(ctx->rtable), duration_ms);

    free(ws);
    return LSDB_OK;
}

void spf_get_stats(spf_ctx_t *ctx, spf_stats_t *stats)
{
    if (ctx && stats)
        *stats = ctx->stats;
}

void spf_dump_tree(spf_ctx_t *ctx, FILE *out)
{
    if (!ctx || !out) return;

    fprintf(out, "\n=== SPF Statistics ===\n");
    fprintf(out, "Run count:      %u\n", ctx->stats.run_count);
    fprintf(out, "Last nodes:     %u\n", ctx->stats.last_node_count);
    fprintf(out, "Last duration:  %.3f ms\n", ctx->stats.last_duration_ms);
    if (ctx->stats.last_run_time > 0) {
        char timebuf[64];
        struct tm tm;
        localtime_r(&ctx->stats.last_run_time, &tm);
        strftime(timebuf, sizeof(timebuf), "%Y-%m-%d %H:%M:%S", &tm);
        fprintf(out, "Last run at:    %s\n", timebuf);
    }
    fprintf(out, "=== End of SPF Stats ===\n\n");
}
