/*
 * engine.c - LSDB Engine Core: Multi-threaded Processing
 *
 * Implements the producer-consumer threading model:
 *   - Receiver thread: dequeues events and installs LSAs into the LSDB
 *   - SPF thread: waits for LSDB changes and runs Dijkstra
 *   - Aging thread: periodically scans for and removes MaxAge LSAs
 *
 * Uses a bounded event queue with condition variables for
 * efficient thread synchronization.
 */

#include "engine.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ctype.h>

#define LOG_MODULE "ENGINE"

/* ---- Event Queue Operations ---- */

static void eq_init(event_queue_t *eq)
{
    memset(eq->events, 0, sizeof(eq->events));
    eq->head = 0;
    eq->tail = 0;
    eq->count = 0;
    pthread_mutex_init(&eq->lock, NULL);
    pthread_cond_init(&eq->not_empty, NULL);
    pthread_cond_init(&eq->not_full, NULL);
}

static void eq_destroy(event_queue_t *eq)
{
    pthread_mutex_lock(&eq->lock);
    /* Free any remaining LSAs in the queue */
    while (eq->count > 0) {
        engine_event_t *ev = &eq->events[eq->head];
        if (ev->lsa)
            lsa_free(ev->lsa);
        eq->head = (eq->head + 1) % EVENT_QUEUE_SIZE;
        eq->count--;
    }
    pthread_mutex_unlock(&eq->lock);

    pthread_mutex_destroy(&eq->lock);
    pthread_cond_destroy(&eq->not_empty);
    pthread_cond_destroy(&eq->not_full);
}

static int eq_push(event_queue_t *eq, engine_event_t *event)
{
    pthread_mutex_lock(&eq->lock);

    while (eq->count >= EVENT_QUEUE_SIZE) {
        pthread_cond_wait(&eq->not_full, &eq->lock);
    }

    eq->events[eq->tail] = *event;
    eq->tail = (eq->tail + 1) % EVENT_QUEUE_SIZE;
    eq->count++;

    pthread_cond_signal(&eq->not_empty);
    pthread_mutex_unlock(&eq->lock);

    return LSDB_OK;
}

static int eq_pop(event_queue_t *eq, engine_event_t *event)
{
    pthread_mutex_lock(&eq->lock);

    while (eq->count == 0) {
        pthread_cond_wait(&eq->not_empty, &eq->lock);
    }

    *event = eq->events[eq->head];
    eq->head = (eq->head + 1) % EVENT_QUEUE_SIZE;
    eq->count--;

    pthread_cond_signal(&eq->not_full);
    pthread_mutex_unlock(&eq->lock);

    return LSDB_OK;
}

/* Timed pop with timeout - returns -1 on timeout */
static int eq_pop_timed(event_queue_t *eq, engine_event_t *event,
                         unsigned int timeout_ms)
{
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (timeout_ms % 1000) * 1000000;
    if (ts.tv_nsec >= 1000000000) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000;
    }

    pthread_mutex_lock(&eq->lock);

    while (eq->count == 0) {
        int rc = pthread_cond_timedwait(&eq->not_empty, &eq->lock, &ts);
        if (rc != 0) {
            pthread_mutex_unlock(&eq->lock);
            return -1;  /* Timeout */
        }
    }

    *event = eq->events[eq->head];
    eq->head = (eq->head + 1) % EVENT_QUEUE_SIZE;
    eq->count--;

    pthread_cond_signal(&eq->not_full);
    pthread_mutex_unlock(&eq->lock);

    return 0;
}

/* ---- LSDB Change Callback ---- */

static void lsdb_changed(void *ctx)
{
    engine_t *eng = (engine_t *)ctx;

    pthread_mutex_lock(&eng->spf_mutex);
    eng->spf_scheduled = true;
    pthread_cond_signal(&eng->spf_cond);
    pthread_mutex_unlock(&eng->spf_mutex);
}

/* ---- Thread Functions ---- */

/*
 * Receiver thread: dequeues events and processes them.
 * This is the "producer" side that feeds the LSDB.
 */
static void *receiver_thread_fn(void *arg)
{
    engine_t *eng = (engine_t *)arg;

    LOG_INFO(LOG_MODULE, "Receiver thread started");

    while (eng->running) {
        engine_event_t event;
        int rc = eq_pop_timed(&eng->eq, &event, 500);
        if (rc != 0)
            continue;  /* Timeout, check running flag */

        switch (event.type) {
        case EVENT_LSA_UPDATE:
            if (event.lsa) {
                rc = lsdb_install(eng->lsdb, event.lsa);
                if (rc != LSDB_OK) {
                    /* LSDB rejected, free the LSA */
                    lsa_free(event.lsa);
                }
                /* On success, LSDB owns the LSA now */
            }
            break;

        case EVENT_LSA_DELETE:
            if (event.lsa) {
                lsa_key_t key = lsa_get_key(event.lsa);
                lsdb_remove(eng->lsdb, &key);
                lsa_free(event.lsa);
            }
            break;

        case EVENT_SPF_TRIGGER:
            lsdb_changed(eng);
            break;

        case EVENT_SHUTDOWN:
            LOG_INFO(LOG_MODULE, "Receiver thread received shutdown");
            eng->running = false;
            break;
        }
    }

    LOG_INFO(LOG_MODULE, "Receiver thread stopped");
    return NULL;
}

/*
 * SPF thread: waits for LSDB changes and runs SPF computation.
 * Implements a hold-down timer to avoid excessive recalculations
 * during rapid LSDB changes (topology flaps).
 */
static void *spf_thread_fn(void *arg)
{
    engine_t *eng = (engine_t *)arg;

    LOG_INFO(LOG_MODULE, "SPF thread started (delay: %u ms)",
             eng->config.spf_delay_ms);

    while (eng->running) {
        pthread_mutex_lock(&eng->spf_mutex);

        /* Wait for SPF trigger */
        while (!eng->spf_scheduled && eng->running) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 1;  /* Check running flag every second */
            pthread_cond_timedwait(&eng->spf_cond, &eng->spf_mutex, &ts);
        }

        if (!eng->running) {
            pthread_mutex_unlock(&eng->spf_mutex);
            break;
        }

        eng->spf_scheduled = false;
        pthread_mutex_unlock(&eng->spf_mutex);

        /* Hold-down timer: delay SPF to coalesce rapid changes */
        if (eng->config.spf_delay_ms > 0) {
            usleep(eng->config.spf_delay_ms * 1000);
        }

        /* Run SPF */
        spf_run(eng->spf);
    }

    LOG_INFO(LOG_MODULE, "SPF thread stopped");
    return NULL;
}

/*
 * Aging thread: periodically scans the LSDB for MaxAge LSAs
 * and removes them. Runs at a configurable interval.
 */
static void *aging_thread_fn(void *arg)
{
    engine_t *eng = (engine_t *)arg;

    LOG_INFO(LOG_MODULE, "Aging thread started (interval: %u s)",
             eng->config.aging_interval_s);

    while (eng->running) {
        sleep(eng->config.aging_interval_s);

        if (!eng->running)
            break;

        int aged = lsdb_age_out(eng->lsdb);
        if (aged > 0) {
            LOG_INFO(LOG_MODULE, "Aging scan: removed %d expired LSAs", aged);
        }
    }

    LOG_INFO(LOG_MODULE, "Aging thread stopped");
    return NULL;
}

/* ---- Topology Config Parser ---- */

/*
 * Parse a simple topology configuration file.
 *
 * Format:
 *   # Comments start with #
 *   router <router-id>
 *     link p2p <neighbor-id> <interface-ip> <metric>
 *     link stub <network> <mask> <metric>
 *     flags [B] [E] [V]
 *
 *   external <router-id> <network> <mask> <metric> [E1|E2]
 */
int engine_load_topology(engine_t *eng, const char *filename)
{
    FILE *fp = fopen(filename, "r");
    if (!fp) {
        LOG_ERROR(LOG_MODULE, "Cannot open topology file: %s", filename);
        return LSDB_ERR;
    }

    char line[512];
    lsa_t *current_lsa = NULL;
    int lsa_count = 0;

    LOG_INFO(LOG_MODULE, "Loading topology from %s", filename);

    while (fgets(line, sizeof(line), fp)) {
        /* Strip trailing newline */
        size_t len = strlen(line);
        while (len > 0 && (line[len-1] == '\n' || line[len-1] == '\r'))
            line[--len] = '\0';

        /* Skip empty lines and comments */
        char *p = line;
        while (*p && isspace((unsigned char)*p)) p++;
        if (*p == '\0' || *p == '#')
            continue;

        if (strncmp(p, "router ", 7) == 0) {
            /* Finalize previous LSA */
            if (current_lsa) {
                current_lsa->checksum = lsa_compute_checksum(current_lsa);
                engine_submit_lsa(eng, current_lsa);
                lsa_count++;
            }

            char rid_str[IP_ADDR_STRLEN];
            if (sscanf(p + 7, "%15s", rid_str) != 1) {
                LOG_WARN(LOG_MODULE, "Invalid router line: %s", line);
                continue;
            }
            uint32_t rid = ip_to_u32(rid_str);
            current_lsa = lsa_create(LSA_TYPE_ROUTER, rid, rid);

        } else if (strncmp(p, "  link ", 7) == 0 || strncmp(p, "    link ", 9) == 0) {
            while (*p && isspace((unsigned char)*p)) p++;
            if (strncmp(p, "link ", 5) != 0) continue;
            p += 5;

            if (!current_lsa) continue;

            char type_str[16], id_str[IP_ADDR_STRLEN], data_str[IP_ADDR_STRLEN];
            uint32_t metric;

            if (sscanf(p, "%15s %15s %15s %u", type_str, id_str, data_str, &metric) != 4) {
                LOG_WARN(LOG_MODULE, "Invalid link line: %s", line);
                continue;
            }

            uint8_t link_type = LINK_TYPE_P2P;
            if (strcmp(type_str, "p2p") == 0) link_type = LINK_TYPE_P2P;
            else if (strcmp(type_str, "transit") == 0) link_type = LINK_TYPE_TRANSIT;
            else if (strcmp(type_str, "stub") == 0) link_type = LINK_TYPE_STUB;

            lsa_add_router_link(current_lsa,
                                ip_to_u32(id_str),
                                ip_to_u32(data_str),
                                link_type, metric);

        } else if (strncmp(p, "  flags ", 8) == 0 || strncmp(p, "    flags ", 10) == 0) {
            if (!current_lsa) continue;
            while (*p && isspace((unsigned char)*p)) p++;
            p += 6; /* skip "flags " */

            if (strstr(p, "B")) current_lsa->body.router.flags |= ROUTER_FLAG_B;
            if (strstr(p, "E")) current_lsa->body.router.flags |= ROUTER_FLAG_E;
            if (strstr(p, "V")) current_lsa->body.router.flags |= ROUTER_FLAG_V;

        } else if (strncmp(p, "external ", 9) == 0) {
            /* Finalize previous LSA */
            if (current_lsa) {
                current_lsa->checksum = lsa_compute_checksum(current_lsa);
                engine_submit_lsa(eng, current_lsa);
                lsa_count++;
                current_lsa = NULL;
            }

            char rid_str[IP_ADDR_STRLEN], net_str[IP_ADDR_STRLEN];
            char mask_str[IP_ADDR_STRLEN], etype_str[4];
            uint32_t metric;

            int n = sscanf(p + 9, "%15s %15s %15s %u %3s",
                           rid_str, net_str, mask_str, &metric, etype_str);
            if (n < 4) {
                LOG_WARN(LOG_MODULE, "Invalid external line: %s", line);
                continue;
            }

            uint32_t rid = ip_to_u32(rid_str);
            uint32_t net = ip_to_u32(net_str);
            lsa_t *ext_lsa = lsa_create(LSA_TYPE_EXTERNAL, rid, net);
            if (ext_lsa) {
                ext_lsa->body.external.network_mask = ip_to_u32(mask_str);
                ext_lsa->body.external.metric = metric;
                ext_lsa->body.external.e_bit = (n >= 5 && strcmp(etype_str, "E2") == 0);
                ext_lsa->checksum = lsa_compute_checksum(ext_lsa);
                engine_submit_lsa(eng, ext_lsa);
                lsa_count++;
            }
        }
    }

    /* Finalize last LSA */
    if (current_lsa) {
        current_lsa->checksum = lsa_compute_checksum(current_lsa);
        engine_submit_lsa(eng, current_lsa);
        lsa_count++;
    }

    fclose(fp);
    LOG_INFO(LOG_MODULE, "Loaded %d LSAs from topology file", lsa_count);
    return LSDB_OK;
}

/* ---- Public API ---- */

engine_t *engine_create(const engine_config_t *config)
{
    engine_t *eng = calloc(1, sizeof(engine_t));
    if (!eng) return NULL;

    eng->config = *config;
    eng->running = false;

    /* Create subsystems */
    eng->lsdb = lsdb_create();
    eng->rtable = route_table_create(MAX_NETWORKS);
    eng->policy = policy_engine_create();

    if (!eng->lsdb || !eng->rtable || !eng->policy) {
        engine_destroy(eng);
        return NULL;
    }

    eng->spf = spf_create(eng->lsdb, eng->rtable, config->local_router_id);
    if (!eng->spf) {
        engine_destroy(eng);
        return NULL;
    }

    /* Set up LSDB change notification */
    lsdb_set_change_callback(eng->lsdb, lsdb_changed, eng);

    /* Initialize event queue */
    eq_init(&eng->eq);

    /* Initialize SPF scheduling */
    pthread_mutex_init(&eng->spf_mutex, NULL);
    pthread_cond_init(&eng->spf_cond, NULL);
    eng->spf_scheduled = false;

    LOG_INFO(LOG_MODULE, "Engine created (router-id: %u.%u.%u.%u)",
             (config->local_router_id >> 24) & 0xFF,
             (config->local_router_id >> 16) & 0xFF,
             (config->local_router_id >> 8) & 0xFF,
             config->local_router_id & 0xFF);

    return eng;
}

void engine_destroy(engine_t *eng)
{
    if (!eng) return;

    if (eng->running)
        engine_stop(eng);

    eq_destroy(&eng->eq);
    pthread_mutex_destroy(&eng->spf_mutex);
    pthread_cond_destroy(&eng->spf_cond);

    if (eng->spf)    spf_destroy(eng->spf);
    if (eng->policy) policy_engine_destroy(eng->policy);
    if (eng->rtable) route_table_destroy(eng->rtable);
    if (eng->lsdb)   lsdb_destroy(eng->lsdb);

    free(eng);
}

int engine_start(engine_t *eng)
{
    if (!eng || eng->running)
        return LSDB_ERR;

    eng->running = true;

    /* Start receiver thread */
    if (pthread_create(&eng->receiver_thread, NULL, receiver_thread_fn, eng) != 0) {
        eng->running = false;
        return LSDB_ERR;
    }

    /* Start SPF thread */
    if (pthread_create(&eng->spf_thread, NULL, spf_thread_fn, eng) != 0) {
        eng->running = false;
        pthread_join(eng->receiver_thread, NULL);
        return LSDB_ERR;
    }

    /* Start aging thread */
    if (pthread_create(&eng->aging_thread, NULL, aging_thread_fn, eng) != 0) {
        eng->running = false;
        /* Wake SPF thread so it exits */
        pthread_mutex_lock(&eng->spf_mutex);
        eng->spf_scheduled = true;
        pthread_cond_signal(&eng->spf_cond);
        pthread_mutex_unlock(&eng->spf_mutex);
        pthread_join(eng->receiver_thread, NULL);
        pthread_join(eng->spf_thread, NULL);
        return LSDB_ERR;
    }

    LOG_INFO(LOG_MODULE, "Engine started (3 threads running)");
    return LSDB_OK;
}

int engine_stop(engine_t *eng)
{
    if (!eng || !eng->running)
        return LSDB_ERR;

    LOG_INFO(LOG_MODULE, "Stopping engine...");
    eng->running = false;

    /* Wake up SPF thread */
    pthread_mutex_lock(&eng->spf_mutex);
    eng->spf_scheduled = true;
    pthread_cond_signal(&eng->spf_cond);
    pthread_mutex_unlock(&eng->spf_mutex);

    /* Push shutdown event to wake receiver */
    engine_event_t shutdown_ev = { .type = EVENT_SHUTDOWN, .lsa = NULL };
    eq_push(&eng->eq, &shutdown_ev);

    /* Join threads */
    pthread_join(eng->receiver_thread, NULL);
    pthread_join(eng->spf_thread, NULL);
    pthread_join(eng->aging_thread, NULL);

    LOG_INFO(LOG_MODULE, "Engine stopped");
    return LSDB_OK;
}

int engine_submit_event(engine_t *eng, engine_event_t *event)
{
    if (!eng) return LSDB_ERR_PARAM;
    return eq_push(&eng->eq, event);
}

int engine_submit_lsa(engine_t *eng, lsa_t *lsa)
{
    if (!eng || !lsa) return LSDB_ERR_PARAM;

    engine_event_t event = {
        .type = EVENT_LSA_UPDATE,
        .lsa = lsa,
    };
    return eq_push(&eng->eq, &event);
}

int engine_trigger_spf(engine_t *eng)
{
    if (!eng) return LSDB_ERR_PARAM;

    engine_event_t event = {
        .type = EVENT_SPF_TRIGGER,
        .lsa = NULL,
    };
    return eq_push(&eng->eq, &event);
}

void engine_dump_stats(engine_t *eng, FILE *out)
{
    if (!eng || !out) return;

    fprintf(out, "\n=== LSDB Engine Statistics ===\n");

    char rid[IP_ADDR_STRLEN];
    u32_to_ip(eng->config.local_router_id, rid, sizeof(rid));
    fprintf(out, "Router ID:       %s\n", rid);
    fprintf(out, "Engine running:  %s\n", eng->running ? "yes" : "no");
    fprintf(out, "SPF delay:       %u ms\n", eng->config.spf_delay_ms);
    fprintf(out, "Aging interval:  %u s\n", eng->config.aging_interval_s);

    size_t count, installs, deletes, aged;
    lsdb_get_stats(eng->lsdb, &count, &installs, &deletes, &aged);
    fprintf(out, "\nLSDB:\n");
    fprintf(out, "  Current entries: %zu\n", count);
    fprintf(out, "  Total installs:  %zu\n", installs);
    fprintf(out, "  Total deletes:   %zu\n", deletes);
    fprintf(out, "  Aged out:        %zu\n", aged);

    fprintf(out, "\nEvent queue:\n");
    fprintf(out, "  Pending events:  %zu\n", eng->eq.count);

    spf_stats_t spf_stats;
    spf_get_stats(eng->spf, &spf_stats);
    fprintf(out, "\nSPF:\n");
    fprintf(out, "  Run count:       %u\n", spf_stats.run_count);
    fprintf(out, "  Last nodes:      %u\n", spf_stats.last_node_count);
    fprintf(out, "  Last duration:   %.3f ms\n", spf_stats.last_duration_ms);

    fprintf(out, "\nRouting table:   %zu routes\n", route_table_count(eng->rtable));
    fprintf(out, "=== End of Statistics ===\n\n");
}
