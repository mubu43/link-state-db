/*
 * test_spf.c - Unit tests for SPF (Dijkstra) computation
 */

#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include "../include/lsdb.h"
#include "../include/spf.h"
#include "../include/log.h"

/*
 * Build a simple 3-router linear topology:
 *
 *   R1 ---10--- R2 ---20--- R3
 *   |           |           |
 *  10.0.1.0/24 10.0.2.0/24 10.0.3.0/24
 *
 * Verify SPF from R1 produces correct routes.
 */
static void test_spf_linear_topology(void)
{
    printf("  test_spf_linear_topology... ");

    lsdb_t *db = lsdb_create();
    route_table_t *rt = route_table_create(256);

    uint32_t r1 = ip_to_u32("1.1.1.1");
    uint32_t r2 = ip_to_u32("2.2.2.2");
    uint32_t r3 = ip_to_u32("3.3.3.3");

    /* R1 */
    lsa_t *lsa1 = lsa_create(LSA_TYPE_ROUTER, r1, r1);
    lsa_add_router_link(lsa1, r2, ip_to_u32("10.0.12.1"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa1, ip_to_u32("10.0.1.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_add_router_link(lsa1, ip_to_u32("10.0.12.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa1->checksum = lsa_compute_checksum(lsa1);
    lsdb_install(db, lsa1);

    /* R2 */
    lsa_t *lsa2 = lsa_create(LSA_TYPE_ROUTER, r2, r2);
    lsa_add_router_link(lsa2, r1, ip_to_u32("10.0.12.2"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa2, r3, ip_to_u32("10.0.23.2"), LINK_TYPE_P2P, 20);
    lsa_add_router_link(lsa2, ip_to_u32("10.0.2.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_add_router_link(lsa2, ip_to_u32("10.0.12.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 10);
    lsa_add_router_link(lsa2, ip_to_u32("10.0.23.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 20);
    lsa2->checksum = lsa_compute_checksum(lsa2);
    lsdb_install(db, lsa2);

    /* R3 */
    lsa_t *lsa3 = lsa_create(LSA_TYPE_ROUTER, r3, r3);
    lsa_add_router_link(lsa3, r2, ip_to_u32("10.0.23.3"), LINK_TYPE_P2P, 20);
    lsa_add_router_link(lsa3, ip_to_u32("10.0.3.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa_add_router_link(lsa3, ip_to_u32("10.0.23.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 20);
    lsa3->checksum = lsa_compute_checksum(lsa3);
    lsdb_install(db, lsa3);

    /* Run SPF from R1 */
    spf_ctx_t *spf = spf_create(db, rt, r1);
    int rc = spf_run(spf);
    assert(rc == LSDB_OK);

    /* Verify routes exist */
    size_t count = route_table_count(rt);
    assert(count > 0);

    /* Check: R1's local network should be connected */
    route_entry_t local;
    assert(route_table_lookup_exact(rt, ip_to_u32("10.0.1.0"), 24, &local) == LSDB_OK);
    assert(local.type == ROUTE_TYPE_CONNECTED);

    /* Check: R2's network should be reachable via R2 */
    route_entry_t r2_net;
    assert(route_table_lookup_exact(rt, ip_to_u32("10.0.2.0"), 24, &r2_net) == LSDB_OK);
    assert(r2_net.type == ROUTE_TYPE_INTRA_AREA);
    assert(r2_net.next_hop == r2);

    /* Check: R3's network cost should be higher */
    route_entry_t r3_net;
    assert(route_table_lookup_exact(rt, ip_to_u32("10.0.3.0"), 24, &r3_net) == LSDB_OK);
    assert(r3_net.metric > r2_net.metric);

    /* SPF stats should show 1 run */
    spf_stats_t stats;
    spf_get_stats(spf, &stats);
    assert(stats.run_count == 1);
    assert(stats.last_node_count == 3);

    spf_destroy(spf);
    route_table_destroy(rt);
    lsdb_destroy(db);
    printf("PASSED\n");
}

/*
 * Triangle topology - verify shortest path is taken:
 *
 *       R1
 *      / \
 *    10   100
 *    /     \
 *   R2--5--R3
 *
 * From R1: R3 should be reached via R2 (cost 15) not direct (cost 100)
 */
static void test_spf_shortest_path(void)
{
    printf("  test_spf_shortest_path... ");

    lsdb_t *db = lsdb_create();
    route_table_t *rt = route_table_create(256);

    uint32_t r1 = ip_to_u32("1.1.1.1");
    uint32_t r2 = ip_to_u32("2.2.2.2");
    uint32_t r3 = ip_to_u32("3.3.3.3");

    /* R1: links to R2(10) and R3(100) */
    lsa_t *lsa1 = lsa_create(LSA_TYPE_ROUTER, r1, r1);
    lsa_add_router_link(lsa1, r2, ip_to_u32("10.0.12.1"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa1, r3, ip_to_u32("10.0.13.1"), LINK_TYPE_P2P, 100);
    lsa_add_router_link(lsa1, ip_to_u32("10.0.1.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa1->checksum = lsa_compute_checksum(lsa1);
    lsdb_install(db, lsa1);

    /* R2: links to R1(10) and R3(5) */
    lsa_t *lsa2 = lsa_create(LSA_TYPE_ROUTER, r2, r2);
    lsa_add_router_link(lsa2, r1, ip_to_u32("10.0.12.2"), LINK_TYPE_P2P, 10);
    lsa_add_router_link(lsa2, r3, ip_to_u32("10.0.23.2"), LINK_TYPE_P2P, 5);
    lsa_add_router_link(lsa2, ip_to_u32("10.0.2.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa2->checksum = lsa_compute_checksum(lsa2);
    lsdb_install(db, lsa2);

    /* R3: links to R1(100) and R2(5) */
    lsa_t *lsa3 = lsa_create(LSA_TYPE_ROUTER, r3, r3);
    lsa_add_router_link(lsa3, r1, ip_to_u32("10.0.13.3"), LINK_TYPE_P2P, 100);
    lsa_add_router_link(lsa3, r2, ip_to_u32("10.0.23.3"), LINK_TYPE_P2P, 5);
    lsa_add_router_link(lsa3, ip_to_u32("10.0.3.0"),
                         ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 1);
    lsa3->checksum = lsa_compute_checksum(lsa3);
    lsdb_install(db, lsa3);

    /* Run SPF from R1 */
    spf_ctx_t *spf = spf_create(db, rt, r1);
    spf_run(spf);

    /* R3's host route should go via R2 (cost 10+5=15, not direct 100) */
    route_entry_t r3_host;
    assert(route_table_lookup_exact(rt, r3, 32, &r3_host) == LSDB_OK);
    assert(r3_host.next_hop == r2);  /* Via R2, not direct */
    assert(r3_host.metric == 15);    /* 10 + 5 = 15 */

    spf_destroy(spf);
    route_table_destroy(rt);
    lsdb_destroy(db);
    printf("PASSED\n");
}

static void test_spf_empty_lsdb(void)
{
    printf("  test_spf_empty_lsdb... ");

    lsdb_t *db = lsdb_create();
    route_table_t *rt = route_table_create(256);

    spf_ctx_t *spf = spf_create(db, rt, ip_to_u32("1.1.1.1"));
    int rc = spf_run(spf);
    assert(rc == LSDB_OK);
    assert(route_table_count(rt) == 0);

    spf_destroy(spf);
    route_table_destroy(rt);
    lsdb_destroy(db);
    printf("PASSED\n");
}

int main(void)
{
    log_init(LOG_LEVEL_WARN, stderr);

    printf("\n=== SPF (Dijkstra) Tests ===\n");

    test_spf_linear_topology();
    test_spf_shortest_path();
    test_spf_empty_lsdb();

    printf("\nAll SPF tests PASSED!\n\n");
    return 0;
}
