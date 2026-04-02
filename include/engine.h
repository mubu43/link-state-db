/*
 * engine.h - LSDB Engine Core
 *
 * Orchestrates the multi-threaded engine with:
 *  - Packet receiver thread (producer)
 *  - SPF computation thread (consumer)
 *  - LSA aging thread
 *  - Thread-safe event queue between producer and SPF consumer
 */

#ifndef LSDB_ENGINE_H
#define LSDB_ENGINE_H

#include "lsdb.h"
#include "spf.h"
#include "route_table.h"
#include "route_policy.h"
#include <pthread.h>

/* Engine configuration */
typedef struct engine_config {
    uint32_t  local_router_id;    /* This router's ID */
    uint32_t  spf_delay_ms;       /* SPF hold-down timer (ms) */
    uint32_t  aging_interval_s;   /* Aging scan interval (seconds) */
    int       log_level;          /* Logging verbosity */
} engine_config_t;

/* Event types for the internal event queue */
typedef enum {
    EVENT_LSA_UPDATE = 0,   /* New/updated LSA received */
    EVENT_LSA_DELETE,       /* LSA withdrawal */
    EVENT_SPF_TRIGGER,      /* Manual SPF trigger */
    EVENT_SHUTDOWN,         /* Engine shutdown */
} event_type_t;

typedef struct engine_event {
    event_type_t  type;
    lsa_t        *lsa;     /* Associated LSA (for UPDATE/DELETE) */
} engine_event_t;

/* Thread-safe event queue */
#define EVENT_QUEUE_SIZE 4096

typedef struct event_queue {
    engine_event_t   events[EVENT_QUEUE_SIZE];
    size_t           head;
    size_t           tail;
    size_t           count;
    pthread_mutex_t  lock;
    pthread_cond_t   not_empty;
    pthread_cond_t   not_full;
} event_queue_t;

/* Main engine context */
typedef struct engine {
    engine_config_t  config;
    lsdb_t          *lsdb;
    spf_ctx_t       *spf;
    route_table_t   *rtable;
    policy_engine_t *policy;
    event_queue_t    eq;

    /* Threads */
    pthread_t        receiver_thread;
    pthread_t        spf_thread;
    pthread_t        aging_thread;

    /* Control flags */
    volatile bool    running;
    pthread_mutex_t  spf_mutex;
    pthread_cond_t   spf_cond;
    volatile bool    spf_scheduled;
} engine_t;

/* Lifecycle */
engine_t *engine_create(const engine_config_t *config);
void      engine_destroy(engine_t *eng);

/* Start the engine threads */
int       engine_start(engine_t *eng);

/* Stop the engine (graceful shutdown) */
int       engine_stop(engine_t *eng);

/* Submit an event to the engine */
int       engine_submit_event(engine_t *eng, engine_event_t *event);

/* Submit an LSA update (convenience wrapper) */
int       engine_submit_lsa(engine_t *eng, lsa_t *lsa);

/* Trigger an immediate SPF computation */
int       engine_trigger_spf(engine_t *eng);

/* Get engine statistics */
void      engine_dump_stats(engine_t *eng, FILE *out);

/* Load topology from a configuration file */
int       engine_load_topology(engine_t *eng, const char *filename);

#endif /* LSDB_ENGINE_H */
