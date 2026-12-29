#define _GNU_SOURCE
#include "bdmute.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

static pthread_t g_net_thread;
static int       g_net_started = 0;
static int       g_tcp_fd = -1;
static int       g_http_fd = -1;

static int bind_listen(const char *bind_addr, int port) {
    int fd;
    int opt = 1;
    struct sockaddr_in addr;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (!bind_addr || !bind_addr[0] || !strcmp(bind_addr, "0.0.0.0"))
        addr.sin_addr.s_addr = INADDR_ANY;
    else if (inet_pton(AF_INET, bind_addr, &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 4) < 0) {
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, O_NONBLOCK);
    return fd;
}

static void set_client_timeout(int fd) {
    struct timeval tv;
    tv.tv_sec = 2;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static void build_status_text(char *buf, size_t len) {
    runtime_t snap;
    config_t cfg;

    pthread_mutex_lock(&g_state_mutex);
    snap = g_runtime;
    cfg = g_config;
    pthread_mutex_unlock(&g_state_mutex);

    snprintf(buf, len,
             "BD-Mute v%s | fw=%s | auto=%s | paused=%s | BD=%s | disc=%s | "
             "game=%s | title=%s | force_off=%s | http=%s | silent=%s",
             BD_MUTE_VERSION,
             snap.firmware[0] ? snap.firmware : "?",
             snap.auto_enabled ? "ON" : "OFF",
             snap.paused ? "yes" : "no",
             snap.bd_state == BD_OFF ? "OFF" : (snap.bd_state == BD_ON ? "ON" : "unknown"),
             snap.disc_state == DISC_PRESENT ? "present" :
             (snap.disc_state == DISC_UNKNOWN ? "unknown" : "absent"),
             snap.game_running ? "yes" : "no",
             snap.title_id[0] ? snap.title_id : "-",
             snap.force_off ? "yes" : "no",
             cfg.http_enable ? "on" : "off",
             cfg.silent ? "yes" : "no");
}

static void build_status_json(char *buf, size_t len) {
    runtime_t snap;

    pthread_mutex_lock(&g_state_mutex);
    snap = g_runtime;
    pthread_mutex_unlock(&g_state_mutex);

    snprintf(buf, len,
             "{"
             "\"version\":\"%s\","
             "\"firmware\":\"%s\","
             "\"active\":%s,"
             "\"paused\":%s,"
             "\"title_id\":\"%s\","
             "\"game_running\":%s,"
             "\"drive\":\"%s\","
             "\"disc\":\"%s\","
             "\"last_action\":\"%s\""
             "}\n",
             BD_MUTE_VERSION,
             snap.firmware[0] ? snap.firmware : "",
             snap.auto_enabled ? "true" : "false",
             snap.paused ? "true" : "false",
             snap.title_id[0] ? snap.title_id : "",
             snap.game_running ? "true" : "false",
             snap.bd_state == BD_OFF ? "off" : (snap.bd_state == BD_ON ? "on" : "unknown"),
             snap.disc_state == DISC_PRESENT ? "present" :
             (snap.disc_state == DISC_UNKNOWN ? "unknown" : "absent"),
             snap.last_action);
}

void net_handle_command(const char *cmd, char *reply, size_t reply_len) {
    if (!cmd || !reply || reply_len == 0)
        return;
    reply[0] = '\0';

    if (!strcasecmp(cmd, "ENABLE") || !strcasecmp(cmd, "RESUME")) {
        pthread_mutex_lock(&g_state_mutex);
        g_runtime.auto_enabled = 1;
        g_runtime.paused = 0;
        pthread_mutex_unlock(&g_state_mutex);
        log_action("ENABLE", "auto-mute on");
        snprintf(reply, reply_len, "OK auto=ON\n");
    } else if (!strcasecmp(cmd, "DISABLE")) {
        pthread_mutex_lock(&g_state_mutex);
        g_runtime.auto_enabled = 0;
        g_runtime.force_off = 0;
        g_runtime.force_on = 1;
        pthread_mutex_unlock(&g_state_mutex);
        bd_set_power(1);
        log_action("DISABLE", "auto-mute off, drive forced on");
        snprintf(reply, reply_len, "OK auto=OFF\n");
    } else if (!strcasecmp(cmd, "PAUSE")) {
        pthread_mutex_lock(&g_state_mutex);
        g_runtime.paused = 1;
        pthread_mutex_unlock(&g_state_mutex);
        log_action("PAUSE", "auto-mute paused");
        snprintf(reply, reply_len, "OK paused=yes\n");
    } else if (!strcasecmp(cmd, "TOGGLE")) {
        int now;
        pthread_mutex_lock(&g_state_mutex);
        g_runtime.auto_enabled = !g_runtime.auto_enabled;
        now = g_runtime.auto_enabled;
        if (!now) {
            g_runtime.force_off = 0;
            g_runtime.force_on = 1;
        }
        pthread_mutex_unlock(&g_state_mutex);
        if (!now)
            bd_set_power(1);
        log_action("TOGGLE", now ? "auto-mute on" : "auto-mute off");
        snprintf(reply, reply_len, "OK auto=%s\n", now ? "ON" : "OFF");
    } else if (!strcasecmp(cmd, "STATUS")) {
        build_status_text(reply, reply_len);
        strncat(reply, "\n", reply_len - strlen(reply) - 1);
    } else if (!strcasecmp(cmd, "BD_ON") || !strcasecmp(cmd, "ON")) {
        pthread_mutex_lock(&g_state_mutex);
        g_runtime.force_off = 0;
        g_runtime.force_on = 1;
        pthread_mutex_unlock(&g_state_mutex);
        bd_set_power(1);
        snprintf(reply, reply_len, "OK BD=ON\n");
    } else if (!strcasecmp(cmd, "BD_OFF") || !strcasecmp(cmd, "OFF")) {
        disc_info_t disc;

        disc_probe_info(&disc);
        if (disc_guard_blocks(g_config.disc_guard, &disc, g_runtime.title_id)) {
            log_msg(LOG_WARN, "refusing BD_OFF disc=%s disc_title=%s method=%s guard=%s",
                    disc_state_name(disc.state),
                    disc.title[0] ? disc.title : "-",
                    disc.method,
                    disc_guard_name(g_config.disc_guard));
            snprintf(reply, reply_len, "ERR disc guard; drive left ON\n");
            return;
        }
        pthread_mutex_lock(&g_state_mutex);
        g_runtime.force_on = 0;
        g_runtime.force_off = 1;
        pthread_mutex_unlock(&g_state_mutex);
        bd_set_power(0);
        snprintf(reply, reply_len, "OK BD=OFF\n");
    } else if (!strcasecmp(cmd, "RELOAD")) {
        config_t fresh;
        config_load(&fresh);
        pthread_mutex_lock(&g_state_mutex);
        g_config = fresh;
        pthread_mutex_unlock(&g_state_mutex);
        log_set_level(fresh.debug ? LOG_DEBUG : LOG_INFO);
        log_action("RELOAD", "configuration reloaded");
        snprintf(reply, reply_len, "OK reloaded blacklist=%d whitelist=%d\n",
                 fresh.blacklist.count, fresh.whitelist.count);
    } else if (!strcasecmp(cmd, "QUIT") || !strcasecmp(cmd, "EXIT")) {
        log_action("QUIT", "shutdown requested");
        g_running = 0;
        snprintf(reply, reply_len, "OK quitting\n");
    } else {
        snprintf(reply, reply_len,
                 "ERR unknown. Commands: ENABLE|DISABLE|PAUSE|RESUME|TOGGLE|"
                 "STATUS|BD_ON|BD_OFF|RELOAD|QUIT\n");
    }
}

static void handle_tcp_client(int client_fd) {
    char buf[256];
    char reply[512];
    ssize_t n;
    ssize_t i;

    set_client_timeout(client_fd);
    memset(buf, 0, sizeof(buf));
    n = recv(client_fd, buf, sizeof(buf) - 1, 0);
    if (n > 0) {
        for (i = 0; i < n; i++) {
            if (buf[i] == '\r' || buf[i] == '\n') {
                buf[i] = '\0';
                break;
            }
        }
        if (buf[0]) {
            net_handle_command(buf, reply, sizeof(reply));
            send(client_fd, reply, strlen(reply), 0);
        }
    }
    close(client_fd);
}

static void http_reply(int fd, int code, const char *ctype, const char *body) {
    char hdr[256];
    const char *reason = (code == 200) ? "OK" : (code == 404 ? "Not Found" : "Bad Request");
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %zu\r\n"
                     "Connection: close\r\n"
                     "Access-Control-Allow-Origin: *\r\n"
                     "\r\n",
                     code, reason, ctype, strlen(body));
    send(fd, hdr, (size_t)n, 0);
    send(fd, body, strlen(body), 0);
}

static void handle_http_client(int client_fd) {
    char buf[1024];
    char body[768];
    char reply[256];
    ssize_t n;
    char method[8] = "";
    char path[128] = "";

    set_client_timeout(client_fd);
    memset(buf, 0, sizeof(buf));
    n = recv(client_fd, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        close(client_fd);
        return;
    }
    sscanf(buf, "%7s %127s", method, path);

    if (!strcmp(path, "/status") || !strcmp(path, "/")) {
        build_status_json(body, sizeof(body));
        http_reply(client_fd, 200, "application/json", body);
    } else if (!strcmp(path, "/pause")) {
        net_handle_command("PAUSE", reply, sizeof(reply));
        http_reply(client_fd, 200, "text/plain", reply);
    } else if (!strcmp(path, "/resume")) {
        net_handle_command("RESUME", reply, sizeof(reply));
        http_reply(client_fd, 200, "text/plain", reply);
    } else if (!strcmp(path, "/toggle")) {
        net_handle_command("TOGGLE", reply, sizeof(reply));
        http_reply(client_fd, 200, "text/plain", reply);
    } else if (!strcmp(path, "/bd/on") || !strcmp(path, "/on")) {
        net_handle_command("BD_ON", reply, sizeof(reply));
        http_reply(client_fd, 200, "text/plain", reply);
    } else if (!strcmp(path, "/bd/off") || !strcmp(path, "/off")) {
        net_handle_command("BD_OFF", reply, sizeof(reply));
        http_reply(client_fd, 200, "text/plain", reply);
    } else if (!strcmp(path, "/reload")) {
        net_handle_command("RELOAD", reply, sizeof(reply));
        http_reply(client_fd, 200, "text/plain", reply);
    } else {
        http_reply(client_fd, 404, "text/plain", "not found\n");
    }
    close(client_fd);
}

static void *net_thread(void *arg) {
    (void)arg;

    while (g_running) {
        fd_set rfds;
        struct timeval tv;
        int maxfd = -1;
        int rc;

        FD_ZERO(&rfds);
        if (g_tcp_fd >= 0) {
            FD_SET(g_tcp_fd, &rfds);
            if (g_tcp_fd > maxfd)
                maxfd = g_tcp_fd;
        }
        if (g_http_fd >= 0) {
            FD_SET(g_http_fd, &rfds);
            if (g_http_fd > maxfd)
                maxfd = g_http_fd;
        }
        if (maxfd < 0)
            break;

        tv.tv_sec = 0;
        tv.tv_usec = 250000;
        rc = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (rc < 0) {
            if (errno == EINTR)
                continue;
            log_msg(LOG_ERROR, "select() failed errno=%d", errno);
            break;
        }
        if (rc == 0)
            continue;
        if (g_tcp_fd >= 0 && FD_ISSET(g_tcp_fd, &rfds)) {
            int cfd = accept(g_tcp_fd, NULL, NULL);
            if (cfd >= 0)
                handle_tcp_client(cfd);
        }
        if (g_http_fd >= 0 && FD_ISSET(g_http_fd, &rfds)) {
            int cfd = accept(g_http_fd, NULL, NULL);
            if (cfd >= 0)
                handle_http_client(cfd);
        }
    }
    log_msg(LOG_INFO, "network thread stopped");
    return NULL;
}

int net_start(void) {
    if (g_config.tcp_enable) {
        g_tcp_fd = bind_listen(g_config.tcp_bind, g_config.tcp_port);
        if (g_tcp_fd < 0)
            log_msg(LOG_ERROR, "TCP bind %s:%d failed errno=%d",
                    g_config.tcp_bind, g_config.tcp_port, errno);
        else
            log_msg(LOG_INFO, "TCP listening on %s:%d",
                    g_config.tcp_bind, g_config.tcp_port);
    }
    if (g_config.http_enable) {
        g_http_fd = bind_listen(g_config.http_bind, g_config.http_port);
        if (g_http_fd < 0)
            log_msg(LOG_ERROR, "HTTP bind %s:%d failed errno=%d",
                    g_config.http_bind, g_config.http_port, errno);
        else
            log_msg(LOG_INFO, "HTTP listening on %s:%d",
                    g_config.http_bind, g_config.http_port);
    }
    if (g_tcp_fd < 0 && g_http_fd < 0)
        return 0;
    if (pthread_create(&g_net_thread, NULL, net_thread, NULL) != 0) {
        log_msg(LOG_ERROR, "failed to start network thread");
        return -1;
    }
    g_net_started = 1;
    return 0;
}

void net_stop(void) {
    if (g_net_started) {
        pthread_join(g_net_thread, NULL);
        g_net_started = 0;
    }
    if (g_tcp_fd >= 0) {
        close(g_tcp_fd);
        g_tcp_fd = -1;
    }
    if (g_http_fd >= 0) {
        close(g_http_fd);
        g_http_fd = -1;
    }
}
