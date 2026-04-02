/*
 * log.c - Logging infrastructure
 */

#include "log.h"
#include <stdarg.h>
#include <string.h>

static log_level_t  g_log_level = LOG_LEVEL_INFO;
static FILE        *g_log_output = NULL;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

static const char *level_str[] = {
    "DEBUG", "INFO ", "WARN ", "ERROR"
};

void log_init(log_level_t level, FILE *output)
{
    g_log_level = level;
    g_log_output = output ? output : stderr;
}

void log_set_level(log_level_t level)
{
    g_log_level = level;
}

void log_msg(log_level_t level, const char *module, const char *fmt, ...)
{
    if (level < g_log_level || level >= LOG_LEVEL_NONE)
        return;

    if (!g_log_output)
        g_log_output = stderr;

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);

    pthread_mutex_lock(&g_log_mutex);

    fprintf(g_log_output, "%02d:%02d:%02d.%03ld [%s] [%-8s] ",
            tm.tm_hour, tm.tm_min, tm.tm_sec,
            ts.tv_nsec / 1000000,
            level_str[level],
            module);

    va_list args;
    va_start(args, fmt);
    vfprintf(g_log_output, fmt, args);
    va_end(args);

    fprintf(g_log_output, "\n");
    fflush(g_log_output);

    pthread_mutex_unlock(&g_log_mutex);
}
