/*
 * PS5 BD-Mute Daemon v2
 * Author: Akut0
 *
 * Powers the Blu-ray drive down while a digital game is running, and
 * restores power on game exit, disc insert, rest mode, and daemon stop.
 */
#define _GNU_SOURCE
#include "bdmute.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

volatile sig_atomic_t g_running = 1;
pthread_mutex_t       g_state_mutex = PTHREAD_MUTEX_INITIALIZER;
config_t              g_config;
runtime_t             g_runtime;

static volatile sig_atomic_t g_crash_restore = 0;

static void handle_stop(int sig) {
    (void)sig;
    g_running = 0;
}

static void handle_crash(int sig) {
    if (!g_crash_restore) {
        g_crash_restore = 1;
        bd_restore_on_best_effort();
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

static void install_signals(void) {
    signal(SIGINT, handle_stop);
    signal(SIGTERM, handle_stop);
    signal(SIGHUP, handle_stop);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGSEGV, handle_crash);
    signal(SIGABRT, handle_crash);
    signal(SIGBUS, handle_crash);
    signal(SIGILL, handle_crash);
}

static int title_allowed_to_mute(const char *title_id) {
    if (!title_id || !title_id[0])
        return 0;
    if (title_list_contains(&g_config.blacklist, title_id))
        return 0;
    if (g_config.whitelist_mode || g_config.whitelist.count > 0) {
        if (!title_list_contains(&g_config.whitelist, title_id))
            return 0;
    }
    return 1;
}

static int disc_blocks_mute(disc_state_t disc) {
    if (g_config.allow_mute_with_disc)
        return 0;
    if (!g_config.never_mute_if_disc)
        return 0;
    return disc != DISC_ABSENT;
}

static void set_runtime_observe(int game, const char *title, disc_state_t disc) {
    pthread_mutex_lock(&g_state_mutex);
    g_runtime.game_running = game;
    g_runtime.disc_state = disc;
    if (title && title[0]) {
        copy_trunc(g_runtime.title_id, sizeof(g_runtime.title_id), title);
    } else {
        g_runtime.title_id[0] = '\0';
    }
    pthread_mutex_unlock(&g_state_mutex);
    log_set_title(title);
}

int main(void) {
    uint32_t fw;
    char fw_str[16];
    char start_msg[192];
    time_t game_seen_at = 0;
    time_t idle_since = 0;
    time_t no_game_since = 0;
    int last_game = 0;
    disc_state_t last_disc = DISC_UNKNOWN;

    memset(&g_runtime, 0, sizeof(g_runtime));
    g_runtime.bd_state = BD_UNKNOWN;
    g_runtime.disc_state = DISC_UNKNOWN;
    g_runtime.started_at = time(NULL);

    install_signals();
    config_load(&g_config);
    log_init();

    if (daemon_lock_acquire() != 0) {
        notify_toast("BD-Mute: already running");
        return 1;
    }

    fw = platform_read_firmware();
    g_runtime.firmware_raw = fw;
    if (!platform_firmware_supported(fw, fw_str, sizeof(fw_str))) {
        snprintf(start_msg, sizeof(start_msg),
                 "BD-Mute: unsupported firmware %s (raw=0x%08x). Exiting.",
                 fw_str, fw);
        log_msg(LOG_ERROR, "%s", start_msg);
        notify_toast(start_msg);
        daemon_lock_release();
        return 1;
    }
    copy_trunc(g_runtime.firmware, sizeof(g_runtime.firmware), fw_str);
    log_msg(LOG_INFO, "firmware %s raw=0x%08x sdk=%s",
            fw_str, fw, BD_MUTE_SDK_LABEL);

    if (platform_init() != 0) {
        notify_toast("BD-Mute: libkernel symbols missing, exiting");
        daemon_lock_release();
        return 1;
    }

    g_runtime.auto_enabled = g_config.auto_mute;
    if (rest_watch_init() == 0)
        g_runtime.rest_watch_ok = 1;

    {
        uint8_t raw = 0;
        bd_state_t cur = BD_UNKNOWN;
        if (bd_get_power_raw(&raw) == 0) {
            cur = raw ? BD_ON : BD_OFF;
            log_msg(LOG_INFO, "startup BD getter raw=%u interpreted=%s; state machine starts unknown until first command",
                    (unsigned)raw, bd_state_name(cur));
        } else {
            log_msg(LOG_INFO, "startup BD getter unavailable");
        }
        (void)cur;
    }

    if (g_config.boot_mute) {
        disc_state_t disc = disc_probe(NULL, 0);
        if (disc == DISC_ABSENT) {
            bd_set_power(0);
            g_runtime.force_off = g_config.keep_off_when_idle;
            notify_toast("BD-Mute: boot mute, drive off");
        } else {
            log_msg(LOG_WARN, "boot mute skipped because a disc is present or unknown");
            bd_set_power(1);
        }
    }

    snprintf(start_msg, sizeof(start_msg),
             "BD-Mute v%s started on firmware %s", BD_MUTE_VERSION, fw_str);
    notify_toast(start_msg);
    log_msg(LOG_INFO, "config delay=%ds idle_timer=%ds disc_guard=%d whitelist_mode=%d silent=%d",
            g_config.delay_after_game_start_sec, g_config.idle_timer_sec,
            g_config.never_mute_if_disc, g_config.whitelist_mode, g_config.silent);

    net_start();

    while (g_running) {
        char title[TITLE_ID_LEN];
        char seen[256];
        char disc_title[TITLE_ID_LEN];
        char disc_method[96];
        int is_game;
        disc_state_t disc;
        int auto_on;
        int paused;
        int force_off;
        int force_on;
        bd_state_t bd;
        time_t now = time(NULL);
        int want_off = 0;
        int want_on = 0;
        const char *reason = NULL;

        if (rest_is_suspending()) {
            log_action("REST", "suspend/rest detected, restoring drive");
            bd_set_power(1);
            pthread_mutex_lock(&g_state_mutex);
            g_runtime.force_off = 0;
            pthread_mutex_unlock(&g_state_mutex);
            sleep(g_config.poll_interval_sec);
            continue;
        }

        is_game = game_detect(title, sizeof(title), seen, sizeof(seen));
        disc = disc_probe_detail(disc_title, sizeof(disc_title),
                                 disc_method, sizeof(disc_method));
        set_runtime_observe(is_game, is_game ? title : "", disc);

        if (disc != last_disc) {
            log_msg(LOG_INFO, "disc state %s method=%s title=%s",
                    disc_state_name(disc), disc_method,
                    disc_title[0] ? disc_title : "-");
            last_disc = disc;
        }
        if (is_game != last_game) {
            log_msg(LOG_INFO, "game %s title=%s seen=%s",
                    is_game ? "started" : "stopped",
                    title[0] ? title : "-",
                    seen[0] ? seen : "-");
        }

        pthread_mutex_lock(&g_state_mutex);
        auto_on = g_runtime.auto_enabled;
        paused = g_runtime.paused;
        force_off = g_runtime.force_off;
        force_on = g_runtime.force_on;
        bd = g_runtime.bd_state;
        pthread_mutex_unlock(&g_state_mutex);

        /* Disc insert or unknown disc while muted: restore immediately. */
        if (disc_blocks_mute(disc) && bd == BD_OFF) {
            want_on = 1;
            reason = "disc present or unknown, drive restored";
        }

        if (force_on) {
            want_on = 1;
            reason = "manual force on";
        } else if (force_off && !disc_blocks_mute(disc)) {
            want_off = 1;
            reason = "manual/boot force off";
        } else if (!auto_on || paused) {
            if (bd == BD_OFF && !force_off) {
                want_on = 1;
                reason = paused ? "paused" : "auto-mute disabled";
            } else {
                reason = paused ? "paused, drive left as-is" : "auto-mute disabled, drive left as-is";
            }
        } else if (is_game) {
            idle_since = 0;
            no_game_since = 0;
            if (!last_game) {
                game_seen_at = now;
                log_msg(LOG_INFO, "delay start title=%s delay=%ds disc=%s method=%s",
                        title[0] ? title : "-",
                        g_config.delay_after_game_start_sec,
                        disc_state_name(disc), disc_method);
            }
            last_game = 1;

            if (disc_blocks_mute(disc)) {
                want_on = 1;
                reason = (disc == DISC_PRESENT) ?
                         "skip mute: disc present" :
                         "skip mute: disc state unknown";
            } else if (!title_allowed_to_mute(title)) {
                want_on = 1;
                reason = "skip mute: title excluded by whitelist/blacklist";
            } else if (disc_title[0] && title[0] &&
                       !strcasecmp(disc_title, title) &&
                       !g_config.allow_mute_with_disc) {
                want_on = 1;
                reason = "skip mute: running game matches inserted disc";
            } else if ((now - game_seen_at) < g_config.delay_after_game_start_sec) {
                reason = "skip mute: delay after game start";
                log_msg(LOG_INFO, "delay waiting title=%s elapsed=%lds of %ds",
                        title[0] ? title : "-",
                        (long)(now - game_seen_at),
                        g_config.delay_after_game_start_sec);
            } else {
                want_off = 1;
                reason = "delay expired, mute digital game";
                log_msg(LOG_INFO, "delay expired title=%s disc=%s method=%s",
                        title[0] ? title : "-", disc_state_name(disc), disc_method);
            }
        } else {
            last_game = 0;
            game_seen_at = 0;
            if (no_game_since == 0)
                no_game_since = now;
            if (idle_since == 0)
                idle_since = now;

            if (g_config.idle_timer_sec > 0 &&
                (now - idle_since) >= g_config.idle_timer_sec &&
                !disc_blocks_mute(disc)) {
                want_off = 1;
                reason = "idle timer elapsed";
            } else if (g_config.keep_off_when_idle && !disc_blocks_mute(disc)) {
                want_off = 1;
                reason = "keep_off_when_idle";
            } else if ((now - no_game_since) >= g_config.restore_debounce_sec) {
                want_on = 1;
                reason = "no game running, drive restored";
            }
        }

        log_msg(LOG_INFO,
                "decision game=%d title=%s disc=%s method=%s commanded=%s getter=%s/%u auto=%d paused=%d want_off=%d want_on=%d reason=%s",
                is_game,
                title[0] ? title : "-",
                disc_state_name(disc),
                disc_method,
                bd_state_name(bd),
                g_runtime.bd_getter_ok ? bd_state_name(g_runtime.bd_getter) : "n/a",
                (unsigned)g_runtime.bd_getter_raw,
                auto_on, paused, want_off, want_on,
                reason ? reason : "-");

        if (want_on && bd != BD_ON) {
            if (bd_set_power(1) == 0) {
                notify_toast("BD-Mute: drive ON");
                log_action("RESTORE", reason ? reason : "drive on");
            }
        } else if (want_off && bd != BD_OFF) {
            int rc = bd_set_power(0);
            log_msg(LOG_INFO, "mute call title=%s rc=%d", title[0] ? title : "-", rc);
            if (rc == 0) {
                notify_toast("BD-Mute: drive OFF");
                log_action("MUTE", reason ? reason : "drive off");
            } else {
                notify_toast("BD-Mute: mute failed");
            }
        } else if (!want_off && !want_on && reason && is_game) {
            static char last_skip[128];
            if (strcmp(last_skip, reason) != 0) {
                char toast[160];
                copy_trunc(last_skip, sizeof(last_skip), reason);
                snprintf(toast, sizeof(toast), "BD-Mute: %s", reason);
                notify_toast(toast);
            }
        }

        if (force_on && (bd == BD_ON || want_on)) {
            pthread_mutex_lock(&g_state_mutex);
            if (g_runtime.bd_state == BD_ON)
                g_runtime.force_on = 0;
            pthread_mutex_unlock(&g_state_mutex);
        }
        if (force_off && g_runtime.bd_state == BD_OFF && !g_config.keep_off_when_idle) {
            /* leave boot keep-off alone; manual force_off clears on BD_ON */
        }

        last_game = is_game;
        sleep((unsigned)g_config.poll_interval_sec);
    }

    log_msg(LOG_INFO, "shutting down, restoring drive power");
    bd_set_power(1);
    notify_toast("BD-Mute: stopped, drive ON");
    net_stop();
    platform_shutdown();
    daemon_lock_release();
    return 0;
}
