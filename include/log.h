/*
 * log.h - Logging infrastructure for LSDB Engine
 */

#ifndef LSDB_LOG_H
#define LSDB_LOG_H

#include <stdio.h>
#include <time.h>
#include <pthread.h>

typedef enum {
    LOG_LEVEL_DEBUG = 0,
    LOG_LEVEL_INFO,
    LOG_LEVEL_WARN,
    LOG_LEVEL_ERROR,
    LOG_LEVEL_NONE
} log_level_t;

void log_init(log_level_t level, FILE *output);
void log_set_level(log_level_t level);
void log_msg(log_level_t level, const char *module, const char *fmt, ...);

#define LOG_DEBUG(mod, ...) log_msg(LOG_LEVEL_DEBUG, mod, __VA_ARGS__)
#define LOG_INFO(mod, ...)  log_msg(LOG_LEVEL_INFO,  mod, __VA_ARGS__)
#define LOG_WARN(mod, ...)  log_msg(LOG_LEVEL_WARN,  mod, __VA_ARGS__)
#define LOG_ERROR(mod, ...) log_msg(LOG_LEVEL_ERROR, mod, __VA_ARGS__)

#endif /* LSDB_LOG_H */
