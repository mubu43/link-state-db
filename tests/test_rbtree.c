/*
 * test_rbtree.c - Unit tests for Red-Black Tree
 */

#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include "../include/rbtree.h"

static int int_compare(const void *a, const void *b)
{
    int ia = *(const int *)a;
    int ib = *(const int *)b;
    return ia - ib;
}

static int *make_int(int val)
{
    int *p = malloc(sizeof(int));
    *p = val;
    return p;
}

static void test_insert_and_search(void)
{
    printf("  test_insert_and_search... ");
    rb_tree_t *tree = rb_tree_create(int_compare, free, free);
    assert(tree != NULL);
    assert(rb_tree_is_empty(tree));

    /* Insert 10 elements */
    for (int i = 0; i < 10; i++) {
        rb_tree_insert(tree, make_int(i * 10), make_int(i * 100));
    }

    assert(rb_tree_count(tree) == 10);
    assert(!rb_tree_is_empty(tree));

    /* Search for existing keys */
    for (int i = 0; i < 10; i++) {
        int key = i * 10;
        rb_node_t *node = rb_tree_search(tree, &key);
        assert(node != NULL);
        assert(*(int *)node->key == key);
        assert(*(int *)node->value == i * 100);
    }

    /* Search for non-existing key */
    int missing = 55;
    assert(rb_tree_search(tree, &missing) == NULL);

    rb_tree_destroy(tree);
    printf("PASSED\n");
}

static void test_delete(void)
{
    printf("  test_delete... ");
    rb_tree_t *tree = rb_tree_create(int_compare, free, free);

    for (int i = 0; i < 20; i++) {
        rb_tree_insert(tree, make_int(i), make_int(i * 10));
    }
    assert(rb_tree_count(tree) == 20);

    /* Delete even numbers */
    for (int i = 0; i < 20; i += 2) {
        int key = i;
        assert(rb_tree_delete(tree, &key) == 0);
    }
    assert(rb_tree_count(tree) == 10);

    /* Verify odd numbers remain */
    for (int i = 1; i < 20; i += 2) {
        int key = i;
        rb_node_t *node = rb_tree_search(tree, &key);
        assert(node != NULL);
        assert(*(int *)node->value == i * 10);
    }

    /* Verify even numbers removed */
    for (int i = 0; i < 20; i += 2) {
        int key = i;
        assert(rb_tree_search(tree, &key) == NULL);
    }

    rb_tree_destroy(tree);
    printf("PASSED\n");
}

static void test_min_max(void)
{
    printf("  test_min_max... ");
    rb_tree_t *tree = rb_tree_create(int_compare, free, free);

    int values[] = {50, 30, 70, 10, 40, 60, 90, 20, 80};
    for (int i = 0; i < 9; i++) {
        rb_tree_insert(tree, make_int(values[i]), make_int(values[i]));
    }

    rb_node_t *min = rb_tree_min(tree);
    assert(min != NULL && *(int *)min->key == 10);

    rb_node_t *max = rb_tree_max(tree);
    assert(max != NULL && *(int *)max->key == 90);

    rb_tree_destroy(tree);
    printf("PASSED\n");
}

struct traverse_ctx {
    int values[100];
    int count;
};

static int collect_values(rb_node_t *node, void *ctx)
{
    struct traverse_ctx *tc = (struct traverse_ctx *)ctx;
    tc->values[tc->count++] = *(int *)node->key;
    return 0;
}

static void test_inorder_traversal(void)
{
    printf("  test_inorder_traversal... ");
    rb_tree_t *tree = rb_tree_create(int_compare, free, free);

    int values[] = {50, 30, 70, 10, 40, 60, 90};
    for (int i = 0; i < 7; i++) {
        rb_tree_insert(tree, make_int(values[i]), make_int(values[i]));
    }

    struct traverse_ctx tc = { .count = 0 };
    rb_tree_inorder(tree, collect_values, &tc);

    assert(tc.count == 7);
    /* Verify sorted order */
    for (int i = 1; i < tc.count; i++) {
        assert(tc.values[i] > tc.values[i-1]);
    }

    rb_tree_destroy(tree);
    printf("PASSED\n");
}

static void test_large_insert_delete(void)
{
    printf("  test_large_insert_delete (1000 elements)... ");
    rb_tree_t *tree = rb_tree_create(int_compare, free, free);

    /* Insert 1000 elements */
    for (int i = 0; i < 1000; i++) {
        rb_tree_insert(tree, make_int(i), make_int(i));
    }
    assert(rb_tree_count(tree) == 1000);

    /* Verify all searchable */
    for (int i = 0; i < 1000; i++) {
        int key = i;
        assert(rb_tree_search(tree, &key) != NULL);
    }

    /* Delete all */
    for (int i = 0; i < 1000; i++) {
        int key = i;
        assert(rb_tree_delete(tree, &key) == 0);
    }
    assert(rb_tree_count(tree) == 0);
    assert(rb_tree_is_empty(tree));

    rb_tree_destroy(tree);
    printf("PASSED\n");
}

static void test_duplicate_key_update(void)
{
    printf("  test_duplicate_key_update... ");
    rb_tree_t *tree = rb_tree_create(int_compare, free, free);

    rb_tree_insert(tree, make_int(42), make_int(100));
    assert(rb_tree_count(tree) == 1);

    /* Insert same key with new value - should update */
    rb_tree_insert(tree, make_int(42), make_int(200));
    assert(rb_tree_count(tree) == 1);

    int key = 42;
    rb_node_t *node = rb_tree_search(tree, &key);
    assert(node != NULL);
    assert(*(int *)node->value == 200);

    rb_tree_destroy(tree);
    printf("PASSED\n");
}

int main(void)
{
    printf("\n=== Red-Black Tree Tests ===\n");

    test_insert_and_search();
    test_delete();
    test_min_max();
    test_inorder_traversal();
    test_large_insert_delete();
    test_duplicate_key_update();

    printf("\nAll RB-tree tests PASSED!\n\n");
    return 0;
}
