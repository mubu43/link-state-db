/*
 * lsa.c - Link State Advertisement operations
 *
 * Implements LSA creation, comparison, aging, checksum computation,
 * and human-readable formatting.
 */

#include "lsa.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

lsa_t *lsa_create(uint8_t type, uint32_t adv_router, uint32_t ls_id)
{
    lsa_t *lsa = calloc(1, sizeof(lsa_t));
    if (!lsa) return NULL;

    lsa->type = type;
    lsa->adv_router = adv_router;
    lsa->link_state_id = ls_id;
    lsa->seq_number = LSA_INIT_SEQ;
    lsa->age = 0;
    lsa->install_time = time(NULL);

    return lsa;
}

lsa_t *lsa_clone(const lsa_t *src)
{
    if (!src) return NULL;

    lsa_t *dst = malloc(sizeof(lsa_t));
    if (!dst) return NULL;

    memcpy(dst, src, sizeof(lsa_t));
    return dst;
}

void lsa_free(lsa_t *lsa)
{
    free(lsa);
}

/*
 * Compare two LSA keys for tree ordering.
 * Order: type -> link_state_id -> adv_router
 */
int lsa_key_compare(const void *a, const void *b)
{
    const lsa_key_t *ka = (const lsa_key_t *)a;
    const lsa_key_t *kb = (const lsa_key_t *)b;

    if (ka->type != kb->type)
        return (int)ka->type - (int)kb->type;
    if (ka->link_state_id != kb->link_state_id) {
        if (ka->link_state_id < kb->link_state_id) return -1;
        return 1;
    }
    if (ka->adv_router != kb->adv_router) {
        if (ka->adv_router < kb->adv_router) return -1;
        return 1;
    }
    return 0;
}

/*
 * Determine if 'received' is newer than 'existing' per RFC 2328 Section 13.1:
 *  1. Higher sequence number is newer
 *  2. If equal, higher checksum is newer
 *  3. If equal, MaxAge LSA is newer
 *  4. If equal, younger (lower age) is newer if age difference > MaxAgeDiff
 */
bool lsa_is_newer(const lsa_t *received, const lsa_t *existing)
{
    if (received->seq_number > existing->seq_number)
        return true;
    if (received->seq_number < existing->seq_number)
        return false;

    /* Same sequence number - compare checksums */
    if (received->checksum > existing->checksum)
        return true;
    if (received->checksum < existing->checksum)
        return false;

    /* Same checksum - MaxAge wins */
    uint16_t recv_age = lsa_current_age(received);
    uint16_t exist_age = lsa_current_age(existing);

    if (recv_age >= LSA_MAX_AGE && exist_age < LSA_MAX_AGE)
        return true;
    if (exist_age >= LSA_MAX_AGE && recv_age < LSA_MAX_AGE)
        return false;

    /* Age difference > 15 minutes: younger wins */
    int age_diff = (int)exist_age - (int)recv_age;
    if (age_diff > 900)  /* MaxAgeDiff = 900 seconds */
        return true;

    return false;
}

uint16_t lsa_current_age(const lsa_t *lsa)
{
    time_t now = time(NULL);
    time_t elapsed = now - lsa->install_time;
    uint32_t age = lsa->age + (uint32_t)elapsed;

    if (age > LSA_MAX_AGE)
        age = LSA_MAX_AGE;
    return (uint16_t)age;
}

bool lsa_is_maxage(const lsa_t *lsa)
{
    return lsa_current_age(lsa) >= LSA_MAX_AGE;
}

/*
 * Compute Fletcher-16 checksum.
 * Simplified version operating over key LSA header fields.
 */
uint16_t lsa_compute_checksum(const lsa_t *lsa)
{
    /* Compute over: type, adv_router, link_state_id, seq_number */
    const uint8_t data[] = {
        lsa->type,
        (uint8_t)(lsa->adv_router >> 24),
        (uint8_t)(lsa->adv_router >> 16),
        (uint8_t)(lsa->adv_router >> 8),
        (uint8_t)(lsa->adv_router),
        (uint8_t)(lsa->link_state_id >> 24),
        (uint8_t)(lsa->link_state_id >> 16),
        (uint8_t)(lsa->link_state_id >> 8),
        (uint8_t)(lsa->link_state_id),
        (uint8_t)(lsa->seq_number >> 24),
        (uint8_t)(lsa->seq_number >> 16),
        (uint8_t)(lsa->seq_number >> 8),
        (uint8_t)(lsa->seq_number),
    };

    uint16_t sum1 = 0, sum2 = 0;
    for (size_t i = 0; i < sizeof(data); i++) {
        sum1 = (sum1 + data[i]) % 255;
        sum2 = (sum2 + sum1) % 255;
    }

    return (sum2 << 8) | sum1;
}

int lsa_add_router_link(lsa_t *lsa, uint32_t link_id, uint32_t link_data,
                        uint8_t type, uint32_t metric)
{
    if (!lsa || lsa->type != LSA_TYPE_ROUTER)
        return LSDB_ERR_PARAM;

    router_lsa_body_t *body = &lsa->body.router;
    if (body->num_links >= MAX_LINKS_PER_LSA)
        return LSDB_ERR_FULL;

    router_link_t *link = &body->links[body->num_links];
    link->link_id = link_id;
    link->link_data = link_data;
    link->type = type;
    link->metric = metric;

    body->num_links++;
    lsa->checksum = lsa_compute_checksum(lsa);

    return LSDB_OK;
}

const char *lsa_type_str(uint8_t type)
{
    switch (type) {
    case LSA_TYPE_ROUTER:   return "Router";
    case LSA_TYPE_NETWORK:  return "Network";
    case LSA_TYPE_SUMMARY:  return "Summary";
    case LSA_TYPE_EXTERNAL: return "External";
    default:                return "Unknown";
    }
}

static const char *link_type_str(uint8_t type)
{
    switch (type) {
    case LINK_TYPE_P2P:     return "P2P";
    case LINK_TYPE_TRANSIT: return "Transit";
    case LINK_TYPE_STUB:    return "Stub";
    case LINK_TYPE_VIRTUAL: return "Virtual";
    default:                return "Unknown";
    }
}

void lsa_dump(const lsa_t *lsa, char *buf, size_t buflen)
{
    char adv_ip[IP_ADDR_STRLEN], ls_ip[IP_ADDR_STRLEN];
    u32_to_ip(lsa->adv_router, adv_ip, sizeof(adv_ip));
    u32_to_ip(lsa->link_state_id, ls_ip, sizeof(ls_ip));

    int off_i = snprintf(buf, buflen,
        "  Type: %-8s  LS-ID: %-15s  Adv-Rtr: %-15s\n"
        "  Seq: 0x%08x  Age: %-5u  Chksum: 0x%04x\n",
        lsa_type_str(lsa->type), ls_ip, adv_ip,
        lsa->seq_number, lsa_current_age(lsa), lsa->checksum);

    size_t off = (off_i > 0) ? (size_t)off_i : 0;

    if (lsa->type == LSA_TYPE_ROUTER && off < buflen) {
        const router_lsa_body_t *rbody = &lsa->body.router;
        off += (size_t)snprintf(buf + off, buflen - off,
            "  Flags: %s%s%s  Links: %u\n",
            (rbody->flags & ROUTER_FLAG_B) ? "B" : "-",
            (rbody->flags & ROUTER_FLAG_E) ? "E" : "-",
            (rbody->flags & ROUTER_FLAG_V) ? "V" : "-",
            rbody->num_links);

        for (uint16_t i = 0; i < rbody->num_links && off < buflen; i++) {
            char lid[IP_ADDR_STRLEN], ldata[IP_ADDR_STRLEN];
            u32_to_ip(rbody->links[i].link_id, lid, sizeof(lid));
            u32_to_ip(rbody->links[i].link_data, ldata, sizeof(ldata));
            off += (size_t)snprintf(buf + off, buflen - off,
                "    Link[%u]: %-7s  ID: %-15s  Data: %-15s  Metric: %u\n",
                i, link_type_str(rbody->links[i].type),
                lid, ldata, rbody->links[i].metric);
        }
    } else if (lsa->type == LSA_TYPE_EXTERNAL && off < buflen) {
        const external_lsa_body_t *ebody = &lsa->body.external;
        char mask[IP_ADDR_STRLEN], fwd[IP_ADDR_STRLEN];
        u32_to_ip(ebody->network_mask, mask, sizeof(mask));
        u32_to_ip(ebody->forwarding_addr, fwd, sizeof(fwd));
        snprintf(buf + off, buflen - off,
            "  Mask: %-15s  Metric: %-5u  Type: E%d  Fwd: %s  Tag: %u\n",
            mask, ebody->metric, ebody->e_bit ? 2 : 1, fwd,
            ebody->external_route_tag);
    }
}
