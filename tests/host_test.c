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
    expect(cfg.never_mute_if_disc == 1, "default disc guard");
    expect(cfg.allow_mute_with_disc == 0, "default disc override off");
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
