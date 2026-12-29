/*
 * PS5 BD-Mute daemon — shared types and constants.
 * Author: Akut0
 */
#ifndef BDMUTE_H
#define BDMUTE_H

#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define BD_MUTE_VERSION          "2.0.2"
#define BD_MUTE_SDK_COMMIT       "ca939c8d983adfce23df9d58d803695452424e3b"
#define BD_MUTE_SDK_LABEL        "ps5-payload-sdk master ca939c8 (post-v0.50, 14.42 offsets)"

#define DATA_DIR                 "/data/bd-mute"
#define CONFIG_PATH              "/data/bd-mute/config.ini"
#define LOG_PATH                 "/data/bd-mute/bd-mute.log"
#define LOCK_PATH                "/data/bd-mute/bd-mute.lock"
#define PID_PATH                 "/data/bd-mute/bd-mute.pid"

/* v1.1.1 paths, still honoured when present */
#define LEGACY_LOG_PATH          "/data/bd_mute.log"
#define LEGACY_ENABLE_PATH       "/data/bd_mute_enabled"
#define LEGACY_EXCLUDE_PATH      "/data/bd_mute_exclude.txt"

#define TITLE_ID_LEN             16
#define MAX_TITLE_LIST           128
#define MAX_PATH_LEN             256

#define DEFAULT_TCP_PORT         9033
#define DEFAULT_HTTP_PORT        9034

typedef enum {
    LOG_ERROR = 0,
    LOG_WARN  = 1,
    LOG_INFO  = 2,
    LOG_DEBUG = 3
} log_level_t;

typedef enum {
    DISC_ABSENT  = 0,
    DISC_PRESENT = 1,
    DISC_UNKNOWN = 2
} disc_state_t;

typedef enum {
    DISC_GUARD_OFF    = 0,
    DISC_GUARD_TITLE  = 1,
    DISC_GUARD_STRICT = 2
} disc_guard_t;

typedef struct {
    disc_state_t state;
    int          media_confirmed; /* 1 if /dev/cd0 reported media */
    char         title[TITLE_ID_LEN];
    char         method[96];
} disc_info_t;

typedef enum {
    BD_UNKNOWN = -1,
    BD_ON      = 0,
    BD_OFF     = 1
} bd_state_t;

typedef struct {
    char ids[MAX_TITLE_LIST][TITLE_ID_LEN];
    int  count;
} title_list_t;

typedef struct {
    int  auto_mute;
    int  delay_after_game_start_sec;
    int  idle_timer_sec;          /* 0 = disabled; home-screen spin-down */
    int  restore_debounce_sec;
    int  never_mute_if_disc;      /* legacy; mapped onto disc_guard */
    int  allow_mute_with_disc;    /* legacy; 1 maps to disc_guard=off */
    int  disc_guard;              /* DISC_GUARD_* ; default off, like v1 */
    int  whitelist_mode;          /* 1 = only mute titles in whitelist */
    int  silent;
    int  debug;
    int  boot_mute;               /* power drive off at start if no disc */
    int  keep_off_when_idle;      /* v1 force_off behaviour */
    int  log_max_kb;
    int  log_keep_files;
    int  tcp_enable;
    int  tcp_port;
    char tcp_bind[64];
    int  http_enable;
    int  http_port;
    char http_bind[64];
    int  poll_interval_sec;
    title_list_t blacklist;
    title_list_t whitelist;
} config_t;

typedef struct {
    uint32_t app_id;
    uint64_t unknown1;
    char     title_id[14];
    char     unknown2[0x3c];
} app_info_t;

typedef struct {
    char pad[45];
    char message[3075];
} notify_request_t;

/* Runtime snapshot shared with the network threads. */
typedef struct {
    int         auto_enabled;
    int         paused;
    int         force_off;
    int         force_on;
    bd_state_t  bd_state;       /* last successful command; state machine uses this */
    bd_state_t  bd_getter;      /* last getter reading, diagnostic only */
    uint8_t     bd_getter_raw;
    int         bd_getter_ok;
    disc_state_t disc_state;
    int         game_running;
    char        title_id[TITLE_ID_LEN];
    char        firmware[16];
    uint32_t    firmware_raw;
    int         rest_watch_ok;
    time_t      started_at;
    char        last_action[128];
} runtime_t;

extern volatile sig_atomic_t g_running;
extern pthread_mutex_t       g_state_mutex;
extern config_t              g_config;
extern runtime_t             g_runtime;

static inline void copy_trunc(char *dst, size_t dst_len, const char *src) {
    size_t i = 0;

    if (!dst || dst_len == 0)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    while (i + 1 < dst_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/* log.c */
int  log_init(void);
void log_set_level(log_level_t level);
void log_set_title(const char *title_id);
void log_msg(log_level_t level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
void log_action(const char *action, const char *detail);

/* config.c */
void config_defaults(config_t *cfg);
int  config_load(config_t *cfg);
int  config_ensure_dir(void);
int  title_list_contains(const title_list_t *list, const char *title_id);
int  title_is_game_id(const char *title_id);

/* platform.c */
int  platform_init(void);
void platform_shutdown(void);
int  platform_firmware_supported(uint32_t fw, char *out, size_t out_len);
uint32_t platform_read_firmware(void);
int  bd_set_power(int on);
int  bd_get_power(bd_state_t *out);
int  bd_get_power_raw(uint8_t *raw);
int  bd_restore_on_best_effort(void);
disc_state_t disc_probe(char *disc_title, size_t disc_title_len);
void disc_probe_info(disc_info_t *info);
int  disc_guard_blocks(int mode, const disc_info_t *disc, const char *running_title);
const char *disc_guard_name(int mode);
const char *disc_state_name(disc_state_t state);
const char *bd_state_name(bd_state_t state);
int  game_detect(char *title_out, size_t title_len, char *seen, size_t seen_len);
int  rest_watch_init(void);
int  rest_is_suspending(void);
void notify_toast(const char *msg);
int  daemon_lock_acquire(void);
void daemon_lock_release(void);

/* net.c */
int  net_start(void);
void net_stop(void);
void net_handle_command(const char *cmd, char *reply, size_t reply_len);

#endif /* BDMUTE_H */
