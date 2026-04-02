/*
 * lsdb.h - Thread-Safe Link State Database
 *
 * Wraps a Red-Black tree to provide a thread-safe LSDB with
 * read-write locking. Supports install, lookup, removal, aging,
 * and change notification for SPF scheduling.
 */

#ifndef LSDB_LSDB_H
#define LSDB_LSDB_H

#include "lsa.h"
#include "rbtree.h"
#include <pthread.h>

/* Callback invoked when the LSDB changes (for SPF scheduling) */
typedef void (*lsdb_change_cb)(void *ctx);

typedef struct lsdb {
    rb_tree_t        *tree;          /* RB-tree indexed by lsa_key_t */
    pthread_rwlock_t  rwlock;        /* Read-write lock for thread safety */
    lsdb_change_cb    on_change;     /* Change notification callback */
    void             *change_ctx;    /* Context for change callback */
    size_t            install_count; /* Total installs (stats) */
    size_t            delete_count;  /* Total deletions (stats) */
    size_t            aged_out;      /* Total aged-out LSAs (stats) */
} lsdb_t;

/* Lifecycle */
lsdb_t *lsdb_create(void);
void    lsdb_destroy(lsdb_t *db);

/* Register change notification callback */
void    lsdb_set_change_callback(lsdb_t *db, lsdb_change_cb cb, void *ctx);

/*
 * Install an LSA into the LSDB.
 * If a newer or equal instance exists, the install is rejected.
 * The LSDB takes ownership of the LSA on success.
 * Returns LSDB_OK on success, LSDB_ERR_EXISTS if existing is newer.
 */
int     lsdb_install(lsdb_t *db, lsa_t *lsa);

/*
 * Look up an LSA by key. Returns a CLONE of the LSA (caller must free).
 * Returns NULL if not found.
 */
lsa_t  *lsdb_lookup(lsdb_t *db, const lsa_key_t *key);

/*
 * Remove an LSA from the LSDB.
 * Returns LSDB_OK on success, LSDB_ERR_NOTFOUND if not found.
 */
int     lsdb_remove(lsdb_t *db, const lsa_key_t *key);

/*
 * Age out all MaxAge LSAs. Returns count of aged-out entries.
 */
int     lsdb_age_out(lsdb_t *db);

/* Get the count of LSAs in the database */
size_t  lsdb_count(lsdb_t *db);

/* Traversal callback for lsdb_foreach */
typedef int (*lsdb_iter_fn)(const lsa_t *lsa, void *ctx);

/*
 * Iterate over all LSAs in the LSDB (read-locked).
 * The callback receives a pointer to the LSA - do NOT free it.
 */
void    lsdb_foreach(lsdb_t *db, lsdb_iter_fn fn, void *ctx);

/* Dump all LSAs to the given file stream */
void    lsdb_dump(lsdb_t *db, FILE *out);

/* Get statistics */
void    lsdb_get_stats(lsdb_t *db, size_t *count, size_t *installs,
                       size_t *deletes, size_t *aged);

#endif /* LSDB_LSDB_H */
