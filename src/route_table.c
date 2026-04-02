/*
 * route_table.c - IP Routing Table Implementation
 *
 * Stores computed routes and supports longest-prefix-match lookups.
 * Thread-safe via mutex for concurrent access from SPF and CLI threads.
 */

#include "route_table.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>

#define LOG_MODULE "RTABLE"

const char *route_type_str(route_type_t type)
{
    switch (type) {
    case ROUTE_TYPE_INTRA_AREA: return "O  ";   /* OSPF intra-area */
    case ROUTE_TYPE_INTER_AREA: return "O IA";  /* OSPF inter-area */
    case ROUTE_TYPE_EXTERNAL_1: return "O E1";  /* External type 1 */
    case ROUTE_TYPE_EXTERNAL_2: return "O E2";  /* External type 2 */
    case ROUTE_TYPE_CONNECTED:  return "C  ";   /* Connected */
    default:                    return "?  ";
    }
}

route_table_t *route_table_create(size_t initial_capacity)
{
    route_table_t *rt = calloc(1, sizeof(route_table_t));
    if (!rt) return NULL;

    rt->entries = calloc(initial_capacity, sizeof(route_entry_t));
    if (!rt->entries) {
        free(rt);
        return NULL;
    }

    rt->capacity = initial_capacity;
    rt->count = 0;
    pthread_mutex_init(&rt->lock, NULL);

    return rt;
}

void route_table_destroy(route_table_t *rt)
{
    if (!rt) return;
    pthread_mutex_destroy(&rt->lock);
    free(rt->entries);
    free(rt);
}

static int rt_find_index(route_table_t *rt, uint32_t prefix, uint8_t prefix_len)
{
    uint32_t mask = prefixlen_to_mask(prefix_len);
    uint32_t masked = prefix & mask;

    for (size_t i = 0; i < rt->count; i++) {
        uint32_t entry_mask = prefixlen_to_mask(rt->entries[i].prefix_len);
        if (rt->entries[i].prefix_len == prefix_len &&
            (rt->entries[i].dest_prefix & entry_mask) == masked) {
            return (int)i;
        }
    }
    return -1;
}

int route_table_add(route_table_t *rt, const route_entry_t *entry)
{
    if (!rt || !entry) return LSDB_ERR_PARAM;

    pthread_mutex_lock(&rt->lock);

    /* Check for existing route to same prefix */
    int idx = rt_find_index(rt, entry->dest_prefix, entry->prefix_len);
    if (idx >= 0) {
        /* Update existing: prefer lower metric */
        if (entry->metric < rt->entries[idx].metric ||
            entry->type < rt->entries[idx].type) {
            rt->entries[idx] = *entry;
            rt->entries[idx].active = true;
            rt->entries[idx].install_time = time(NULL);
        }
        pthread_mutex_unlock(&rt->lock);
        return LSDB_OK;
    }

    /* Grow if needed */
    if (rt->count >= rt->capacity) {
        size_t new_cap = rt->capacity * 2;
        route_entry_t *new_entries = realloc(rt->entries,
                                              new_cap * sizeof(route_entry_t));
        if (!new_entries) {
            pthread_mutex_unlock(&rt->lock);
            return LSDB_ERR_NOMEM;
        }
        rt->entries = new_entries;
        rt->capacity = new_cap;
    }

    rt->entries[rt->count] = *entry;
    rt->entries[rt->count].active = true;
    rt->entries[rt->count].install_time = time(NULL);
    rt->count++;

    pthread_mutex_unlock(&rt->lock);
    return LSDB_OK;
}

int route_table_remove(route_table_t *rt, uint32_t prefix, uint8_t prefix_len)
{
    if (!rt) return LSDB_ERR_PARAM;

    pthread_mutex_lock(&rt->lock);

    int idx = rt_find_index(rt, prefix, prefix_len);
    if (idx < 0) {
        pthread_mutex_unlock(&rt->lock);
        return LSDB_ERR_NOTFOUND;
    }

    /* Swap with last entry */
    if ((size_t)idx < rt->count - 1) {
        rt->entries[idx] = rt->entries[rt->count - 1];
    }
    rt->count--;

    pthread_mutex_unlock(&rt->lock);
    return LSDB_OK;
}

int route_table_lookup(route_table_t *rt, uint32_t dest_ip, route_entry_t *out)
{
    if (!rt || !out) return LSDB_ERR_PARAM;

    int found = -1;
    uint8_t best_len = 0;

    pthread_mutex_lock(&rt->lock);

    for (size_t i = 0; i < rt->count; i++) {
        if (!rt->entries[i].active)
            continue;

        uint32_t mask = prefixlen_to_mask(rt->entries[i].prefix_len);
        if ((dest_ip & mask) == (rt->entries[i].dest_prefix & mask)) {
            if (rt->entries[i].prefix_len >= best_len) {
                found = (int)i;
                best_len = rt->entries[i].prefix_len;
            }
        }
    }

    if (found >= 0)
        *out = rt->entries[found];

    pthread_mutex_unlock(&rt->lock);
    return (found >= 0) ? LSDB_OK : LSDB_ERR_NOTFOUND;
}

int route_table_lookup_exact(route_table_t *rt,
                             uint32_t prefix, uint8_t prefix_len,
                             route_entry_t *out)
{
    if (!rt || !out) return LSDB_ERR_PARAM;

    pthread_mutex_lock(&rt->lock);
    int idx = rt_find_index(rt, prefix, prefix_len);
    if (idx >= 0)
        *out = rt->entries[idx];
    pthread_mutex_unlock(&rt->lock);

    return (idx >= 0) ? LSDB_OK : LSDB_ERR_NOTFOUND;
}

void route_table_clear(route_table_t *rt)
{
    if (!rt) return;
    pthread_mutex_lock(&rt->lock);
    rt->count = 0;
    pthread_mutex_unlock(&rt->lock);
}

size_t route_table_count(route_table_t *rt)
{
    pthread_mutex_lock(&rt->lock);
    size_t c = rt->count;
    pthread_mutex_unlock(&rt->lock);
    return c;
}

void route_table_dump(route_table_t *rt, FILE *out)
{
    if (!rt) return;

    pthread_mutex_lock(&rt->lock);

    fprintf(out, "\n=== IP Routing Table (%zu routes) ===\n", rt->count);
    fprintf(out, "%-6s %-18s %-18s %-8s %-15s\n",
            "Type", "Destination", "Next-Hop", "Metric", "Adv-Router");
    fprintf(out, "--------------------------------------------------------------\n");

    for (size_t i = 0; i < rt->count; i++) {
        if (!rt->entries[i].active)
            continue;

        char dest[IP_ADDR_STRLEN], nh[IP_ADDR_STRLEN], adv[IP_ADDR_STRLEN];
        u32_to_ip(rt->entries[i].dest_prefix, dest, sizeof(dest));
        u32_to_ip(rt->entries[i].next_hop, nh, sizeof(nh));
        u32_to_ip(rt->entries[i].adv_router, adv, sizeof(adv));

        char prefix_str[24];
        snprintf(prefix_str, sizeof(prefix_str), "%s/%u", dest,
                 rt->entries[i].prefix_len);

        fprintf(out, "%-6s %-18s %-18s %-8u %s\n",
                route_type_str(rt->entries[i].type),
                prefix_str, nh,
                rt->entries[i].metric, adv);
    }

    fprintf(out, "=== End of Routing Table ===\n\n");

    pthread_mutex_unlock(&rt->lock);
}
