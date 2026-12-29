#define _GNU_SOURCE
#include "bdmute.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void trim(char *s) {
    char *p = s;
    size_t len;

    while (*p == ' ' || *p == '\t')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
                       s[len - 1] == ' '  || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
}

static int parse_bool(const char *v, int fallback) {
    if (!v || !v[0])
        return fallback;
    if (!strcasecmp(v, "1") || !strcasecmp(v, "true") ||
        !strcasecmp(v, "yes") || !strcasecmp(v, "on"))
        return 1;
    if (!strcasecmp(v, "0") || !strcasecmp(v, "false") ||
        !strcasecmp(v, "no") || !strcasecmp(v, "off"))
        return 0;
    return fallback;
}

static int parse_int(const char *v, int fallback, int min, int max) {
    char *end = NULL;
    long n;

    if (!v || !v[0])
        return fallback;
    n = strtol(v, &end, 10);
    if (end == v)
        return fallback;
    if (n < min)
        n = min;
    if (n > max)
        n = max;
    return (int)n;
}

int title_is_game_id(const char *title_id) {
    if (!title_id || strlen(title_id) < 4)
        return 0;
    return (!strncmp(title_id, "PPSA", 4) || !strncmp(title_id, "CUSA", 4));
}

int title_list_contains(const title_list_t *list, const char *title_id) {
    int i;

    if (!list || !title_id || !title_id[0])
        return 0;
    for (i = 0; i < list->count; i++) {
        if (strcasecmp(list->ids[i], title_id) == 0)
            return 1;
    }
    return 0;
}

static void title_list_add(title_list_t *list, const char *id) {
    char tmp[TITLE_ID_LEN];
    size_t i;

    if (!list || !id || !id[0] || list->count >= MAX_TITLE_LIST)
        return;
    copy_trunc(tmp, sizeof(tmp), id);
    for (i = 0; tmp[i]; i++)
        tmp[i] = (char)toupper((unsigned char)tmp[i]);
    if (title_list_contains(list, tmp))
        return;
    copy_trunc(list->ids[list->count], TITLE_ID_LEN, tmp);
    list->count++;
}

void config_defaults(config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->auto_mute = 1;
    cfg->delay_after_game_start_sec = 15;
    cfg->idle_timer_sec = 0;
    cfg->restore_debounce_sec = 2;
    cfg->never_mute_if_disc = 0;
    cfg->allow_mute_with_disc = 1;
    cfg->disc_guard = DISC_GUARD_OFF;
    cfg->whitelist_mode = 0;
    cfg->silent = 0;
    cfg->debug = 0;
    cfg->boot_mute = 0;
    cfg->keep_off_when_idle = 0;
    cfg->log_max_kb = 256;
    cfg->log_keep_files = 3;
    cfg->tcp_enable = 1;
    cfg->tcp_port = DEFAULT_TCP_PORT;
    copy_trunc(cfg->tcp_bind, sizeof(cfg->tcp_bind), "0.0.0.0");
    cfg->http_enable = 0;
    cfg->http_port = DEFAULT_HTTP_PORT;
    copy_trunc(cfg->http_bind, sizeof(cfg->http_bind), "0.0.0.0");
    cfg->poll_interval_sec = 1;
}

int config_ensure_dir(void) {
    if (mkdir("/data", 0777) != 0 && errno != EEXIST) {
        /* /data should already exist on a jailbroken console */
    }
    if (mkdir(DATA_DIR, 0777) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

static void write_default_config(void) {
    FILE *f = fopen(CONFIG_PATH, "w");
    if (!f)
        return;
    fprintf(f,
            "# PS5 BD-Mute v%s configuration\n"
            "# Lines starting with # or ; are comments.\n"
            "# Title IDs go under [blacklist] or [whitelist], one per line.\n"
            "\n"
            "[general]\n"
            "auto_mute = 1\n"
            "delay_after_game_start_sec = 15\n"
            "idle_timer_sec = 0\n"
            "restore_debounce_sec = 2\n"
            "disc_guard = off\n"
            "# disc_guard=off is the default and matches v1: mute after the delay\n"
            "# even when a disc game is running. Use title or strict only for a\n"
            "# game that keeps reading the disc. A blacklist entry does the same.\n"
            "whitelist_mode = 0\n"
            "boot_mute = 0\n"
            "keep_off_when_idle = 0\n"
            "poll_interval_sec = 1\n"
            "\n"
            "[notify]\n"
            "silent = 0\n"
            "\n"
            "[log]\n"
            "debug = 0\n"
            "max_kb = 256\n"
            "keep_files = 3\n"
            "\n"
            "[network]\n"
            "tcp_enable = 1\n"
            "tcp_port = 9033\n"
            "tcp_bind = 0.0.0.0\n"
            "http_enable = 0\n"
            "http_port = 9034\n"
            "http_bind = 0.0.0.0\n"
            "\n"
            "[blacklist]\n"
            "# CUSA12345\n"
            "\n"
            "[whitelist]\n"
            "# PPSA67890\n",
            BD_MUTE_VERSION);
    fclose(f);
}

static void load_legacy_exclude(title_list_t *blacklist) {
    FILE *f = fopen(LEGACY_EXCLUDE_PATH, "r");
    char line[64];

    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        trim(line);
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';')
            continue;
        title_list_add(blacklist, line);
    }
    fclose(f);
}

static void apply_kv(config_t *cfg, const char *section, const char *key, const char *val) {
    if (!strcasecmp(section, "general") || section[0] == '\0') {
        if (!strcasecmp(key, "auto_mute"))
            cfg->auto_mute = parse_bool(val, cfg->auto_mute);
        else if (!strcasecmp(key, "delay_after_game_start_sec"))
            cfg->delay_after_game_start_sec = parse_int(val, cfg->delay_after_game_start_sec, 0, 600);
        else if (!strcasecmp(key, "idle_timer_sec"))
            cfg->idle_timer_sec = parse_int(val, cfg->idle_timer_sec, 0, 86400);
        else if (!strcasecmp(key, "restore_debounce_sec"))
            cfg->restore_debounce_sec = parse_int(val, cfg->restore_debounce_sec, 0, 60);
        else if (!strcasecmp(key, "never_mute_if_disc"))
            cfg->never_mute_if_disc = parse_bool(val, cfg->never_mute_if_disc);
        else if (!strcasecmp(key, "allow_mute_with_disc"))
            cfg->allow_mute_with_disc = parse_bool(val, cfg->allow_mute_with_disc);
        else if (!strcasecmp(key, "disc_guard")) {
            if (!strcasecmp(val, "off") || !strcasecmp(val, "0"))
                cfg->disc_guard = DISC_GUARD_OFF;
            else if (!strcasecmp(val, "strict"))
                cfg->disc_guard = DISC_GUARD_STRICT;
            else
                cfg->disc_guard = DISC_GUARD_TITLE;
        }
        else if (!strcasecmp(key, "whitelist_mode"))
            cfg->whitelist_mode = parse_bool(val, cfg->whitelist_mode);
        else if (!strcasecmp(key, "boot_mute"))
            cfg->boot_mute = parse_bool(val, cfg->boot_mute);
        else if (!strcasecmp(key, "keep_off_when_idle"))
            cfg->keep_off_when_idle = parse_bool(val, cfg->keep_off_when_idle);
        else if (!strcasecmp(key, "poll_interval_sec"))
            cfg->poll_interval_sec = parse_int(val, cfg->poll_interval_sec, 1, 30);
    } else if (!strcasecmp(section, "notify")) {
        if (!strcasecmp(key, "silent"))
            cfg->silent = parse_bool(val, cfg->silent);
    } else if (!strcasecmp(section, "log")) {
        if (!strcasecmp(key, "debug"))
            cfg->debug = parse_bool(val, cfg->debug);
        else if (!strcasecmp(key, "max_kb"))
            cfg->log_max_kb = parse_int(val, cfg->log_max_kb, 32, 4096);
        else if (!strcasecmp(key, "keep_files"))
            cfg->log_keep_files = parse_int(val, cfg->log_keep_files, 1, 10);
    } else if (!strcasecmp(section, "network")) {
        if (!strcasecmp(key, "tcp_enable"))
            cfg->tcp_enable = parse_bool(val, cfg->tcp_enable);
        else if (!strcasecmp(key, "tcp_port"))
            cfg->tcp_port = parse_int(val, cfg->tcp_port, 1, 65535);
        else if (!strcasecmp(key, "tcp_bind")) {
            copy_trunc(cfg->tcp_bind, sizeof(cfg->tcp_bind), val);
        } else if (!strcasecmp(key, "http_enable"))
            cfg->http_enable = parse_bool(val, cfg->http_enable);
        else if (!strcasecmp(key, "http_port"))
            cfg->http_port = parse_int(val, cfg->http_port, 1, 65535);
        else if (!strcasecmp(key, "http_bind")) {
            copy_trunc(cfg->http_bind, sizeof(cfg->http_bind), val);
        }
    }
}

int config_load(config_t *cfg) {
    FILE *f;
    char line[256];
    char section[32] = "";
    int wrote_default = 0;

    config_defaults(cfg);
    config_ensure_dir();

    f = fopen(CONFIG_PATH, "r");
    if (!f) {
        write_default_config();
        wrote_default = 1;
        f = fopen(CONFIG_PATH, "r");
    }

    if (f) {
        while (fgets(line, sizeof(line), f)) {
            char *eq;
            char *key;
            char *val;

            trim(line);
            if (line[0] == '\0' || line[0] == '#' || line[0] == ';')
                continue;
            if (line[0] == '[') {
                char *end = strchr(line, ']');
                if (end) {
                    *end = '\0';
                    copy_trunc(section, sizeof(section), line + 1);
                }
                continue;
            }
            if (!strcasecmp(section, "blacklist")) {
                title_list_add(&cfg->blacklist, line);
                continue;
            }
            if (!strcasecmp(section, "whitelist")) {
                title_list_add(&cfg->whitelist, line);
                continue;
            }
            eq = strchr(line, '=');
            if (!eq)
                continue;
            *eq = '\0';
            key = line;
            val = eq + 1;
            trim(key);
            trim(val);
            apply_kv(cfg, section, key, val);
        }
        fclose(f);
    }

    load_legacy_exclude(&cfg->blacklist);

    if (access(LEGACY_ENABLE_PATH, F_OK) == 0) {
        cfg->boot_mute = 1;
        cfg->keep_off_when_idle = 1;
    }

    /* Missing disc_guard keeps the v1 default: mute even if a disc is in.
     * title/strict apply only when the config sets disc_guard explicitly. */
    (void)wrote_default;
    return 0;
}
