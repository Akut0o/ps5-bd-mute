#include "../src/bdmute.h"

#include <stdio.h>
#include <string.h>

pthread_mutex_t g_state_mutex = PTHREAD_MUTEX_INITIALIZER;
config_t g_config;
runtime_t g_runtime;
volatile sig_atomic_t g_running = 1;

static int failures = 0;

static void expect(int cond, const char *msg) {
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        failures++;
    }
}

int main(void) {
    config_t cfg;

    config_defaults(&cfg);
    expect(cfg.auto_mute == 1, "default auto_mute");
    expect(cfg.disc_guard == DISC_GUARD_OFF, "default disc_guard is off, like v1");
    expect(cfg.allow_mute_with_disc == 1, "default allows mute with a disc");

    {
        disc_info_t disc;
        memset(&disc, 0, sizeof(disc));
        disc.state = DISC_PRESENT;
        disc.media_confirmed = 0;
        copy_trunc(disc.title, sizeof(disc.title), "CUSA00001");
        expect(!disc_guard_blocks(DISC_GUARD_TITLE, &disc, "PPSA07925"),
               "title guard allows a different installed game");
        expect(disc_guard_blocks(DISC_GUARD_TITLE, &disc, "CUSA00001"),
               "title guard blocks the disc game");
        expect(disc_guard_blocks(DISC_GUARD_STRICT, &disc, "PPSA07925"),
               "strict guard blocks any present disc");
        expect(!disc_guard_blocks(DISC_GUARD_OFF, &disc, "CUSA00001"),
               "off guard never blocks");
        disc.title[0] = '\0';
        disc.media_confirmed = 1;
        expect(disc_guard_blocks(DISC_GUARD_TITLE, &disc, "PPSA07925"),
               "title guard blocks an unidentified confirmed disc");
        disc.media_confirmed = 0;
        disc.state = DISC_PRESENT;
        expect(!disc_guard_blocks(DISC_GUARD_TITLE, &disc, "PPSA07925"),
               "title guard ignores unidentified mount files");
    }
    expect(cfg.http_enable == 0, "HTTP off by default");
    expect(cfg.tcp_port == 9033, "legacy TCP port");
    expect(cfg.http_port == 9034, "HTTP port");
    expect(cfg.delay_after_game_start_sec == 15, "default delay");
    expect(cfg.idle_timer_sec == 0, "idle timer off by default");

    expect(title_is_game_id("PPSA01234"), "PPSA is a game id");
    expect(title_is_game_id("CUSA12345"), "CUSA is a game id");
    expect(!title_is_game_id("NPXS40087"), "system apps are not games");

    if (failures) {
        fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    puts("host-test: ok");
    return 0;
}
