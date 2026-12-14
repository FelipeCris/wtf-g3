/* Linux/Android canvas notifications for plane-punch. Original MIT code. */
#ifndef WTFG3_ANALOG_COMPOSITOR_WATCH_H
#define WTFG3_ANALOG_COMPOSITOR_WATCH_H

#include <errno.h>
#include <string.h>
#include <sys/inotify.h>
#include <unistd.h>

#define AC_CANVAS_NAME "sdr-canvas.bin"

enum ac_watch_result { AC_WATCH_IDLE, AC_WATCH_CHANGED, AC_WATCH_LOST };

static inline int ac_watch_open(const char *dir)
{
    int fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
    if (fd < 0)
        return -1;
    if (inotify_add_watch(fd, dir, IN_ONLYDIR | IN_DONT_FOLLOW | IN_DELETE_SELF |
                         IN_MOVE_SELF | IN_MOVED_TO | IN_MOVED_FROM | IN_CLOSE_WRITE |
                         IN_DELETE | IN_ATTRIB) < 0) {
        int failure = errno;
        close(fd);
        errno = failure;
        return -1;
    }
    return fd;
}

/* The directory watch survives the producer's atomic rename. Publications
 * queued while rendering trigger one snapshot read of the newest file. */
static inline enum ac_watch_result ac_watch_read(int fd)
{
    char events[4096];
    ssize_t bytes = read(fd, events, sizeof(events));
    if (bytes < 0 && (errno == EAGAIN || errno == EINTR))
        return AC_WATCH_IDLE;
    if (bytes <= 0)
        return AC_WATCH_LOST;
    enum ac_watch_result result = AC_WATCH_IDLE;
    for (size_t pos = 0; pos < (size_t)bytes;) {
        struct inotify_event event;
        memcpy(&event, events + pos, sizeof(event));
        const char *name = events + pos + sizeof(event);
        if (event.mask & (IN_IGNORED | IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT))
            return AC_WATCH_LOST;
        if ((event.mask & IN_Q_OVERFLOW) ||
            (event.len >= sizeof(AC_CANVAS_NAME) &&
             memcmp(name, AC_CANVAS_NAME, sizeof(AC_CANVAS_NAME)) == 0))
            result = AC_WATCH_CHANGED;
        pos += sizeof(event) + event.len;
    }
    return result;
}

#endif
