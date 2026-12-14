#ifndef WTFG3_ANALOG_SOURCE_IPC_H
#define WTFG3_ANALOG_SOURCE_IPC_H

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATH_MENU_CMD "/data/local/tmp/wtfg3/menu.cmd"

enum wtfg3_menu_action { WTFG3_MENU_NONE, WTFG3_MENU_CONFIRM, WTFG3_MENU_CANCEL, WTFG3_MENU_STOCK };

static enum wtfg3_menu_action wtfg3_menu_selection(bool stock, int button, bool analog_selected)
{
    if (stock)
        return button == 1 && analog_selected ? WTFG3_MENU_STOCK : WTFG3_MENU_NONE;
    if (button == 1)
        return WTFG3_MENU_CONFIRM;
    return button == 0 ? WTFG3_MENU_CANCEL : WTFG3_MENU_NONE;
}

static const char *wtfg3_menu_command(enum wtfg3_menu_action action)
{
    switch (action) {
    case WTFG3_MENU_CONFIRM: return "analog";
    case WTFG3_MENU_CANCEL:
    case WTFG3_MENU_STOCK: return "close";
    case WTFG3_MENU_NONE: return NULL;
    }
    return NULL;
}

/* A writer may publish only into an empty mailbox. The daemon unlinks the
 * pathname after reading it, so replacing an occupied mailbox can lose a command. */
static int wtfg3_publish_menu_command(const char *path, enum wtfg3_menu_action action,
                                     unsigned int busy_retries)
{
    const char *command = wtfg3_menu_command(action);
    if (!command)
        return EINVAL;
    char line[8];
    int length = snprintf(line, sizeof(line), "%s\n", command);
    if (length < 0 || (size_t)length >= sizeof(line))
        return EINVAL;

    char temp[PATH_MAX];
    int required = snprintf(temp, sizeof(temp), "%s.analog-source.XXXXXX", path);
    if (required < 0 || (size_t)required >= sizeof(temp))
        return ENAMETOOLONG;
    int fd = mkostemp(temp, O_CLOEXEC);
    if (fd < 0)
        return errno;

    int error = 0;
    for (size_t sent = 0; sent < (size_t)length;) {
        ssize_t written = write(fd, line + sent, (size_t)length - sent);
        if (written > 0) {
            sent += (size_t)written;
        } else if (written == 0 || errno != EINTR) {
            error = written == 0 ? EIO : errno;
            break;
        }
    }
    if (!error && fchmod(fd, 0644) != 0)
        error = errno;
    if (close(fd) != 0 && !error)
        error = errno;
    if (!error) {
        while (link(temp, path) != 0) {
            if (errno != EEXIST || busy_retries == 0) {
                error = errno;
                break;
            }
            --busy_retries;
            usleep(20000);
        }
    }
    (void)unlink(temp);
    return error;
}

#endif
