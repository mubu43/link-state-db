/*
 * lsa.h - Link State Advertisement types and operations
 *
 * Models OSPF-like LSA structures including Router, Network,
 * Summary, and External LSA types.
 */

#ifndef LSDB_LSA_H
#define LSDB_LSA_H

#include "common.h"

/* ---- OSPF LSA Types ---- */
#define LSA_TYPE_ROUTER    1   /* Type 1: Router LSA */
#define LSA_TYPE_NETWORK   2   /* Type 2: Network LSA */
#define LSA_TYPE_SUMMARY   3   /* Type 3: Summary LSA (ABR) */
#define LSA_TYPE_EXTERNAL  5   /* Type 5: AS-External LSA (ASBR) */

/* ---- Router LSA Link Types ---- */
#define LINK_TYPE_P2P      1   /* Point-to-point connection to another router */
#define LINK_TYPE_TRANSIT  2   /* Connection to a transit network */
#define LINK_TYPE_STUB     3   /* Connection to a stub network */
#define LINK_TYPE_VIRTUAL  4   /* Virtual link */

/* ---- LSA Timing Constants ---- */
#define LSA_MAX_AGE        3600   /* Maximum age in seconds before purge */
#define LSA_REFRESH_TIME   1800   /* Refresh interval in seconds */
#define LSA_INIT_SEQ       0x80000001U
#define LSA_MAX_SEQ        0x7FFFFFFFU

/* ---- Router LSA Flags ---- */
#define ROUTER_FLAG_V      0x04  /* Virtual link endpoint */
#define ROUTER_FLAG_E      0x02  /* AS Boundary Router (ASBR) */
#define ROUTER_FLAG_B      0x01  /* Area Border Router (ABR) */

#define MAX_LINKS_PER_LSA  64

/* ---- Router LSA Link ---- */
typedef struct router_link {
    uint32_t link_id;      /* Neighbor Router ID (P2P) or DR IP (Transit) */
    uint32_t link_data;    /* Local interface IP or MIB-II ifIndex */
    uint8_t  type;         /* Link type (P2P, Transit, Stub, Virtual) */
    uint32_t metric;       /* Cost of this link */
} router_link_t;

/* ---- Type-Specific LSA Bodies ---- */

typedef struct router_lsa_body {
    uint8_t       flags;
    uint16_t      num_links;
    router_link_t links[MAX_LINKS_PER_LSA];
} router_lsa_body_t;

typedef struct network_lsa_body {
    uint32_t network_mask;
    uint16_t num_attached;
    uint32_t attached_routers[MAX_LINKS_PER_LSA];
} network_lsa_body_t;

typedef struct summary_lsa_body {
    uint32_t network_mask;
    uint32_t metric;
} summary_lsa_body_t;

typedef struct external_lsa_body {
    uint32_t network_mask;
    uint32_t metric;
    uint32_t forwarding_addr;
    uint32_t external_route_tag;
    bool     e_bit;        /* true = E2 (external type 2), false = E1 */
} external_lsa_body_t;

/* ---- Main LSA Structure ---- */
typedef struct lsa {
    /* Header fields */
    uint8_t   type;
    uint32_t  adv_router;      /* Advertising Router ID */
    uint32_t  link_state_id;   /* Link State ID */
    uint32_t  seq_number;      /* Sequence number for versioning */
    uint16_t  age;             /* Age at install time */
    uint16_t  checksum;        /* Fletcher-16 checksum */
    time_t    install_time;    /* Wall-clock time when installed in LSDB */

    /* Type-specific body */
    union {
        router_lsa_body_t   router;
        network_lsa_body_t  network;
        summary_lsa_body_t  summary;
        external_lsa_body_t external;
    } body;
} lsa_t;

/* ---- LSA Lookup Key ---- */
typedef struct lsa_key {
    uint8_t  type;
    uint32_t link_state_id;
    uint32_t adv_router;
} lsa_key_t;

/* ---- LSA API ---- */

/* Create a new LSA with initial sequence number */
lsa_t      *lsa_create(uint8_t type, uint32_t adv_router, uint32_t ls_id);

/* Deep-copy an LSA */
lsa_t      *lsa_clone(const lsa_t *src);

/* Free an LSA */
void        lsa_free(lsa_t *lsa);

/* Compare two LSA keys: returns <0, 0, >0 */
int         lsa_key_compare(const void *a, const void *b);

/* Determine if 'received' is newer than 'existing' */
bool        lsa_is_newer(const lsa_t *received, const lsa_t *existing);

/* Compute current age accounting for elapsed time */
uint16_t    lsa_current_age(const lsa_t *lsa);

/* Check if LSA has reached MaxAge */
bool        lsa_is_maxage(const lsa_t *lsa);

/* Compute Fletcher-16 checksum over LSA */
uint16_t    lsa_compute_checksum(const lsa_t *lsa);

/* Add a link to a Router LSA */
int         lsa_add_router_link(lsa_t *lsa, uint32_t link_id, uint32_t link_data,
                                uint8_t type, uint32_t metric);

/* Get human-readable LSA type string */
const char *lsa_type_str(uint8_t type);

/* Format LSA into a human-readable string */
void        lsa_dump(const lsa_t *lsa, char *buf, size_t buflen);

/* Extract key from an LSA */
static inline lsa_key_t lsa_get_key(const lsa_t *lsa)
{
    lsa_key_t key = { .type = lsa->type,
                      .link_state_id = lsa->link_state_id,
                      .adv_router = lsa->adv_router };
    return key;
}

#endif /* LSDB_LSA_H */
