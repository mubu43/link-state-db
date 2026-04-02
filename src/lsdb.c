/*
 * lsdb.c - Thread-Safe Link State Database
 *
 * Provides a concurrency-safe wrapper around the Red-Black tree,
 * implementing LSA installation with versioning, aging, and
 * change notification for triggering SPF recomputation.
 */

#include "lsdb.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>

#define LOG_MODULE "LSDB"

/* Free function for lsa_key_t used as RB-tree key */
static void lsdb_free_key(void *ptr)
{
    free(ptr);
}

/* Free function for lsa_t used as RB-tree value */
static void lsdb_free_value(void *ptr)
{
    lsa_free((lsa_t *)ptr);
}

lsdb_t *lsdb_create(void)
{
    lsdb_t *db = calloc(1, sizeof(lsdb_t));
    if (!db) return NULL;

    db->tree = rb_tree_create(lsa_key_compare, lsdb_free_key, lsdb_free_value);
    if (!db->tree) {
        free(db);
        return NULL;
    }

    if (pthread_rwlock_init(&db->rwlock, NULL) != 0) {
        rb_tree_destroy(db->tree);
        free(db);
        return NULL;
    }

    return db;
}

void lsdb_destroy(lsdb_t *db)
{
    if (!db) return;
    pthread_rwlock_destroy(&db->rwlock);
    rb_tree_destroy(db->tree);
    free(db);
}

void lsdb_set_change_callback(lsdb_t *db, lsdb_change_cb cb, void *ctx)
{
    db->on_change = cb;
    db->change_ctx = ctx;
}

int lsdb_install(lsdb_t *db, lsa_t *lsa)
{
    if (!db || !lsa) return LSDB_ERR_PARAM;

    lsa_key_t search_key = lsa_get_key(lsa);
    bool changed = false;

    pthread_rwlock_wrlock(&db->rwlock);

    /* Check if an instance already exists */
    rb_node_t *existing = rb_tree_search(db->tree, &search_key);
    if (existing) {
        lsa_t *old_lsa = (lsa_t *)existing->value;
        if (!lsa_is_newer(lsa, old_lsa)) {
            pthread_rwlock_unlock(&db->rwlock);
            LOG_DEBUG(LOG_MODULE, "Rejected older LSA (type=%u, adv=%u.%u.%u.%u)",
                      lsa->type,
                      (lsa->adv_router >> 24) & 0xFF,
                      (lsa->adv_router >> 16) & 0xFF,
                      (lsa->adv_router >> 8) & 0xFF,
                      lsa->adv_router & 0xFF);
            return LSDB_ERR_EXISTS;
        }
        /* Remove old entry - tree will free old key and value */
        rb_tree_delete(db->tree, &search_key);
        db->delete_count++;
    }

    /* Create a key copy for the tree (tree takes ownership) */
    lsa_key_t *key = malloc(sizeof(lsa_key_t));
    if (!key) {
        pthread_rwlock_unlock(&db->rwlock);
        return LSDB_ERR_NOMEM;
    }
    *key = search_key;

    /* Set install time */
    lsa->install_time = time(NULL);

    /* Insert into tree (tree takes ownership of both key and lsa) */
    if (rb_tree_insert(db->tree, key, lsa) != 0) {
        free(key);
        pthread_rwlock_unlock(&db->rwlock);
        return LSDB_ERR;
    }

    db->install_count++;
    changed = true;

    char adv_ip[IP_ADDR_STRLEN];
    u32_to_ip(lsa->adv_router, adv_ip, sizeof(adv_ip));
    LOG_INFO(LOG_MODULE, "Installed LSA type=%s adv=%s seq=0x%08x (total: %zu)",
             lsa_type_str(lsa->type), adv_ip, lsa->seq_number,
             rb_tree_count(db->tree));

    pthread_rwlock_unlock(&db->rwlock);

    /* Notify change outside of the lock to avoid deadlocks */
    if (changed && db->on_change)
        db->on_change(db->change_ctx);

    return LSDB_OK;
}

lsa_t *lsdb_lookup(lsdb_t *db, const lsa_key_t *key)
{
    if (!db || !key) return NULL;

    pthread_rwlock_rdlock(&db->rwlock);

    rb_node_t *node = rb_tree_search(db->tree, key);
    lsa_t *result = NULL;
    if (node)
        result = lsa_clone((lsa_t *)node->value);

    pthread_rwlock_unlock(&db->rwlock);
    return result;
}

int lsdb_remove(lsdb_t *db, const lsa_key_t *key)
{
    if (!db || !key) return LSDB_ERR_PARAM;

    pthread_rwlock_wrlock(&db->rwlock);

    int rc = rb_tree_delete(db->tree, key);
    if (rc == 0)
        db->delete_count++;

    pthread_rwlock_unlock(&db->rwlock);

    if (rc == 0 && db->on_change)
        db->on_change(db->change_ctx);

    return rc == 0 ? LSDB_OK : LSDB_ERR_NOTFOUND;
}

/* Context for aging traversal */
typedef struct {
    lsa_key_t  keys[MAX_ROUTERS];
    size_t     count;
} age_ctx_t;

static int age_check_cb(rb_node_t *node, void *ctx)
{
    age_ctx_t *ac = (age_ctx_t *)ctx;
    lsa_t *lsa = (lsa_t *)node->value;

    if (lsa_is_maxage(lsa) && ac->count < MAX_ROUTERS) {
        ac->keys[ac->count++] = lsa_get_key(lsa);
    }
    return 0;
}

int lsdb_age_out(lsdb_t *db)
{
    if (!db) return 0;

    age_ctx_t ac = { .count = 0 };

    /* First pass: identify MaxAge LSAs under read lock */
    pthread_rwlock_rdlock(&db->rwlock);
    rb_tree_inorder(db->tree, age_check_cb, &ac);
    pthread_rwlock_unlock(&db->rwlock);

    if (ac.count == 0)
        return 0;

    /* Second pass: remove identified LSAs under write lock */
    pthread_rwlock_wrlock(&db->rwlock);
    int removed = 0;
    for (size_t i = 0; i < ac.count; i++) {
        if (rb_tree_delete(db->tree, &ac.keys[i]) == 0) {
            removed++;
            db->aged_out++;
        }
    }
    pthread_rwlock_unlock(&db->rwlock);

    if (removed > 0) {
        LOG_INFO(LOG_MODULE, "Aged out %d MaxAge LSAs", removed);
        if (db->on_change)
            db->on_change(db->change_ctx);
    }

    return removed;
}

size_t lsdb_count(lsdb_t *db)
{
    pthread_rwlock_rdlock(&db->rwlock);
    size_t count = rb_tree_count(db->tree);
    pthread_rwlock_unlock(&db->rwlock);
    return count;
}

/* Context for foreach traversal */
typedef struct {
    lsdb_iter_fn fn;
    void        *user_ctx;
} foreach_ctx_t;

static int foreach_cb(rb_node_t *node, void *ctx)
{
    foreach_ctx_t *fc = (foreach_ctx_t *)ctx;
    return fc->fn((const lsa_t *)node->value, fc->user_ctx);
}

void lsdb_foreach(lsdb_t *db, lsdb_iter_fn fn, void *ctx)
{
    if (!db || !fn) return;

    foreach_ctx_t fc = { .fn = fn, .user_ctx = ctx };

    pthread_rwlock_rdlock(&db->rwlock);
    rb_tree_inorder(db->tree, foreach_cb, &fc);
    pthread_rwlock_unlock(&db->rwlock);
}

static int dump_cb(const lsa_t *lsa, void *ctx)
{
    FILE *out = (FILE *)ctx;
    char buf[1024];
    lsa_dump(lsa, buf, sizeof(buf));
    fprintf(out, "%s\n", buf);
    return 0;
}

void lsdb_dump(lsdb_t *db, FILE *out)
{
    fprintf(out, "\n=== Link State Database (%zu entries) ===\n\n", lsdb_count(db));
    lsdb_foreach(db, dump_cb, out);
    fprintf(out, "=== End of LSDB ===\n\n");
}

void lsdb_get_stats(lsdb_t *db, size_t *count, size_t *installs,
                    size_t *deletes, size_t *aged)
{
    pthread_rwlock_rdlock(&db->rwlock);
    if (count)    *count    = rb_tree_count(db->tree);
    if (installs) *installs = db->install_count;
    if (deletes)  *deletes  = db->delete_count;
    if (aged)     *aged     = db->aged_out;
    pthread_rwlock_unlock(&db->rwlock);
}
