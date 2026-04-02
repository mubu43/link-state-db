/*
 * test_lsdb.c - Unit tests for LSDB and LSA operations
 */

#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <unistd.h>
#include "../include/lsdb.h"
#include "../include/log.h"

static void test_lsa_create_and_compare(void)
{
    printf("  test_lsa_create_and_compare... ");

    lsa_t *lsa1 = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    assert(lsa1 != NULL);
    assert(lsa1->type == LSA_TYPE_ROUTER);
    assert(lsa1->adv_router == ip_to_u32("1.1.1.1"));
    assert(lsa1->seq_number == LSA_INIT_SEQ);

    lsa_t *lsa2 = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("2.2.2.2"), ip_to_u32("2.2.2.2"));
    assert(lsa2 != NULL);

    /* Compare keys */
    lsa_key_t k1 = lsa_get_key(lsa1);
    lsa_key_t k2 = lsa_get_key(lsa2);
    assert(lsa_key_compare(&k1, &k2) < 0);  /* 1.1.1.1 < 2.2.2.2 */
    assert(lsa_key_compare(&k2, &k1) > 0);
    assert(lsa_key_compare(&k1, &k1) == 0);

    lsa_free(lsa1);
    lsa_free(lsa2);
    printf("PASSED\n");
}

static void test_lsa_router_links(void)
{
    printf("  test_lsa_router_links... ");

    lsa_t *lsa = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));

    /* Add links */
    int rc = lsa_add_router_link(lsa, ip_to_u32("2.2.2.2"),
                                  ip_to_u32("10.0.0.1"), LINK_TYPE_P2P, 10);
    assert(rc == LSDB_OK);
    assert(lsa->body.router.num_links == 1);

    rc = lsa_add_router_link(lsa, ip_to_u32("10.0.0.0"),
                              ip_to_u32("255.255.255.0"), LINK_TYPE_STUB, 5);
    assert(rc == LSDB_OK);
    assert(lsa->body.router.num_links == 2);

    /* Verify link data */
    assert(lsa->body.router.links[0].type == LINK_TYPE_P2P);
    assert(lsa->body.router.links[0].metric == 10);
    assert(lsa->body.router.links[1].type == LINK_TYPE_STUB);

    /* Cannot add link to non-router LSA */
    lsa_t *ext = lsa_create(LSA_TYPE_EXTERNAL, ip_to_u32("1.1.1.1"), ip_to_u32("10.0.0.0"));
    rc = lsa_add_router_link(ext, ip_to_u32("2.2.2.2"),
                              ip_to_u32("10.0.0.1"), LINK_TYPE_P2P, 10);
    assert(rc == LSDB_ERR_PARAM);

    lsa_free(lsa);
    lsa_free(ext);
    printf("PASSED\n");
}

static void test_lsa_versioning(void)
{
    printf("  test_lsa_versioning... ");

    lsa_t *old = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    old->seq_number = 100;

    lsa_t *new = lsa_clone(old);
    new->seq_number = 101;

    assert(lsa_is_newer(new, old) == true);
    assert(lsa_is_newer(old, new) == false);

    /* Same seq: not newer */
    new->seq_number = 100;
    assert(lsa_is_newer(new, old) == false);

    lsa_free(old);
    lsa_free(new);
    printf("PASSED\n");
}

static void test_lsa_dump(void)
{
    printf("  test_lsa_dump... ");

    lsa_t *lsa = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    lsa_add_router_link(lsa, ip_to_u32("2.2.2.2"),
                         ip_to_u32("10.0.0.1"), LINK_TYPE_P2P, 10);
    lsa->checksum = lsa_compute_checksum(lsa);

    char buf[2048];
    lsa_dump(lsa, buf, sizeof(buf));
    assert(strlen(buf) > 0);
    assert(strstr(buf, "Router") != NULL);
    assert(strstr(buf, "1.1.1.1") != NULL);

    lsa_free(lsa);
    printf("PASSED\n");
}

static void test_lsdb_install_and_lookup(void)
{
    printf("  test_lsdb_install_and_lookup... ");

    lsdb_t *db = lsdb_create();
    assert(db != NULL);
    assert(lsdb_count(db) == 0);

    /* Install an LSA */
    lsa_t *lsa = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    lsa_add_router_link(lsa, ip_to_u32("2.2.2.2"),
                         ip_to_u32("10.0.0.1"), LINK_TYPE_P2P, 10);
    lsa->checksum = lsa_compute_checksum(lsa);

    int rc = lsdb_install(db, lsa);
    assert(rc == LSDB_OK);
    assert(lsdb_count(db) == 1);

    /* Lookup */
    lsa_key_t key = { .type = LSA_TYPE_ROUTER,
                      .link_state_id = ip_to_u32("1.1.1.1"),
                      .adv_router = ip_to_u32("1.1.1.1") };
    lsa_t *found = lsdb_lookup(db, &key);
    assert(found != NULL);
    assert(found->adv_router == ip_to_u32("1.1.1.1"));
    assert(found->body.router.num_links == 1);
    lsa_free(found);

    /* Lookup non-existing */
    lsa_key_t missing_key = { .type = LSA_TYPE_ROUTER,
                               .link_state_id = ip_to_u32("9.9.9.9"),
                               .adv_router = ip_to_u32("9.9.9.9") };
    assert(lsdb_lookup(db, &missing_key) == NULL);

    lsdb_destroy(db);
    printf("PASSED\n");
}

static void test_lsdb_newer_replaces_older(void)
{
    printf("  test_lsdb_newer_replaces_older... ");

    lsdb_t *db = lsdb_create();

    /* Install initial LSA */
    lsa_t *v1 = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    v1->seq_number = 100;
    v1->checksum = lsa_compute_checksum(v1);
    assert(lsdb_install(db, v1) == LSDB_OK);

    /* Install newer version - should replace */
    lsa_t *v2 = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    v2->seq_number = 101;
    v2->checksum = lsa_compute_checksum(v2);
    assert(lsdb_install(db, v2) == LSDB_OK);
    assert(lsdb_count(db) == 1);

    /* Verify newer version is stored */
    lsa_key_t key = lsa_get_key(v2);
    lsa_t *found = lsdb_lookup(db, &key);
    assert(found != NULL);
    assert(found->seq_number == 101);
    lsa_free(found);

    /* Install older version - should be rejected */
    lsa_t *v0 = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    v0->seq_number = 50;
    v0->checksum = lsa_compute_checksum(v0);
    assert(lsdb_install(db, v0) == LSDB_ERR_EXISTS);
    lsa_free(v0);  /* We own it since install rejected it */

    lsdb_destroy(db);
    printf("PASSED\n");
}

static void test_lsdb_remove(void)
{
    printf("  test_lsdb_remove... ");

    lsdb_t *db = lsdb_create();

    lsa_t *lsa = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    lsa->checksum = lsa_compute_checksum(lsa);
    lsdb_install(db, lsa);
    assert(lsdb_count(db) == 1);

    lsa_key_t key = { .type = LSA_TYPE_ROUTER,
                      .link_state_id = ip_to_u32("1.1.1.1"),
                      .adv_router = ip_to_u32("1.1.1.1") };
    assert(lsdb_remove(db, &key) == LSDB_OK);
    assert(lsdb_count(db) == 0);

    /* Remove non-existing */
    assert(lsdb_remove(db, &key) == LSDB_ERR_NOTFOUND);

    lsdb_destroy(db);
    printf("PASSED\n");
}

static void test_lsdb_multiple_types(void)
{
    printf("  test_lsdb_multiple_types... ");

    lsdb_t *db = lsdb_create();

    /* Install different LSA types */
    lsa_t *router = lsa_create(LSA_TYPE_ROUTER, ip_to_u32("1.1.1.1"), ip_to_u32("1.1.1.1"));
    router->checksum = lsa_compute_checksum(router);
    lsdb_install(db, router);

    lsa_t *ext = lsa_create(LSA_TYPE_EXTERNAL, ip_to_u32("1.1.1.1"), ip_to_u32("10.0.0.0"));
    ext->body.external.network_mask = ip_to_u32("255.0.0.0");
    ext->body.external.metric = 100;
    ext->checksum = lsa_compute_checksum(ext);
    lsdb_install(db, ext);

    assert(lsdb_count(db) == 2);

    /* Both should be findable */
    lsa_key_t rkey = { .type = LSA_TYPE_ROUTER,
                       .link_state_id = ip_to_u32("1.1.1.1"),
                       .adv_router = ip_to_u32("1.1.1.1") };
    lsa_t *found_r = lsdb_lookup(db, &rkey);
    assert(found_r != NULL);
    assert(found_r->type == LSA_TYPE_ROUTER);
    lsa_free(found_r);

    lsa_key_t ekey = { .type = LSA_TYPE_EXTERNAL,
                       .link_state_id = ip_to_u32("10.0.0.0"),
                       .adv_router = ip_to_u32("1.1.1.1") };
    lsa_t *found_e = lsdb_lookup(db, &ekey);
    assert(found_e != NULL);
    assert(found_e->type == LSA_TYPE_EXTERNAL);
    lsa_free(found_e);

    lsdb_destroy(db);
    printf("PASSED\n");
}

static int count_cb(const lsa_t *lsa, void *ctx)
{
    (void)lsa;
    int *count = (int *)ctx;
    (*count)++;
    return 0;
}

static void test_lsdb_foreach(void)
{
    printf("  test_lsdb_foreach... ");

    lsdb_t *db = lsdb_create();

    for (int i = 1; i <= 5; i++) {
        char ip[16];
        snprintf(ip, sizeof(ip), "%d.%d.%d.%d", i, i, i, i);
        uint32_t rid = ip_to_u32(ip);
        lsa_t *lsa = lsa_create(LSA_TYPE_ROUTER, rid, rid);
        lsa->checksum = lsa_compute_checksum(lsa);
        lsdb_install(db, lsa);
    }

    int count = 0;
    lsdb_foreach(db, count_cb, &count);
    assert(count == 5);

    lsdb_destroy(db);
    printf("PASSED\n");
}

int main(void)
{
    log_init(LOG_LEVEL_WARN, stderr);  /* Suppress info logs during tests */

    printf("\n=== LSDB and LSA Tests ===\n");

    test_lsa_create_and_compare();
    test_lsa_router_links();
    test_lsa_versioning();
    test_lsa_dump();
    test_lsdb_install_and_lookup();
    test_lsdb_newer_replaces_older();
    test_lsdb_remove();
    test_lsdb_multiple_types();
    test_lsdb_foreach();

    printf("\nAll LSDB tests PASSED!\n\n");
    return 0;
}
