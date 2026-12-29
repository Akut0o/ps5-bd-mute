#include "bdmute.h"

#include <strings.h>

const char *disc_guard_name(int mode) {
    if (mode == DISC_GUARD_OFF)
        return "off";
    if (mode == DISC_GUARD_STRICT)
        return "strict";
    return "title";
}

int disc_guard_blocks(int mode, const disc_info_t *disc, const char *running_title) {
    if (!disc || mode == DISC_GUARD_OFF)
        return 0;

    if (mode == DISC_GUARD_STRICT)
        return disc->state != DISC_ABSENT;

    /* title: block only when this running game is the disc game, or a
     * confirmed disc is present and its title could not be read. Mere
     * files under /mnt/disc do not block a different installed title. */
    if (disc->title[0] && running_title && running_title[0] &&
        strcasecmp(disc->title, running_title) == 0)
        return 1;
    if (disc->media_confirmed && disc->title[0] == '\0')
        return 1;
    return 0;
}
