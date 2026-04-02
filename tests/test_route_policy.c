/*
 * test_route_policy.c - Unit tests for Route Policy framework
 */

#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include "../include/route_policy.h"
#include "../include/log.h"

static void test_prefix_list_basic(void)
{
    printf("  test_prefix_list_basic... ");

    policy_engine_t *pe = policy_engine_create();
    prefix_list_t *pl = policy_create_prefix_list(pe, "TEST-PL");
    assert(pl != NULL);

    /* Permit 10.0.0.0/8 */
    policy_add_prefix_entry(pl, 10, PREFIX_ACTION_PERMIT,
                             ip_to_u32("10.0.0.0"), 8, 0, 0);
    /* Deny everything else (implicit) */

    /* Test matches */
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.0.0.0"), 8) == PREFIX_ACTION_PERMIT);
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.0.0.0"), 16) == PREFIX_ACTION_DENY);  /* Wrong prefix len */
    assert(policy_evaluate_prefix(pl, ip_to_u32("192.168.0.0"), 16) == PREFIX_ACTION_DENY);

    policy_engine_destroy(pe);
    printf("PASSED\n");
}

static void test_prefix_list_ge_le(void)
{
    printf("  test_prefix_list_ge_le... ");

    policy_engine_t *pe = policy_engine_create();
    prefix_list_t *pl = policy_create_prefix_list(pe, "GE-LE-TEST");

    /* Permit 10.0.0.0/8 ge 16 le 24 - matches /16 through /24 within 10.0.0.0/8 */
    policy_add_prefix_entry(pl, 10, PREFIX_ACTION_PERMIT,
                             ip_to_u32("10.0.0.0"), 8, 16, 24);

    /* Should match */
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.1.0.0"), 16) == PREFIX_ACTION_PERMIT);
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.0.1.0"), 24) == PREFIX_ACTION_PERMIT);
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.10.10.0"), 20) == PREFIX_ACTION_PERMIT);

    /* Should NOT match */
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.0.0.0"), 8) == PREFIX_ACTION_DENY);   /* Too short */
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.0.0.0"), 28) == PREFIX_ACTION_DENY);   /* Too long */
    assert(policy_evaluate_prefix(pl, ip_to_u32("192.168.0.0"), 16) == PREFIX_ACTION_DENY); /* Wrong network */

    policy_engine_destroy(pe);
    printf("PASSED\n");
}

static void test_prefix_list_ordering(void)
{
    printf("  test_prefix_list_ordering... ");

    policy_engine_t *pe = policy_engine_create();
    prefix_list_t *pl = policy_create_prefix_list(pe, "ORDER-TEST");

    /* Deny 10.0.0.0/24 (more specific, higher seq) */
    policy_add_prefix_entry(pl, 20, PREFIX_ACTION_DENY,
                             ip_to_u32("10.0.0.0"), 24, 0, 0);
    /* Permit 10.0.0.0/8 ge 8 le 32 (broader, lower seq - first match) */
    policy_add_prefix_entry(pl, 10, PREFIX_ACTION_PERMIT,
                             ip_to_u32("10.0.0.0"), 8, 8, 32);

    /* 10.0.0.0/24 should match seq 10 first (permit) */
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.0.0.0"), 24) == PREFIX_ACTION_PERMIT);

    policy_engine_destroy(pe);
    printf("PASSED\n");
}

static void test_route_map_basic(void)
{
    printf("  test_route_map_basic... ");

    policy_engine_t *pe = policy_engine_create();

    /* Create prefix list */
    prefix_list_t *pl = policy_create_prefix_list(pe, "MATCH-PL");
    policy_add_prefix_entry(pl, 10, PREFIX_ACTION_PERMIT,
                             ip_to_u32("10.0.0.0"), 8, 8, 32);

    /* Create route map */
    route_map_t *rm = policy_create_route_map(pe, "TEST-RM");
    assert(rm != NULL);

    route_map_match_t match = { .type = MATCH_TYPE_PREFIX_LIST };
    strncpy(match.value.prefix_list_name, "MATCH-PL", MAX_POLICY_NAME_LEN - 1);
    route_map_set_t set = { .type = SET_ACTION_METRIC, .value = 500 };

    policy_add_route_map_entry(rm, 10, PREFIX_ACTION_PERMIT, &match, &set);

    /* Test with matching route */
    route_entry_t route_in = {
        .dest_prefix = ip_to_u32("10.1.0.0"),
        .prefix_len = 16,
        .metric = 100,
        .type = ROUTE_TYPE_INTRA_AREA,
    };

    route_entry_t route_out;
    prefix_action_t result = policy_apply_route_map(pe, rm, &route_in, &route_out);
    assert(result == PREFIX_ACTION_PERMIT);
    assert(route_out.metric == 500);  /* Metric was set to 500 */

    /* Test with non-matching route */
    route_entry_t route_nomatch = {
        .dest_prefix = ip_to_u32("192.168.0.0"),
        .prefix_len = 16,
        .metric = 100,
        .type = ROUTE_TYPE_INTRA_AREA,
    };
    result = policy_apply_route_map(pe, rm, &route_nomatch, &route_out);
    assert(result == PREFIX_ACTION_DENY);  /* Implicit deny */

    policy_engine_destroy(pe);
    printf("PASSED\n");
}

static void test_rfc1918_filter(void)
{
    printf("  test_rfc1918_filter... ");

    policy_engine_t *pe = policy_engine_create();

    prefix_list_t *pl = policy_create_prefix_list(pe, "RFC1918");
    policy_add_prefix_entry(pl, 10, PREFIX_ACTION_DENY,
                             ip_to_u32("10.0.0.0"), 8, 8, 32);
    policy_add_prefix_entry(pl, 20, PREFIX_ACTION_DENY,
                             ip_to_u32("172.16.0.0"), 12, 12, 32);
    policy_add_prefix_entry(pl, 30, PREFIX_ACTION_DENY,
                             ip_to_u32("192.168.0.0"), 16, 16, 32);
    policy_add_prefix_entry(pl, 100, PREFIX_ACTION_PERMIT,
                             0, 0, 0, 32);

    /* Private addresses should be denied */
    assert(policy_evaluate_prefix(pl, ip_to_u32("10.1.2.0"), 24) == PREFIX_ACTION_DENY);
    assert(policy_evaluate_prefix(pl, ip_to_u32("172.16.0.0"), 16) == PREFIX_ACTION_DENY);
    assert(policy_evaluate_prefix(pl, ip_to_u32("172.31.0.0"), 16) == PREFIX_ACTION_DENY);
    assert(policy_evaluate_prefix(pl, ip_to_u32("192.168.1.0"), 24) == PREFIX_ACTION_DENY);

    /* Public addresses should be permitted */
    assert(policy_evaluate_prefix(pl, ip_to_u32("8.8.8.0"), 24) == PREFIX_ACTION_PERMIT);
    assert(policy_evaluate_prefix(pl, ip_to_u32("1.0.0.0"), 8) == PREFIX_ACTION_PERMIT);

    policy_engine_destroy(pe);
    printf("PASSED\n");
}

static void test_hit_counters(void)
{
    printf("  test_hit_counters... ");

    policy_engine_t *pe = policy_engine_create();
    prefix_list_t *pl = policy_create_prefix_list(pe, "COUNTER-TEST");
    policy_add_prefix_entry(pl, 10, PREFIX_ACTION_PERMIT,
                             ip_to_u32("10.0.0.0"), 8, 8, 32);

    /* Evaluate multiple times */
    for (int i = 0; i < 5; i++) {
        policy_evaluate_prefix(pl, ip_to_u32("10.1.0.0"), 16);
    }

    assert(pl->entries[0].hit_count == 5);

    policy_engine_destroy(pe);
    printf("PASSED\n");
}

int main(void)
{
    log_init(LOG_LEVEL_WARN, stderr);

    printf("\n=== Route Policy Tests ===\n");

    test_prefix_list_basic();
    test_prefix_list_ge_le();
    test_prefix_list_ordering();
    test_route_map_basic();
    test_rfc1918_filter();
    test_hit_counters();

    printf("\nAll Route Policy tests PASSED!\n\n");
    return 0;
}
