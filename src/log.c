#define _GNU_SOURCE
#include "bdmute.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static log_level_t     g_level = LOG_INFO;
static char            g_title[TITLE_ID_LEN] = "-";

static const char *level_name(log_level_t level) {
    switch (level) {
    case LOG_ERROR: return "ERROR";
    case LOG_WARN:  return "WARN";
    case LOG_INFO:  return "INFO";
    case LOG_DEBUG: return "DEBUG";
    default:        return "INFO";
    }
}

static void rotate_if_needed(void) {
    struct stat st;
    int max_bytes;
    int keep;
    char src[MAX_PATH_LEN];
    char dst[MAX_PATH_LEN];
    int i;

    if (stat(LOG_PATH, &st) != 0)
        return;

    max_bytes = g_config.log_max_kb > 0 ? g_config.log_max_kb * 1024 : 256 * 1024;
    keep = g_config.log_keep_files > 0 ? g_config.log_keep_files : 3;
    if (st.st_size < max_bytes)
        return;

    for (i = keep; i >= 1; i--) {
        snprintf(dst, sizeof(dst), "%s.%d", LOG_PATH, i);
        if (i == keep) {
            unlink(dst);
            continue;
        }
        snprintf(src, sizeof(src), "%s.%d", LOG_PATH, i);
        snprintf(dst, sizeof(dst), "%s.%d", LOG_PATH, i + 1);
        rename(src, dst);
    }
    snprintf(dst, sizeof(dst), "%s.1", LOG_PATH);
    rename(LOG_PATH, dst);
}

int log_init(void) {
    config_ensure_dir();
    g_level = g_config.debug ? LOG_DEBUG : LOG_INFO;
    return 0;
}

void log_set_level(log_level_t level) {
    g_level = level;
}

void log_set_title(const char *title_id) {
    pthread_mutex_lock(&g_log_mutex);
    if (title_id && title_id[0]) {
        strncpy(g_title, title_id, sizeof(g_title) - 1);
        g_title[sizeof(g_title) - 1] = '\0';
    } else {
        strncpy(g_title, "-", sizeof(g_title));
    }
    pthread_mutex_unlock(&g_log_mutex);
}

void log_msg(log_level_t level, const char *fmt, ...) {
    time_t now;
    struct tm tm_buf;
    char timestamp[32];
    char line[512];
    char title[TITLE_ID_LEN];
    va_list ap;
    FILE *f;

    if (level > g_level)
        return;

    now = time(NULL);
    localtime_r(&now, &tm_buf);
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", &tm_buf);

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);

    pthread_mutex_lock(&g_log_mutex);
    strncpy(title, g_title, sizeof(title) - 1);
    title[sizeof(title) - 1] = '\0';
    rotate_if_needed();
    f = fopen(LOG_PATH, "a");
    if (f) {
        fprintf(f, "[%s] %-5s title=%s %s\n", timestamp, level_name(level), title, line);
        fclose(f);
    }
    pthread_mutex_unlock(&g_log_mutex);
}

void log_action(const char *action, const char *detail) {
    log_msg(LOG_INFO, "action=%s %s", action ? action : "-", detail ? detail : "");
    pthread_mutex_lock(&g_state_mutex);
    snprintf(g_runtime.last_action, sizeof(g_runtime.last_action), "%s %s",
             action ? action : "-", detail ? detail : "");
    pthread_mutex_unlock(&g_state_mutex);
}
