/*
 * route_policy.c - Route Policy and Prefix Filtering Framework
 *
 * Implements IOS-style prefix-lists and route-maps for controlling
 * route advertisement and redistribution.
 */

#include "route_policy.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>

#define LOG_MODULE "POLICY"

/* ---- Policy Engine ---- */

policy_engine_t *policy_engine_create(void)
{
    policy_engine_t *pe = calloc(1, sizeof(policy_engine_t));
    return pe;
}

void policy_engine_destroy(policy_engine_t *pe)
{
    free(pe);
}

/* ---- Prefix List ---- */

prefix_list_t *policy_create_prefix_list(policy_engine_t *pe, const char *name)
{
    if (!pe || !name) return NULL;
    if (pe->num_prefix_lists >= MAX_PREFIX_LISTS) return NULL;

    /* Check for duplicate name */
    for (size_t i = 0; i < pe->num_prefix_lists; i++) {
        if (strncmp(pe->prefix_lists[i].name, name, MAX_POLICY_NAME_LEN) == 0)
            return &pe->prefix_lists[i];  /* Return existing */
    }

    prefix_list_t *pl = &pe->prefix_lists[pe->num_prefix_lists];
    memset(pl, 0, sizeof(prefix_list_t));
    strncpy(pl->name, name, MAX_POLICY_NAME_LEN - 1);
    pe->num_prefix_lists++;

    LOG_INFO(LOG_MODULE, "Created prefix-list '%s'", name);
    return pl;
}

int policy_add_prefix_entry(prefix_list_t *pl, uint32_t seq,
                             prefix_action_t action,
                             uint32_t network, uint8_t prefix_len,
                             uint8_t ge, uint8_t le)
{
    if (!pl || pl->count >= MAX_PREFIX_LIST_ENTRIES)
        return LSDB_ERR_FULL;

    /* Validate ge/le: ge >= prefix_len, le >= ge, le <= 32 */
    if (ge > 0 && ge < prefix_len) return LSDB_ERR_PARAM;
    if (le > 0 && le > 32) return LSDB_ERR_PARAM;
    if (ge > 0 && le > 0 && le < ge) return LSDB_ERR_PARAM;

    /* Insert sorted by sequence number */
    size_t insert_pos = pl->count;
    for (size_t i = 0; i < pl->count; i++) {
        if (pl->entries[i].seq > seq) {
            insert_pos = i;
            break;
        }
    }

    /* Shift entries down */
    if (insert_pos < pl->count) {
        memmove(&pl->entries[insert_pos + 1],
                &pl->entries[insert_pos],
                (pl->count - insert_pos) * sizeof(prefix_list_entry_t));
    }

    prefix_list_entry_t *entry = &pl->entries[insert_pos];
    entry->seq = seq;
    entry->action = action;
    entry->network = network & prefixlen_to_mask(prefix_len);
    entry->prefix_len = prefix_len;
    entry->ge = ge;
    entry->le = le;
    entry->hit_count = 0;
    pl->count++;

    return LSDB_OK;
}

/*
 * Match a prefix against a prefix-list entry considering ge/le modifiers.
 *
 * Without ge/le: exact prefix_len match, network bits must match
 * With ge/le:    network bits must match for entry prefix_len,
 *                and the candidate prefix_len must be in [ge, le] range
 */
static bool prefix_entry_matches(const prefix_list_entry_t *entry,
                                  uint32_t prefix, uint8_t prefix_len)
{
    uint32_t mask = prefixlen_to_mask(entry->prefix_len);

    /* Network bits must match under the entry's prefix length */
    if ((prefix & mask) != (entry->network & mask))
        return false;

    if (entry->ge == 0 && entry->le == 0) {
        /* Exact match only */
        return prefix_len == entry->prefix_len;
    }

    /* Apply ge/le range */
    uint8_t ge = entry->ge > 0 ? entry->ge : entry->prefix_len;
    uint8_t le = entry->le > 0 ? entry->le : 32;

    return prefix_len >= ge && prefix_len <= le;
}

prefix_action_t policy_evaluate_prefix(prefix_list_t *pl,
                                        uint32_t prefix, uint8_t prefix_len)
{
    if (!pl) return PREFIX_ACTION_DENY;

    /* Evaluate entries in sequence order (first match wins) */
    for (size_t i = 0; i < pl->count; i++) {
        if (prefix_entry_matches(&pl->entries[i], prefix, prefix_len)) {
            pl->entries[i].hit_count++;
            return pl->entries[i].action;
        }
    }

    /* Implicit deny all */
    return PREFIX_ACTION_DENY;
}

prefix_list_t *policy_find_prefix_list(policy_engine_t *pe, const char *name)
{
    if (!pe || !name) return NULL;

    for (size_t i = 0; i < pe->num_prefix_lists; i++) {
        if (strncmp(pe->prefix_lists[i].name, name, MAX_POLICY_NAME_LEN) == 0)
            return &pe->prefix_lists[i];
    }
    return NULL;
}

/* ---- Route Map ---- */

route_map_t *policy_create_route_map(policy_engine_t *pe, const char *name)
{
    if (!pe || !name) return NULL;
    if (pe->num_route_maps >= MAX_ROUTE_MAPS) return NULL;

    for (size_t i = 0; i < pe->num_route_maps; i++) {
        if (strncmp(pe->route_maps[i].name, name, MAX_POLICY_NAME_LEN) == 0)
            return &pe->route_maps[i];
    }

    route_map_t *rm = &pe->route_maps[pe->num_route_maps];
    memset(rm, 0, sizeof(route_map_t));
    strncpy(rm->name, name, MAX_POLICY_NAME_LEN - 1);
    pe->num_route_maps++;

    LOG_INFO(LOG_MODULE, "Created route-map '%s'", name);
    return rm;
}

int policy_add_route_map_entry(route_map_t *rm, uint32_t seq,
                                prefix_action_t action,
                                route_map_match_t *match,
                                route_map_set_t *set)
{
    if (!rm || rm->count >= MAX_ROUTE_MAP_ENTRIES)
        return LSDB_ERR_FULL;

    /* Insert sorted by sequence number */
    size_t insert_pos = rm->count;
    for (size_t i = 0; i < rm->count; i++) {
        if (rm->entries[i].seq > seq) {
            insert_pos = i;
            break;
        }
    }

    if (insert_pos < rm->count) {
        memmove(&rm->entries[insert_pos + 1],
                &rm->entries[insert_pos],
                (rm->count - insert_pos) * sizeof(route_map_entry_t));
    }

    route_map_entry_t *entry = &rm->entries[insert_pos];
    entry->seq = seq;
    entry->action = action;
    entry->hit_count = 0;

    if (match)
        entry->match = *match;
    else
        memset(&entry->match, 0, sizeof(route_map_match_t));

    if (set)
        entry->set = *set;
    else {
        entry->set.type = SET_ACTION_NONE;
        entry->set.value = 0;
    }

    rm->count++;
    return LSDB_OK;
}

prefix_action_t policy_apply_route_map(policy_engine_t *pe, route_map_t *rm,
                                        const route_entry_t *route_in,
                                        route_entry_t *route_out)
{
    if (!rm || !route_in) return PREFIX_ACTION_DENY;

    if (route_out)
        *route_out = *route_in;

    for (size_t i = 0; i < rm->count; i++) {
        route_map_entry_t *entry = &rm->entries[i];
        bool matched = false;

        switch (entry->match.type) {
        case MATCH_TYPE_PREFIX_LIST: {
            prefix_list_t *pl = policy_find_prefix_list(
                pe, entry->match.value.prefix_list_name);
            if (pl) {
                prefix_action_t result = policy_evaluate_prefix(
                    pl, route_in->dest_prefix, route_in->prefix_len);
                matched = (result == PREFIX_ACTION_PERMIT);
            }
            break;
        }
        case MATCH_TYPE_METRIC:
            matched = (route_in->metric == entry->match.value.metric);
            break;
        case MATCH_TYPE_ROUTE_TYPE:
            matched = (route_in->type == entry->match.value.route_type);
            break;
        }

        if (!matched)
            continue;

        entry->hit_count++;

        /* Apply set actions if permit */
        if (entry->action == PREFIX_ACTION_PERMIT && route_out) {
            switch (entry->set.type) {
            case SET_ACTION_METRIC:
                route_out->metric = entry->set.value;
                break;
            case SET_ACTION_METRIC_ADD:
                route_out->metric += entry->set.value;
                break;
            case SET_ACTION_TAG:
                /* Tags could be stored in route_entry_t if extended */
                break;
            case SET_ACTION_NONE:
                break;
            }
        }

        return entry->action;
    }

    /* Implicit deny */
    return PREFIX_ACTION_DENY;
}

route_map_t *policy_find_route_map(policy_engine_t *pe, const char *name)
{
    if (!pe || !name) return NULL;

    for (size_t i = 0; i < pe->num_route_maps; i++) {
        if (strncmp(pe->route_maps[i].name, name, MAX_POLICY_NAME_LEN) == 0)
            return &pe->route_maps[i];
    }
    return NULL;
}

/* ---- Display ---- */

void policy_dump_prefix_list(const prefix_list_t *pl, FILE *out)
{
    if (!pl || !out) return;

    fprintf(out, "\nPrefix-list '%s' (%zu entries):\n", pl->name, pl->count);
    fprintf(out, "  %-6s %-8s %-20s %-4s %-4s %-8s\n",
            "Seq", "Action", "Prefix", "GE", "LE", "Hits");
    fprintf(out, "  -------------------------------------------------------\n");

    for (size_t i = 0; i < pl->count; i++) {
        const prefix_list_entry_t *e = &pl->entries[i];
        char net[IP_ADDR_STRLEN];
        u32_to_ip(e->network, net, sizeof(net));

        char prefix_str[24];
        snprintf(prefix_str, sizeof(prefix_str), "%s/%u", net, e->prefix_len);

        fprintf(out, "  %-6u %-8s %-20s",
                e->seq,
                e->action == PREFIX_ACTION_PERMIT ? "permit" : "deny",
                prefix_str);

        if (e->ge > 0)
            fprintf(out, " ge %-2u", e->ge);
        else
            fprintf(out, "      ");

        if (e->le > 0)
            fprintf(out, " le %-2u", e->le);
        else
            fprintf(out, "      ");

        fprintf(out, " %u\n", e->hit_count);
    }
    fprintf(out, "\n");
}

void policy_dump_route_map(const route_map_t *rm, FILE *out)
{
    if (!rm || !out) return;

    fprintf(out, "\nRoute-map '%s' (%zu entries):\n", rm->name, rm->count);

    for (size_t i = 0; i < rm->count; i++) {
        const route_map_entry_t *e = &rm->entries[i];
        fprintf(out, "  Seq %u, %s:\n", e->seq,
                e->action == PREFIX_ACTION_PERMIT ? "permit" : "deny");

        switch (e->match.type) {
        case MATCH_TYPE_PREFIX_LIST:
            fprintf(out, "    match ip address prefix-list %s\n",
                    e->match.value.prefix_list_name);
            break;
        case MATCH_TYPE_METRIC:
            fprintf(out, "    match metric %u\n", e->match.value.metric);
            break;
        case MATCH_TYPE_ROUTE_TYPE:
            fprintf(out, "    match route-type %s\n",
                    route_type_str(e->match.value.route_type));
            break;
        }

        if (e->set.type != SET_ACTION_NONE) {
            switch (e->set.type) {
            case SET_ACTION_METRIC:
                fprintf(out, "    set metric %u\n", e->set.value);
                break;
            case SET_ACTION_METRIC_ADD:
                fprintf(out, "    set metric +%u\n", e->set.value);
                break;
            case SET_ACTION_TAG:
                fprintf(out, "    set tag %u\n", e->set.value);
                break;
            default:
                break;
            }
        }

        fprintf(out, "    Hits: %u\n", e->hit_count);
    }
    fprintf(out, "\n");
}
