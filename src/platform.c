#define _GNU_SOURCE
#include "bdmute.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>

#include <ps5/kernel.h>
#include <sys/cdio.h>

#define SYSCTL_ENTRY_MIN_SIZE  76
#define SYSCTL_PID_OFFSET      72
#define MAX_SYSCTL_ENTRIES     512

typedef int (*bd_ctrl_fn)(int);
typedef int (*bd_get_fn)(uint8_t *);
typedef int (*appinfo_fn)(pid_t, app_info_t *);
typedef int (*notify_fn)(int, notify_request_t *, size_t, int);
typedef int (*swver_fn)(void *);
typedef int (*evf_open_fn)(intptr_t *, const char *);
typedef int (*evf_poll_fn)(intptr_t, uint64_t, unsigned, uint64_t *);
typedef int (*evf_close_fn)(intptr_t);

static void        *g_khandle = NULL;
static bd_ctrl_fn   g_bd_ctrl = NULL;
static bd_get_fn    g_bd_get = NULL;
static appinfo_fn   g_appinfo = NULL;
static notify_fn    g_notify = NULL;
static swver_fn     g_swver = NULL;
static evf_open_fn  g_evf_open = NULL;
static evf_poll_fn  g_evf_poll = NULL;
static evf_close_fn g_evf_close = NULL;
static intptr_t     g_evf_info = -1;
static intptr_t     g_evf_status = -1;
static int          g_lock_fd = -1;
static int          g_rest_seen_working = 0;

/* Firmware values the pinned SDK CRT knows (kernel_get_fw_version high 16 bits). */
static const uint32_t k_sdk_firmwares[] = {
    0x01000000, 0x01010000, 0x01020000, 0x01050000, 0x01100000, 0x01110000,
    0x01120000, 0x01130000, 0x01140000, 0x02000000, 0x02200000, 0x02250000,
    0x02260000, 0x02300000, 0x02500000, 0x02700000, 0x03000000, 0x03100000,
    0x03200000, 0x03210000, 0x04000000, 0x04020000, 0x04030000, 0x04500000,
    0x04510000, 0x05000000, 0x05020000, 0x05100000, 0x05500000, 0x06000000,
    0x06020000, 0x06500000, 0x07000000, 0x07010000, 0x07200000, 0x07400000,
    0x07600000, 0x07610000, 0x08000000, 0x08200000, 0x08400000, 0x08600000,
    0x09000000, 0x09050000, 0x09200000, 0x09400000, 0x09600000, 0x10000000,
    0x10010000, 0x10200000, 0x10400000, 0x10600000, 0x11000000, 0x11200000,
    0x11400000, 0x11600000, 0x12000000, 0x12020000, 0x12200000, 0x12400000,
    0x12600000, 0x12700000, 0x13000000, 0x13200000, 0x13400000, 0x13420000,
    0x13600000, 0x14000000, 0x14100000, 0x14200000, 0x14220000, 0x14230000,
    0x14400000, 0x14420000, 0
};

static void *resolve_sym(const char *name) {
    void *sym = dlsym(RTLD_DEFAULT, name);
    if (!sym && g_khandle)
        sym = dlsym(g_khandle, name);
    return sym;
}

int platform_init(void) {
    g_bd_ctrl = (bd_ctrl_fn)dlsym(RTLD_DEFAULT, "sceKernelIccControlBDPowerState");
    g_bd_get  = (bd_get_fn)dlsym(RTLD_DEFAULT, "sceKernelIccGetBDPowerState");
    g_appinfo = (appinfo_fn)dlsym(RTLD_DEFAULT, "sceKernelGetAppInfo");
    g_notify  = (notify_fn)dlsym(RTLD_DEFAULT, "sceKernelSendNotificationRequest");
    g_swver   = (swver_fn)dlsym(RTLD_DEFAULT, "sceKernelGetProsperoSystemSwVersion");
    g_evf_open  = (evf_open_fn)dlsym(RTLD_DEFAULT, "sceKernelOpenEventFlag");
    g_evf_poll  = (evf_poll_fn)dlsym(RTLD_DEFAULT, "sceKernelPollEventFlag");
    g_evf_close = (evf_close_fn)dlsym(RTLD_DEFAULT, "sceKernelCloseEventFlag");

    if (!g_bd_ctrl || !g_appinfo || !g_notify || !g_bd_get) {
        g_khandle = dlopen("libkernel.sprx", RTLD_LAZY);
        if (!g_khandle)
            g_khandle = dlopen("libkernel_web.sprx", RTLD_LAZY);
        if (!g_khandle)
            g_khandle = dlopen("libkernel_sys.sprx", RTLD_LAZY);
        if (!g_bd_ctrl)
            g_bd_ctrl = (bd_ctrl_fn)resolve_sym("sceKernelIccControlBDPowerState");
        if (!g_bd_get)
            g_bd_get = (bd_get_fn)resolve_sym("sceKernelIccGetBDPowerState");
        if (!g_appinfo)
            g_appinfo = (appinfo_fn)resolve_sym("sceKernelGetAppInfo");
        if (!g_notify)
            g_notify = (notify_fn)resolve_sym("sceKernelSendNotificationRequest");
        if (!g_swver)
            g_swver = (swver_fn)resolve_sym("sceKernelGetProsperoSystemSwVersion");
        if (!g_evf_open)
            g_evf_open = (evf_open_fn)resolve_sym("sceKernelOpenEventFlag");
        if (!g_evf_poll)
            g_evf_poll = (evf_poll_fn)resolve_sym("sceKernelPollEventFlag");
        if (!g_evf_close)
            g_evf_close = (evf_close_fn)resolve_sym("sceKernelCloseEventFlag");
    }

    if (!g_bd_ctrl || !g_appinfo) {
        log_msg(LOG_ERROR, "required libkernel symbols missing (bd=%p appinfo=%p)",
                (void *)g_bd_ctrl, (void *)g_appinfo);
        return -1;
    }
    if (!g_notify)
        log_msg(LOG_WARN, "sceKernelSendNotificationRequest missing; toasts disabled");
    return 0;
}

void platform_shutdown(void) {
    if (g_evf_close) {
        if (g_evf_info >= 0)
            g_evf_close(g_evf_info);
        if (g_evf_status >= 0)
            g_evf_close(g_evf_status);
    }
    g_evf_info = -1;
    g_evf_status = -1;
    if (g_khandle) {
        dlclose(g_khandle);
        g_khandle = NULL;
    }
}

uint32_t platform_read_firmware(void) {
    uint32_t fw = kernel_get_fw_version();
    uint8_t buf[0x28];

    if (fw != 0)
        return fw;
    if (!g_swver)
        return 0;
    memset(buf, 0, sizeof(buf));
    *((uint32_t *)buf) = sizeof(buf);
    if (g_swver(buf) != 0)
        return 0;
    return *(uint32_t *)&buf[0x24];
}

int platform_firmware_supported(uint32_t fw, char *out, size_t out_len) {
    uint32_t key = fw & 0xffff0000;
    size_t i;
    unsigned major = (fw >> 24) & 0xff;
    unsigned minor = (fw >> 16) & 0xff;

    if (out && out_len)
        snprintf(out, out_len, "%x.%02x", major, minor);

    if (fw == 0)
        return 0;
    for (i = 0; k_sdk_firmwares[i]; i++) {
        if (k_sdk_firmwares[i] == key)
            return 1;
    }
    return 0;
}

const char *bd_state_name(bd_state_t state) {
    if (state == BD_ON)
        return "on";
    if (state == BD_OFF)
        return "off";
    return "unknown";
}

const char *disc_state_name(disc_state_t state) {
    if (state == DISC_PRESENT)
        return "present";
    if (state == DISC_ABSENT)
        return "absent";
    return "unknown";
}

int bd_get_power_raw(uint8_t *raw) {
    uint8_t st = 0;
    int rc;

    if (!g_bd_get)
        return -1;
    rc = g_bd_get(&st);
    if (rc != 0) {
        log_msg(LOG_INFO, "sceKernelIccGetBDPowerState failed rc=%d", rc);
        return -1;
    }
    if (raw)
        *raw = st;
    return 0;
}

int bd_get_power(bd_state_t *out) {
    uint8_t st = 0;

    if (bd_get_power_raw(&st) != 0)
        return -1;
    /* Homebrew convention used by ps5-hwinfo: 0 = off, non-zero = on.
     * The state machine does not trust this getter; v1 never read it. */
    if (out)
        *out = st ? BD_ON : BD_OFF;
    pthread_mutex_lock(&g_state_mutex);
    g_runtime.bd_getter_raw = st;
    g_runtime.bd_getter = st ? BD_ON : BD_OFF;
    g_runtime.bd_getter_ok = 1;
    pthread_mutex_unlock(&g_state_mutex);
    return 0;
}

int bd_set_power(int on) {
    int ret;
    bd_state_t actual = BD_UNKNOWN;

    if (!g_bd_ctrl)
        return -1;
    ret = g_bd_ctrl(on ? 1 : 0);
    log_msg(LOG_INFO, "sceKernelIccControlBDPowerState(%d) rc=%d", on ? 1 : 0, ret);
    if (ret != 0) {
        log_msg(LOG_ERROR, "sceKernelIccControlBDPowerState(%d) failed code=%d",
                on ? 1 : 0, ret);
        return ret;
    }
    /* v1 treated a zero return as success and remembered the command.
     * Do not let the getter rewrite that command: a wrong polarity would
     * make the daemon believe the drive is already off and skip mute. */
    pthread_mutex_lock(&g_state_mutex);
    g_runtime.bd_state = on ? BD_ON : BD_OFF;
    pthread_mutex_unlock(&g_state_mutex);
    if (bd_get_power(&actual) == 0) {
        log_msg(LOG_INFO, "BD getter after set(%s): raw=%u interpreted=%s",
                on ? "ON" : "OFF",
                (unsigned)g_runtime.bd_getter_raw,
                bd_state_name(actual));
        if ((on && actual != BD_ON) || (!on && actual != BD_OFF)) {
            log_msg(LOG_WARN, "BD getter disagrees after set(%s); keeping commanded state",
                    on ? "ON" : "OFF");
        }
    } else {
        log_msg(LOG_INFO, "BD getter unavailable after set(%s)", on ? "ON" : "OFF");
    }
    log_action(on ? "BD_ON" : "BD_OFF", "drive power updated");
    return 0;
}

int bd_restore_on_best_effort(void) {
    if (!g_bd_ctrl)
        return -1;
    return g_bd_ctrl(1);
}

/* 1 = files present, 0 = directory readable and empty, -1 = not readable. */
static int mount_disc_status(void) {
    DIR *dir = opendir("/mnt/disc");
    struct dirent *ent;
    int has = 0;

    if (!dir)
        return -1;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.' &&
            (ent->d_name[1] == '\0' ||
             (ent->d_name[1] == '.' && ent->d_name[2] == '\0')))
            continue;
        has = 1;
        break;
    }
    closedir(dir);
    return has;
}

static int extract_title_id(const char *buf, size_t n, char *out, size_t out_len) {
    size_t i;

    if (!buf || !out || out_len < 10)
        return 0;
    for (i = 0; i + 9 <= n; i++) {
        if ((buf[i] == 'P' && buf[i + 1] == 'P' && buf[i + 2] == 'S' && buf[i + 3] == 'A') ||
            (buf[i] == 'C' && buf[i + 1] == 'U' && buf[i + 2] == 'S' && buf[i + 3] == 'A')) {
            size_t k = 0;
            while (k + 1 < out_len && i + k < n &&
                   ((buf[i + k] >= 'A' && buf[i + k] <= 'Z') ||
                    (buf[i + k] >= '0' && buf[i + k] <= '9'))) {
                out[k] = buf[i + k];
                k++;
            }
            out[k] = '\0';
            if (k >= 9)
                return 1;
        }
    }
    return 0;
}

static int read_title_from_file(const char *path, char *out, size_t out_len) {
    FILE *f = fopen(path, "r");
    char buf[4096];
    size_t n;

    if (!f)
        return 0;
    n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    return extract_title_id(buf, n, out, out_len);
}

static void read_disc_title(char *out, size_t out_len) {
    DIR *dir;
    struct dirent *ent;

    if (!out || out_len == 0)
        return;
    out[0] = '\0';

    if (read_title_from_file("/mnt/disc/bd/param.json", out, out_len))
        return;
    if (read_title_from_file("/mnt/disc/bd/param.sfo", out, out_len))
        return;
    if (read_title_from_file("/mnt/disc/sce_sys/param.sfo", out, out_len))
        return;

    dir = opendir("/mnt/disc/app");
    if (!dir)
        dir = opendir("/mnt/disc");
    if (!dir)
        return;
    while ((ent = readdir(dir)) != NULL) {
        if (title_is_game_id(ent->d_name) && strlen(ent->d_name) >= 9) {
            copy_trunc(out, out_len, ent->d_name);
            break;
        }
    }
    closedir(dir);
}

static void log_mnt_disc_names(void) {
    DIR *dir = opendir("/mnt/disc");
    struct dirent *ent;
    char names[192];
    int count = 0;

    names[0] = '\0';
    if (!dir) {
        log_msg(LOG_INFO, "/mnt/disc is not readable");
        return;
    }
    while ((ent = readdir(dir)) != NULL && count < 8) {
        if (ent->d_name[0] == '.')
            continue;
        if (names[0])
            strncat(names, ",", sizeof(names) - strlen(names) - 1);
        strncat(names, ent->d_name, sizeof(names) - strlen(names) - 1);
        count++;
    }
    closedir(dir);
    log_msg(LOG_INFO, "/mnt/disc entries: %s", names[0] ? names : "(empty)");
}

void disc_probe_info(disc_info_t *info) {
    int fd;
    int open_errno = 0;
    int ioctl_errno = 0;
    int mount_status;
    struct ioc_toc_header toc;
    bd_state_t commanded = BD_UNKNOWN;

    if (!info)
        return;
    memset(info, 0, sizeof(*info));
    info->state = DISC_UNKNOWN;
    copy_trunc(info->method, sizeof(info->method), "unset");

    mount_status = mount_disc_status();

    pthread_mutex_lock(&g_state_mutex);
    commanded = g_runtime.bd_state;
    pthread_mutex_unlock(&g_state_mutex);

    /* Prefer the drive itself. /mnt/disc can keep files after eject, and the
     * 13.42 log showed mnt-disc-files while a different title was running. */
    if (commanded != BD_OFF) {
        fd = open("/dev/cd0", O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            memset(&toc, 0, sizeof(toc));
            if (ioctl(fd, CDIOREADTOCHEADER, &toc) == 0) {
                close(fd);
                info->state = DISC_PRESENT;
                info->media_confirmed = 1;
                copy_trunc(info->method, sizeof(info->method), "cd0-toc");
                read_disc_title(info->title, sizeof(info->title));
                return;
            }
            ioctl_errno = errno;
            close(fd);
            if (ioctl_errno == ENXIO || ioctl_errno == ENODEV || ioctl_errno == EIO) {
                info->state = DISC_ABSENT;
                info->media_confirmed = 0;
                if (mount_status > 0) {
                    copy_trunc(info->method, sizeof(info->method), "cd0-no-media-stale-mnt");
                    log_mnt_disc_names();
                } else {
                    copy_trunc(info->method, sizeof(info->method), "cd0-no-media");
                }
                return;
            }
            if (ioctl_errno == EBUSY) {
                info->state = DISC_PRESENT;
                info->media_confirmed = 1;
                copy_trunc(info->method, sizeof(info->method), "cd0-toc-ebusy");
                read_disc_title(info->title, sizeof(info->title));
                return;
            }
        } else {
            open_errno = errno;
            if (open_errno == ENOENT || open_errno == ENXIO || open_errno == ENODEV) {
                info->state = DISC_ABSENT;
                snprintf(info->method, sizeof(info->method), "cd0-open-errno-%d", open_errno);
                return;
            }
            if (open_errno == EBUSY) {
                info->state = DISC_PRESENT;
                info->media_confirmed = 1;
                copy_trunc(info->method, sizeof(info->method), "cd0-open-ebusy");
                read_disc_title(info->title, sizeof(info->title));
                return;
            }
        }
    }

    /* Drive query unavailable, or drive is powered down. Use the mount only
     * as a title source. Files alone are not treated as confirmed media. */
    read_disc_title(info->title, sizeof(info->title));
    if (info->title[0]) {
        info->state = DISC_PRESENT;
        info->media_confirmed = 0;
        copy_trunc(info->method, sizeof(info->method),
                   commanded == BD_OFF ? "drive-off-mnt-title" : "mnt-title");
        return;
    }
    if (mount_status > 0) {
        info->state = DISC_PRESENT;
        info->media_confirmed = 0;
        copy_trunc(info->method, sizeof(info->method), "mnt-disc-files");
        log_mnt_disc_names();
        return;
    }
    if (mount_status == 0 || commanded == BD_OFF) {
        info->state = DISC_ABSENT;
        copy_trunc(info->method, sizeof(info->method),
                   commanded == BD_OFF ? "drive-off-mnt-empty" : "mnt-empty");
        return;
    }
    info->state = DISC_UNKNOWN;
    snprintf(info->method, sizeof(info->method), "unreadable open_errno=%d ioctl_errno=%d",
             open_errno, ioctl_errno);
}

disc_state_t disc_probe(char *disc_title, size_t disc_title_len) {
    disc_info_t info;

    disc_probe_info(&info);
    if (disc_title && disc_title_len)
        copy_trunc(disc_title, disc_title_len, info.title);
    return info.state;
}

int game_detect(char *title_out, size_t title_len, char *seen, size_t seen_len) {
    int mib[4] = {1, 14, 8, 0};
    size_t buf_size = 0;
    uint8_t *buf;
    size_t offset;
    size_t entries = 0;
    int found = 0;

    if (title_out && title_len)
        title_out[0] = '\0';
    if (seen && seen_len)
        seen[0] = '\0';

    if (!g_appinfo)
        return 0;
    if (sysctl(mib, 4, NULL, &buf_size, NULL, 0) || buf_size == 0) {
        log_msg(LOG_WARN, "game_detect sysctl size query failed errno=%d size=%zu",
                errno, buf_size);
        return 0;
    }

    buf = malloc(buf_size);
    if (!buf) {
        log_msg(LOG_ERROR, "game_detect malloc(%zu) failed", buf_size);
        return 0;
    }
    if (sysctl(mib, 4, buf, &buf_size, NULL, 0)) {
        log_msg(LOG_WARN, "sysctl process list failed errno=%d", errno);
        free(buf);
        return 0;
    }

    for (offset = 0;
         offset + SYSCTL_ENTRY_MIN_SIZE <= buf_size && entries < MAX_SYSCTL_ENTRIES;
         entries++) {
        int entry_size;
        pid_t pid;
        app_info_t info;

        memcpy(&entry_size, buf + offset, sizeof(entry_size));
        if (entry_size < SYSCTL_ENTRY_MIN_SIZE ||
            (size_t)entry_size > buf_size - offset) {
            break;
        }

        memcpy(&pid, buf + offset + SYSCTL_PID_OFFSET, sizeof(pid));
        memset(&info, 0, sizeof(info));

        if (pid > 0 && g_appinfo(pid, &info) == 0 && info.title_id[0] != '\0') {
            info.title_id[sizeof(info.title_id) - 1] = '\0';
            if (seen && seen_len) {
                if (!strstr(seen, info.title_id)) {
                    if (seen[0] != '\0')
                        strncat(seen, " ", seen_len - strlen(seen) - 1);
                    strncat(seen, info.title_id, seen_len - strlen(seen) - 1);
                }
            }
            if (title_is_game_id(info.title_id)) {
                found = 1;
                if (title_out && title_len && title_out[0] == '\0') {
                    copy_trunc(title_out, title_len, info.title_id);
                }
            }
        }
        offset += (size_t)entry_size;
    }

    free(buf);
    return found;
}

int rest_watch_init(void) {
    int rc;

    if (!g_evf_open || !g_evf_poll) {
        log_msg(LOG_WARN, "rest-mode event flags unavailable; wake restore only");
        return -1;
    }
    rc = g_evf_open(&g_evf_info, "SceSystemStateMgrInfo");
    if (rc < 0) {
        log_msg(LOG_WARN, "open SceSystemStateMgrInfo failed rc=0x%x", rc);
        g_evf_info = -1;
    }
    rc = g_evf_open(&g_evf_status, "SceSystemStateMgrStatus");
    if (rc < 0) {
        log_msg(LOG_WARN, "open SceSystemStateMgrStatus failed rc=0x%x", rc);
        g_evf_status = -1;
    }
    if (g_evf_info < 0 && g_evf_status < 0)
        return -1;
    log_msg(LOG_INFO, "rest-mode watch active (info=%s status=%s)",
            g_evf_info >= 0 ? "yes" : "no",
            g_evf_status >= 0 ? "yes" : "no");
    return 0;
}

int rest_is_suspending(void) {
    uint64_t info = 0;
    uint64_t status = 0;
    unsigned state;
    const uint64_t suspend_bits =
        0x200000ULL | 0x80000ULL | 0x40000ULL | 0x400ULL | 0x200ULL | 0x100ULL;

    if (!g_evf_poll)
        return 0;

    if (g_evf_info >= 0) {
        if (g_evf_poll(g_evf_info, ~0ULL, 2u, &info) != 0)
            info = 0;
    }
    if (g_evf_status >= 0) {
        if (g_evf_poll(g_evf_status, ~0ULL, 2u, &status) != 0)
            status = 0;
    }

    state = (unsigned)(info & 0xffffu);
    if (state == 1000 && (status & suspend_bits) == 0) {
        g_rest_seen_working = 1;
        return 0;
    }
    /* Fail open until we have observed a normal working state once. */
    if (!g_rest_seen_working)
        return 0;
    if (state == 300 || state == 500)
        return 1;
    if (status & suspend_bits)
        return 1;
    return 0;
}

void notify_toast(const char *msg) {
    notify_request_t req;

    if (!msg)
        return;
    log_msg(LOG_INFO, "notify: %s", msg);
    if (g_config.silent || !g_notify)
        return;
    memset(&req, 0, sizeof(req));
    snprintf(req.message, sizeof(req.message), "%s", msg);
    g_notify(0, &req, sizeof(req), 0);
}

int daemon_lock_acquire(void) {
    char pidbuf[32];
    int n;

    config_ensure_dir();
    g_lock_fd = open(LOCK_PATH, O_RDWR | O_CREAT, 0644);
    if (g_lock_fd < 0) {
        log_msg(LOG_ERROR, "cannot open lock file %s errno=%d", LOCK_PATH, errno);
        return -1;
    }
    if (flock(g_lock_fd, LOCK_EX | LOCK_NB) != 0) {
        log_msg(LOG_ERROR, "another BD-Mute instance is already running");
        close(g_lock_fd);
        g_lock_fd = -1;
        return -1;
    }
    if (ftruncate(g_lock_fd, 0) != 0) {
        /* non-fatal */
    }
    n = snprintf(pidbuf, sizeof(pidbuf), "%d\n", (int)getpid());
    if (write(g_lock_fd, pidbuf, (size_t)n) < 0) {
        /* non-fatal */
    }
    {
        FILE *pf = fopen(PID_PATH, "w");
        if (pf) {
            fprintf(pf, "%d\n", (int)getpid());
            fclose(pf);
        }
    }
    return 0;
}

void daemon_lock_release(void) {
    unlink(PID_PATH);
    if (g_lock_fd >= 0) {
        flock(g_lock_fd, LOCK_UN);
        close(g_lock_fd);
        g_lock_fd = -1;
    }
}
