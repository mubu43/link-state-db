/*
 * common.h - Common definitions for LSDB Engine
 *
 * High-Performance Link-State Database Engine
 * A simplified OSPF LSDB implementation demonstrating routing protocol internals.
 */

#ifndef LSDB_COMMON_H
#define LSDB_COMMON_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>

/* Return codes */
#define LSDB_OK           0
#define LSDB_ERR         -1
#define LSDB_ERR_NOMEM   -2
#define LSDB_ERR_EXISTS  -3
#define LSDB_ERR_NOTFOUND -4
#define LSDB_ERR_FULL    -5
#define LSDB_ERR_PARAM   -6

/* Limits */
#define MAX_ROUTERS       1024
#define MAX_NETWORKS      4096
#define MAX_PREFIX_LEN    32
#define IP_ADDR_STRLEN    16

/* Utility: convert dotted-quad string to uint32 (network byte order concept) */
static inline uint32_t ip_to_u32(const char *ip)
{
    uint32_t a, b, c, d;
    if (sscanf(ip, "%u.%u.%u.%u", &a, &b, &c, &d) != 4)
        return 0;
    return (a << 24) | (b << 16) | (c << 8) | d;
}

/* Utility: convert uint32 to dotted-quad string */
static inline void u32_to_ip(uint32_t ip, char *buf, size_t len)
{
    snprintf(buf, len, "%u.%u.%u.%u",
             (ip >> 24) & 0xFF,
             (ip >> 16) & 0xFF,
             (ip >> 8)  & 0xFF,
             ip & 0xFF);
}

/* Utility: prefix length to network mask */
static inline uint32_t prefixlen_to_mask(uint8_t prefixlen)
{
    if (prefixlen == 0) return 0;
    if (prefixlen >= 32) return 0xFFFFFFFF;
    return ~((1U << (32 - prefixlen)) - 1);
}

/* Utility: network mask to prefix length */
static inline uint8_t mask_to_prefixlen(uint32_t mask)
{
    uint8_t len = 0;
    while (mask & 0x80000000) {
        len++;
        mask <<= 1;
    }
    return len;
}

#endif /* LSDB_COMMON_H */
