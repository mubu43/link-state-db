/*
 * route_table.h - IP Routing Table
 *
 * Stores computed routes with destination prefix, next-hop,
 * metric, and route type information.
 */

#ifndef LSDB_ROUTE_TABLE_H
#define LSDB_ROUTE_TABLE_H

#include "common.h"
#include <pthread.h>

/* Route types */
typedef enum {
    ROUTE_TYPE_INTRA_AREA = 0,  /* OSPF intra-area route */
    ROUTE_TYPE_INTER_AREA,      /* OSPF inter-area route */
    ROUTE_TYPE_EXTERNAL_1,      /* External type 1 */
    ROUTE_TYPE_EXTERNAL_2,      /* External type 2 */
    ROUTE_TYPE_CONNECTED,       /* Directly connected */
} route_type_t;

typedef struct route_entry {
    uint32_t     dest_prefix;   /* Destination network */
    uint8_t      prefix_len;    /* Prefix length (CIDR) */
    uint32_t     next_hop;      /* Next-hop IP address */
    uint32_t     adv_router;    /* Advertising router that originated this */
    uint32_t     metric;        /* Route metric / cost */
    route_type_t type;          /* Route type */
    time_t       install_time;  /* When this route was installed */
    bool         active;        /* Is this route currently active */
} route_entry_t;

typedef struct route_table {
    route_entry_t   *entries;
    size_t           count;
    size_t           capacity;
    pthread_mutex_t  lock;
} route_table_t;

/* Lifecycle */
route_table_t *route_table_create(size_t initial_capacity);
void           route_table_destroy(route_table_t *rt);

/* Add or update a route. Updates if a route to the same prefix exists. */
int            route_table_add(route_table_t *rt, const route_entry_t *entry);

/* Remove a route by prefix */
int            route_table_remove(route_table_t *rt, uint32_t prefix, uint8_t prefix_len);

/* Lookup: longest prefix match. Copies result into *out. Returns LSDB_OK or LSDB_ERR_NOTFOUND. */
int route_table_lookup(route_table_t *rt, uint32_t dest_ip, route_entry_t *out);

/* Lookup: exact prefix match. Copies result into *out. Returns LSDB_OK or LSDB_ERR_NOTFOUND. */
int route_table_lookup_exact(route_table_t *rt, uint32_t prefix, uint8_t prefix_len, route_entry_t *out);

/* Clear all routes */
void           route_table_clear(route_table_t *rt);

/* Get count of active routes */
size_t         route_table_count(route_table_t *rt);

/* Dump routing table to output stream */
void           route_table_dump(route_table_t *rt, FILE *out);

/* Get route type as string */
const char    *route_type_str(route_type_t type);

#endif /* LSDB_ROUTE_TABLE_H */
