/*
 * rbtree.c - Red-Black Tree Implementation
 *
 * Classic Red-Black tree with sentinel (nil) nodes.
 * Properties maintained:
 *   1. Every node is red or black
 *   2. Root is black
 *   3. Every leaf (NIL) is black
 *   4. Red node's children are both black
 *   5. All paths from any node to its leaves contain the same number of black nodes
 *
 * Provides O(log n) insert, delete, and search.
 */

#include "rbtree.h"
#include <stdlib.h>
#include <string.h>

/* ---- Internal Helpers ---- */

static void rb_left_rotate(rb_tree_t *tree, rb_node_t *x)
{
    rb_node_t *y = x->right;
    x->right = y->left;

    if (y->left != tree->nil)
        y->left->parent = x;

    y->parent = x->parent;

    if (x->parent == tree->nil)
        tree->root = y;
    else if (x == x->parent->left)
        x->parent->left = y;
    else
        x->parent->right = y;

    y->left = x;
    x->parent = y;
}

static void rb_right_rotate(rb_tree_t *tree, rb_node_t *x)
{
    rb_node_t *y = x->left;
    x->left = y->right;

    if (y->right != tree->nil)
        y->right->parent = x;

    y->parent = x->parent;

    if (x->parent == tree->nil)
        tree->root = y;
    else if (x == x->parent->right)
        x->parent->right = y;
    else
        x->parent->left = y;

    y->right = x;
    x->parent = y;
}

static void rb_insert_fixup(rb_tree_t *tree, rb_node_t *z)
{
    while (z->parent->color == RB_RED) {
        if (z->parent == z->parent->parent->left) {
            rb_node_t *y = z->parent->parent->right;  /* uncle */
            if (y->color == RB_RED) {
                /* Case 1: uncle is red */
                z->parent->color = RB_BLACK;
                y->color = RB_BLACK;
                z->parent->parent->color = RB_RED;
                z = z->parent->parent;
            } else {
                if (z == z->parent->right) {
                    /* Case 2: uncle black, z is right child */
                    z = z->parent;
                    rb_left_rotate(tree, z);
                }
                /* Case 3: uncle black, z is left child */
                z->parent->color = RB_BLACK;
                z->parent->parent->color = RB_RED;
                rb_right_rotate(tree, z->parent->parent);
            }
        } else {
            /* Mirror cases */
            rb_node_t *y = z->parent->parent->left;
            if (y->color == RB_RED) {
                z->parent->color = RB_BLACK;
                y->color = RB_BLACK;
                z->parent->parent->color = RB_RED;
                z = z->parent->parent;
            } else {
                if (z == z->parent->left) {
                    z = z->parent;
                    rb_right_rotate(tree, z);
                }
                z->parent->color = RB_BLACK;
                z->parent->parent->color = RB_RED;
                rb_left_rotate(tree, z->parent->parent);
            }
        }
    }
    tree->root->color = RB_BLACK;
}

static void rb_transplant(rb_tree_t *tree, rb_node_t *u, rb_node_t *v)
{
    if (u->parent == tree->nil)
        tree->root = v;
    else if (u == u->parent->left)
        u->parent->left = v;
    else
        u->parent->right = v;
    v->parent = u->parent;
}

static rb_node_t *rb_minimum(rb_tree_t *tree, rb_node_t *node)
{
    while (node->left != tree->nil)
        node = node->left;
    return node;
}

static rb_node_t *rb_maximum(rb_tree_t *tree, rb_node_t *node)
{
    while (node->right != tree->nil)
        node = node->right;
    return node;
}

static void rb_delete_fixup(rb_tree_t *tree, rb_node_t *x)
{
    while (x != tree->root && x->color == RB_BLACK) {
        if (x == x->parent->left) {
            rb_node_t *w = x->parent->right;
            if (w->color == RB_RED) {
                /* Case 1 */
                w->color = RB_BLACK;
                x->parent->color = RB_RED;
                rb_left_rotate(tree, x->parent);
                w = x->parent->right;
            }
            if (w->left->color == RB_BLACK && w->right->color == RB_BLACK) {
                /* Case 2 */
                w->color = RB_RED;
                x = x->parent;
            } else {
                if (w->right->color == RB_BLACK) {
                    /* Case 3 */
                    w->left->color = RB_BLACK;
                    w->color = RB_RED;
                    rb_right_rotate(tree, w);
                    w = x->parent->right;
                }
                /* Case 4 */
                w->color = x->parent->color;
                x->parent->color = RB_BLACK;
                w->right->color = RB_BLACK;
                rb_left_rotate(tree, x->parent);
                x = tree->root;
            }
        } else {
            /* Mirror cases */
            rb_node_t *w = x->parent->left;
            if (w->color == RB_RED) {
                w->color = RB_BLACK;
                x->parent->color = RB_RED;
                rb_right_rotate(tree, x->parent);
                w = x->parent->left;
            }
            if (w->right->color == RB_BLACK && w->left->color == RB_BLACK) {
                w->color = RB_RED;
                x = x->parent;
            } else {
                if (w->left->color == RB_BLACK) {
                    w->right->color = RB_BLACK;
                    w->color = RB_RED;
                    rb_left_rotate(tree, w);
                    w = x->parent->left;
                }
                w->color = x->parent->color;
                x->parent->color = RB_BLACK;
                w->left->color = RB_BLACK;
                rb_right_rotate(tree, x->parent);
                x = tree->root;
            }
        }
    }
    x->color = RB_BLACK;
}

static void rb_destroy_subtree(rb_tree_t *tree, rb_node_t *node)
{
    if (node == tree->nil)
        return;

    rb_destroy_subtree(tree, node->left);
    rb_destroy_subtree(tree, node->right);

    if (tree->free_key && node->key)
        tree->free_key(node->key);
    if (tree->free_value && node->value)
        tree->free_value(node->value);
    free(node);
}

static void rb_inorder_walk(rb_tree_t *tree, rb_node_t *node,
                            rb_traverse_fn fn, void *ctx, int *stop)
{
    if (node == tree->nil || *stop)
        return;

    rb_inorder_walk(tree, node->left, fn, ctx, stop);
    if (*stop) return;

    if (fn(node, ctx) != 0) {
        *stop = 1;
        return;
    }

    rb_inorder_walk(tree, node->right, fn, ctx, stop);
}

/* ---- Public API ---- */

rb_tree_t *rb_tree_create(rb_cmp_fn cmp, rb_free_fn free_key, rb_free_fn free_value)
{
    if (!cmp) return NULL;

    rb_tree_t *tree = calloc(1, sizeof(rb_tree_t));
    if (!tree) return NULL;

    /* Create sentinel node */
    tree->nil = calloc(1, sizeof(rb_node_t));
    if (!tree->nil) {
        free(tree);
        return NULL;
    }
    tree->nil->color = RB_BLACK;
    tree->nil->parent = tree->nil;
    tree->nil->left = tree->nil;
    tree->nil->right = tree->nil;

    tree->root = tree->nil;
    tree->count = 0;
    tree->compare = cmp;
    tree->free_key = free_key;
    tree->free_value = free_value;

    return tree;
}

void rb_tree_destroy(rb_tree_t *tree)
{
    if (!tree) return;
    rb_destroy_subtree(tree, tree->root);
    free(tree->nil);
    free(tree);
}

int rb_tree_insert(rb_tree_t *tree, void *key, void *value)
{
    rb_node_t *z = calloc(1, sizeof(rb_node_t));
    if (!z) return -1;

    z->key = key;
    z->value = value;

    rb_node_t *y = tree->nil;
    rb_node_t *x = tree->root;

    while (x != tree->nil) {
        y = x;
        int cmp = tree->compare(key, x->key);
        if (cmp < 0)
            x = x->left;
        else if (cmp > 0)
            x = x->right;
        else {
            /* Key already exists - update value */
            if (tree->free_value && x->value)
                tree->free_value(x->value);
            x->value = value;
            /* Free the unused node and key */
            if (tree->free_key && key)
                tree->free_key(key);
            free(z);
            return 0;
        }
    }

    z->parent = y;
    if (y == tree->nil)
        tree->root = z;
    else if (tree->compare(key, y->key) < 0)
        y->left = z;
    else
        y->right = z;

    z->left = tree->nil;
    z->right = tree->nil;
    z->color = RB_RED;

    rb_insert_fixup(tree, z);
    tree->count++;

    return 0;
}

rb_node_t *rb_tree_search(rb_tree_t *tree, const void *key)
{
    rb_node_t *x = tree->root;

    while (x != tree->nil) {
        int cmp = tree->compare(key, x->key);
        if (cmp < 0)
            x = x->left;
        else if (cmp > 0)
            x = x->right;
        else
            return x;
    }
    return NULL;
}

int rb_tree_delete_node(rb_tree_t *tree, rb_node_t *z)
{
    if (!z) return -1;

    rb_node_t *y = z;
    rb_node_t *x;
    rb_color_t y_orig_color = y->color;

    if (z->left == tree->nil) {
        x = z->right;
        rb_transplant(tree, z, z->right);
    } else if (z->right == tree->nil) {
        x = z->left;
        rb_transplant(tree, z, z->left);
    } else {
        y = rb_minimum(tree, z->right);
        y_orig_color = y->color;
        x = y->right;

        if (y->parent == z) {
            x->parent = y;
        } else {
            rb_transplant(tree, y, y->right);
            y->right = z->right;
            y->right->parent = y;
        }
        rb_transplant(tree, z, y);
        y->left = z->left;
        y->left->parent = y;
        y->color = z->color;
    }

    if (tree->free_key && z->key)
        tree->free_key(z->key);
    if (tree->free_value && z->value)
        tree->free_value(z->value);
    free(z);
    tree->count--;

    if (y_orig_color == RB_BLACK)
        rb_delete_fixup(tree, x);

    return 0;
}

int rb_tree_delete(rb_tree_t *tree, const void *key)
{
    rb_node_t *node = rb_tree_search(tree, key);
    if (!node) return -1;
    return rb_tree_delete_node(tree, node);
}

rb_node_t *rb_tree_min(rb_tree_t *tree)
{
    if (tree->root == tree->nil)
        return NULL;
    return rb_minimum(tree, tree->root);
}

rb_node_t *rb_tree_max(rb_tree_t *tree)
{
    if (tree->root == tree->nil)
        return NULL;
    return rb_maximum(tree, tree->root);
}

rb_node_t *rb_tree_successor(rb_tree_t *tree, rb_node_t *node)
{
    if (node->right != tree->nil)
        return rb_minimum(tree, node->right);

    rb_node_t *y = node->parent;
    while (y != tree->nil && node == y->right) {
        node = y;
        y = y->parent;
    }
    return (y == tree->nil) ? NULL : y;
}

size_t rb_tree_count(rb_tree_t *tree)
{
    return tree->count;
}

bool rb_tree_is_empty(rb_tree_t *tree)
{
    return tree->count == 0;
}

void rb_tree_inorder(rb_tree_t *tree, rb_traverse_fn fn, void *ctx)
{
    int stop = 0;
    rb_inorder_walk(tree, tree->root, fn, ctx, &stop);
}
