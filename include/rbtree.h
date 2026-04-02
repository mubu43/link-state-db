/*
 * rbtree.h - Generic Red-Black Tree
 *
 * A self-balancing binary search tree used as the backbone for the LSDB.
 * Provides O(log n) insert, delete, and lookup operations.
 * Keys are compared via a user-supplied comparison function.
 */

#ifndef LSDB_RBTREE_H
#define LSDB_RBTREE_H

#include <stddef.h>
#include <stdbool.h>

typedef enum { RB_RED, RB_BLACK } rb_color_t;

typedef struct rb_node {
    struct rb_node *parent;
    struct rb_node *left;
    struct rb_node *right;
    rb_color_t      color;
    void           *key;
    void           *value;
} rb_node_t;

/*
 * Comparison function type.
 * Returns < 0 if a < b, 0 if a == b, > 0 if a > b.
 */
typedef int (*rb_cmp_fn)(const void *a, const void *b);

/* Optional destructor callbacks */
typedef void (*rb_free_fn)(void *ptr);

typedef struct rb_tree {
    rb_node_t  *root;
    rb_node_t  *nil;       /* Sentinel node */
    size_t      count;
    rb_cmp_fn   compare;
    rb_free_fn  free_key;
    rb_free_fn  free_value;
} rb_tree_t;

/* Traversal callback: return non-zero to stop traversal */
typedef int (*rb_traverse_fn)(rb_node_t *node, void *ctx);

/* Lifecycle */
rb_tree_t  *rb_tree_create(rb_cmp_fn cmp, rb_free_fn free_key, rb_free_fn free_value);
void        rb_tree_destroy(rb_tree_t *tree);

/* Operations */
int         rb_tree_insert(rb_tree_t *tree, void *key, void *value);
rb_node_t  *rb_tree_search(rb_tree_t *tree, const void *key);
int         rb_tree_delete(rb_tree_t *tree, const void *key);
int         rb_tree_delete_node(rb_tree_t *tree, rb_node_t *node);

/* Accessors */
rb_node_t  *rb_tree_min(rb_tree_t *tree);
rb_node_t  *rb_tree_max(rb_tree_t *tree);
rb_node_t  *rb_tree_successor(rb_tree_t *tree, rb_node_t *node);
size_t      rb_tree_count(rb_tree_t *tree);
bool        rb_tree_is_empty(rb_tree_t *tree);

/* Traversal (in-order) */
void        rb_tree_inorder(rb_tree_t *tree, rb_traverse_fn fn, void *ctx);

/* Check if node is the sentinel */
static inline bool rb_node_is_nil(rb_tree_t *tree, rb_node_t *node)
{
    return node == tree->nil;
}

#endif /* LSDB_RBTREE_H */
