/*
 * route_policy.h - Route Policy and Prefix Filtering Framework
 *
 * Implements prefix-list filtering and route-map processing
 * for controlling route redistribution and prefix distribution.
 */

#ifndef LSDB_ROUTE_POLICY_H
#define LSDB_ROUTE_POLICY_H

#include "route_table.h"

/* ---- Prefix List ---- */

#define MAX_PREFIX_LIST_ENTRIES 256
#define MAX_POLICY_NAME_LEN     64

typedef enum {
    PREFIX_ACTION_PERMIT = 0,
    PREFIX_ACTION_DENY
} prefix_action_t;

typedef struct prefix_list_entry {
    uint32_t         network;     /* Network address */
    uint8_t          prefix_len;  /* Exact prefix length to match */
    uint8_t          ge;          /* Greater-than-or-equal modifier */
    uint8_t          le;          /* Less-than-or-equal modifier */
    prefix_action_t  action;      /* Permit or deny */
    uint32_t         seq;         /* Sequence number for ordering */
    uint32_t         hit_count;   /* Match counter (stats) */
} prefix_list_entry_t;

typedef struct prefix_list {
    char                  name[MAX_POLICY_NAME_LEN];
    prefix_list_entry_t   entries[MAX_PREFIX_LIST_ENTRIES];
    size_t                count;
} prefix_list_t;

/* ---- Route Map ---- */

#define MAX_ROUTE_MAP_ENTRIES 64

typedef enum {
    MATCH_TYPE_PREFIX_LIST = 0,  /* Match using a prefix-list */
    MATCH_TYPE_METRIC,           /* Match on metric value */
    MATCH_TYPE_ROUTE_TYPE,       /* Match on route type */
} match_type_t;

typedef enum {
    SET_ACTION_METRIC = 0,       /* Set metric to a value */
    SET_ACTION_METRIC_ADD,       /* Add to metric */
    SET_ACTION_TAG,              /* Set route tag */
    SET_ACTION_NONE,
} set_action_type_t;

typedef struct route_map_match {
    match_type_t     type;
    union {
        char         prefix_list_name[MAX_POLICY_NAME_LEN];
        uint32_t     metric;
        route_type_t route_type;
    } value;
} route_map_match_t;

typedef struct route_map_set {
    set_action_type_t type;
    uint32_t          value;
} route_map_set_t;

typedef struct route_map_entry {
    uint32_t            seq;
    prefix_action_t     action;     /* Permit or deny */
    route_map_match_t   match;
    route_map_set_t     set;
    uint32_t            hit_count;
} route_map_entry_t;

typedef struct route_map {
    char                name[MAX_POLICY_NAME_LEN];
    route_map_entry_t   entries[MAX_ROUTE_MAP_ENTRIES];
    size_t              count;
} route_map_t;

/* ---- Policy Engine Context ---- */

#define MAX_PREFIX_LISTS 32
#define MAX_ROUTE_MAPS   32

typedef struct policy_engine {
    prefix_list_t  prefix_lists[MAX_PREFIX_LISTS];
    size_t         num_prefix_lists;
    route_map_t    route_maps[MAX_ROUTE_MAPS];
    size_t         num_route_maps;
} policy_engine_t;

/* ---- Prefix List API ---- */

policy_engine_t *policy_engine_create(void);
void             policy_engine_destroy(policy_engine_t *pe);

/* Create a new prefix list. Returns pointer or NULL on error. */
prefix_list_t   *policy_create_prefix_list(policy_engine_t *pe, const char *name);

/* Add an entry to a prefix list */
int              policy_add_prefix_entry(prefix_list_t *pl, uint32_t seq,
                                         prefix_action_t action,
                                         uint32_t network, uint8_t prefix_len,
                                         uint8_t ge, uint8_t le);

/* Evaluate a prefix against a prefix list. Returns PERMIT or DENY. */
prefix_action_t  policy_evaluate_prefix(prefix_list_t *pl,
                                         uint32_t prefix, uint8_t prefix_len);

/* Find a prefix list by name */
prefix_list_t   *policy_find_prefix_list(policy_engine_t *pe, const char *name);

/* ---- Route Map API ---- */

/* Create a new route map */
route_map_t     *policy_create_route_map(policy_engine_t *pe, const char *name);

/* Add an entry to a route map */
int              policy_add_route_map_entry(route_map_t *rm, uint32_t seq,
                                            prefix_action_t action,
                                            route_map_match_t *match,
                                            route_map_set_t *set);

/*
 * Apply a route map to a route entry.
 * Returns PERMIT if the route is accepted (possibly modified), DENY if filtered.
 * If route_out is non-NULL, it receives the (possibly modified) route.
 */
prefix_action_t  policy_apply_route_map(policy_engine_t *pe, route_map_t *rm,
                                         const route_entry_t *route_in,
                                         route_entry_t *route_out);

/* Find a route map by name */
route_map_t     *policy_find_route_map(policy_engine_t *pe, const char *name);

/* ---- Display ---- */
void             policy_dump_prefix_list(const prefix_list_t *pl, FILE *out);
void             policy_dump_route_map(const route_map_t *rm, FILE *out);

#endif /* LSDB_ROUTE_POLICY_H */
